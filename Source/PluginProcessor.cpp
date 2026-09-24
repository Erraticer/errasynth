#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "ui/OpenSynthEditor.h"
#include "ControlServer.h"
#include "FxpImporter.h"
#include "FxpVitalConverter.h"
#include "Serum2Importer.h"
#include "Serum2Converter.h"
#include "sound_engine.h"
#include "synth_gui_interface.h"
#include "load_save.h"
#include <algorithm>
#include <cstdlib>

// ================= VitalEngine =================
VitalEngine::VitalEngine (OpenSynthAudioProcessor& owner) : owner_ (owner) {}

VitalEngine::~VitalEngine()
{
    // Vital's own plugin clears these first: MidiManager and MidiKeyboardState both
    // hold raw pointers back into the synth, and the GUI may still be alive.
    midi_manager_ = nullptr;
    keyboard_state_ = nullptr;
}

// An edit made in the GUI (or a gesture the GUI started) has to reach the DAW.
void VitalEngine::setValueNotifyHost (const std::string& name, vital::mono_float value)
{
    if (auto* bridge = owner_.findBridge (name))
        bridge->setValueNotifyHost (bridge->convertToPluginValue (value));
}

void VitalEngine::beginChangeGesture (const std::string& name)
{
    if (auto* bridge = owner_.findBridge (name))
        bridge->beginChangeGesture();
}

void VitalEngine::endChangeGesture (const std::string& name)
{
    if (auto* bridge = owner_.findBridge (name))
        bridge->endChangeGesture();
}

const juce::CriticalSection& VitalEngine::getCriticalSection()
{
    // the host holds this around processBlock, so it is the correct lock to take
    // before touching the engine from the message thread
    return owner_.getCallbackLock();
}

void VitalEngine::pauseProcessing (bool pause)
{
    owner_.suspendProcessing (pause);
}

SynthGuiInterface* VitalEngine::getGuiInterface()
{
    return owner_.guiInterface();
}

juce::String VitalEngine::stateToString()
{
    json data = LoadSave::stateToJson (this, getCriticalSection());
    data["tuning"] = getTuning()->stateToJson();
    return juce::String (data.dump());
}

