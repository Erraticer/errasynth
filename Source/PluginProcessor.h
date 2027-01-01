#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <array>
#include "synth_constants.h"
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// ================= Vital engine (GPLv3, (c) Matt Tytel) =================
#include "synth_base.h"
#include "value_bridge.h"

#include "UndoHistory.h"
#include "Serum2BankOffer.h"

#if ERRA_FX_ONLY
// poly_float is the layout the engine reads its input in; the synth build never
// needs the type here, the effect build keeps a scratch buffer of it.
#include "poly_values.h"
#endif

class ErraSynthAudioProcessor;
namespace osui { class KeyboardWheel; }
namespace errasynth_control { struct ParameterChange; }

class ControlServer;

// VitalEngine exposes SynthBase's protected process methods and routes the
// callbacks Vital fires for host-visible changes back into the AudioProcessor,
// which owns the parameter list the host sees.
//
// Same division of labour Vital's own plugin uses (src/plugin/synth_plugin.{h,cpp}),
// except there the AudioProcessor *is* the SynthBase. We keep them separate so
// ErraSynth stays free to layer preset import on top.
#include "wasm_module_chain.h"   // errasynth::WasmModuleChain — the user module DSP
#include "TakeRecorder.h"        // errasynth::TakeRecorder — the REC page's buffer
#include "Audio/CallbackMeter.h"
#include "AudioTap.h"            // errasynth::AudioTap — the `listen` stream's ring
#include "SamplePreview.h"       // errasynth::SamplePreview — the SAMPLE page's audition
#include "ui/SampleEdit.h"
#include "Vst3ZoneInput.h"
#include "Vst3HostInput.h"
#include "InstrumentMidi.h"
#include "PresetDemo.h"
namespace errasynth::demo { class Player; }
#include "NoteSequencer.h"       // errasynth::NoteSequencer — the piano roll's scheduler
#include "ai/AiSession.h"        // osai::AiSession — the AI page's conversation and undo

// The user module slot table.  The full definition is in user_module_rack.h
// (vital's), which only the .cpp needs; the header only carries a pointer.
namespace vital { class UserModuleRack; }

// ================= engine wrapper =================
namespace erra { struct PreparedTables; }
class VitalEngine : public HeadlessSynth
{
public:
    using SynthBase::processAudio;
#if ERRA_FX_ONLY
    // the effect build's one audio entry point
    using SynthBase::processAudioWithInput;
#endif
    using SynthBase::processMidi;
   #if ! ERRA_FX_ONLY
    struct Wheel
    {
        std::atomic<unsigned> revision { 0 };
        // Physical MIDI moves the display without owning a DAW automation
        // write. Keep the two invalidation boundaries independent.
        std::atomic<unsigned> parameterWrites { 0 }, notifyEpoch { 0 };
        std::atomic<unsigned> inputEpoch { 0 };
        std::atomic<float> display { 0 };
        std::atomic<bool> touched { false };
        void external (float raw) { display.store (raw); ++revision; }
    };
    Wheel bend, modulation;
    std::atomic<float> mousePitch { -1.f }; // host units, negative when not held
    // A global parameter write supersedes all channels. Later MIDI may
    // reclaim just one channel or one MPE zone before a live preset switch.
    std::atomic<unsigned> midiBendMask { 0 };
    void restorePitch (bool wholeProject);
    int bendChannel = 0;
    bool bypassBendRelease = false;
    std::atomic<bool> wheelMpe { false };
    erra::ZoneInput zoneInput;
    erra::HostInputs hostInputs;
    void zonesThrough (int sample)
    {
        zoneInput.through (sample, [this] (int master, int size) {
            midi_manager_->setVst3Zone (master, size);
        });
    }
    void pitchWheelMidiChanged (float) override;
    void modWheelMidiChanged (float) override;
    Wheel* wheelFor (const std::string& name)
    {
        return name == "pitch_wheel" ? &bend : name == "mod_wheel" ? &modulation : nullptr;
    }
    unsigned wheelWrite (const std::string&, float);
   #endif
    void processMidiChunk (errasynth::MidiChunkCursor& cursor, int offset, int count)
    {
        cursor.dispatch (offset, count, [this, offset] (const juce::MidiMessageMetadata& event, int position) {
           #if ! ERRA_FX_ONLY
            if (zoneInput.block) zonesThrough (offset + position);
            if (event.numBytes == 3 && (event.data[0] & 0xf0) == 0xe0)
                bendChannel = event.data[0] & 15;
           #endif
            midi_manager_->processMidiMessage (event.getMessage(), position);
        });
       #if ! ERRA_FX_ONLY
        if (zoneInput.block) zonesThrough (offset + count - 1);
       #endif
    }
    using SynthBase::processKeyboardEvents;
#if ! ERRA_FX_ONLY
    void processBypassRelease (const juce::MidiMessageMetadata&, int position);
#endif
    using SynthBase::processModulationChanges;
    using SynthBase::loadFromJson;

    explicit VitalEngine (ErraSynthAudioProcessor& owner);
    ~VitalEngine() override;

    // SynthBase hooks: without these the on-screen keyboard, the modulation matrix
    // and host automation all silently do nothing.
    void setValueNotifyHost (const std::string& name, vital::mono_float value) override;
    void beginChangeGesture (const std::string& name) override;
    void endChangeGesture (const std::string& name) override;
    const juce::CriticalSection& getCriticalSection() override;
    void pauseProcessing (bool pause) override;

    // whole engine state: all controls, modulations, wavetables, LFOs, sample
    juce::String stateToString();
    bool loadStateDocument (json, bool restoreSample);

    // M3. Same document as stateToString(), except that the sample audio may be
    // moved out to a folder beside `target` - see Source/PresetAssets.h for the
    // rule that decides. `note` says what happened when it was not the plain
    // case (folded, or folded and then put back because a write failed); empty
    // means "nothing worth a word on the status bar". The document returned is
    // always writable: when folding fails it is the inline one, which is large
    // but valid.
    // A draft can name just the serialized copy. The live patch stays untouched.
    juce::String stateToStringForFile (const juce::File& target, juce::String& note,
                                       const juce::String& copyName = {});

    // Prebuilt PCM is only supplied by the current-version Serum 2 converter.
    bool applyWithRollback (json&, std::string& error, vital::Sample* prepared = nullptr,
                            erra::PreparedTables* tables = nullptr);

    // The reading half. Behaves like SynthBase::loadFromFile - same errors, same
    // preset name, same full GUI refresh - and in addition pulls the audio back
    // in from the sidecar when the document references files. A sidecar that is
    // missing or unreadable is an error here rather than a silent empty sampler:
    // half a preset is worse than a refused one.
    bool loadPresetFile (const juce::File&, std::string& error,
                         std::vector<juce::String>* notes = nullptr,
                         std::vector<juce::String>* dropped = nullptr,
                         std::shared_ptr<const errasynth::PresetDemo>* demo = nullptr,
                         std::shared_ptr<const juce::StringArray>* tags = nullptr);

    using Tags = std::shared_ptr<const juce::StringArray>;
    Tags presetTags() const { return std::atomic_load (&tags_); }
    void replaceTags (Tags tags) { std::atomic_store (&tags_, std::move (tags)); }

private:
    SynthGuiInterface* getGuiInterface() override;
    ErraSynthAudioProcessor& owner_;
    Tags tags_; // Immutable native metadata, shared with host state capture.

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VitalEngine)
};