bool VitalEngine::loadStateFromString (const juce::String& text)
{
    try
    {
        json json_data = json::parse (text.toStdString());
        LoadSave::jsonToState (this, save_info_, json_data);
        if (json_data.count ("tuning"))
            getTuning()->jsonToState (json_data["tuning"]);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

// ================= OpenSynthAudioProcessor =================
OpenSynthAudioProcessor::OpenSynthAudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    // no file IO in the constructor: host scanners instantiate plugins in a sandbox
    // and any exception here silently kills the scan (learned the hard way).
    vital = std::make_unique<VitalEngine> (*this);

    // one host-visible parameter per engine control (794 of them), the same way
    // Vital's own plugin exposes them - so the DAW can automate anything the GUI can
    setUpHostParameters();
}

OpenSynthAudioProcessor::~OpenSynthAudioProcessor() = default;

void OpenSynthAudioProcessor::setUpHostParameters()
{
    if (vital == nullptr)
        return;

    auto& controls = vital->getControls();
    const int numParams = vital::Parameters::getNumParameters();
    for (int i = 0; i < numParams; ++i)
    {
        const vital::ValueDetails* details = vital::Parameters::getDetails (i);
        if (details == nullptr)
            continue;
        auto control = controls.find (details->name);
        if (control == controls.end())
            continue;                      // engine has no such control in this build

        auto* bridge = new ValueBridge (details->name, control->second);
        bridge->setListener (this);
        bridgeLookup[details->name] = bridge;
        addParameter (bridge);
    }

    auto bypass = bridgeLookup.find ("bypass");
    bypassParameter = bypass != bridgeLookup.end() ? bypass->second : nullptr;
}

ValueBridge* OpenSynthAudioProcessor::findBridge (const std::string& name) const
{
    auto it = bridgeLookup.find (name);
    return it != bridgeLookup.end() ? it->second : nullptr;
}

SynthGuiInterface* OpenSynthAudioProcessor::guiInterface()
{
    return dynamic_cast<SynthGuiInterface*> (getActiveEditor());
}

void OpenSynthAudioProcessor::refreshGui()
{
    // Only the official editor needs telling; the OpenSynth editor polls the
    // engine on a timer so it picks the change up on its own.
    if (auto* gui = guiInterface())
        gui->updateFullGui();
}

bool OpenSynthAudioProcessor::setControlValue (const std::string& name, vital::mono_float value)
{
    if (vital == nullptr)
        return false;

    auto& controls = vital->getControls();
    auto it = controls.find (name);
    if (it == controls.end() || it->second == nullptr)
        return false;

    if (vital::Parameters::isParameter (name))
    {
        const auto& d = vital::Parameters::getDetails (name);
        value = juce::jlimit (d.min, d.max, value);
    }

    vital->valueChangedExternal (name, value);   // engine (and the official UI, if built)
    queueHostNotification (name, value);         // the host, on the message thread
    return true;
}

// ================= external control =================
void OpenSynthAudioProcessor::ensureControlServer()
{
    if (controlServer != nullptr || vital == nullptr || ! vitalInitialised)
        return;

    // Started lazily, never in the constructor: host scanners instantiate plugins
    // inside a sandbox, where a listening socket is both useless and a liability.
    auto server = std::make_unique<ControlServer> (*this);
    if (server->start())
        controlServer = std::move (server);
    // otherwise every port in the range was taken; the plugin still works normally
}

int OpenSynthAudioProcessor::getControlPort() const
{
    return controlServer != nullptr ? controlServer->getPort() : 0;
}

// A control was written by the external interface. The host has to be told, but
// setValueNotifyingHost is a message-thread operation, so park the change and let
// handleAsyncUpdate() flush it.
void OpenSynthAudioProcessor::queueHostNotification (const std::string& name, float value)
{
    {
        const juce::SpinLock::ScopedLockType lock (hostNotifyLock);
        pendingHostNotifications[name] = value;
    }
    triggerAsyncUpdate();
}

void OpenSynthAudioProcessor::handleAsyncUpdate()
{
    std::map<std::string, float> pending;
    {
        const juce::SpinLock::ScopedLockType lock (hostNotifyLock);
        pending.swap (pendingHostNotifications);
    }

    for (auto& change : pending)
        if (auto* bridge = findBridge (change.first))
            bridge->setValueNotifyHost (bridge->convertToPluginValue (change.second));
}

// The host wrote a parameter (automation or a preset it restored). Route it into
// the engine the same way Vital does, so mod wheel / pitch wheel keep working.
void OpenSynthAudioProcessor::parameterChanged (std::string name, vital::mono_float value)
{
    if (vital == nullptr || inPresetLoad)
        return;
    vital->valueChangedExternal (name, value);
}

void OpenSynthAudioProcessor::ensureVitalReady (double sampleRate)
{
    if (vital == nullptr || vitalInitialised)
        return;

    if (sampleRate <= 0.0)
        sampleRate = getSampleRate();
    if (sampleRate <= 0.0)
        sampleRate = 44100.0;              // editor opened before the host started playback

    vital->getEngine()->setSampleRate ((int) sampleRate);
    vital->initEngine();
    vital->getEngine()->setBpm (120.0f);
    vitalInitialised = true;
    lastRate = sampleRate;
}

void OpenSynthAudioProcessor::prepareToPlay (double sampleRate, int)
{
    if (vital == nullptr)
        return;

    if (! vitalInitialised)
    {
        ensureVitalReady (sampleRate);
    }
    else if (std::abs (sampleRate - lastRate) > 0.5)
    {
        vital->getEngine()->setSampleRate ((int) sampleRate);
        vital->getEngine()->updateAllModulationSwitches();
        lastRate = sampleRate;
    }

    ensureControlServer();
}

// ================= preset import =================
bool OpenSynthAudioProcessor::failImport (const juce::String& why)
{
    lastImportOk = false;
    lastImportMessage = why;
    return false;
}

bool OpenSynthAudioProcessor::succeedImport (const juce::String& what)
{
    lastImportOk = true;
    lastImportMessage = what;
    return true;
}

// Serum keeps wavetables and noise samples in an external library ("Tables" and
// "Noises" under the "Serum Presets" folder) - a preset stores a path, never the
// audio. Find that folder once, preferring an explicit override, then the usual
// install locations. Returning a missing folder is fine: every reference is then
// reported as unresolved and the preset still loads, just without that layer.
const juce::File& OpenSynthAudioProcessor::serumPresetsDir()
{
    static const juce::File dir = []
    {
        juce::StringArray candidates;
        if (const char* env = std::getenv("OPEN_SYNTH_SERUM_DIR"))
            if (*env != 0)
                candidates.add(juce::String::fromUTF8(env));
        candidates.add(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                           .getChildFile("Xfer").getChildFile("Serum Presets").getFullPathName());
        candidates.add("D:/BaiduNetdiskDownload/Serum Presets/Serum Presets");

        for (const auto& c : candidates)
        {
            const juce::File f(c);
            if (f.getChildFile("Tables").isDirectory() || f.getChildFile("Noises").isDirectory())
                return f;
        }
        return juce::File();
    }();
    return dir;
}

// Serum 2 has its own library of the same shape ("Tables", with the newer tables
// in a "S2 Tables" folder inside it). Its presets reference tables the same way.
const juce::File& OpenSynthAudioProcessor::serum2PresetsDir()
{
    static const juce::File dir = []
    {
        juce::StringArray candidates;
        if (const char* env = std::getenv("OPEN_SYNTH_SERUM2_DIR"))
            if (*env != 0)
                candidates.add(juce::String::fromUTF8(env));
        candidates.add(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                           .getChildFile("Xfer").getChildFile("Serum 2 Presets").getFullPathName());

        for (const auto& c : candidates)
        {
            const juce::File f(c);
            if (f.getChildFile("Tables").isDirectory())
                return f;
        }
        return juce::File();
    }();
    return dir;
}

// append-only breadcrumb trail for preset loads, so a crash that takes the
// process down still tells us which stage it reached
static void traceImport (const juce::String& what)
{
    static const juce::File log (juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                     .getChildFile ("OpenSynth").getChildFile ("import_trace.log"));
    log.getParentDirectory().createDirectory();
    log.appendText (juce::Time::getCurrentTime().toString (true, true, true, true)
                    + " [" + osui::threadLabel() + "] " + what + juce::newLine);
}

// Which wavetable each oscillator actually ended up with. The panel shows this,
// but a preset load can only be checked after the fact from the log, and "the
// oscillator kept the previous preset's table" is otherwise invisible.
static juce::String wavetableSummary (const nlohmann::json& settings)
{
    const auto it = settings.find ("wavetables");
    if (it == settings.end() || ! it->is_array()) return "none";

    juce::StringArray slots;
    for (const auto& wt : *it)
    {
        int frames = 0;
        const auto groups = wt.find ("groups");
        if (groups != wt.end() && groups->is_array() && ! groups->empty())
        {
            const auto& group = groups->at (0);
            const auto comps = group.find ("components");
            if (comps != group.end() && comps->is_array() && ! comps->empty())
            {
                const auto& comp = comps->at (0);
                const auto keyframes = comp.find ("keyframes");
                if (keyframes != comp.end() && keyframes->is_array())
                    frames = (int) keyframes->size();
            }
        }
        const auto name = wt.find ("name");
        slots.add ((name != wt.end() && name->is_string() ? juce::String (name->get<std::string>())
                                                          : juce::String ("?"))
                   + "/" + juce::String (frames) + "f");
    }
    return slots.joinIntoString (", ");
}

// Serum 1 .fxp: VST2 preset with a zlib parameter block.
bool OpenSynthAudioProcessor::importFxp (const juce::File& f)
{
    ensureVitalReady();
    if (vital == nullptr)
        return failImport ("engine not ready");

    serum::Preset sp;
    if (! serum::parse (f, sp))
        return failImport ("not a readable .fxp");

    const juce::File& root = serumPresetsDir();
    std::vector<std::string> missing;
    auto state = fxp2vital::convert (sp, root.getChildFile ("Tables"),
                                     root.getChildFile ("Noises"), nullptr, &missing);
    traceImport ("  tables " + wavetableSummary (state["settings"]));

    // SynthBase::loadFromJson only *asks* for a pause - the processBlock already
    // running keeps reading the wavetable we are about to replace. With a large
    // table (a .vital with 200+ frames) and another preset straight after, that
    // race took the plugin down. The host holds this lock around processBlock, so
    // taking it here waits for the running block and keeps the swap to ourselves.
    // No extra lock belongs here. loadFromJson pauses the audio thread, and both
    // Sample::loadSample and Wavetable::setNumFrames keep the old table alive and
    // spin until the audio thread has let go of it - taking the host's callback
    // lock would block that thread and deadlock the very wait that makes this safe.
    bool ok = false;
    juce::String why;
    traceImport ("  engine load begin");
    try { ok = vital->loadFromJson (state); }
    catch (const std::exception& e) { why = e.what(); ok = false; }
    catch (...) { why = "unknown exception"; ok = false; }
    traceImport ("  engine load end ok=" + juce::String (ok ? 1 : 0));

    if (! ok)
        return failImport ("engine rejected the converted preset"
                           + (why.isNotEmpty() ? ": " + why : juce::String()));

    vital->setPresetName (sp.name.isNotEmpty() ? sp.name : f.getFileNameWithoutExtension());
    lastPresetDir = f.getParentDirectory();
    refreshGui();

    // a preset names wavetables that ship outside it, so some may be absent here
    missingWavetables = (int)missing.size();
    juce::String msg = "Serum 1  " + f.getFileNameWithoutExtension();
    if (! missing.empty())
    {
        msg << "  [" << (int)missing.size() << " wavetable/sample ref(s) not found";
        if (root.getChildFile ("Tables").isDirectory())
            msg << ", closest: " << juce::String (missing.front());
        msg << "]";
    }
    return succeedImport (msg);
}

// Serum 2 .SerumPreset: XferJson container, zstd frame, CBOR body.
bool OpenSynthAudioProcessor::importSerum2 (const juce::File& f)
{
    ensureVitalReady();
    if (vital == nullptr)
        return failImport ("engine not ready");

    serum2::Patch patch;
    if (! serum2::parse (f, patch))
        return failImport (patch.error.isNotEmpty() ? patch.error : juce::String ("not a readable .SerumPreset"));

    // a preset names its wavetables; they live in Serum 2's own library
    const juce::File& s2root = serum2PresetsDir();
    std::vector<std::string> missing;
    serum2::Ctx ctx = serum2::convert (patch, s2root.getChildFile ("Tables"), &missing);
    traceImport ("  tables " + wavetableSummary (ctx.settings));

    // serum2::convert produces the control values only, but LoadSave::jsonToState
    // wants the same envelope a .vital file has: a synth_version plus the settings
    // document. Without this it reads data["synth_version"] on a missing key and
    // throws, which surfaced as "engine rejected the converted preset".
    auto state = nlohmann::json::object();
    state["synth_version"] = "99999.9.9";   // same trick the .fxp path uses
    state["preset_name"] = f.getFileNameWithoutExtension().toStdString();
    state["preset_style"] = "";
    state["author"] = "";
    state["comments"] = "";
    state["settings"] = ctx.settings;
    if (! state["settings"].count ("wavetables"))
        state["settings"]["wavetables"] = nlohmann::json::array();
    if (! state["settings"].count ("modulations"))
        state["settings"]["modulations"] = nlohmann::json::object();
    if (! state["settings"].count ("sample"))
        state["settings"]["sample"] = nlohmann::json::object();
    if (! state["settings"].count ("lfos"))
        state["settings"]["lfos"] = nlohmann::json::array();

    // SynthBase::loadFromJson only *asks* for a pause - the processBlock already
    // running keeps reading the wavetable we are about to replace. With a large
    // table (a .vital with 200+ frames) and another preset straight after, that
    // race took the plugin down. The host holds this lock around processBlock, so
    // taking it here waits for the running block and keeps the swap to ourselves.
    // No extra lock belongs here. loadFromJson pauses the audio thread, and both
    // Sample::loadSample and Wavetable::setNumFrames keep the old table alive and
    // spin until the audio thread has let go of it - taking the host's callback
    // lock would block that thread and deadlock the very wait that makes this safe.
    bool ok = false;
    juce::String why;
    traceImport ("  engine load begin");
    try { ok = vital->loadFromJson (state); }
    catch (const std::exception& e) { why = e.what(); ok = false; }
    catch (...) { why = "unknown exception"; ok = false; }
    traceImport ("  engine load end ok=" + juce::String (ok ? 1 : 0));

    if (! ok)
        return failImport ("engine rejected the converted preset"
                           + (why.isNotEmpty() ? ": " + why : juce::String()));

    vital->setPresetName (f.getFileNameWithoutExtension());
    lastPresetDir = f.getParentDirectory();

    missingWavetables = (int) missing.size();
    juce::String msg = "Serum 2  " + f.getFileNameWithoutExtension();
    if (! ctx.notes.empty())
        msg += "   (" + juce::String ((int) ctx.notes.size()) + " unsupported)";
    if (! missing.empty())
        msg << "   [" << (int) missing.size() << " wavetable ref(s) not found]";
    refreshGui();
    return succeedImport (msg);
}

// a .vital preset goes straight in - the engine speaks that format natively
bool OpenSynthAudioProcessor::importVital (const juce::File& f)
{
    ensureVitalReady();
    if (vital == nullptr)
        return failImport ("engine not ready");

    std::string error;
    traceImport ("  engine loadFile begin");
    const bool loaded = vital->loadFromFile (f, error);   // same threading note as importFxp
    traceImport ("  engine loadFile end ok=" + juce::String (loaded ? 1 : 0));
    if (! loaded)
        return failImport (error.empty() ? juce::String ("could not load .vital") : juce::String (error));

    lastPresetDir = f.getParentDirectory();
    refreshGui();
    return succeedImport (".vital  " + f.getFileNameWithoutExtension());
}

// dispatch on content, not on the extension: presets get renamed constantly
bool OpenSynthAudioProcessor::importPreset (const juce::File& f)
{
    if (! f.existsAsFile())
        return failImport ("file not found");

    traceImport ("start  " + f.getFileName());

    bool result = false;
    if (serum2::looksLikeSerum2 (f))
        result = importSerum2 (f);
    else if (f.hasFileExtension ("vital"))
        result = importVital (f);
    else
        result = importFxp (f);

    traceImport ("done   " + f.getFileName() + "  ok=" + juce::String (result ? 1 : 0));
    return result;
}

void OpenSynthAudioProcessor::ensureDefaultPreset()
{
    // deliberately does nothing on a machine without the author's preset folders -
    // it exists so the plugin has something musical loaded during development
    ensureVitalReady();
    lastImportMessage = vital != nullptr ? vital->getPresetName() : juce::String ("Init");
}

// ================= audio =================
void OpenSynthAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    if (vital == nullptr || ! vitalInitialised)
    {
        buffer.clear();
        return;
    }

    if (bypassParameter != nullptr && bypassParameter->getValue() > 0.5f)
    {
        processBlockBypassed (buffer, midi);
        return;
    }

    const int totalSamples = buffer.getNumSamples();
    const int numChannels = getTotalNumOutputChannels();

    // host transport -> engine bpm / song position (tempo-synced LFOs and delays)
    if (auto* head = getPlayHead())
    {
        if (auto position = head->getPosition())
        {
            const auto bpm = position->getBpm();
            if (bpm.hasValue() && *bpm > 0.0)
            {
                vital->getEngine()->setBpm ((vital::mono_float) *bpm);
                if (position->getIsPlaying())
                    if (auto ppq = position->getPpqPosition())
                        lastSecondsTime = *ppq * 60.0 / *bpm;
            }
        }
    }

    // connect/disconnect modulation requested from the GUI (the matrix)
    vital->processModulationChanges();

    // the on-screen keyboard lives in the interface, not in MIDI
    if (totalSamples > 0)
        vital->processKeyboardEvents (midi, totalSamples);

    const double sampleTime = 1.0 / juce::jmax (1.0, AudioProcessor::getSampleRate());
    for (int offset = 0; offset < totalSamples; )
    {
        // the engine renders fixed 128-sample blocks; chunk the host block to match
        // or it overruns its output buffer
        const int numSamples = juce::jmin (totalSamples - offset, (int) vital::kMaxBufferSize);

        vital->getEngine()->correctToTime (lastSecondsTime);
        vital->processMidi (midi, offset, offset + numSamples);
        vital->processAudio (&buffer, numChannels, numSamples, offset);

        lastSecondsTime += numSamples * sampleTime;
        offset += numSamples;
    }
}