// ================= plugin =================
class ErraSynthAudioProcessor : public juce::AudioProcessor,
                                public ValueBridge::Listener,
                                private juce::AsyncUpdater,
                                //  Undo needs one deferred commit: an edit that
                                //  has no mouseDown/mouseUp of its own (a
                                //  dropdown pick, a matrix connect, an import)
                                //  has to settle before its snapshot is taken,
                                //  and a timer that is re-armed on every write
                                //  is what turns a burst of writes into one
                                //  step. See armUndoCommit().
                                private juce::Timer
{
public:
    ErraSynthAudioProcessor();
    ~ErraSynthAudioProcessor() override;

    // Immutable example. Neither the editor nor the sequencer owns these notes.
    using PresetDemo = errasynth::PresetDemo;
    std::shared_ptr<const PresetDemo> presetDemo() const { return std::atomic_load (&demo_); }
    bool startDemoPreview (juce::String& error);
    enum class DemoStart { started, retry, cancelled, failed };
    DemoStart tryStartDemoPreview (std::shared_ptr<const PresetDemo>, std::optional<unsigned>& ticket,
                                   juce::String& error);
    DemoStart tryStartLiveDemoPreview (std::shared_ptr<const PresetDemo>, std::optional<unsigned>& ticket,
                                       juce::String& error);
    void stopDemoPreview (bool manual = false);
    bool demoPreviewActive() const;
    double demoPreviewPpq() const;
    juce::String demoPreviewStatus() const;
    bool legacyPatternMix() const { return legacyMix_.load(); }
    // A temporary, explicit audition. It never arms playback in the host or
    // changes the saved project source. Only the message thread starts one.
    bool startProjectPreview();
    void stopProjectPreview() noexcept;
    // Closing the editor may only cancel the temporary preview. Some older
    // projects own an independent transport that must survive the window.
    void dismissProjectPreview() noexcept { projectRequest_.store (false, std::memory_order_release); }
    bool projectPreviewActive() const noexcept;
    bool projectHostBusy() const noexcept { return projectHostBusy_.load(); }

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    // A device change takes the audio thread away mid-take, and a recorder left
    // saying "rolling" with nobody filling it would hold the REC button down for
    // ever. stop() is what lets the page finish the take off; the samples already
    // captured are kept, because they are real audio.
    void releaseResources() override;
   #if ERRA_FX_ONLY
    void reset() override;
   #else
    const char* rateWaitReason() const noexcept;
    static constexpr const char* rateRecovery() noexcept
    {
        return "Stop and release notes. After the tail, save a copy and reopen it. Check the active rate.";
    }
    int appliedOversampling() const noexcept { return rateIndex_.load(); }
    int effectiveOversampling() const noexcept { return rateFactor_.load(); }
   #endif
    bool audioPrepared() const noexcept { return audioPrepared_.load(); }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlockBypassed;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
#if ERRA_FX_ONLY
    // The effect's audio path: input -> chain -> output, with none of the
    // synth's note handling around it.  Called from processBlock so there is one
    // host-facing entry point either way.
    void processBlockFx (juce::AudioBuffer<float>&, juce::MidiBuffer&);
#endif
#if ERRA_FX_ONLY
    // The FX build has a window: four tabs (FX / MODULES / MATRIX / PRESETS), the
    // modulation dock underneath and no keyboard.  Same editor class - the page
    // whitelist lives in ErraSynthEditor::buildPages, under the same switch, so
    // there is one window implementation rather than two that drift.
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
#else
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
#endif
    const juce::String getName() const override
    {
#if ERRA_FX_ONLY
        return "ErraSynth FX";
#else
        return "ErraSynth";
#endif
    }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool supportsMPE() const override { return true; }
    double getTailLengthSeconds() const override { return 3.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override;
    void changeProgramName (int, const juce::String&) override {}
    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParameter; }
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // a control was edited in the GUI or written by the host
    void parameterChanged (std::string name, vital::mono_float value) override;

    // ---- preset import ----
    bool importFxp (const juce::File&);        // Serum 1, VST2 .fxp (zlib)
    bool importSerum2 (const juce::File&);     // Serum 2, .SerumPreset (zstd + cbor)
    bool importVital (const juce::File&);      // .vital
    bool importPreset (const juce::File&);     // dispatch on content, not extension
    // Editor and REAPER VST3 Agent loads call this immediately after a successful import.
    void notifyEditorPresetLoaded();
    // One completed external parameter request, on the message thread.
    void notifyBridgeParameterEdit();
    bool canCheckBridgeClock() const
    {
        // A new strict gesture settles the previous timer first. Only allow
        // chaining when it, too, was an unchanged bridge request.
        return ! moduleEditBusy() && (! isTimerRunning() || undoCheckClock_.load() != ClockCheck::none);
    }
    void noteUnchangedBridgeBatch (bool withTempo);
    // Runs a strict single-tempo write exactly once, inside its own gesture.
    void editBridgeTempo (float before, float target, double bpm, const std::function<bool()>& write);
    // Message-thread preset requests only. No bank, history or project mutation on refusal.
    bool rejectPresetDuringWrite();
    juce::uint32 presetWriteRefusedAt() const noexcept { return presetWriteRefusedAt_.load(); }
    static juce::String presetWriteReason();
    juce::VST2ClientExtensions* getVST2ClientExtensions() override;
    juce::VST3ClientExtensions* getVST3ClientExtensions() override;
    // For interactive imports and external workers only. A queued request
    // has not succeeded until the message-thread completion reports it.
    bool canQueueSerum2 (const juce::File&) const;
    using ImportCallback = std::function<void (bool loaded, bool cancelled)>;
    using BankApproval = std::shared_ptr<const serum2::BankOffer>;
    using BankReview = std::function<void (BankApproval)>;
    void requestSerum2 (const juce::File&, ImportCallback,
                        std::shared_ptr<std::atomic<bool>> claim = {},
                        BankReview review = {}, BankApproval approved = {});

    //  What the bar's DEF button calls. Prefers Default.errasynth from the
    //  library (the user's own version, if they made one); when the library has
    //  presets but was never seeded with a Default, writes the factory patch
    //  that is compiled into this binary and loads that. Clicking is an
    //  explicit request for the default, which is what makes writing it here
    //  right even though automatic seeding leaves a user-owned library alone.
    bool loadFactoryDefaultPreset();

    // ---- factory content ----
    //  Put the presets the synth ships with into the user's own library, so a
    //  fresh install has something in the menu before the user has saved
    //  anything.  Called from presetRoots(), which every listing path goes
    //  through - the browser, `preset list`, `preset load` and the AI's own
    //  library command all end up there.
    //
    //  Two things it deliberately does not do: it never writes into an install
    //  folder (those are read-only in practice, and a per-user library is what
    //  survives an upgrade), and it never writes into a library that already has
    //  anything in it - so deleting the factory patch is a real deletion, and it
    //  only comes back if the whole folder is emptied.  A no-op after the first
    //  call in a session.
    static void ensureFactoryPreset();

    // ---- skins ----
    //  The skin format ships with one example in `resources/skins/`, written into
    //  the user's own Skins folder on first run - the same shape as
    //  ensureFactoryPreset, and for the same reasons: the resource is compiled in
    //  (so there is no second file to install), and a folder that already holds
    //  any .erratheme is a folder its owner has taken over, so nothing is added
    //  to it.  Without this the format is documented and unexercised: a user has
    //  no file to open, and the one thing a skin format needs is an example that
    //  is known to load.
    static void ensureFactorySkin();

    // ---- mascots ----
    //  One example character, written into the user's own Mascots folder on
    //  first run - the same shape as the two above, and for the same reason: an
    //  empty folder teaches nobody the format, and a format nobody can see is a
    //  format nobody uses.
    //
    //  It differs from the skin example in one way worth naming: that one copies
    //  a file out of BinaryData, this one *draws* its frames - the built-in
    //  vector character, rendered to PNG with the same geometry the editor draws
    //  it with.  Shipping pre-made PNGs would be a second description of what
    //  the character looks like, free to drift from the first.
    //
    //  The packs under resources/mascots/ are a different thing and are copied in
    //  beside it: they are not a second description of Default, they are *other*
    //  characters, and no vector code draws them.  So a fresh install now starts
    //  with Default - still drawn, still the template the readme tells you to
    //  copy - plus whatever characters the release shipped.  See
    //  erraSynthFactoryMascotsDir().
    static void ensureFactoryMascot();

    // ---- preset save ----
    //  Writes the live state out as a Vital preset (.vital, the engine's own
    //  writer), as the native .errasynth file - the same state document in
    //  plain readable JSON, so a patch can be diffed and versioned like code -
    //  or as a Serum 1 .fxp, assembled by hand from the engine state by
    //  FxpExporter (the inverse of the FxpVitalConverter import path; wavetable
    //  bodies travel as name-only references, so they resolve by name or fall
    //  back to a sine on a foreign machine, reported as missing on import).
    bool savePreset (const juce::File&);

   #if ! ERRA_FX_ONLY
    // Explicit opt-in only. Capture notePatternRevision() and previewEditEpoch()
    // before opening the chooser. The new native copy never becomes the selection.
    juce::Result savePresetCopyWithProjectDemo (const juce::File& newFile,
                                                 std::uint32_t expectedPatternRevision,
                                                 std::uint64_t expectedEditEpoch);
   #endif

    // ---- a generated clip into the sample slot ----
    //  The AI page's sound-generation path lands here: the service returns a
    //  wav of some seconds, and this puts it where the sample oscillator reads
    //  from and makes it audible.
    //
    //  It is deliberately not an import. An import installs a whole preset; a
    //  sample is one new sound source dropped into whatever the user is already
    //  building, so the preset stays and only the sample changes. Its first
    //  caller was the AI page, but nothing about it is specific to generated
    //  audio: the sample page's name strip and the editor's file drop go in
    //  through this same door.
    //
    //  Message thread only - it swaps a buffer the audio thread reads, and it
    //  spins on the engine's own hand-off exactly like a preset load does. See
    //  the note above importFxp about why no extra lock belongs around this.
    //  zoneIndex names the zone the clip goes into; -1 keeps the older meaning
    //  of "wherever a plain load goes", which has always been zone 0. Naming a
    //  zone is how the sample page's drop lands on the zone the user selected
    //  rather than always on the first one - the engine's zone table is what
    //  owns the rows, so this can only pick one of them, never add one.
    //  Returns "" on success or the reason it failed.
    juce::String loadSampleFile (const juce::File& wav, const juce::String& name,
                                 int zoneIndex = -1);

    // ---- one recording, cut into a kit ----
    //  S0 + S1 of the slice work: `osslice::slice()` finds the transients, this
    //  turns each one into a zone, and the whole table goes in through
    //  `Sample::replaceZones` in a single publish.
    //
    //  Why this is a kit and not a pitched instrument: measured on real stems,
    //  half a minute of material covered 7-9 pitch classes, polyphonic takes
    //  sliced into chords, and sustained/legato playing produced no pieces at
    //  all. A drum loop has none of those failure modes - its structure *is* the
    //  transients - so it is the half of the idea that can be promised.
    //
    //  It replaces the zone table rather than adding to it. A caller that has
    //  just decided the table should be "these 24 pieces" is describing the whole
    //  instrument, and merging that into whatever was there would leave rows the
    //  caller never saw and the user cannot explain.
    //
    //  Message thread only, for the same reason loadSampleFile is: it publishes
    //  a bank the audio thread reads. The work is bounded by the file, not by the
    //  block size (~30 s of audio is ~10^4 FFT frames).
    struct KitDraft
    {
        std::vector<juce::AudioBuffer<float>> clips;
        std::vector<int> starts;
        juce::AudioBuffer<float> sourceAudio; // selection, before edge fades
        int firstKey = 36, rate = 0;
        juce::String label;
        juce::File source;
    };
    // A confirmation is valid only for the same SAMPLE bank and edit history.
    struct KitTarget
    {
        const void* bankOwner = nullptr;
        int version = 0, zones = 0;
        std::uint64_t epoch = 0;
        bool empty = false;
        bool sameBank (const KitTarget& other) const
        {
            return bankOwner && bankOwner == other.bankOwner && version == other.version
                   && zones == other.zones && empty == other.empty;
        }
    };
    KitTarget kitTarget() const;
    enum class KitResult { ok, targetChanged, invalid };
    KitResult publishKit (const KitDraft&, const KitTarget&, bool replaceConfirmed, bool slicesOnly);

    struct SliceKitReport
    {
        bool ok = false;
        juce::String message;       //  what happened, in the words the status bar uses

        //  A refusal in two parts, because a status row has two sizes of type in
        //  it: `headline` is the one clause that has to be read ("this is
        //  continuous sound, not hits") and `detail` is the evidence under it
        //  ("294 cuts in 30 s ..."). The slicer writes them as one sentence and
        //  message keeps that shape, so the control port and the preset bar are
        //  unaffected; these two exist for the page that draws them apart.
        juce::String headline;
        juce::String detail;        //  the slicer's own sentence, when there is one

        int pieces = 0;
        int firstKey = 0;           //  MIDI note of the first piece
        int lastKey = 0;
        int onsetsFound = 0;
        int droppedOver = 0;        //  hits past the last key the kit was given
        int replacedZones = 0;      //  rows the table had before

        //  Two numbers the status row needs to be honest about a kit that is not
        //  "one hit, one key": how many sounds the grouping found, and how many
        //  hits were kept with the hit before them because they were too close to
        //  be a key of their own. `pieces` is what landed on the keyboard.
        int sounds = 0;
        int foldedHits = 0;

        //  The density refusal, in the two directions a page needs it. Refused:
        //  `forcePieces` is what `force` would deliver, which is the whole of the
        //  "cut anyway (64)" offer - a refusal that cannot say how much it would
        //  give is asking the user to press a button blind. Accepted through
        //  force: `forced` is set so the result row can admit it.
        int forcePieces = 0;
        bool forced = false;

        double milliseconds = 0.0;
        double seconds = 0.0;       //  source length
        int sampleRate = 0;
        int channels = 0;

        //  The detector's own numbers, passed through untouched. A probe needs
        //  them to tell "your file has no hits" from "the margin ended up above
        //  every hit", and those are the same sentence otherwise.
        int frames = 0;
        float fluxP50 = 0.0f;
        float fluxP90 = 0.0f;
        float fluxPeak = 0.0f;
        float threshold = 0.0f;
        int aboveLine = 0;
        int localMaxima = 0;
        float density = 0.0f;       //  detected hits per second
    };

    //  Publishing replaces the full table. firstKey sets the first mapping.
    //  maxKeys caps how many keys the
    //  cut may use, which is what keeps it inside replaceZones' ceiling.
    //
    //  `force` cuts material the detector calls continuous anyway - see
    //  osslice::Options::force. It is the second press ("cut anyway"), never the
    //  default: the guard exists because 280 hits are usually a loop, and a
    //  feature that silently ignored that would make the refusal pointless.
    //  `onePerSound` groups the pieces by timbre and keeps one key per sound
    //  instead of one per hit; `soundMergeDb` is how far apart two pieces may be
    //  and still count as the same instrument. Both are in osslice::Options,
    //  where the measurements behind the numbers live.
    SliceKitReport sliceSampleToKit (const juce::File& wav, int firstKey = 36, int maxKeys = 64,
                                     float sensitivity = 0.4f, bool force = false,
                                     bool onePerSound = true, float soundMergeDb = 4.5f);

    //  The same cut over part of a file. TRANSCRIBE's selection is the material
    //  the user actually framed, so a kit cut there has to come from that span
    //  and nothing else; a whole-file cut is just this with lengthSeconds 0.
    //
    //  The span is read in *stereo* on purpose. The page keeps a mono mixdown
    //  for its waveform and its audition - that is a picture, and halving the
    //  read is what makes scrubbing a long file feel immediate - but cutting
    //  from it would turn every kit into a mono kit for no reason the user
    //  asked for. Dropping the right channel is a 6 ms-per-hit save and a
    //  permanent loss, so the span is re-read here instead.
    SliceKitReport sliceFileSpanToKit (const juce::File& wav, double startSeconds, double lengthSeconds,
                                       const juce::String& label,
                                       int firstKey = 36, int maxKeys = 64,
                                       float sensitivity = 0.4f, bool force = false,
                                       bool onePerSound = true, float soundMergeDb = 4.5f,
                                     KitDraft* draft = nullptr);

    //  The core of the cut: a buffer in, a published zone table out. Both entry
    //  points above end here, so a kit built from a selection and a kit built
    //  from a file cannot drift apart - the fade lengths, the DC blocker, the
    //  key layout and the three controls switched on afterwards all live in one
    //  place.
    //
    //  Takes the buffer by value so the DC blocker can run in place: a caller
    //  that has just read the file hands it over with std::move and pays no
    //  copy. `label` is what the sample strip ends up called.
    SliceKitReport sliceBufferToKit (juce::AudioBuffer<float> audio, double sampleRate,
                                     const juce::String& label,
                                     int firstKey = 36, int maxKeys = 64,
                                     float sensitivity = 0.4f, bool force = false,
                                     bool onePerSound = true, float soundMergeDb = 4.5f,
                                     KitDraft* draft = nullptr);

    // Where generated clips are written: Documents/ErraSynth/Generated by
    // default, or SETTINGS' GENERATED row when that is filled in. Inside the
    // content tree so it is covered by whatever backs that up, and its own
    // folder so a user can find - and delete - everything the synth synthesised
    // for them without hunting through wavetables. The override exists because
    // this is the folder that fills up, and a second disk is a thing a content
    // tree with presets and skins in it may not want to follow.
    static const juce::File& generatedAudioDir();

    // Where exported patterns go: Documents/ErraSynth/MIDI. Kept apart from
    // Generated\ for the same reason samples are not in Wavetables: one folder
    // per kind of content, and a score is not a generated clip.
    static const juce::File& generatedMidiDir();

    // ---- offline analysis: the audio regression channel ----
    // Renders the loaded preset offline with the audio thread parked, and returns
    // a JSON fingerprint of what came out: level, peak, crest factor, zero
    // crossing rate, attack time, spectral centroid and eight log-spaced band
    // levels.  Level plus spectral shape is enough to tell "the wavetable did not
    // load" (right level, wrong shape), "the master trim is wrong" (right shape,
    // wrong level) and "the preset inherited the previous one's table" apart -
    // none of which the parameter dump can see.  Same build + same preset + same
    // arguments always give the same numbers, so a converter change that alters
    // the sound is caught by diffing numbers instead of by ear.
    //
    //  `dumpTo` writes the very buffer those numbers came from.  Measuring the
    //  render twice - once for numbers, once for a file - would be two renders,
    //  and two renders of the same note are what this function was fixed to stop
    //  disagreeing with itself.  Empty file = measure without keeping the audio.
    juce::String analyseLoadedPreset (double seconds, int note, float velocity,
                                      const juce::File& dumpTo = {},
                                      const std::function<bool ()>& prepare = {});

    //  The render above, without the numbers taken off it.
    //
    //  Split from analyseLoadedPreset (which wants only the fingerprint) rather
    //  than copied, so a caller that wants the samples does not pay for a JSON
    //  parse and a table of statistics it never reads - and so the two cannot
    //  drift apart the day one of the quiet-flush or time-zero details is
    //  touched. The samples-wanting caller used to be the MATCH page's GROW
    //  search; that search and its page are gone (tag `match-final-20261024`),
    //  so a `dumpTo` caller today is new code and should say why it needs the
    //  audio rather than the numbers.
    //
    //  `prepare` runs inside the measurement window: after the audio thread is
    //  parked and before the callback lock is taken. That is the only place a
    //  wavetable may be rebuilt during a render. Rebuilding anywhere earlier
    //  lets the audio thread read a table that is being rewritten, and anywhere
    //  later - inside the lock - deadlocks on the engine's own "wait for the
    //  audio thread to let go of the old table" spin, which is the trap the
    //  comment about preset loads warns about. Returning false abandons the
    //  render, so `renderLoadedNote` returns false with `out` untouched.
    //
    //  False means the engine is not ready; `out` is then untouched.
    bool renderLoadedNote (double seconds, int note, float velocity,
                           const juce::File& dumpTo,
                           juce::AudioBuffer<float>& out,
                           const std::function<bool ()>& prepare = {});

    //  Put the engine's own wave shapes into a wavetable slot, replacing whatever
    //  the slot held (a sample cut from a wav, usually).
    //
    //  This is the difference between the two things MATCH can do. With the
    //  sample's frames in slot 0 every candidate is a way of playing the
    //  recording; with these frames in slot 0 a candidate is a synth patch whose
    //  oscillator is the engine's, and the recording is only a target to measure
    //  against. The second is what Synplant's Genopatch produces, and the reason
    //  a grown node can be carried into another project without its wav.
    //
    //  False means nothing was changed: `error` then says why.
    bool installPredefinedTable (int slot, juce::String& error);

    //  The same shapes, pushed through the wave modifiers - so the table holds a
    //  waveform that does not exist anywhere in the engine's presets, built from
    //  harmonics rather than played back from a recording.
    //
    //  Three knobs, each a continuous coordinate a search can walk:
    //    `warpH`  WaveWarpModifier horizontal power, -1..1. Bends the phase axis,
    //             which moves where the harmonics sit rather than how loud.
    //    `warpV`  vertical power, -1..1. Vertical warp redistributes amplitude
    //             across the cycle - the axis that turns a saw into something
    //             with a different harmonic slope.
    //    `fold`   WaveFoldModifier boost, 0..1. Folding reflects the wave back on
    //             itself, so it *adds* harmonics above what the shape had.
    //
    //  Cost is 46 ms for the whole table (docs 17.6), which is why this is a
    //  per-candidate step and not a per-parameter one: at 0.22 ms a frame the
    //  rebuild only pays for itself once the frames to be read are known.
    //
    //  Must be called with the audio thread parked. renderLoadedNote's `prepare`
    //  hook exists to be that place.
    //
    //  `smooth` is the difference between six waveforms and 257. The engine's
    //  own `initPredefinedWaves()` lays six shapes at frames 0/42/85/128/171/214
    //  and then sets the interpolation style to kNone, so every position between
    //  two shapes sounds exactly like the shape before it - measured: 17 points
    //  across 0..256 came back as six flat shelves, and five genes that exist to
    //  move the frame (FRAME, DEPTH, F-ATK, F-POW, L-AMT) all read under 0.01 dB
    //  of effect because they share that one six-valued axis. With kLinear the
    //  same sweep is a ramp, and the frame axis becomes what its 0..256 range
    //  claims.
    bool installShapedTable (float warpH, float warpV, float fold, bool smooth,
                             juce::String& error);

    //  Slot 0's frames, built out of the recording instead of the six shapes.
    //
    //  Why this exists: the shapes table is six static single-cycle waves
    //  (sin / saturated sin / triangle / square / pulse / saw, see
    //  `PredefinedWaveFrames::kNumShapes`), and every frame between them is a
    //  blend of two of those. Measured over 39 grow runs, the worst band sat at
    //  B6/B7 (2137-10492 Hz) in essentially every one of them at 12-24 dB, and
    //  the best run of all (3.7069 mean) still carried 12.35 dB there. A mean of
    //  3.7 dB assembled from seven good bands and one 12 dB hole is a number
    //  about the search, not about the sound; the ear hears the hole. The hole
    //  is not a search failure - a stack of six harmonic textbook waves has
    //  nothing at 2-10 kHz to offer a plucked string's attack noise or its
    //  inharmonic partials, so no genome could ever fill it.
    //
    //  `initFromAudioFile(kPitched)` is the engine's own answer and it was
    //  already sitting on the creator this file had in hand: it detects the
    //  recording's period, then lays 257 frames of the recording itself - each
    //  frame one cycle, phase-aligned - along the frame axis. The frame axis
    //  therefore becomes *time through the recording*, which is what makes the
    //  What a shape gene would cost. GROW currently renders a candidate in 36 ms;
    //  if moving a wave modifier's keyframe costs more than that, then a genome
    //  that includes waveform shape cannot be searched the way the 13 continuous
    //  parameters are searched, and the architecture has to change before the
    //  genes do. Measured rather than estimated, because the estimate ("257
    //  frames of 2048 samples") leaves out normalisation and the table hand-over.
    juce::String probeShapeRebuild (int rounds);

    // Empty until something has actually happened. It used to start at "Init",
    // which is the very word the preset field falls back to when the engine has
    // no name - so a fresh launch already said it twice, in two places, before
    // the user had done anything. See the 2026-10-08 note on the top bar.
    juce::String lastImportMessage;
    bool lastImportOk = true;
    //  What kind of event the message above describes, so a reader does not have
    //  to guess from the text. The bar shows a word only for the first two: a
    //  save, a sliced sample or a generated clip also writes `lastImportMessage`,
    //  and none of them is a load that could have failed part-way.
    enum class ImportKind { other, loaded, failed };
    ImportKind lastImportKind = ImportKind::other;
    //  Whether the preset bar says the line above out loud. A successful import
    //  does not: the bar used to repeat what the report button beside it already
    //  shows - "Serum 2   (15 mapping note(s))" sitting 12px from a red "! 15" -
    //  and the source word (Serum 1 / Serum 2 / .vital) says nothing the preset
    //  field does not. Refusals are never quiet: both drop doors ignore the
    //  reason they are handed back, so the bar is the only place a refused drop
    //  can speak. lastImportMessage keeps its value either way - the control
    //  port echoes it in five places and the forked editor has a status label of
    //  its own reading it.
    bool lastImportMessageQuiet = false;
    //  Bumped by the one door that writes the message above. The bar has to tell
    //  "something just happened" from "the same thing is still the last thing
    //  that happened", and the text alone cannot: a file refused twice in a row
    //  produces the same sentence, and comparing strings would swallow the
    //  second refusal. Atomic because the control port writes it off the message
    //  thread and the editor reads it at 20 Hz.
    std::atomic<std::uint32_t> lastImportSeq { 0 };
    int missingWavetables = 0;                 // external refs the last import could not find
    // What the last import had to approximate or skip, so it is data rather than
    // a sentence: a scan over the library can rank the gaps instead of guessing.
    std::vector<juce::String> lastImportNotes;    // substitutions, drops, conflicts
    std::vector<juce::String> lastImportDropped;  // parameter names Vital has no home for
    std::vector<juce::String> lastImportMissing;  // external .wav refs that did not resolve
    // Names that did resolve to *several* files. Listed apart from missing: the
    // file is on this disk, but a basename cannot say which copy the preset
    // meant, so the import refuses it rather than play the wrong table.
    std::vector<juce::String> lastImportAmbiguous;
    juce::File lastPresetDir { erraSynthPresetsDir() };

    VitalEngine& engine() { return *vital; }

    // ---- recording the synth's own output ----
    //  The REC page's buffer. It lives on the processor rather than on the page
    //  because the tap that fills it is in processBlock - the audio thread - and
    //  the page is a component that may not exist at all (a host can run the
    //  plugin with no editor open). See TakeRecorder.h for the threading rules.
    errasynth::TakeRecorder& recorder() { return recorder_; }

    // Message-thread handoff between editors of this one instance. The draft
    // is never serialized to a project/preset or used to drive the sampler.
    struct RecordingDraft
    {
        osui::sampleedit::Pcm audio;
        osui::sampleedit::Edit edit;
        juce::String lastFile;
        std::uint64_t context = 0;
        int take = 0;
        float peakDb = -100.0f;
        bool silent = false, pending = false;
    };
    RecordingDraft& recordingDraft() { return recordingDraft_; }
    std::uint64_t recordingContext() const noexcept { return recordingContext_.load(); }

    // ---- the live audio stream (`listen`) ----
    //  The ring the `listen` command reads from. Same placement and the same
    //  threading rules as recorder(): filled at the end of processBlock on the
    //  audio thread, read by the Connection that asked for the stream. See
    //  AudioTap.h.
    errasynth::CallbackMeter& callbackMeter() { return callbackMeter_; }
    errasynth::AudioTap& audioTap() { return audioTap_; }

    // ---- the piano roll ----
    //  The pattern the audio thread schedules. It lives on the processor rather
    //  than on the page for the same reason the recorder does: a host can run
    //  the plugin with no editor open, and the notes have to keep playing. The
    //  page edits notePattern() and then calls publishNotePattern() - that call
    //  is the hand-off, and forgetting it means the edit is visible and silent,
    //  which is exactly the failure that looks like "the grid does nothing".
    //
    //  Message thread only. The audio thread never sees this object; it sees the
    //  snapshot noteSequencer_ made of it (see NoteSequencer.h for the rules).
    errasynth::NotePattern& notePattern() { return notePattern_; }
    void publishNotePattern()
    {
        if (notePattern_.count == 0) projectRequest_.store (false);
        noteSequencer_.publish (notePattern_);
    }

    // The page's hand-off, and the port's: bump a revision so a poller can tell
    // "someone else edited this" from "nothing moved", then publish. One writer
    // of both, or the grid and the scheduler can disagree about what is playing.
    // Preview frames reach the sequencer but only the completed edit belongs
    // to the host project. Compare the same representation getState saves.
    std::uint32_t notePatternChanged (bool commit = true)
    {
        notePatternRev_.fetch_add (1, std::memory_order_relaxed);
        publishNotePattern();
        return commit ? commitPatternEdit() : patternHistoryRevision();
    }
    // The ROLL page owns its undo stack. A real replacement invalidates it
    // even if two writes between timer ticks happen to end on the same notes.
    std::uint32_t patternHistoryRevision() const { return patternHistoryRev_.load(); }
    std::uint32_t notePatternRevision() const
    {
        return notePatternRev_.load (std::memory_order_relaxed);
    }

    errasynth::NoteSequencer& noteSequencer() { return noteSequencer_; }

    // ---- the AI page's memory ----
    //  The conversation and the undo stack, here rather than on the page for the
    //  same reason the notes are: the page is a child of the editor, and the host
    //  destroys the editor every time the window closes. Anything the page owned
    //  was lost on reopen, which is why the assistant appeared to forget the
    //  conversation the moment the user looked away.
    //
    //  The two halves have different lifetimes on purpose; see AiSession.h. The
    //  conversation is also on disk, keyed by the id this processor's state
    //  carries (see getStateInformation), and the undo stack is memory only
    //  because an engine snapshot from before a restart has nothing to undo into.
    osai::AiSession& aiSession() { return aiSession_; }

    // The id the AI session files live under, published for the tests and for
    // anything that needs to point at this project's conversation.
    juce::String aiSessionId() const { return aiSession_.id(); }

    // Replace-and-publish, sanitised. The one way in for the port and for a
    // project load, so a value from outside cannot skip the clamp.
    void setNotePattern (const errasynth::NotePattern& p, bool commit = true)
    {
        notePattern_ = p;
        notePattern_.normalise();
        notePatternChanged (commit);
    }

    // The song position the sequencer was last clocked at, in quarter notes,
    // published by processBlock. This is what the grid's playhead draws from -
    // uiPpq() is the *host's* number and is therefore 0 in standalone, where the
    // internal clock is the only one running.
    double sequencerPpq() const { return seqPpq_.load (std::memory_order_relaxed); }

    // Put the pattern's playhead at `ppq` (quarter notes into the pattern).
    //
    // Only the internal clock can be moved: with a host, processBlock follows the
    // host's song position every block and drops the request, because the
    // transport is the host's and a plugin that fought it would lose every
    // block. Callers are expected to check hostClockAvailable() first - the
    // piano roll's ruler does.
    void setLocatePpq (double ppq) { locatePpq_.store (juce::jmax (0.0, ppq), std::memory_order_relaxed); }

    // ---- transport, for the grid's playhead and the standalone fallback ----
    //  A host gives the plugin a clock; standalone does not - uiBpm() stays at
    //  zero, which is how the editor already tells the two apart. The sequencer
    //  needs a running clock either way, so when there is no host it falls back
    //  to an internal one: lastSecondsTime is already a wall clock in that case
    //  (nothing resets it from ppq), so the same arithmetic produces a
    //  free-running position at the internal tempo.
    bool hostClockAvailable() const { return uiBpm() > 0.0; }
    bool transportPlaying() const
    {
        return hostClockAvailable() ? hostPlaying_.load (std::memory_order_relaxed)
                                    : internalRunning_.load (std::memory_order_relaxed);
    }
    bool internalRunning() const { return internalRunning_.load (std::memory_order_relaxed); }
    void setInternalRunning (bool r)
    {
       #if ! ERRA_FX_ONLY
        // A physical edit between Play and the first callback must win too.
        if (r && vital) rollWheelStart_.store (vital->modulation.revision.load());
       #endif
        internalRunning_.store (r, std::memory_order_release);
    }
    bool projectWheelManual() const noexcept { return rollWheelManual_.load (std::memory_order_relaxed); }
    double internalBpm() const { return internalBpm_; }
    void setInternalBpm (double bpm)
    {
        internalBpm_ = juce::jlimit (20.0, 300.0, bpm);
    }

    ValueBridge* findBridge (const std::string& name) const;
    SynthGuiInterface* guiInterface();
    void refreshGui();                         // rebuild the interface from engine state

    //  MPE is the one switch whose value lives in two places: the engine's
    //  control (what the host automates, what a preset stores) and a plain bool
    //  inside MidiManager (what the MIDI path actually reads). Only Vital's own
    //  editor ever wrote the second one, so here every path that changes the
    //  first has to push it across. See the definition.
    void syncMpeFromControls();

    // ---- the single write path for a control ----
    // Clamps to the range the engine declares for the name, applies it to the
    // engine and hands a copy to the host. Both the editor and the control
    // server go through here, so clamping and host notification cannot drift
    // apart between the two. Returns false for an unknown name.
    bool setControlValue (const std::string& name, vital::mono_float value);

    // Explicit sound-design edits affect the instrument state and its history.
    // They never publish automation points to the VST3 host.
    bool supportsPresetEdit() const noexcept;
    bool hostEditPending (const std::string& name) const;
    // Reads an atomic counter from the immutable parameter registry.
    // Unlike presetStamp, it does not read message-thread state.
    unsigned presetInputEpoch (const std::string& name) const;
    // Per-control generations cover a turn away and back, including a host
    // point which repeats the current value. A preset recall retires them too.
    struct PresetStamp
    {
        unsigned edit, input;
        bool operator== (const PresetStamp& other) const noexcept
        {
            return edit == other.edit && input == other.input;
        }
    };
    PresetStamp presetStamp (const std::string& name) const;
    std::string editPresetParameters (std::vector<errasynth_control::ParameterChange>& changes,
                                      const std::function<bool()>& stillCurrent = {});

    // ---- undo / redo ----
    //  Snapshots, not diffs: an LFO shape, a modulation route, a swapped
    //  wavetable and a dragged module card all change the engine without moving
    //  a host-visible parameter, so a diff would not bring them back.
    //  UndoHistory.h carries the measurements and the budget.
    //
    //  Two ways in, because the UI has two kinds of edit:
    //    * a drag brackets itself with beginUndoGesture()/endUndoGesture(), so
    //      one sweep of a knob is one step no matter how many values it wrote;
    //    * everything else (dropdown, switch, matrix connect, preset switch,
    //      module card) has no bracket and settles on a short timer armed by
    //      setControlValue() - see armUndoCommit().
    //  Both paths end in commitUndoPoint(), which compares against the current
    //  snapshot and does nothing when the state did not actually move. That
    //  comparison is what makes the two paths safe to overlap: an extra commit
    //  is free, a missing one is not.
    // A message-thread bridge edit must not end another control's gesture.
    bool moduleEditBusy() const { return undoGestureActive_ || applyingUndoSnapshot_ || inPresetLoad; }
    void beginUndoGesture();
    void beginSampleGesture();
    void endUndoGesture();
    void commitUndoPoint();
    void armUndoCommit();

    //  An applied snapshot is not an edit, but it does cause writes: the module
    //  chain is re-instantiated, its cards are rebuilt, and each card re-seeds
    //  the slot base of every dial it draws. Those arrive after
    //  applyingUndoSnapshot_ has already gone back to false, so they would arm a
    //  commit and put a spurious step on top of the state that was just
    //  restored - which showed up as "redo, and now Ctrl+Z does nothing".
    //  Settling on this instead asks the engine what it ended up at and writes
    //  that into the entry the cursor is already on (History::absorb).
    void absorbUndoTop();
    void settleAfterUndoApply();

    bool undo (std::vector<std::string>* preserved = nullptr);
    bool redo (std::vector<std::string>* preserved = nullptr);
    bool historyHostPending() const noexcept { return historyPendingAt_.load() != 0; }
    juce::String historyNotice() const;
    bool undoFromEditor();
    bool redoFromEditor();
    bool canUndo() const { return undoHistory_.canUndo(); }
    bool canRedo() const { return undoHistory_.canRedo(); }
    // A gesture changes this immediately. Its deferred history commit does not.
    std::uint64_t previewEditEpoch() const { return bankEpoch_.load(); }
   #if JUCE_WINDOWS
    enum class StepSafety { ready, retry, inactive };
    StepSafety deferredStepSafety() const; // message thread only
    unsigned restoredStateSerial() const { return restoreSerial_.load(); }
   #endif
    int  undoDepth() const { return undoHistory_.depth(); }
    int  undoPosition() const { return undoHistory_.position(); }

    // ---- the modulation matrix ----
    //  A source and a destination are not parameters, so unlike everything else
    //  on screen a connection cannot be read or written through setControlValue:
    //  it lives in the engine's own connection list. These calls are the whole of
    //  what the editor needs from it, and they keep the engine's types out of the
    //  UI files.
    //
    //  A slot is numbered from 1 in the parameter names (modulation_7_amount)
    //  and from 0 in the engine's bank. That off-by-one is kept here so nothing
    //  else has to know about it; 0 means "no such connection".
    struct ModulationLink
    {
        int slot = 0;                      // 1-based, as the parameter names number it
        std::string source;
        std::string destination;
        float amount = 0.0f;
        bool bipolar = false;
        bool stereo = false;
        bool bypassed = false;
    };

    // How deep a connection goes when it is made without anyone asking for a
    // depth.
    //
    //  The engine has no such default - a connection starts at 0, which is a
    //  connection that does nothing at all - so every way of making one has to
    //  apply the same floor, or the same gesture gives different results
    //  depending on where it was made. It is the value the editor's own drag
    //  ends up at (kDefaultModulationRatio in vital's
    //  modulation_manager.cpp:28). One author for the number: the control port
    //  and the matrix both use this, because two copies would drift and the
    //  drift would look like one of them being broken.
    static constexpr float kDefaultModulationAmount = 0.25f;

    std::vector<std::string> modulationSources();               // everything that can drive
    // Everything that can be driven - the two maps together, each name once, so
    // a control that is both a mono and a poly destination is not listed twice.
    //
    //  One thing is deliberately absent: a slot's own amount knob. The engine
    //  publishes every "modulation_<n>_amount" as a destination and then refuses
    //  to connect it, because pointing a modulator at the knob that says how much
    //  it modulates is a feedback loop (synth_types.cpp:60-63). Offering it in a
    //  menu would put nineteen items in it that can only ever fail.
    std::vector<std::string> modulationDestinations();
    bool isModulationDestination (const std::string& name);      // can this be driven
    int connectModulation (const std::string& source, const std::string& destination);
    bool disconnectModulation (const std::string& source, const std::string& destination);

    // Change what a connection connects, without moving it to another slot.
    //
    //  Disconnect-then-connect would not do. ModulationConnectionBank::
    //  createConnection() takes the first *free* slot (synth_types.cpp:59-71),
    //  so a rebuilt connection lands wherever the first hole is and a row the
    //  user is editing jumps to a different line of the table. Vital's matrix
    //  avoids this by keeping the connection object and rewriting only its two
    //  names (modulation_matrix.cpp:491-499); this is that, spelled out.
    //
    //  Keeping the object keeps the slot, and the slot is what owns amount,
    //  power, bipolar, stereo and bypass - they are modulation_<n>_* parameters,
    //  not fields of the connection - so the row's settings come with it. False
    //  means nothing was changed: either there is no such connection, or the new
    //  pair is one the engine would refuse.
    bool reassignModulation (const std::string& source, const std::string& destination,
                             const std::string& newSource, const std::string& newDestination);

    // What to draw for a modulation destination.
    //
    //  Vital's own display_name - "Filter 1 Cutoff" for filter_1_cutoff - which
    //  is what its matrix shows, so this is not a second naming scheme. It lives
    //  here rather than in the UI because it needs synth_parameters.h, and that
    //  header cannot come into an editor translation unit: vital's
    //  `using namespace juce` and ours collide there on every
    //  `juce::Rectangle<int>` (C2872). Returns the name unchanged when it is not
    //  a destination, because getDetails() on an unknown name is UB in release -
    //  its only guard is a VITAL_ASSERT, which is compiled out.
    std::string modulationDestinationLabel (const std::string& name);

    std::vector<ModulationLink> modulationLinks();               // what is driving what
    // A disconnected slot can be immediately reused, even by the same pair.
    unsigned routeGeneration (int slot) const
    {
        return slot > 0 && slot <= vital::kMaxModulationConnections
            ? routeGenerations_[(size_t) slot - 1].load() : 0;
    }
    int modulationSlotCount();                                   // the engine's ceiling

    // ---- the remap curve of a connection ----
    //  Every connection owns a curve that re-shapes its source before the amount
    //  is applied. The engine has always had it - it is what
    //  ModulationConnectionProcessor's map_generator_ is, and what
    //  processAudioRateRemapped() / processControlRate() sample - but nothing in
    //  the fork could reach it, so every connection was stuck on the identity
    //  line. This is that curve in plain types: the editor may not include
    //  vital's headers, and a point needs a name rather than a bit of explaining.
    //
    //  Keyed to the *slot*, not to the pair, because the curve lives on the
    //  connection object and a connection is what a slot holds. That is also why
    //  reassignModulation() can rename a row without disturbing its curve: the
    //  object survives the rename.
    struct ModulationCurvePoint
    {
        float x = 0.0f;      // 0..1 along the source's own range, low to high
        // 0..1, where the segment arrives. The engine plays `1 - y`: the stored
        // shape reads as a graph with the *low* output at the top, which is how
        // vital's own line editor draws it and how the identity comes out as the
        // points (0,1) (1,0) rather than the other way round.
        float y = 0.0f;
        float power = 0.0f;  // the exponent bending the segment that leaves here
    };

    struct ModulationCurve
    {
        int slot = 0;                          // 1-based; 0 means "no such connection"
        std::vector<ModulationCurvePoint> points;
        bool smooth = false;                   // s-curve every segment
        // The engine's own answer to "is this still the identity", and the
        // switch it uses: processAudioRate() takes the remap path only when
        // `!map_generator_->linear()` (modulation_connection_processor.cpp:76).
        // Reading it out rather than inferring it from the points matters,
        // because a two-point curve dragged back to the identity *is* linear
        // again while one that is merely close is not.
        bool linear = true;
        // Bumped by the engine on every render (LineGenerator::render_count_).
        // A poller uses this to tell "the curve changed" from "the curve is the
        // same" without comparing point lists, and it also catches a preset
        // load - which rewrites the curve without going through any setter here.
        int revision = 0;
    };

    ModulationCurve modulationCurve (int slot);

    // Replace the whole curve. All-or-nothing on purpose: the shape is rendered
    // once after every point has been written, so the audio thread never samples
    // a half-written curve, and a rejected list leaves the previous one intact.
    //
    //  Rejected when the slot has no connection, when there are fewer than two
    //  points or more than LineGenerator::kMaxPoints, when a coordinate is
    //  outside 0..1, or when x steps backwards. The last is not fussiness:
    //  render() walks the points in order and divides by
    //  (current.first - last.first), so a point that moves left makes a segment
    //  of negative width and the shape stops meaning anything.
    bool setModulationCurve (int slot, const std::vector<ModulationCurvePoint>& points,
                             bool smooth);

    // The six shapes vital's own remap panel offers in its preset selector:
    // "linear", "triangle", "square", "sin", "saw_up", "saw_down". False for an
    // unknown name, so a typo is a refusal rather than a silent identity.
    bool setModulationCurvePreset (int slot, const std::string& preset);

    bool resetModulationCurve (int slot);                    // back to the identity
    bool flipModulationCurve (int slot, bool horizontal);

    // The curve as the engine samples it: `count` values evenly spaced across the
    // source's range, read from the generator's own rendered buffer rather than
    // recomputed here from the points. Deliberate - the picture then cannot
    // disagree with the sound about what a power bend or a smooth segment does,
    // because there is only one implementation of either.
    std::vector<float> modulationCurveSamples (int slot, int count);

    // ---- what a control is worth *after* modulation ----
    //  The engine keeps a readout per modulatable control: the base value plus
    //  everything currently driving it, summed at audio rate. It is what Vital's
    //  own EQ, envelope and wavetable pictures read to follow their modulators,
    //  and it is the only way to draw a control that a modulator has moved - the
    //  raw parameter value never changes when an LFO drives it.
    //
    //  Two maps, not one: a control can be a monophonic destination, a
    //  polyphonic one, or both, and an LFO driving osc_1_wave_frame lands in the
    //  polyphonic sum only. The polyphonic half is added only while a voice is
    //  playing, because with nothing held the per-voice values are not being
    //  computed and adding them would count the base value twice.
    //
    //  Same construction as Vital's own Wavetable3d. Both maps are fetched once
    //  and cached, not per frame: getMonoModulations() walks the submodules and
    //  inserts into the engine's map as it goes, so it writes while it reads.
    //  Returns `fallback` for a name the engine does not have a readout for.
    float drivenControlValue (const std::string& name, float fallback);

    // Diagnostic for the wavetable trace: says whether `name` has a readout at
    // all, and if so what rate it runs at and what the raw buffer slot holds.
    // "none" means the engine publishes no readout for this control, which is
    // what made drivenControlValue() fall back silently; the distinction
    // matters because a missing readout and a readout of zero look identical
    // from the outside, and they are fixed in different places.
    std::string drivenReadoutState (const std::string& name);

    // ---- real-time playhead data (the engine's status outputs) ----
    //  The same readouts vital's own LFO and envelope editors animate from,
    //  published by the audio thread as it runs. -1 means "nothing to show":
    //  no voice is playing, or the modulator has nothing moving.
    //
    //  lfoPhase decodes the packed word the engine writes ("lfo_N_phase":
    //  integer voice part plus cycle position times 0.9, see
    //  vital::utils::encodePhaseAndVoice) back into a plain 0..1 phase.
    //
    //  envPhase returns the raw stage encoding ("env_N_phase"): the integer
    //  part is a vital::VoiceState (1 delay, 2 attack, 3 hold, 4 decay,
    //  5 release; 0 idle and 6 the kill ramp are outside what a shape can
    //  show) and the fraction is the position inside that stage. The view maps
    //  it onto the timeline it draws, exactly the way vital's EnvelopeEditor
    //  maps its own - the same window (attack through release) and the same
    //  stage numbers.
    //
    //  samplePhase decodes "sample_phase" the same way lfoPhase does - it is
    //  written by the sample source with the same packed encoding, and is the
    //  readout vital's own SampleViewer animates from. It is a position inside
    //  the sample, 0..1, so the view multiplies it by the sample's length in
    //  milliseconds rather than treating it as a cycle.
    float lfoPhase (int index);
    float envPhase (int index);

    //  The note serial that rides in the same word lfoPhase decodes: the
    //  integer part is (note count & 0xf) + 1 (poly_utils.h
    //  encodePhaseAndVoice), so it steps every time the voice behind lane 0 is
    //  handed a new note. A view that draws a trail needs it because a
    //  retriggered phase and a wrapping one look identical from the fraction
    //  alone, and the difference is the whole picture: a wrap really did sweep
    //  from the old position to the end and from the start to the new one, a
    //  retrigger swept nothing - the stretch in between was never played.
    //  -1 when nothing is playing, same convention as lfoPhase.
    int lfoPhaseNote (int index);

    //  randomValue is the random modulator's own output, not a phase: the voice
    //  handler publishes one status output per random source under the
    //  modulator's own name, which is the same registry lfoPhase reads out of.
    //  That is why this takes the name rather than an index: the four random
    //  LFOs are "random_1" .. "random_4" (synth_voice_handler.cpp:108-113) and
    //  the fifth random source is the bare "random" (TriggerRandom, :115) - one
    //  value drawn per note and held for its whole length, with no rate and no
    //  style to name. Unipolar 0..1 for the LFOs, because the engine maps them
    //  that way at the end of their own process() (random_lfo.cpp:160
    //  `result * 0.5f + 0.5f`); TriggerRandom draws straight from a 0..1
    //  generator (trigger_random.cpp:24).
    //
    //  -1 means "nothing to show", the same sentinel as the three above. For
    //  this family that is one condition: no voice sounding. Every status output
    //  in the voice handler is cleared at zero voices
    //  (synth_voice_handler.cpp:317-319), so an idle synth has no random
    //  readout at all - which is a fact about the display, not a failure to
    //  read one, and the view has to say so rather than draw a zero.
    float randomValue (const std::string& source);

    //  Ask the engine to run a modulator because the editor is displaying it.
    //  The engine stops every modulator nothing is routed to
    //  (SynthVoiceHandler::disableUnnecessaryModSources), which on a fresh patch
    //  is all of them but the amp envelope - and a curve of a stopped modulator
    //  is a still picture with a stale playhead, because its status readout is
    //  the last thing it wrote before it was switched off.
    //
    //  vital asks for exactly this from its own modulation buttons
    //  (modulation_button.cpp:325 -> SynthBase::forceShowModulation), and the
    //  request is harmless: an unrouted modulator has nowhere to write, so
    //  nothing sounds different. Callers pass a source the engine knows
    //  (env_N / lfo_N / random_N) - SoundEngine::enableModSource dereferences the
    //  lookup without a guard, so an unknown name is a crash and not a no-op.
    void showModulator (const std::string& name);

    float samplePhase();
    bool voicesActive();       // at least one voice is sounding

    // ---- the held-mouse audition (SAMPLE and REC) ----
    //  Plays what the picture is showing while it is held down. Not a note:
    //  the PCM goes into the output after the engine has written its block,
    //  so the patch's envelope, filters, effects and master level are all out
    //  of the path, and the clip plays at its own rate rather than transposed
    //  from the zone's root. See SamplePreview.h for what that is for.
    //
    //  Two sources, one player. startSamplePreview() reads the selected zone
    //  out of the engine; startTakePreview() takes the REC page's take and the
    //  edit the picture is drawing, because a take has no engine behind it.
    //
    //  All message-thread calls, and safe to repeat: the page starts on a press
    //  that missed every handle and stops on the release, whichever way the
    //  gesture ended.
    std::uint64_t startSamplePreview();
    std::uint64_t startTakePreview (const juce::AudioBuffer<float>& take, double sampleRate,
                                    const osui::sampleedit::Edit& shape);
    void stopSamplePreview();

    // Message thread only. A later SAMPLE/REC/TRANSCRIBE audition supersedes
    // this handle, so a delayed stop from the AI page cannot cut it short.
    std::uint64_t startWavePreview (const juce::AudioBuffer<float>& clip, int rate);
    std::uint64_t startSlicePreview (const juce::AudioBuffer<float>& clip, int rate, bool repeat);
    bool ownsWavePreview (std::uint64_t id) const { return id != 0 && samplePreview_.sourceId() == id; }
    bool stopOwnedPreview (std::uint64_t id)
    {
        if (! ownsWavePreview (id)) return false;
        stopSamplePreview();
        return true;
    }

    //  Where the audition has got to, as a fraction of the WHOLE picture (not
    //  of the slice being played), or -1 when nothing is auditioning. This is
    //  the number the waveform's played-region highlight follows, which is why
    //  the mapping lives here rather than in the view: only the code that chose
    //  the window knows what the slice's 0..1 means in file coordinates.
    float samplePreviewPhase() const;

    //  The loudest sample that audition produced, 0 when it produced silence.
    //  The one number that separates "the press never arrived" from "the press
    //  arrived and drove zeros into the output", which is what a trace line on
    //  its own cannot say.
    float samplePreviewPeak() const { return samplePreview_.lastPeak(); }

    //  ---- the TRANSCRIBE page's segment audition ----
    //  The same player, a different source. The page owns the file it read and
    //  hands over just the selected window, mixed to mono, so holding the
    //  selection plays exactly the audio that is about to be transcribed - not
    //  the whole song, and not through any patch. Re-pushed on every press
    //  rather than cached here: the window is at most two bars, and a copy kept
    //  in the processor would have to be invalidated whenever the page loads a
    //  different file.
    void previewTranscribeSegment (const float* pcm, int length, double sourceRate);
    void stopTranscribeSegmentPreview() { samplePreview_.stop(); }

    // ---- external control (see ControlServer.h) ----
    // Called from the control server thread after it writes a control, so the host's
    // copy of the parameter follows. Deferred to the message thread because
    // setValueNotifyingHost is not safe from an arbitrary thread.
    void queueHostNotification (const std::string& name, float value, unsigned epoch);
    int getControlPort() const;                // 0 when the server is off
    ControlServer* getControlServer() const { return controlServer.get(); }

    // ---- user modules (wasm DSP) ----
    //  Built and owned here rather than by the editor, so it survives the editor
    //  being closed and reopened.  Null until the engine has been prepared.
    errasynth::WasmModuleChain* getUserModuleChain() const { return userChain.get(); }

    // A module the project asked for that is not on disk right now.
    //
    // Nothing is loaded for it, but the project's claim is remembered rather
    // than dropped: a module that has moved is far more common than one that has
    // been deleted, and the saved knob values are still the user's work.  The
    // rack draws these as cards that can be pointed at a new file.
    struct MissingUserModule
    {
        juce::String path;    // where the module was when the project was saved
        juce::String name;
        juce::String savedEntry; // Complete v1 entry, including unknown fields.
        int position = 0, slot = -1;
        uint32_t writtenParams = 0; // explicit automation while the file was missing
        juce::String reason;  // "file not found" / the loader's own complaint
        std::vector<std::pair<juce::String, float>> params;   // keyed by address
    };

    std::vector<MissingUserModule> missingUserModules() const;   // message thread
    // Forgets one entry, so it is not written back on the next save.
    void discardMissingUserModule (const juce::String& path, int position = -1);
    // Points a missing entry at a file the user chose, loads it, and re-applies
    // whatever saved addresses the new module actually has.  Returns a line to
    // show the user - always, because "loaded but matched none of the saved
    // settings" is an outcome, not a success.
    juce::String relocateMissingUserModule (const juce::String& path, const juce::File& wasm, int position = -1);

    // Where a module of this name lives, per the folder layout - checked in the
    // user folder first, then the factory one, since that is the order a scan
    // resolves them in.  An empty File means "not by this name anywhere", which
    // is what turns a moved module from a re-pointing chore back into a load.
    static juce::File findUserModuleByName (const juce::String& name);

    // Serum's external wavetable / noise library (".../Serum Presets"). A preset
    // only stores a reference into it, so the folder has to be located at import.
    // Serum 2 has its own library, laid out the same way. Vital's is the native
    // one, browsed and loaded by the AI library tools. All three re-derive on
    // every call so a SETTINGS edit takes effect without a restart.
    static const juce::File& serumPresetsDir();
    static const juce::File& serum2PresetsDir();
    static const juce::File& vitalPresetsDir();

    // The synth's own content tree under Documents (Presets / Wavetables /
    // Samples / Skins / Modules / Agent), created on first use - the home for
    // the preset library and the sample browser, the fourth AI library, the
    // folder the user module scan reads, and the AI's user-written knowledge.
    // Machine state stays in AppData; this is what a user backs up.
    static const juce::File& erraSynthContentDir();
    static const juce::File& erraSynthPresetsDir();
    static const juce::File& erraSynthWavetablesDir();
    // Where the sample browser starts when the current patch has no sample of
    // its own, and where anything the synth records lands.  A sample is content
    // the user made, like a wavetable, so it lives in the tree a backup copies
    // rather than beside the machine's settings - which is where this pointed
    // before, and meant a user who backed up their content lost their samples.
    static const juce::File& erraSynthSamplesDir();
    static const juce::File& erraSynthSkinsDir();
    // One folder per character, the same shape as Modules. Created empty with
    // the rest of the tree, because an empty folder named after the feature is
    // the only manual it gets - and because nothing reads it yet: the character
    // this build ships is drawn in code, so the folder is where the next
    // version will look for one the user made.
    static const juce::File& erraSynthMascotsDir();
    // One .wasm + a same-named .json beside it.  Scanned on demand, never
    // created from here: an empty folder is the correct state for a user who
    // has not written a module yet.
    static const juce::File& erraSynthModulesDir();
    // The AI's knowledge the *user* wrote: one .md per document, the file name
    // being the id.  Documents here are merged over the ones compiled into the
    // binary, so a user can add a document the build never had or replace one
    // it did (Source/ai/AgentKnowledge.h decides which wins).
    //
    // Created empty with the rest of the tree, because an empty folder named
    // after the feature is the only manual this gets: `Agent\skills` sitting
    // beside their presets is something a user can work out for themselves,
    // where the same folder under AppData would be hidden by default.
    static const juce::File& erraSynthAgentSkillsDir();
    // The modules this build ships, found beside whichever binary is running
    // (standalone exe / VST2 dll / VST3 bundle).  A same-named file in
    // erraSynthModulesDir() overrides one here, so this folder is what the user
    // replaces rather than edits.
    //
    // Returns an empty File when the platform or the install gives no answer -
    // callers must treat that as "no factory modules", never as a reason to
    // fall back to a Documents path.
    static const juce::File& erraSynthFactoryModulesDir();

    // The characters this build ships, found the same way and beside the same
    // binary - standalone exe, VST2 dll, VST3 bundle.  Same "empty File means
    // none shipped" contract: callers must read that as "this install carries no
    // factory characters", never as a reason to look in a Documents path.
    //
    // One folder per character, so a character travels as one thing: mascot.json
    // and both clip folders arrive together or not at all, which is the same
    // reason the factory modules are copied one folder at a time.
    static const juce::File& erraSynthFactoryMascotsDir();

    // ---- host transport, for the interface --------------------------------
    // processBlock already reads both of these every block, for the engine's own
    // tempo-synced modulators and delays; these two are the same facts kept
    // where the GUI can see them. Plain atomics rather than a lock: the audio
    // thread stores them every block and the mascot window's timer reads them
    // thirty times a second, and neither side can afford to wait for the other.
    //
    // uiPpq() is the host's song position in quarter notes. Animating on it is
    // how the mascot lands on the beat by construction: a timer that counted its
    // own frames would be a whole bar behind by the end of the second bar, and
    // no amount of tuning would fix it - the host moves, and the counter does
    // not.
    double uiBpm() const { return uiBpm_.load (std::memory_order_relaxed); }
    double uiPpq() const { return uiPpq_.load (std::memory_order_relaxed); }

    //  Output samples processed since the engine was (re)started, and the sample
    //  rate that number is counted in. Together they are the phase of every
    //  free-running ring in the effects chain.
    //
    //  A delay is such a ring: `MemoryTemplate::push` advances its write head by
    //  one sample per sample the chain sees (memory.h:56-57), `hardReset` clears
    //  the contents without touching that head (memory.h:84-87), and only
    //  `setMaxSamples` - a sample-rate change - rebuilds it (delay.cpp:46-49).
    //  So "when did the next repeat arrive" is `clock / rate` modulo the period,
    //  which is what FxDelayView animates on.
    //
    //  Counting *output* samples and not the engine's own: the chain may run
    //  oversampled, but both the count and the period are in engine samples, so
    //  the factor cancels in the modulo. That is also why this needs no new
    //  engine readout and no change under /d/vital.
    unsigned audioClockResets() const noexcept { return audioClockResets_.load(); }
    std::uint64_t audioSampleClock() const { return audioSampleClock_.load (std::memory_order_relaxed); }

    // A preset library root: a name the menu shows and the folder it scans.  The
    // synth's own tree is always a root; the three foreign libraries appear only
    // when their folder actually resolves, so a user who never installed Serum
    // gets no empty "Serum" group to wonder about.
    struct PresetRoot
    {
        juce::String name;
        juce::File dir;
    };

    // One loadable preset together with the root it came from, so the browser can
    // group it and the by-name loader can find it again.  Built by
    // scanPresetLibrary() alone - the browser, `preset list`, `preset load` and
    // `preset scan` all go through here, so they cannot disagree about what the
    // library is or what a preset is called.
    struct PresetEntry
    {
        juce::File   file;      // what to hand to importPreset
        juce::String library;   // "ErraSynth" / "Serum" / "Serum 2" / "Vital"
        juce::String relPath;   // "Factory/Bass/BA - Deep.SerumPreset", within its root
        juce::String name;      // "Serum 2/Factory/Bass/BA - Deep" - the display name

        //  Filled during the scan, not read from the file on demand: the browser
        //  paints 30 rows every frame and a stat() per row would make scrolling
        //  a disk-bound operation.  One stat here is already free - the scanner
        //  has just walked the file - and the whole result is cached for 5 s.
        juce::int64  size       = 0;   // bytes; 0 when the file vanished mid-scan
        juce::int64  modifiedMs = 0;   // milliseconds since the epoch, 0 if unknown

        //  Author, description, style and tags, for the formats that carry
        //  them.  Unlike size and date these are inside the file, so the scan
        //  has to open it.  .SerumPreset keeps a JSON header in front of its
        //  body and .vital / .errasynth are plain JSON; .fxp needs its chunk
        //  inflated, but only as far as the metadata block ends.  .fxp states
        //  an author and one 62-byte free-text label, not a style: the label
        //  lands on the description line and the style still comes from the
        //  path.
        juce::String author;           // "Electric Himalaya"; empty when absent
        juce::String description;      // one line; empty when absent
        juce::String descriptionFull;  // as written, newlines and all, for the AI

        //  What the patch is for: "Bass" / "Pad" / "Sequence".  Only .vital
        //  states this outright (its preset_style, 65% filled on this machine);
        //  Serum 2's factory folders name it well enough to infer.  Which of
        //  the two happened is kept, because an inference shown as a fact is
        //  the one thing this column must not do - the AI layer reads styleFrom
        //  to know whether it may trust the value.
        juce::String style;
        enum StyleSource { styleNone = 0, styleInFile = 1, styleFromPath = 2 };
        juce::uint8  styleFrom = styleNone;

        //  Serum 2's tags are construction, not genre: "Wavetable", "Mono",
        //  "Granular", "Arp".  Useful when deciding whether a patch can be bent
        //  into what you want, useless while scrolling - so they live in the
        //  foot detail line, not in a column.
        juce::StringArray tags;

        // Keep quoted phrases together. Outside quotes the control API also
        // splits filename punctuation, while the browser accepts literal paths.
        static juce::StringArray searchTerms (juce::String query, bool splitPunctuation)
        {
            query = query.replaceCharacter (0x201c, '"').replaceCharacter (0x201d, '"');
            const auto separators = splitPunctuation ? " \t\r\n-_/'()[]{},;|" : " \t\r\n";
            auto terms = juce::StringArray::fromTokens (query, separators, "\"");
            for (int i = 0; i < terms.size(); ++i)
            {
                const auto word = terms[i].removeCharacters ("\"").trim();
                // Keep browser quotes around non-native metadata as before.
                terms.set (i, ! splitPunctuation && word.isNotEmpty() && terms[i] != word
                                  ? word.quoted() : word);
            }
            terms.removeEmptyStrings();
            return terms;
        }

        bool nativeTagContains (const juce::String& word) const
        {
            if (word.isNotEmpty() && ! tags.isEmpty() && file.hasFileExtension ("errasynth"))
                for (const auto& tag : tags)
                    if (tag.containsIgnoreCase (word)) return true;
            return false;
        }
    };

    // The roots, in menu order, the synth's own first and always.  A root whose
    // folder is absent is left out; two libraries pointed at one folder are
    // folded into one.
    static std::vector<PresetRoot> presetRoots();

    // One folder of samples the sample oscillator can browse, with the name the
    // menu shows it under.  The same idea as PresetRoot and for the same reason:
    // the external libraries are read where they live rather than copied into
    // the content tree - Serum's is 1.4 GB and a copy would be stale the next
    // time Xfer shipped anything.
    struct SampleRoot
    {
        juce::String name;
        juce::File   dir;
    };

    // Where the sample browser looks, in menu order: the synth's own Samples
    // folder first, then the three libraries' sample folders.  A root whose
    // folder is absent is left out, so a Vital install without the factory pack
    // shows no Vital submenu rather than an empty one that claims the library
    // holds nothing.
    static std::vector<SampleRoot> sampleRoots();

    // One folder of wavetables the oscillator's strip reads, with the name the
    // menu shows it under and the extensions that folder is worth walking for.
    // The pattern travels with the root because the three libraries do not
    // agree on one: Vital's tables are all .vitaltable, Serum's are all .wav,
    // and only the synth's own folder takes every format loadTable reads.
    struct WavetableRoot
    {
        juce::String name;
        juce::File   dir;
        const char*  pattern;
    };

    // Where the wavetable strip looks, in menu order: the synth's own
    // Wavetables tree first, then the libraries' own table folders.  Same rule
    // as sampleRoots(): a root whose folder is absent is left out rather than
    // shown empty, and two paths that resolve to one folder are added once.
    static std::vector<WavetableRoot> wavetableRoots();

    // The extensions a preset can have.  One list: it used to be written twice
    // (the scanner here, and the by-name loader, which needed the same four
    // strings to retry an extension) and that is how the two drift apart.
    static juce::StringArray presetExtensions();

    // Drop the extension only if it is one of presetExtensions().  A dot in a
    // folder name is not an extension, and the obvious upToLastOccurrenceOf('.')
    // cannot tell the difference.  Public because the by-name loader has to
    // compare an extension-less display name against a path that has one, and
    // the two must agree on which suffix is an extension.
    static juce::String stripPresetExtension (juce::String name);

    //  The nine roles a preset can state for itself, in the order the browser
    //  offers them ("Bass", "Keys", "Pad", ...).  One list: the style filter,
    //  the path inference and the AI's `save` all read it, because a role the
    //  filter cannot offer is not a role - it is a preset filed nowhere.
    static juce::StringArray presetStyleNames();

    //  True when `style` is one of those nine, ignoring case and padding.
    static bool isPresetStyle (const juce::String& style);

    // Every loadable preset in every root, recursively, in display-name order.
    // Cached: the walk is ~750 ms and the preset bar asks for it on every click.
    // Re-resolved when the roots change, when a preset is saved, and otherwise
    // after a few seconds - see the implementation for why each of those.
    //
    // The preset bar only needs file names, paths and ordering. Full
    // browser requests still read metadata and refresh the disk cache.
    // Explicit full refreshes also reread unchanged-size files with preserved timestamps.
    static std::vector<PresetEntry> scanPresetLibrary (bool menuOnly = false, bool reread = false);

    // Called after anything that writes a preset into a root.  A caller that
    // just saved one should not have to wait out the cache to see it.
    static void invalidatePresetLibraryCache();
    static int presetLibraryGeneration() noexcept;

private:
    friend class VitalEngine; // retire the live demo before replacing the sound
    friend class osui::KeyboardWheel; // supersede a queued write to the same wheel
    friend class errasynth::demo::Player; // finish a deferred VST2 rack detach
    void setUpHostParameters();                // one ValueBridge per engine control
    void ensureVitalReady (double sampleRate = 0.0);
    void ensureControlServer();
    void attachUserModuleChain();              // message thread; must follow ensureVitalReady
    void detachUserModuleChain();              // message thread; must precede userChain's death

    // The wasm rack rides inside the host's state blob, after the engine state:
    // two length-prefixed strings rather than one, so a project saved before the
    // rack existed still reads back byte for byte as it always did.
    juce::String userModulesToJson (json* snapshotSettings = nullptr) const;
    void userModulesFromJson (std::vector<MissingUserModule> entries);   // message thread
    bool failImport (const juce::String& why);
    bool succeedImport (const juce::String& what, std::shared_ptr<const PresetDemo> demo = {},
                        VitalEngine::Tags tags = {});
    void retireLiveDemo();
    void replaceDemo (std::shared_ptr<const PresetDemo>);
    //  The one door that writes lastImportMessage, so the bar's copy of it cannot
    //  drift out of step with the message itself. `spoken` is whether the preset
    //  bar should say it; every writer but the three import paths wants the
    //  default, which is why it is the default. `kind` is what the bar reads to
    //  decide between silence, one word, and no word at all.
    void setImportMessage (const juce::String& text, bool spoken = true,
                           ImportKind kind = ImportKind::other);

    struct SerumImport;
    std::unique_ptr<juce::ThreadPool> bankPool_;
    std::shared_ptr<SerumImport> queuedBank_;
   #if JUCE_WINDOWS
    std::atomic<unsigned> restoreSerial_ { 0 };
   #endif
    std::atomic<juce::uint32> presetWriteRefusedAt_ { 0 };
    std::atomic<uint64_t> bankEpoch_ { 0 };
    void finishBankTrial();
    void cancelBankTrial();
    bool applySerumImport (SerumImport&);
    struct ImportState;
    ImportState beginImport();
    void commitImportedPreset (const ImportState& before);
    std::uint32_t importClock() const noexcept;
    void handleAsyncUpdate() override;         // flush pending host notifications

    // ---- undo plumbing ----
    //  The three strings of a snapshot, read from the engine as it stands. The
    //  same three getStateInformation() writes into a project, minus the AI
    //  session id - undoing a knob must not change which conversation is open.
    //  Not const: VitalEngine::stateToString() is not.
    struct TempoProbe;
    enum class ClockCheck : unsigned char { none, ordinary, repeatedTempo };
    osundo::Snapshot snapshotNow (ImportState* importComparison = nullptr, ClockCheck checkClock = ClockCheck::none,
                                 TempoProbe* probe = nullptr);
    //  Write one snapshot back into the engine. Segment by segment: an undo of
    //  a knob must not tear down and re-instantiate the wasm rack, because that
    //  is the one expensive part of a restore.
    bool applySnapshot (const osundo::Snapshot& state, bool fromPreset, bool fromEditor);
    bool replayBridgeTempo (float target);
    bool rejectPendingHistory (bool forward);
    std::atomic<juce::uint32> historyPendingAt_ { 0 };
    //  The rebuild setStateInformation() does, lifted out so the host's project
    //  load and an undo cannot drift apart. `modules` and `pattern` are only
    //  applied when they actually differ from what is in the engine now; `aiId`
    //  empty means "leave the conversation alone".
    bool applyProjectState (std::string_view engine,
                            const juce::String& modules,
                            const juce::String& pattern,
                            const juce::String& aiId,
                            bool adoptAiSession, const osundo::SampleState* undoSample = nullptr);

    void timerCallback() override;             // settle a non-drag edit, then commit

    std::unique_ptr<VitalEngine> vital;

#if ERRA_FX_ONLY
    //  The host's block repacked into the engine's poly_float layout.  Sized in
    //  prepareToPlay - the audio thread must not allocate - and owned here so it
    //  survives a device change.  See processBlockFx for the lane layout.
    std::vector<vital::poly_float> fxInput_;

    //  Two samples of history per channel, used only while bypassed.  A host
    //  compensates the latency reported in prepareToPlay, so a bypassed signal
    //  that arrives undelayed would be pulled two samples early.  JUCE's own
    //  processBypassed copies straight through, which is why this exists.
    float fxBypassTail_[2][2] = {};
    int   fxBypassPos_ = 0;

    // The FX transport drives the engine directly, without the synth's UI clock.
    // Odd means that the host supplied tempo. A transition invalidates both
    // sides of an in-flight comparison, even if the clock comes straight back.
    bool trackFxClock_ = false;
    std::atomic<std::uint32_t> fxClockEpoch_ { 0 };
    void publishFxClock (bool active) noexcept;

    //  The wasm module chain's scratch pair.  UserModuleChain::process takes
    //  planar float, and audio_in and audio_out must not be the same pointer:
    //  the empty-chain branch memcpys out <- in, and memcpy(a, a, n) is
    //  undefined even when every real build survives it.  Sized in
    //  prepareToPlay, so the audio thread only ever writes into them.
    //
    //  In the synth build the rack owns this job inside the engine; here there
    //  is no rack to hand the chain to (see the note by attachUserModuleChain),
    //  so the processor drives it directly, after the effect chain.
    juce::AudioBuffer<float> fxModuleIn_ { 2, 0 };
    juce::AudioBuffer<float> fxModuleOut_ { 2, 0 };
#endif

    // The REC page's capture buffer. Sized in prepareToPlay; written by the
    // audio thread and read by the page. Declaration order matters here as
    // everywhere else: it is destroyed before the engine, and it holds no
    // reference to it.
    errasynth::TakeRecorder recorder_;
    RecordingDraft recordingDraft_;
    std::atomic<std::uint64_t> recordingContext_ { 0 };
    // The live-output ring behind `listen`. Declared next to the recorder for
    // the same reason: filled at the same point of processBlock, read by the
    // control server's connection threads rather than the page.
    errasynth::CallbackMeter callbackMeter_;
    errasynth::AudioTap audioTap_;
    // The SAMPLE page's audition, declared beside the recorder because it is
    // the second thing processBlock mixes into the block and the same rules
    // apply: written on the message thread, read on the audio thread, never
    // both at once.
    errasynth::SamplePreview samplePreview_;
    //  The window the audition was given, as fractions of the picture, written
    //  by the same message-thread call that hands over the PCM. Together with
    //  the player's own slice progress they say where the highlight should be -
    //  see samplePreviewPhase().
    float previewFrom_ = 0.0f;
    float previewTo_ = 1.0f;
    // The piano roll's two halves, the same split as above: the pattern is the
    // message thread's document and the sequencer is the audio thread's view of
    // it. Declared together and before the engine, so both die after the audio
    // thread has stopped using them.
    errasynth::NoteSequencer noteSequencer_;
    // The instrument has no MIDI output. Keep the host buffer unmodified.
    errasynth::InstrumentMidi instrumentMidi_;
    errasynth::NotePattern notePattern_;
    std::string committedPattern_ = notePattern_.toString();
    bool applyControlValue (const std::string& name, vital::mono_float value, bool notifyParameter);
    bool writePresetControl (const std::string& name, float value, float& out);
    bool replayPresetEdit (const osundo::PresetStep& step, bool redo, std::vector<std::string>* preserved);
    std::uint32_t commitPatternEdit (bool presetRecall = false, bool soundChanged = false);
    void notifyHostStateChange();
    // The AI page's conversation and undo stack. Declared after the notes and
    // before the engine like everything else here, and touched only from the
    // message thread, the AI page's worker, and the state calls below - all
    // through its own locks.
    std::array<std::atomic<unsigned>, vital::kMaxModulationConnections> routeGenerations_ {};
    osai::AiSession aiSession_;
    // Bumped by every change to notePattern_, whichever thread made it, so the
    // grid can re-read a pattern the port or a project load replaced.
    std::atomic<std::uint32_t> notePatternRev_ { 0 };
    std::atomic<std::uint32_t> patternHistoryRev_ { 0 };
    // ---- undo ----
    //  Message-thread only, like every other writer of engine state. Declared
    //  next to the pattern it snapshots and before the engine, so the strings it
    //  holds are destroyed before the engine they were read from.
    osundo::History undoHistory_;
    //  True between beginUndoGesture() and endUndoGesture(). setControlValue()
    //  must not arm the settle timer while a drag is in flight, or the settle
    //  would land mid-drag and split one sweep into two steps.
    bool undoGestureActive_ = false;
    //  Set while a snapshot is being written into the engine. Writes that reach
    //  setControlValue() during an undo are the undo itself, not a new edit, and
    //  must not arm a commit that would fold the restored state into a new step.
    bool applyingUndoSnapshot_ = false;
    //  True between an applied snapshot and the moment the engine has stopped
    //  settling its own values, which the settle timer measures. While it is set
    //  the commit path writes into the current entry instead of pushing one.
    bool undoAbsorbPending_ = false;
    std::atomic<ClockCheck> undoCheckClock_ { ClockCheck::none }; // only the armed, unchanged strict batch
    // The position the sequencer was clocked at last block - the grid's
    // playhead. See sequencerPpq() for why uiPpq() cannot serve.
    std::atomic<double> seqPpq_ { 0.0 };
    // The standalone fallback clock. Written by the page (a tempo field) and by
    // a project load, read by the audio thread, hence the atomics.
    double internalBpm_ = 120.0;
    // Missing BPM (including the first block of a host) must not arm playback.
    std::atomic<bool> internalRunning_ { false }, rollWheelManual_ { false };
    std::atomic<unsigned> rollWheelStart_ { 0 };
    // Whether the host transport was rolling the last time processBlock looked,
    // so the grid's playhead and the sequencer agree about "playing".
    std::atomic<bool> hostPlaying_ { false };
    std::atomic<bool> projectHostBusy_ { false };
    std::atomic<bool> projectRequest_ { false };
   #if ! ERRA_FX_ONLY
    struct ProjectLease;
    std::unique_ptr<ProjectLease> projectLease_; // swap only under the callback lock
   #endif
    void releaseProjectKeys() noexcept;
    std::unique_ptr<errasynth::WasmModuleChain> userChain;
#if ERRA_FX_ONLY
    //  The effect engine's rack. Cached in prepareToPlay because
    //  findUserModuleRack() takes a mutex and this pointer is read on the audio
    //  thread every block.  It owns no audio path here: the only thing it does
    //  is turn user_mod_* control values (base + modulation) into wasm
    //  parameters - see UserModuleRack::processSlotsOnly.
    vital::UserModuleRack* slotsRack_ = nullptr;
#endif
    // Written by userModulesFromJson (which the host may call off the message
    // thread) and read by the rack UI's timer, so it gets a lock of its own.
    mutable juce::CriticalSection missingModulesLock;
    std::vector<MissingUserModule> missingModules;
    bool vitalInitialised = false;
    std::atomic<bool> audioPrepared_ { false };
    bool inPresetLoad = false;                 // suppress host writes while loading
   #if ! ERRA_FX_ONLY
    enum class RateUse { idle, play, record, bypass, demo, voices, tail };
    std::atomic<RateUse> rateUse_ { RateUse::idle };
    std::atomic<int> rateIndex_ { -1 }, rateFactor_ { 0 };
    void publishRate();
    int bypassQuietFrames_ = 0; // Audio thread. Negative once both histories are retired.
   #endif
    double lastRate = 0.0;
    double lastSecondsTime = 0.0;
    //  The pattern's own position, in quarter notes - deliberately *not* the
    //  same variable as lastSecondsTime, which is the engine's clock (the one
    //  correctToTime drives LFO phases from). Keeping them apart is what lets a
    //  locate jump the playhead without dragging every LFO's phase with it.
    //  Audio thread only; the request comes across in locatePpq_.
    double patternPpq_ = 0.0;
    //  A locate request from the message thread, -1 for "none". Written by the
    //  editor's ruler and taken once per block, so the audio thread never
    //  blocks and a click can never arrive half-applied.
    std::atomic<double> locatePpq_ { -1.0 };
    // Stored on the audio thread in processBlock, read by the mascot window's
    // timer. See uiBpm() / uiPpq() above for why they are atomics.
    std::atomic<double> uiBpm_ { 0.0 };
    std::atomic<double> uiPpq_ { 0.0 };

    // The delay picture's clock. See audioSampleClock(). Reset in prepareToPlay,
    // which is also where the engine rebuilds its ring buffers.
    std::atomic<std::uint64_t> audioSampleClock_ { 0 };
    // Last positive block that actually supplied a tempo to this instrument.
    std::atomic<std::uint64_t> hostTempoBlock_ { 0 };
    std::atomic<unsigned> audioClockResets_ { 0 };

    ValueBridge* bypassParameter = nullptr;
    std::map<std::string, ValueBridge*> bridgeLookup;

    std::unique_ptr<ControlServer> controlServer;
    juce::SpinLock hostNotifyLock;
    bool dispatchingHostChanges_ = false; // message-thread callbacks can re-enter the bridge
    // Cached by drivenControlValue(); see the note there.
    vital::output_map modulationReadouts;
    vital::output_map polyModulationReadouts;
    bool modulationReadoutsFetched = false;
    struct PendingHostValue { float value; unsigned epoch; };
    std::map<std::string, PendingHostValue> pendingHostNotifications;

    std::shared_ptr<const PresetDemo> demo_;
    std::unique_ptr<errasynth::demo::Player> demoPlayer_;
    std::atomic<bool> legacyMix_ { false };

    bool lastImportChanged_ = false;
    bool undoImpl (bool fromEditor, std::vector<std::string>* preserved = nullptr);
    bool redoImpl (bool fromEditor, std::vector<std::string>* preserved = nullptr);
    void notifyEditorPresetChange();
    struct ReaperPresetHost final : juce::VST2ClientExtensions
    {
        juce::pointer_sized_int handleVstManufacturerSpecific (juce::int32, juce::pointer_sized_int,
                                                              void*, float) override { return 0; }
        void handleVstHostCallbackAvailable (std::function<VstHostCallbackType>&& fn) override
        {
            callback = std::move (fn);
        }
        std::function<VstHostCallbackType> callback;
    } reaperPresetHost_;

    struct ReaperPresetHost3 final : juce::VST3ClientExtensions
    {
        void setIHostApplication (Steinberg::FUnknown*) override;
        std::function<bool()> mark;
        std::function<bool (int)> readingVolume;
       #if JUCE_WINDOWS
        std::function<StepSafety()> stepSafety;
        std::function<bool()> writingPreset;
        std::function<bool()> audioStopped;
       #endif
       #if ERRA_FX_ONLY
        std::function<bool()> clockRouted;
       #endif
    } reaperPresetHost3_;

    vital::Value* playingReadVolume() const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ErraSynthAudioProcessor)
};