// ================= host state =================
void OpenSynthAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (vital == nullptr)
        return;

    // never let an exception out here: the host calls this on the message thread
    // while saving a project, and a throw takes the host down with it
    try
    {
        juce::MemoryOutputStream stream (destData, false);
        stream.writeString (vital->stateToString());
    }
    catch (...)
    {
    }
}

void OpenSynthAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (vital == nullptr || data == nullptr || sizeInBytes <= 0)
        return;

    juce::MemoryInputStream stream (data, (size_t) sizeInBytes, false);
    const juce::String text = stream.readEntireStreamAsString();

    inPresetLoad = true;
    vital->pauseProcessing (true);
    const bool ok = vital->loadStateFromString (text);
    vital->pauseProcessing (false);
    inPresetLoad = false;

    if (ok)
        refreshGui();
}

const juce::String OpenSynthAudioProcessor::getProgramName (int)
{
    return vital != nullptr ? vital->getPresetName() : juce::String ("Init");
}

juce::AudioProcessorEditor* OpenSynthAudioProcessor::createEditor()
{
    ensureVitalReady();
    ensureControlServer();

#if OPEN_SYNTH_OFFICIAL_UI
    return new OpenSynthAudioProcessorEditor (*this);
#else
    return new OpenSynthEditor (*this);
#endif
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new OpenSynthAudioProcessor(); }
