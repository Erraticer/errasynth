#include "PluginProcessor.h"
#include "BridgeParameterEdit.h"

// The full JUCE tree includes Cockos' VST3 interface. A minimal JUCE tree
// still supports the standard IComponentHandler2::setDirty notification.
#if JUCE_WINDOWS && __has_include (<pluginterfaces/base/funknown.h>) && __has_include (<../examples/Plugins/extern/reaper_vst3_interfaces.h>)
 #include <pluginterfaces/base/funknown.h>
 namespace erraReaper
 {
     using namespace Steinberg;
     #include <../examples/Plugins/extern/reaper_vst3_interfaces.h>
 }
 #define ERRA_REAPER_HOST3 1
#endif
#include "Audio/AudioAnalyzer.h"
#include "DemoPlayback.h"
#include "ErraTrace.h"
#include "PluginEditor.h"
#include "ui/ErraSynthEditor.h"
#include "ControlServer.h"
#include "FxpImporter.h"
#include "Slicer.h"             // osslice::slice - one recording into kit pieces
#include "FxpVitalConverter.h"
#include "ui/UiSettings.h"
#include "ui/ModDrag.h"        // osui::moddrag::trace - the preview's source line
#include "ui/MascotPack.h"      // kDefaultPackName - the factory character's folder
#include "ai/AgentKnowledge.h"  // the user half of the AI's knowledge lives in Documents
#include "FxpExporter.h"
#include "PresetAssets.h"         // M3: where a preset's sample audio lives on disk
#include "WavetableExport.h"      // the .fxp's table: written out as a wav Serum can name
#include "WavetableFileFormat.h"  // errawt::pickerPattern - what the synth's own folder holds
#include "Serum2Importer.h"
#include "Serum2Converter.h"
#include "sound_engine.h"
#include "smooth_value.h"
#include "Audio/RenderNote.h"
#include "Audio/ControlSnapshot.h"
#include "wavetable_component_factory.h"
#include "Audio/NoteReport.h"
#include "synth_constants.h"
#include "synth_gui_interface.h"
#include "synth_parameters.h"
#include "load_save.h"
#include "fourier_transform.h"
#include "user_module_rack.h"   // vital::UserModuleRack — the wire in the audio path
// The remap curve of a connection lives on the connection's own processor, and
// the fork's headers only forward-declare that class - synth_types.h holds a
// unique_ptr to it. Reading or writing a curve therefore needs the definition,
// which is also what brings in LineGenerator. Included for
// modulationCurve()/setModulationCurve() and nothing else.
#include "modulation_connection_processor.h"
#include "mini_json.h"          // parsing the user module rack back out of a project

//  The three wave modifiers probeShapeRebuild times. WavetableCreator reaches
//  this file through load_save.h, but the modifier subclasses do not, and a
//  forward declaration cannot call setHorizontalPower.
#include "wavetable/wave_warp_modifier.h"
#include "wavetable/wave_fold_modifier.h"
#include "wavetable/frequency_filter_modifier.h"
#include "wavetable/wavetable_creator.h"   // probeShapeRebuild: clear / addGroup / render
#include "wavetable/file_source.h"         // FileSource::FadeStyle, PhaseStyle
#include "wavetable/wavetable_group.h"     // WavetableGroup, for the same probe

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <set>
#include <thread>

#include <juce_dsp/juce_dsp.h>
#include <juce_audio_formats/juce_audio_formats.h>   // analyseLoadedPreset's optional dump

//  The desktop standalone is the only build that owns an AudioDeviceManager, and
//  the processor does not own it - JUCE's StandalonePluginHolder does.  Reaching
//  the manager through the holder is the only way in, and
//  enableAllMidiInputsOnceAtStartup() below explains why we want in at all.
//  juce_audio_utils is included first because the holder's settings dialog is
//  built out of AudioDeviceSelectorComponent and that header refuses to compile
//  without the module visible.
#if JUCE_STANDALONE_APPLICATION
 #include <juce_audio_utils/juce_audio_utils.h>
 #include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

//  MXCSR: the x86 control word that decides, among other things, whether
//  denormals are flushed to zero.  A wasm runtime is entitled to set it - wasm
//  requires IEEE 754 semantics, and a JIT that wants those cheaply on hardware
//  configured for FTZ/DAZ has to switch them off and back on around guest code.
//  This engine was written assuming the host's setting, and a denormal that
//  tails off at -140 dBFS is exactly the kind of thing that moves a spectrum by
//  0.03 dB without failing any test.  Read it, never write it here.
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
 #include <xmmintrin.h>
 #define ERRA_HAVE_MXCSR 1
#endif

// erraSynthFactoryModulesDir() asks the OS which file this plugin was loaded
// from.  juce::File::getSpecialLocation (currentApplicationFile) cannot answer
// that inside a host - it is the host's exe.  Same NOMINMAX as SapiSpeech.cpp,
// which includes this header in the same binary.
#if JUCE_WINDOWS
 #define NOMINMAX
 #include <windows.h>
#endif

#if JUCE_MAC || JUCE_LINUX
 #include <dlfcn.h>     // dladdr - which file is this code in (erraSynthFactoryModulesDir)
#endif

// ================= VitalEngine =================
#if ! ERRA_FX_ONLY
erra::ZoneBlock*& erra::zoneBlockFor (juce::AudioProcessor& p) noexcept
{
    return static_cast<ErraSynthAudioProcessor&> (p).engine().zoneInput.block;
}

erra::HostInputs& erra::hostInputsFor (juce::AudioProcessor& p) noexcept
{
    return static_cast<ErraSynthAudioProcessor&> (p).engine().hostInputs;
}
#endif

VitalEngine::VitalEngine (ErraSynthAudioProcessor& owner) : owner_ (owner) {}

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
    // Preset loading clears the pending modulation queue. Apply outstanding
    // edits while suspended so the audio graph matches the connection list
    // before it is rebuilt, even when no audio block ran after a disconnect.
    if (pause)
    {
        owner_.retireLiveDemo();
       #if ! ERRA_FX_ONLY
        // This Vital pause precedes a whole-sound reset (allSoundsOff).
        // Project/undo restore does not use it and can retain real voices.
        owner_.demoPlayer_->beforeSoundReset (owner_, *getEngine());
       #endif
        processModulationChanges();
    }
}

SynthGuiInterface* VitalEngine::getGuiInterface()
{
    return owner_.guiInterface();
}

//==============================================================================
//  Presets do not carry user-module state.
//
//  A preset is a document about the instrument: engine controls plus the
//  modulation connections between them.  A wasm module's parameters are not in
//  that set.  They belong to the *project* blob, where userModulesToJson() keys
//  them by parameter address, deliberately - an address survives reordering,
//  renaming and recompiling, a slot number survives none of those things.
//
//  Writing them into a preset as user_mod_<k>_param_<n> therefore bakes in the
//  slot the module happened to occupy on the day the preset was saved.  Load
//  that file with a different rack and the values land on whatever module now
//  answers to slot k - a silent sabotage of a different patch.  Measured on the
//  library that shipped this rule: 18 presets carried 64 zero-valued keys and
//  Default.errasynth carried six live ones (slot 1, params 2..5/7/8), so this
//  was not theoretical.
//
//  So the writer drops them and the reader (keepUserModuleState) drops whatever
//  the incoming document says and writes the rack's live values back in:
//  loading a preset leaves the modules alone, whichever preset it is.  Project
//  save/load never comes through here - it uses stateToString() - so a project
//  still keeps its module values.
static bool isUserModuleKey (const std::string& key)
{
    return key.rfind ("user_mod_", 0) == 0;
}

static std::string moduleSlotKey (int slot, int param)
{
    return "user_mod_" + std::to_string (slot + 1) + "_param_" + std::to_string (param + 1);
}

static void restoreModuleBase (const ErraSynthAudioProcessor& processor, errasynth::UserModuleHost& host,
                               int slot, uint32_t written = 0)
{
    if (slot < 0 || slot >= errasynth::WasmModuleChain::kMaxModules || host.isRemoveRequested())
        return;
    const int count = std::min (host.numParameters(), vital::UserModuleRack::kSlotParamCount);
    for (int i = 0; i < count; ++i)
    {
        if (host.pendingParameter (i).from_slot) continue;
        if (auto* bridge = processor.findBridge (moduleSlotKey (slot, i)))
            if (const float raw = bridge->getValue(); raw != 0.f || (written & (uint32_t{1} << i)))
                host.setParameterNormalized (i, raw);
    }
}

static void recordModuleWrite (errasynth::WasmModuleChain* chain, const std::string& name)
{
#if ERRA_EXPLICIT_SLOT_WRITES
    // Called on host automation threads too. Parse the fixed 8x8 names
    // without a lookup, allocation, or touching the module ownership list.
    using Rack = vital::UserModuleRack;
    if (chain == nullptr || name.size() != 18 || ! isUserModuleKey (name)
        || name.compare (10, 7, "_param_") != 0)
        return;
    const int module = name[9] - '1', param = name[17] - '1';
    if (module >= 0 && module < Rack::kSlotModuleCount && param >= 0 && param < Rack::kSlotParamCount)
    {
        chain->noteMissingWrite (module, param);
        chain->markSlotWrite (Rack::slotBit (module, param));
    }
#else
    juce::ignoreUnused (chain, name);
#endif
}

static void stripUserModuleState (json& data)
{
    auto settings_it = data.find ("settings");
    if (settings_it == data.end() || ! settings_it->is_object())
        return;

    json& settings = *settings_it;

    for (auto it = settings.begin(); it != settings.end(); )
    {
        if (isUserModuleKey (it.key()))
            it = settings.erase (it);
        else
            ++it;
    }

    //  A modulation whose destination is a module parameter is module state for
    //  the same reason: it names slot k, not a module.  Saved, it would come
    //  back attached to whichever module holds that slot next time.
    auto modulations_it = settings.find ("modulations");
    if (modulations_it != settings.end() && modulations_it->is_array())
    {
        for (auto& modulation : *modulations_it)
        {
            const bool is_user_module_route =
                modulation.is_object()
                && modulation.count ("destination") == 1
                && modulation["destination"].is_string()
                && isUserModuleKey (modulation["destination"].get<std::string>());

            // The array index owns the depth, bypass and curve addressing.
            // Compacting the list also makes our own 64-slot presets unreadable.
            if (is_user_module_route)
                modulation = json{{"source", ""}, {"destination", ""}};
        }
    }
}

//  The reading half.  LoadSave::loadControls() touches every control it knows:
//  named in the document -> set to that value, absent -> set to the factory
//  default.  Silence is never "leave it alone", which makes both vintages of
//  file wrong in opposite directions - a preset written before the rule above
//  names all 64 and zeroes the rack, a preset written after it names none and
//  zeroes the rack anyway.  So: drop whatever the document says about modules,
//  then write the live values back in.  loadControls() then sets each control
//  to the number it already holds, and no preset from any source or vintage can
//  move a module parameter.
//
//  That reverses the earlier "fill in only what is missing, do not sanitise the
//  old files" rule, which was wrong: 18 presets carried all 64 keys at value 0,
//  and a key holding 0 is not an absent key - loadControls() writes the zero.
//  The behaviour it costs is Default.errasynth's six values (slot 1, params
//  2..5/7/8); they described the module that answered to slot 1 on the day it
//  was saved, not the one that answers now, so honouring them was never right.
static void keepUserModuleState (json& data, vital::control_map& controls)
{
    //  Also removes modulation routes into module parameters, for the reason
    //  stripUserModuleState() gives: they name slot k, not a module.
    stripUserModuleState (data);

    auto settings_it = data.find ("settings");
    if (settings_it == data.end() || ! settings_it->is_object())
        return;

    json& settings = *settings_it;

    for (auto& control : controls)
        if (isUserModuleKey (control.first))
            settings[control.first] = control.second->value();
}

//  .vital does not come through stateToStringForFile: saveToFile() is the
//  engine's own writer (SynthBase::saveToFile -> saveToJson), which knows nothing
//  about user modules.  Rewrite the file on disk afterwards, the same way
//  stampVitalVersionForForeignHosts() does - one parse, the same strip, one dump.
//  The round trip is lossless here: the file *is* a compact dump of this exact
//  json type with the same (sorted) key order, and nlohmann emits floats in a
//  shortest round-trip form, so re-serialising changes nothing but the keys we
//  removed.  A file that carries none is left untouched, byte for byte.
static bool stripUserModuleKeysFromFile (const juce::File& file)
{
    json parsed;
    try {
        parsed = json::parse (file.loadFileAsString().toStdString(), nullptr);
    }
    catch (const std::exception&) {
        return false;
    }

    const std::string before = parsed.dump();
    stripUserModuleState (parsed);
    const std::string after = parsed.dump();

    if (before == after)
        return true;

    return file.replaceWithText (juce::String (after));
}

// Keep optional native labels separate from style and from the demo's identity.
// Missing/invalid labels describe the incoming patch, never the previous one.
static VitalEngine::Tags readNativeTags (const json& doc)
{
    const auto it = doc.find ("tags");
    if (it == doc.end() || ! it->is_array()) return {};
    juce::StringArray labels;
    for (const auto& value : *it)
    {
        if (! value.is_string()) continue;
        const auto& text = value.get_ref<const std::string&>();
        if (text.find ('\0') != std::string::npos) continue;
        auto label = juce::String (text).trim();
        if (label.isNotEmpty()) labels.addIfNotAlreadyThere (label);
    }
    if (labels.isEmpty()) return {};
    return std::make_shared<const juce::StringArray> (std::move (labels));
}

static json captureEngineState (VitalEngine& engine, bool includeSample = true)
{
    json data = LoadSave::stateToJson (&engine, engine.getCriticalSection(), includeSample);
    data["tuning"] = engine.getTuning()->stateToJson();
    if (auto tags = engine.presetTags())
        for (const auto& label : *tags)
            data["tags"].push_back (label.toStdString());
    return data;
}

juce::String VitalEngine::stateToString()
{
    return juce::String (captureEngineState (*this).dump());
}

static juce::String serialisePreset (VitalEngine& engine, const juce::File& target, juce::String& note,
                                     preset_assets::AssetWriter* pending, const juce::String& copyName = {},
                                     const errasynth::demo::Data& demo = {})
{
    json data = captureEngineState (engine);
    errasynth::demo::encode (data, demo);
    if (copyName.isNotEmpty()) data["preset_name"] = copyName.toStdString();
   #if ERRA_FX_ONLY
    data["erra_plugin_kind"] = "effect";
   #endif
    stripUserModuleState (data);

    // Built in full first, moved out afterwards, and the move is the last thing
    // that touches the document: preset_assets::externalise() only assigns the
    // result back when every file it wrote succeeded, so a failed fold leaves
    // the document exactly as it would have been without this feature at all.
    // An empty target requests a portable, fully embedded snapshot.
    if (target != juce::File()) note = preset_assets::externalise (data, target, pending);

    return juce::String (data.dump());
}

juce::String VitalEngine::stateToStringForFile (const juce::File& target, juce::String& note,
                                                const juce::String& copyName)
{
    return serialisePreset (*this, target, note, nullptr, copyName, owner_.presetDemo());
}

namespace
{
bool validPresetLine (const json& line)
{
    if (! line.is_object() || ! line.count ("num_points") || ! line.at ("num_points").is_number_integer()
        || ! line.count ("points") || ! line.count ("powers"))
        return false;
    const auto& points = line.at ("points");
    const auto& powers = line.at ("powers");
    const auto n = line.at ("num_points").get<double>();
    const auto finite = [] (const json& v) { return v.is_number() && std::isfinite (v.get<float>()); };
    return n >= 2 && n <= LineGenerator::kMaxPoints && powers.is_array() && points.is_array()
        && powers.size() >= n && powers.size() <= LineGenerator::kMaxPoints && points.size() >= 2 * powers.size()
        && std::all_of (points.begin(), points.end(), finite)
        && std::all_of (powers.begin(), powers.end(), finite);
}

bool validPresetWave (const json& wave)
{
    if (! wave.is_object()) return false;
    if (wave.count ("num_points")) return validPresetLine (wave);
    if (! wave.count ("groups") || ! wave.at ("groups").is_array() || wave.at ("groups").empty())
        return false;
    for (const auto& group : wave.at ("groups"))
    {
        if (! group.is_object() || ! group.count ("components")
            || ! group.at ("components").is_array() || group.at ("components").empty())
            return false;
        for (const auto& component : group.at ("components"))
        {
            if (! component.is_object() || ! component.count ("type")) return false;
            const auto& type = component.at ("type");
            // Older tables use numeric types which updateJson migrates.
            if (type.is_number_integer()) continue;
            using Factory = WavetableComponentFactory;
            int i = 0;
            while (i < Factory::numComponentTypes()
                   && type != Factory::getComponentName ((Factory::ComponentType) i))
                ++i;
            if (i == Factory::numComponentTypes()) return false;
            if (i == Factory::kShepardToneSource) continue;
            if (! component.count ("keyframes") || ! component.at ("keyframes").is_array()
                || component.at ("keyframes").empty()) return false;
            for (const auto& frame : component.at ("keyframes"))
                if (! frame.is_object() || ! frame.count ("position") || ! frame.at ("position").is_number())
                    return false;
        }
    }
    return true;
}

bool validPresetPcm (const json& zone)
{
    if (! zone.is_object() || ! zone.count ("length") || ! zone.at ("length").is_number_integer()
        || ! zone.count ("sample_rate") || ! zone.at ("sample_rate").is_number()
        || zone.at ("sample_rate").get<double>() <= 0 || ! zone.count ("samples"))
        return false;
    const double length = zone.at ("length").get<double>();
    if (length <= 0 || length > std::numeric_limits<int>::max()) return false;
    const size_t bytes = (size_t) length * 2;
    const size_t padding = (3 - bytes % 3) % 3;
    for (const char* key : { "samples", "samples_stereo" })
    {
        if (! zone.count (key)) continue;
        if (! zone.at (key).is_string()) return false;
        const auto& text = zone.at (key).get_ref<const std::string&>();
        if (text.size() != (bytes + 2) / 3 * 4) return false;
        const size_t end = text.size() - padding;
        // Scan long PCM channels with one lookup per byte. Check padding separately.
        static constexpr auto alphabet = []
        {
            std::array<bool, 256> valid {};
            for (unsigned char c : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/")
                if (c != 0) valid[c] = true;
            return valid;
        }();
        for (size_t i = 0; i < end; ++i)
            if (! alphabet[(unsigned char) text[i]]) return false;
        for (size_t i = end; i < text.size(); ++i)
            if (text[i] != '=') return false;
    }
    return true;
}

// Check fixed-size banks before dispatching to the sequential engine reader.
// Older Vital documents still go through its version migrations.
const char* presetProblem (const json& doc, bool instrument)
{
    if (! doc.count ("synth_version") || ! doc.at ("synth_version").is_string()
        || doc.at ("synth_version").get_ref<const std::string&>().empty())
        return "Missing preset version.";
    const bool native = doc.at ("synth_version") == "99999.9.9";
    const auto& s = doc.at ("settings");
    if (native && (! s.count ("modulations") || ! s.count ("lfos")))
        return "Missing modulation or LFO bank.";
    if (s.count ("modulations"))
    {
        const auto& routes = s.at ("modulations");
        if (! routes.is_array() || routes.size() > vital::kMaxModulationConnections
            || (native && routes.size() != vital::kMaxModulationConnections))
            return "Invalid modulation bank.";
        for (const auto& r : routes)
            if (! r.is_object() || ! r.count ("source") || ! r.at ("source").is_string()
                || ! r.count ("destination") || ! r.at ("destination").is_string()
                || (r.count ("line_mapping") && ! validPresetLine (r.at ("line_mapping"))))
                return "Invalid modulation route.";
    }
    if (s.count ("lfos"))
    {
        const auto& lfos = s.at ("lfos");
        if (! lfos.is_array() || lfos.size() > vital::kNumLfos
            || (native && lfos.size() != vital::kNumLfos)
            || ! std::all_of (lfos.begin(), lfos.end(), validPresetLine))
            return "Invalid LFO bank.";
    }
    if (! instrument) return nullptr;
    if (native && (! s.count ("sample") || ! s.count ("wavetables")))
        return "Missing instrument sample or wavetable bank.";
    if (s.count ("wavetables"))
    {
        const auto& waves = s.at ("wavetables");
        if (! waves.is_array() || waves.size() > vital::kNumOscillators
            || (native && waves.size() != vital::kNumOscillators))
            return "Invalid wavetable count.";
        for (const auto& wave : waves)
            if (! wave.is_object() || (native && ! validPresetWave (wave)))
                return "Incomplete wavetable.";
    }
    if (native && s.count ("sample"))
    {
        const auto& sample = s.at ("sample");
        if (sample.count ("zones"))
        {
            const auto& zones = sample.at ("zones");
            if (! zones.is_array() || zones.empty() || zones.size() > vital::Sample::kMaxZones
                || ! std::all_of (zones.begin(), zones.end(), validPresetPcm))
                return "Incomplete sample zones.";
        }
        else if (! validPresetPcm (sample)) return "Incomplete sample data.";
    }
    return nullptr;
}
}

// Serum 2 always supplies three converted tables. Keep their editable groups
// and playback buffers together. No live creator is touched during preparation.
struct erra::PreparedTables
{
    struct Slot
    {
        vital::Wavetable table { vital::kNumOscillatorWaveFrames };
        WavetableCreator creator { &table };
    };
    std::array<Slot, vital::kNumOscillators> slots;

    void publish (VitalEngine& engine) noexcept
    {
        for (int i = 0; i < vital::kNumOscillators; ++i)
            engine.getWavetableCreator (i)->swapPrepared (slots[(size_t) i].creator);
    }
};

#if ! ERRA_FX_ONLY
// Whole sound replacement only, with the callback suspended. SmoothValue::set
// changes the target but keeps the previous sound's starting value. Seed both
// the interpolator and its output buffer before the first note can arrive.
static void settleLoadedControls (VitalEngine& engine)
{
    for (const auto& entry : engine.getControls())
        if (auto* smooth = dynamic_cast<vital::SmoothValue*> (entry.second))
            smooth->setHard (smooth->value());
}
#endif

bool VitalEngine::applyWithRollback (json& parsed, std::string& error, vital::Sample* prepared,
                                     erra::PreparedTables* preparedTables)
{
    // Keep the original PCM (including float precision) and editable tables.
    // Capture on the message thread before suspending the audio callback.
    erra::ControlSnapshot prior;
    prior.captureControls (*this);
    auto info = save_info_;
    auto* sample = getSample();
    auto bank = sample ? sample->captureForAnalysis() : nullptr;
    // Clone only metadata and shared pointers before suspending. Import
    // preparation already decoded and filtered every non-empty sample.
    auto incoming = prepared ? prepared->captureForAnalysis() : nullptr;
    if (incoming && ! sample) { error = "Sampler is unavailable"; return false; }
    const int selected = sample ? sample->selectedZone() : 0;
    const auto sampleName = sample ? sample->getName() : std::string();
    // A prepared set is published last, after all fallible steps. Until then
    // the live tables are already the rollback copy.
    if (preparedTables)
        for (int i = 0; i < vital::kNumOscillators; ++i)
            if (! getWavetableCreator (i)) { error = "Wavetable editor is unavailable"; return false; }
    json tables;
    if (! preparedTables && getWavetableCreator (0))
        for (int i = 0; i < vital::kNumOscillators; ++i)
            tables.push_back (getWavetableCreator (i)->stateToJson());

    // Query the owning host on the message thread before suspending audio.
    auto* readVolume = owner_.playingReadVolume();
    {
        // SynthBase::loadFromJson resumes before propagating a JSON exception.
        // Keep the callback suspended across both application and recovery.
        struct Resume
        {
            ErraSynthAudioProcessor& owner;
            bool suspended;
            ~Resume() { owner.suspendProcessing (suspended); }
        } resume { owner_, owner_.isSuspended() };
        pauseProcessing (true);
        getEngine()->allSoundsOff();
        try
        {
            // Don't seed the smoother with a preset gain between two host
            // automation deliveries. Use the latest live base, even if nonzero.
            if (readVolume) parsed["settings"]["volume"] = readVolume->value();
            if (preparedTables)
            {
                // Only converter output, upgraded during preparation.
                const auto& settings = parsed.at ("settings");
                LoadSave::loadControls (this, settings);
                LoadSave::loadModulations (this, settings.at ("modulations"));
                if (! incoming) LoadSave::loadSample (this, settings.at ("sample"));
                LoadSave::loadLfos (this, settings.at ("lfos"));
                LoadSave::loadSaveState (save_info_, parsed);
                checkOversampling();
                if (incoming)
                {
                    sample->setName (prepared->getName());
                    sample->applyForAnalysis (std::move (incoming));
                }
                // loadModulations enqueues the new routes. Wire them while the
                // host is still suspended, after LFOs and oversampling are final.
                // The first block should only have to service later live edits.
                const juce::ScopedNoDenormals noDenormals;
                processModulationChanges();
                preparedTables->publish (*this);
            }
            else if (! LoadSave::jsonToState (this, save_info_, parsed))
            {
                // Version rejection precedes all writes.
                error = "Preset was created with a newer version.";
                return false;
            }
        }
        catch (...)
        {
            try
            {
                processModulationChanges();
                LoadSave::loadControls (this, prior.controls);
                LoadSave::loadModulations (this, prior.mods);
                if (bank)
                {
                    sample->applyForAnalysis (std::move (bank));
                    sample->selectZone (selected);
                    sample->setName (sampleName);
                }
                if (! preparedTables) LoadSave::loadWavetables (this, tables);
                LoadSave::loadLfos (this, prior.lfos);
                save_info_.swap (info);
                checkOversampling();
                if (preparedTables) processModulationChanges();
                error = "Invalid preset data. Previous patch restored.";
            }
            catch (...)
            {
                error = "Preset import and recovery failed. Check the current patch before saving.";
            }
            return false;
        }
#if ! ERRA_FX_ONLY
        restorePitch (false);
        settleLoadedControls (*this);
#endif
    }

    return true;
}

bool VitalEngine::loadPresetFile (const juce::File& f, std::string& error,
                                  std::vector<juce::String>* notes,
                                  std::vector<juce::String>* dropped, errasynth::demo::Data* demo, Tags* tags)
{
    if (! f.existsAsFile())
        return false;

    json parsed;
    try
    {
        parsed = json::parse (f.loadFileAsString().toStdString(), nullptr);
    }
    catch (const json::exception&)
    {
        error = "Preset file is corrupted.";
        return false;
    }

    // The engine applies controls and routes before reading sample data.
    // Reject FX-only documents before that first mutation, including older
    // snapshots and .vital files that predate the explicit product marker.
    if (! parsed.is_object() || ! parsed.count ("settings") || ! parsed.at ("settings").is_object())
    {
        error = "Missing preset settings.";
        return false;
    }
    const auto& settings = parsed.at ("settings");
   #if ! ERRA_FX_ONLY
    const bool fxOnly = (parsed.count ("erra_plugin_kind") && parsed.at ("erra_plugin_kind") == "effect")
                     || (settings.count ("effect_chain_order") && ! settings.count ("osc_1_on")
                         && ! settings.count ("wavetables") && ! settings.count ("wave_tables")
                         && ! settings.count ("sample"));
    if (fxOnly)
    {
        error = "FX-only preset. Open it in ErraSynth FX. The instrument was left unchanged.";
        return false;
    }
    juce::ignoreUnused (notes, dropped);
   #else
    const bool instrument = settings.count ("osc_1_on") || settings.count ("wavetables")
                         || settings.count ("wave_tables") || settings.count ("sample");
   #endif

    // Only documents that name files pay for this. A preset that carries its
    // samples inline - which is every preset until someone saves two zones -
    // goes through untouched, byte for byte, so nothing here can change how an
    // existing patch loads.
    if (preset_assets::hasExternalAssets (parsed))
    {
        const juce::String why = preset_assets::unfold (parsed, f);
        if (why.isNotEmpty())
        {
            error = why.toStdString();
            return false;
        }
    }

    //  Before the document reaches the engine: leave the rack's module values
    //  alone.  See keepUserModuleState() - this has to happen after the asset
    //  fold, which rewrites the sample field, and before loadControls().
    if (auto* problem = presetProblem (parsed, getSample() != nullptr))
    {
        error = problem;
        return false;
    }
    keepUserModuleState (parsed, getControls());

    if (demo)
    {
        *demo = errasynth::demo::decode (parsed);
        if (! *demo && notes && parsed.count ("erra_demo"))
            notes->push_back ("Example MIDI unsupported or invalid. Sound loaded without it.");
    }
    if (tags) *tags = f.hasFileExtension ("errasynth") ? readNativeTags (parsed) : Tags {};
    if (! applyWithRollback (parsed, error)) return false;

   #if ERRA_FX_ONLY
    if (instrument && notes)
        notes->push_back ("FX loads compatible settings only. Oscillators, wavetables and samples are excluded. Save to a new FX preset to preserve the original.");
    // Asset expansion may have replaced the document. Read routes afresh.
    const auto& loadedSettings = parsed.at ("settings");
    if (dropped && loadedSettings.count ("modulations") && loadedSettings.at ("modulations").is_array())
        for (const auto& route : loadedSettings.at ("modulations"))
        {
            if (! route.is_object() || ! route.count ("source") || ! route.at ("source").is_string()
                || ! route.count ("destination") || ! route.at ("destination").is_string())
                continue;
            const auto src = route.at ("source").get<std::string>();
            const auto dst = route.at ("destination").get<std::string>();
            if (! src.empty() && ! dst.empty()
                && (! getEngine()->getModulationSource (src) || ! getEngine()->getMonoModulationDestination (dst)))
                dropped->push_back (juce::String (src + " -> " + dst));
        }
   #endif
    active_file_ = f;
    setPresetName (f.getFileNameWithoutExtension());

    if (SynthGuiInterface* gui_interface = getGuiInterface())
    {
        gui_interface->updateFullGui();
        gui_interface->notifyFresh();
    }

    return true;
}

bool VitalEngine::loadStateDocument (json document, bool restoreSample)
{
    try
    {
        // Preserve tuning before handing off the validated document.
        const bool hasTuning = document.count ("tuning") != 0;
        json tuning;
        if (hasTuning) tuning = std::move (document["tuning"]);
        // Project restore and undo suspend the owner directly, bypassing
        // pauseProcessing(). Drain here too, including on rollback.
        processModulationChanges();
        if (! LoadSave::jsonToState (this, save_info_, std::move (document), restoreSample))
            return false;
        if (hasTuning)
            getTuning()->jsonToState (tuning);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

// ================= ErraSynthAudioProcessor =================
#if ERRA_HAVE_MXCSR
//  Captured before anything in this process can touch it: the value the engine
//  was written against, and the one a measurement has to be taken under.
static unsigned int erraBootMxcsr() { static const unsigned int v = _mm_getcsr(); return v; }
#endif

#if ! ERRA_FX_ONLY
// The editor owns the memory. The callback borrows it for one audition,
// exactly as for a live DEMO. Never allocate or destroy delay buffers there.
struct ErraSynthAudioProcessor::ProjectLease
{
    using Access = vital::LiveDemoAccess;
    explicit ProjectLease (Access::Sizes sizes) : buffers (sizes) { access.spare = &buffers; }
    Access::Spare buffers;
    Access access;
    Access::Keys held {};
};
#endif

ErraSynthAudioProcessor::ErraSynthAudioProcessor()
#if ERRA_FX_ONLY
    // The effect has to be fed, so the input bus is declared rather than hoped
    // for - and CMake says IS_SYNTH FALSE, which is what makes a host offer one.
    // The engine reaches it through SynthBase::processAudioWithInput.
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
#else
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
#endif
{
#if ERRA_HAVE_MXCSR
    erraBootMxcsr();
#endif

   #if ERRA_FX_ONLY && ERRA_REAPER_HOST3
    trackFxClock_ = wrapperType == wrapperType_VST3 && juce::PluginHostType().isReaper();
   #endif

    // no file IO in the constructor: host scanners instantiate plugins in a sandbox
    // and any exception here silently kills the scan (learned the hard way).
    demoPlayer_ = std::make_unique<errasynth::demo::Player>();
    vital = std::make_unique<VitalEngine> (*this);

    // The AI knowledge layer's user half, resolved once - and the one file IO
    // that does happen here, deliberately: the content tree is already built by
    // the lastPresetDir member initialiser before this body runs, so the folder
    // is a child of a directory that exists by now.
    //
    // Here rather than in AiPage even though AiPage is the only reader today:
    // the path has to be set before any request can exist, and "the page that
    // happens to read it also sets it" is a promise that breaks the first time
    // something else reads the documents.  AgentKnowledge.h is JUCE-free on
    // purpose, so the path cannot be worked out in there either.
    agent::setUserDocsDir (erraSynthAgentSkillsDir().getFullPathName().toStdString());

    // one host-visible parameter per engine control (794 of them), the same way
    // Vital's own plugin exposes them - so the DAW can automate anything the GUI can
    setUpHostParameters();
}

ErraSynthAudioProcessor::~ErraSynthAudioProcessor()
{
    // The engine's rack holds a raw pointer to userChain, so the pointer has to
    // go before either object does.  detach first; the members then tear down
    // explicitly, in the same order reverse-declaration would have given them.
    //
    // They are torn down by hand, and one at a time, because the order is the
    // only thing that can be observed from outside.  Removing the plugin from a
    // rack can freeze the host, and nothing Windows keeps can be made to say
    // which step did it (see ErraTrace.h).  These three lines turn "somewhere in
    // teardown" into a named step: the last line in
    // %APPDATA%\ErraSynth\shutdown_trace_<pid>.log is the step that finished,
    // and the one after it is the one that never returned.
    ERRA_TRACE ("~processor enter");
    cancelBankTrial();
    if (bankPool_) bankPool_->removeAllJobs (true, -1);
    cancelPendingUpdate();
    audioPrepared_.store (false);
    stopDemoPreview();
    retireLiveDemo();
    detachUserModuleChain();
    ERRA_TRACE ("~processor user module chain detached");

    controlServer.reset();
    demoPlayer_.reset(); // join the worker before its engine and rack disappear
    ERRA_TRACE ("~processor control server destroyed");

    userChain.reset();
    ERRA_TRACE ("~processor wasm module chain destroyed");

    vital.reset();
    ERRA_TRACE ("~processor engine destroyed");

    ERRA_TRACE ("~processor exit");
}

#if ! ERRA_FX_ONLY
namespace
{
// The host sees the live gesture. The stored control never contains a mouse bend.
struct PitchBridge final : ValueBridge
{
    PitchBridge (vital::Value* value, VitalEngine& e)
        : ValueBridge ("pitch_wheel", value), engine (e) {}
    float getValue() const override
    {
        const auto held = engine.mousePitch.load();
        return held >= 0 ? held : ValueBridge::getValue();
    }
    VitalEngine& engine;
};
}

void VitalEngine::pitchWheelMidiChanged (float raw)
{
    // MidiManager calls this after applying ordinary / master bends only.
    // When hardware takes over a global drag, release the other channels,
    // never the newly bent zone or any per-note MPE bend.
    int lo = bendChannel, hi = bendChannel;
    if (wheelMpe && lo == midi_manager_->lowerMasterChannel()) hi = midi_manager_->lowerZoneEndChannel();
    else if (wheelMpe && bendChannel == midi_manager_->upperMasterChannel())
        lo = midi_manager_->upperZoneStartChannel();
    midiBendMask.fetch_or ((2u << hi) - (1u << lo));
    if (mousePitch.exchange (-1.f) >= 0)
    {
        if (lo > 0) getEngine()->setZonedPitchWheel (0, 0, lo - 1);
        if (hi < 15) getEngine()->setZonedPitchWheel (0, hi + 1, 15);
    }
    ++bend.inputEpoch;
    bend.external (raw);
    if (! bypassBendRelease) SynthBase::pitchWheelMidiChanged (raw);
}

void VitalEngine::modWheelMidiChanged (float raw)
{
    ++modulation.inputEpoch;
    modulation.external (raw);
    SynthBase::modWheelMidiChanged (raw);
}

unsigned VitalEngine::wheelWrite (const std::string& name, float raw)
{
    auto* lane = wheelFor (name);
    if (! lane) return 0;
    if (lane == &bend)
    {
        midiBendMask.store (0);
        mousePitch.store (-1.f);
    }
    ++lane->parameterWrites;
    lane->external (raw);
    return ++lane->notifyEpoch;
}

// Successful loads only, with audio suspended or the callback lock held.
// Historical documents serialize pitch_wheel but a fresh instance never
// transposed the sound from it. Keep its parameter value for round trips.
void VitalEngine::restorePitch (bool wholeProject)
{
    zoneInput.clear();
    const auto keep = midi_manager_->preparePitchLoad (wholeProject, midiBendMask.load());
    midiBendMask.store (keep);
    if (wholeProject)
    {
        getEngine()->resetPitchWheelState(); // includes MPE member bends
    }
    else
    {
        // Live selection keeps actual MIDI, including member pitch. Clear
        // old global parameter offsets only on channels not reclaimed by MIDI.
        for (int ch = 0; ch < vital::kNumMidiChannels; ++ch)
            if ((keep & (1u << ch)) == 0)
                getEngine()->setZonedPitchWheel (0.f, ch, ch);
        if (keep != 0) return;
    }
    mousePitch.store (-1.f);
    bend.external (0.f);
}
#endif

namespace
{
// The host can supersede a queued editor write, even after the message
// thread detached its batch. Never take the queue lock from setValue().
struct QueuedParameter final : ValueBridge
{
    using ValueBridge::ValueBridge;
    static_assert (std::atomic<unsigned>::is_always_lock_free);
    std::atomic<unsigned> revision { 0 };
    std::atomic<unsigned> inputEpoch { 0 };

    void setValue (float value) override
    {
        ++revision;
        ++inputEpoch;
        ValueBridge::setValue (value);
    }
};
}

void ErraSynthAudioProcessor::setUpHostParameters()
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

        ValueBridge* bridge =
           #if ! ERRA_FX_ONLY
            control->first == "pitch_wheel" ? new PitchBridge (control->second, *vital) :
            control->first == "mod_wheel" ? new ValueBridge (details->name, control->second) :
           #endif
            new QueuedParameter (details->name, control->second);
        bridge->setListener (this);
        bridgeLookup[details->name] = bridge;
        addParameter (bridge);
       #if ! ERRA_FX_ONLY
        // Parameter indices are assigned by addParameter, not by Vital's registry.
        const auto index = bridge->getParameterIndex();
        if (index < 0) continue;
        auto& slots = vital->hostInputs.lanes;
        if (slots.size() <= (size_t) index) slots.resize ((size_t) index + 1);
        if (auto* wheel = vital->wheelFor (control->first))
            slots[(size_t) index].epoch = &wheel->inputEpoch;
        else if (auto* queued = dynamic_cast<QueuedParameter*> (bridge))
            slots[(size_t) index].epoch = &queued->inputEpoch;
       #endif
    }

    auto bypass = bridgeLookup.find ("bypass");
    bypassParameter = bypass != bridgeLookup.end() ? bypass->second : nullptr;
}

ValueBridge* ErraSynthAudioProcessor::findBridge (const std::string& name) const
{
    auto it = bridgeLookup.find (name);
    return it != bridgeLookup.end() ? it->second : nullptr;
}

SynthGuiInterface* ErraSynthAudioProcessor::guiInterface()
{
    return dynamic_cast<SynthGuiInterface*> (getActiveEditor());
}

//  MPE: a control value plus a copy that nobody syncs.
//
//  SynthBase::setMpeEnabled() is the only thing that writes the flag
//  MidiManager checks (midi_manager.cpp:221/225). With it on, a zone's master
//  channel broadcasts pitch bend / sustain / sostenuto / all-notes-off across
//  its members, and a member channel's bend takes the per-note path; with it
//  off, every one of those stays on the channel the message arrived on, so a
//  controller's master channel does nothing to the voices on channels 2..16.
//
//  That flag has no parameter behind it - Vital's own editor calls
//  setMpeEnabled() straight from its toggle. Here every write is a control
//  value, so the value has to be pushed across from the three paths that can
//  change it: host automation, the editor / control server, and a preset load.
//  Without that the SYSTEM switch writes a number nothing reads.
//
//  Measured in a headless VST2 host (_ws/_mpe_probe.c): before this, master-
//  channel bend and pedal moved nothing at all; after it, both cross the zone.
//
//  The bend SIZE comes across the same way and for the same reason. It is a
//  value the engine's voice handler holds and the panel's BEND knob cannot
//  reach: `pitch_bend_range` scales the zoned path (master channel and the
//  non-MPE case), while a member channel's bend has always been a hardwired
//  48 semitones. Fine for a controller that sends the full MPE range, wrong by
//  4x for one that sends ±12 - measured at +4800 cents where the master saw
//  +200. `mpe_bend_range` is that hardwired number, exposed.
void ErraSynthAudioProcessor::syncMpeFromControls()
{
    if (vital == nullptr)
        return;

    auto& controls = vital->getControls();

    auto it = controls.find ("mpe_enabled");
    if (it != controls.end() && it->second != nullptr)
    {
       #if ! ERRA_FX_ONLY
        const bool mpe = it->second->value() > 0.5f;
        if (mpe != vital->wheelMpe)
        {
            vital->wheelMpe = mpe;
            vital->midiBendMask.store (0);
            vital->mousePitch.store (-1.f);
            vital->bend.external (0.f);
            ++vital->bend.notifyEpoch;
        }
       #endif
        vital->setMpeEnabled (it->second->value() > 0.5f);
    }

    auto range = controls.find ("mpe_bend_range");
    if (range != controls.end() && range->second != nullptr)
        vital->setMpeBendRange (range->second->value());
}

void ErraSynthAudioProcessor::refreshGui()
{
    //  A load writes controls directly - it never goes through
    //  parameterChanged - so this is the only chance to let the MIDI layer know
    //  a patch asked for MPE. Every load path ends here: project state, .fxp,
    //  .SerumPreset, .vital, and a preset loaded by the control server.
    syncMpeFromControls();

    // Only the official editor needs telling; the ErraSynth editor polls the
    // engine on a timer so it picks the change up on its own.
    if (auto* gui = guiInterface())
        gui->updateFullGui();
}

bool ErraSynthAudioProcessor::setControlValue (const std::string& name, vital::mono_float value)
{
    return applyControlValue (name, value, true);
}

bool ErraSynthAudioProcessor::applyControlValue (const std::string& name, vital::mono_float value, bool notifyParameter)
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

    //  An edit is about to land, so undo needs a baseline from before it does.
    //  A drag has already bracketed itself (beginUndoGesture) and this is a
    //  no-op for it; everything else settles on the timer this arms.
    armUndoCommit();

    auto* parameter = dynamic_cast<QueuedParameter*> (findBridge (name));
    unsigned epoch = parameter ? ++parameter->revision : 0;
    vital->valueChangedExternal (name, value);   // engine (and the official UI, if built)
   #if ! ERRA_FX_ONLY
    if (! parameter) epoch = vital->wheelWrite (name, value);
   #endif
    recordModuleWrite (userChain.get(), name);
    //  The editor, the control server and the AI all write through here, so
    //  this is one of the two places the MPE flag crosses into MidiManager.
    if (name == "mpe_enabled" || name == "mpe_bend_range")
        syncMpeFromControls();
    if (notifyParameter) queueHostNotification (name, value, epoch);
    return true;
}

bool ErraSynthAudioProcessor::supportsPresetEdit() const noexcept
{
   #if ERRA_FX_ONLY
    return false;
   #else
    return wrapperType == wrapperType_VST3 || wrapperType == wrapperType_Standalone;
   #endif
}

bool ErraSynthAudioProcessor::hostEditPending (const std::string& name) const
{
    jassert (juce::MessageManager::existsAndIsCurrentThread());
   #if ! ERRA_FX_ONLY
    if (auto* bridge = findBridge (name))
        return vital->hostInputs.awaitingInput (bridge->getParameterIndex());
   #else
    juce::ignoreUnused (name);
   #endif
    return false;
}

unsigned ErraSynthAudioProcessor::presetInputEpoch (const std::string& name) const
{
   #if ! ERRA_FX_ONLY
    if (auto* wheel = vital->wheelFor (name)) return wheel->inputEpoch.load();
   #endif
    if (auto* p = dynamic_cast<QueuedParameter*> (findBridge (name))) return p->inputEpoch.load();
    return 0;
}

ErraSynthAudioProcessor::PresetStamp ErraSynthAudioProcessor::presetStamp (const std::string& name) const
{
    jassert (juce::MessageManager::existsAndIsCurrentThread());
   #if ! ERRA_FX_ONLY
    if (auto* wheel = vital->wheelFor (name))
        return { wheel->notifyEpoch.load(), wheel->inputEpoch.load() };
   #endif
    if (auto* p = dynamic_cast<QueuedParameter*> (findBridge (name)))
        return { p->revision.load(), p->inputEpoch.load() };
    return {};
}

bool ErraSynthAudioProcessor::writePresetControl (const std::string& key, float value, float& out)
{
    if (! applyControlValue (key, value, false)) return false;
    out = vital->getControls().at (key)->value();
    return out == value;
}

std::string ErraSynthAudioProcessor::editPresetParameters (std::vector<errasynth_control::ParameterChange>& changes,
                                                          const std::function<bool()>& stillCurrent)
{
    jassert (juce::MessageManager::existsAndIsCurrentThread());
    if (! supportsPresetEdit()) return "preset edits require a VST3 or standalone instrument";
    if (moduleEditBusy()) return "finish the current edit first";
    if (changes.empty()) return "empty preset edit";
    if (stillCurrent && ! stillCurrent()) return "preview changed";
    for (const auto& c : changes)
        if (hostEditPending (c.name))
            return "Pending host edit for " + c.name
                + ". Let the host process audio, then read back before editing. No parameters written.";
    auto step = std::make_shared<osundo::PresetStep>();
    std::vector<errasynth_control::ParameterChange> writes;
    for (auto& c : changes)
        if (c.before != c.target)
        {
            step->push_back ({ c.name, c.before, c.target, presetInputEpoch (c.name) });
            writes.push_back (c);
        }
        else c.actual = c.before;
    if (step->empty()) return {};

    // performEdit can return as a queued input point on the first block after
    // undo. It is indistinguishable from real automation at the same value.
    // For a requested preset edit, publish only the project dirty notification.
    // Real host points keep their normal priority, including in that first block.
    {
        beginUndoGesture();
        const juce::ScopeGuard end { [this] { endUndoGesture(); } };
        // Host edits do not themselves push plugin history. Capture them
        // before comparing this edit with the last stored snapshot.
        absorbUndoTop();
        auto& controls = vital->getControls();
        // Snapshotting can take time. Check the original read set again
        // just before writing, including unit dependencies and no-op values.
        if (stillCurrent && ! stillCurrent()) return "preview changed";
        for (const auto& e : *step)
        {
            const auto it = controls.find (e.name);
            if (it == controls.end() || ! it->second || it->second->value() != e.before
                || presetInputEpoch (e.name) != e.inputEpoch)
                return "controls changed during validation, read back before retrying";
        }
        const auto failure = errasynth_control::writeParameters (writes,
            [this] (const std::string& key, float v, float& out) { return writePresetControl (key, v, out); });
        if (! failure.empty()) return failure;
    }
    for (auto& c : changes) c.actual = c.target; // writePresetControl checked the engine's readback

    // Commit now, before any later host or editor changes can join this step.
    stopTimer();
    undoCheckClock_.store (ClockCheck::none);
    auto state = snapshotNow();
    state.presetEdit = std::move (step);
    if (undoHistory_.commit (state)) notifyHostStateChange();
    return {};
}

bool ErraSynthAudioProcessor::replayPresetEdit (const osundo::PresetStep& step, bool redo,
                                               std::vector<std::string>* preserved)
{
    std::vector<errasynth_control::ParameterChange> changes;
    for (const auto& e : step)
    {
        auto& controls = vital->getControls();
        const auto it = controls.find (e.name);
        // A host may write the very same value. A later input owns that lane
        // even if comparing the raw value alone would miss it.
        if (it == controls.end() || ! it->second || presetInputEpoch (e.name) != e.inputEpoch
            || it->second->value() != (redo ? e.before : e.after))
        {
            if (preserved) preserved->push_back (e.name);
            continue;
        }
        changes.push_back ({ e.name, redo ? e.before : e.after, redo ? e.after : e.before, 0 });
    }
    {
        juce::ScopedValueSetter<bool> applying (applyingUndoSnapshot_, true);
        const auto failure = errasynth_control::writeParameters (changes,
            [this] (const std::string& key, float v, float& out) { return writePresetControl (key, v, out); });
        if (! failure.empty()) return false;
    }
    undoHistory_.absorb (snapshotNow());
    if (! changes.empty()) notifyHostStateChange();
    return true;
}

// ================= undo / redo =================
//  UndoHistory.h has the shape of the stack and the reason it holds whole
//  snapshots rather than parameter diffs. What lives here is the engine side:
//  reading the three strings, writing them back segment by segment, and the two
//  ways an edit announces itself.
//
//  How long a bracket-less edit has to stand still before it counts as one step.
//  A drag never uses this - it brackets itself, which is what the Serum 2
//  measurement pointed at (20 short drags stayed 20 steps, so it is grouping by
//  the gesture and not by a time window). The timer is the fallback for edits
//  that have no gesture of their own: a dropdown pick, a switch, a matrix
//  connect, an import. 150 ms is below the interval between two deliberate
//  clicks, so it merges a burst of writes and not two separate decisions.
static constexpr int kUndoSettleMilliseconds = 150;

namespace
{
    //  RAII form of the begin/end pair, for the engine writers that have several
    //  ways out - a sample load has a refusal per reason, and a table install can
    //  fail on a shape it cannot build. Wrapping the whole body means no exit
    //  path has to remember to close the gesture, and an exit that changed
    //  nothing is dropped by the compare inside commit.
    struct UndoScope
    {
        explicit UndoScope (ErraSynthAudioProcessor& p) : proc (p) { proc.beginUndoGesture(); }
        ~UndoScope() { if (! settled) proc.endUndoGesture(); }

        ErraSynthAudioProcessor& proc;
        bool settled = false;
    };

   #if ! ERRA_FX_ONLY
    // Watch just the synchronous write. A nested gesture or extra write before
    // or after it invalidates the ticket. No pointer survives the calling scope.
    struct TempoWrite
    {
        ErraSynthAudioProcessor* owner;
        std::uint64_t entry;
        std::optional<std::uint64_t> ticket;
    };
    thread_local TempoWrite* activeTempoWrite = nullptr;
   #endif
}

struct ErraSynthAudioProcessor::ImportState
{
    osundo::Snapshot patch;
    juce::String withoutTempo;
    std::uint32_t clock = 0;

    bool sameEngine (const ImportState& other) const
    {
        // A clock transition must never turn identical documents into an edit.
        if (patch.engine == other.patch.engine) return true;
        return clock != 0 && clock == other.clock && withoutTempo == other.withoutTempo;
    }
};

std::uint32_t ErraSynthAudioProcessor::importClock() const noexcept
{
   #if ERRA_FX_ONLY
    if (! trackFxClock_ || ! reaperPresetHost3_.mark || ! audioPrepared() || isSuspended()
        || (bypassParameter && bypassParameter->getValue() > 0.5f))
        return 0;
    const auto epoch = fxClockEpoch_.load (std::memory_order_acquire);
    return (epoch & 1u) ? epoch : 0;
   #else
    return hostClockAvailable() ? 1u : 0u;
   #endif
}

struct ErraSynthAudioProcessor::TempoProbe
{
    bool matchesPrior = false;
    float readBack = 0;
    juce::String atWrite;
};

osundo::Snapshot ErraSynthAudioProcessor::snapshotNow (ImportState* importComparison, ClockCheck checkClock,
                                                       TempoProbe* probe)
{
    osundo::Snapshot state;

    if (vital == nullptr)
        return state;

    // Private editor history only. Host saves use a complete document.
    auto clock = importComparison ? importClock() : 0u;
   #if ERRA_FX_ONLY
    // A disabled track chain may stop callbacks without sending bypass or
    // release. Check the owning track at each endpoint, only on the UI thread.
    if (clock != 0)
    {
        auto* mm = juce::MessageManager::getInstanceWithoutCreating();
        if (! mm || ! mm->isThisTheMessageThread() || ! reaperPresetHost3_.clockRouted
            || ! reaperPresetHost3_.clockRouted())
            clock = 0;
    }
   #endif
    auto engineState = captureEngineState (*vital, false);
    errasynth::demo::encode (engineState, presetDemo());
    if (auto* sample = vital->getSample())
    {
        const auto* previous = undoHistory_.current();
        state.sample = osundo::SampleState::capture (*sample, previous ? previous->sample : nullptr);
    }
    auto& settings = engineState["settings"];
    state.modules = userModulesToJson (&settings);
    state.pattern = juce::String (notePattern_.toString());
    auto tempo = settings.find ("beats_per_minute");
    if (tempo != settings.end() && tempo->is_number())
        state.capturedBps = tempo->get<float>();

    // For an intentional tempo edit compare both endpoints to the previous
    // entry, without normalising the real snapshots destined for history.
    if (probe && state.capturedBps > 0)
    {
        const auto* prior = undoHistory_.current();
        if (prior && prior->capturedBps > 0 && prior->sample == state.sample
            && prior->modules == state.modules && prior->pattern == state.pattern)
        {
            const auto actual = *tempo;
            *tempo = prior->capturedBps;
            probe->matchesPrior = prior->engine == juce::String (engineState.dump());
            if (probe->matchesPrior && probe->readBack > 0 && probe->readBack != state.capturedBps)
            {
                *tempo = probe->readBack;
                probe->atWrite = juce::String (engineState.dump());
            }
            *tempo = actual;
        }
    }

    // At settlement only, test the existing snapshot with the preset tempo.
    // Keep ALL other bytes, including any late module or parameter changes.
    // A mismatch always gets its full real tempo back before we commit.
    if (checkClock != ClockCheck::none)
    {
        const auto* prior = undoHistory_.current();
        const auto bpm = uiBpm();
        // Protect an existing redo branch even on a live rack or after the
        // host stops audio. A verified repeat of the live clock also applies
        // to a normal edit at the top of the stack with no redo branch.
        if (prior && (checkClock == ClockCheck::repeatedTempo || undoHistory_.canRedo()
                      || (prior->fromPreset && audioPrepared() && ! isSuspended()))
            && prior->capturedBps > 0 && bpm > 0 && std::isfinite (bpm)
            && state.capturedBps > 0 && state.capturedBps == static_cast<float> (bpm) / 60.0f
            && state.capturedBps != prior->capturedBps && prior->sample == state.sample
            && prior->modules == state.modules && prior->pattern == state.pattern)
        {
            const auto actual = *tempo;
            *tempo = prior->capturedBps;
            const auto probe = juce::String (engineState.dump());
            if (prior->engine == probe && uiBpm() == bpm) return *prior;
            *tempo = actual;
        }
    }
    state.engine  = juce::String (engineState.dump());
    // Only compare tempo-free copies if the same host clock covered both
    // captures. Keep the complete snapshots for history and the exact test.
    if (importComparison && clock != 0 && clock == importClock()
        && engineState["settings"].erase ("beats_per_minute"))
    {
        importComparison->clock = clock;
        importComparison->withoutTempo = juce::String (engineState.dump());
    }
    return state;
}

bool ErraSynthAudioProcessor::applyProjectState (std::string_view engine,
                                                 const juce::String& modules,
                                                 const juce::String& pattern,
                                                 const juce::String& aiId,
                                                 bool adoptAiSession, const osundo::SampleState* undoSample)
{
    if (vital == nullptr)
        return false;

    const bool rackDiffers = modules != userModulesToJson()
                          || (adoptAiSession && ! missingUserModules().empty());
    std::vector<MissingUserModule> entries;
    // Validate once, then move this same document into the engine.
    // Legacy projects may omit the rack and pattern.
    json doc;
    try
    {
        doc = json::parse (engine.begin(), engine.end());
        const auto& settings = doc.at ("settings");
        if (! doc.at ("synth_version").is_string() || doc.at ("synth_version").get<std::string>().empty()
            || ! settings.is_object() || ! settings.at ("modulations").is_array()
            || ! settings.at ("lfos").is_array() || settings.at ("lfos").empty())
            return false;
        if (modules.isNotEmpty())
        {
            const auto rack = json::parse (modules.toStdString());
            if (! rack.at ("modules").is_array()
                || (rack.count ("version") && rack.at ("version") != 1))
                return false;
            for (const auto& mod : rack.at ("modules"))
            {
                if (! mod.at ("path").is_string() || mod.at ("path").get<std::string>().empty()
                    || (mod.count ("slot") && ! mod.at ("slot").is_number_integer())
                    || (mod.count ("params") && ! mod.at ("params").is_object()))
                    return false;
                if (mod.count ("params"))
                    for (const auto& value : mod.at ("params"))
                        if (! value.is_number())
                            return false;

                if (! rackDiffers)
                    continue;
                auto& entry = entries.emplace_back();
                entry.position = (int) entries.size() - 1;
                entry.savedEntry = juce::String (mod.dump());
                entry.path = juce::String (mod.at ("path").get<std::string>());
                if (mod.count ("name") && mod.at ("name").is_string())
                    entry.name = juce::String (mod.at ("name").get<std::string>());
                entry.slot = mod.value ("slot", -1);
                if (mod.count ("writtenParams") && mod.at ("writtenParams").is_number_integer())
                    entry.writtenParams = mod.at ("writtenParams").get<uint32_t>() & 0xffu;
                if (mod.count ("params"))
                    for (auto it = mod.at ("params").begin(); it != mod.at ("params").end(); ++it)
                        entry.params.emplace_back (juce::String (it.key()), it.value().get<float>());
            }
        }
        if (pattern.isNotEmpty())
        {
            const auto count = pattern.fromFirstOccurrenceOf (";n=", false, false)
                                      .upToFirstOccurrenceOf (";", false, false);
            const auto length = pattern.fromFirstOccurrenceOf (";len=", false, false)
                                       .upToFirstOccurrenceOf (";", false, false);
            bool wheelOk = false;
            const auto decodedCount = errasynth::NotePattern::fromString (pattern.toStdString(), &wheelOk).count;
            if (! wheelOk || ! pattern.endsWithChar (';') || ! length.containsOnly ("0123456789")
                || length.getIntValue() <= 0
                || count.isEmpty() || ! count.containsOnly ("0123456789")
                || decodedCount != count.getIntValue())
                return false;
        }
    }
    catch (const json::exception&) { return false; }

    // Rebuild expired PCM outside the audio suspension window. Ordinary
    // parameter undo reuses the live bank and never decodes or publishes.
    auto demo = errasynth::demo::decode (doc);
    auto tags = readNativeTags (doc);
    // Pre-v1 projects with a real roll retain their old routing. A preset
    // never opts the host into legacy playback, even if it carries a demo.
    bool legacy = false;
    if (adoptAiSession && pattern.isNotEmpty())
        legacy = doc.count ("erra_pattern_source")
               ? doc.at ("erra_pattern_source") == "legacy"
               : errasynth::NotePattern::fromString (pattern.toStdString()).count > 0;
    auto* sample = vital->getSample();
    std::unique_ptr<vital::Sample::Bank> incoming;
    std::string incomingName;
    if (undoSample)
    {
        if (! sample) return false;
        try
        {
            incoming = undoSample->prepare (*sample);
            if (incoming) incomingName = undoSample->name;
        }
        catch (...) { return false; }
    }

    const bool patternDiffers = pattern.isNotEmpty()
                             && pattern != juce::String (notePattern_.toString());
    // Undo/redo can replay a snapshot captured before the lane existed.
    // A host project restore must still honour the supplied document.
    auto* readVolume = adoptAiSession ? nullptr : playingReadVolume();
    {
        juce::ScopedValueSetter<bool> loading (inPresetLoad, true);
        struct Resume
        {
            ErraSynthAudioProcessor& owner;
            bool suspended;
            ~Resume() { owner.suspendProcessing (suspended); }
        } resume { *this, isSuspended() };
        suspendProcessing (true);
        retireLiveDemo();
        // A host may supply the whole project before prepareToPlay. Initialising
        // afterwards would erase the restored controls, tables and connections.
        ensureVitalReady();
        // Rollback keeps a short-lived shared reference to the current
        // float bank, avoiding a second PCM encode even for host restores.
        auto backupBank = sample ? sample->captureForAnalysis() : nullptr;
        const int selection = sample ? sample->selectedZone() : 0;
        const auto backupName = sample ? sample->getName() : std::string();
        auto backup = captureEngineState (*vital, false);
        if (readVolume) doc["settings"]["volume"] = readVolume->value();
        bool ok = vital->loadStateDocument (std::move (doc), undoSample == nullptr);
        if (ok && incoming)
        {
            try
            {
                sample->setName (incomingName);
                sample->applyForAnalysis (std::move (incoming));
                sample->selectZone (selection);
            }
            catch (...) { ok = false; }
        }
        if (! ok)
        {
            bool restored = vital->loadStateDocument (std::move (backup), false);
            if (backupBank)
            {
                try
                {
                    sample->setName (backupName);
                    sample->applyForAnalysis (std::move (backupBank));
                    sample->selectZone (selection);
                }
                catch (...) { restored = false; }
            }
            if (! restored) juce::Logger::writeToLog ("Project restore and rollback failed");
            return false;
        }
        // Publish the missing entries and the live rack as one unit. Never
        // acquire the callback lock while visiting the owned host list.
        const juce::ScopedLock rackLock (missingModulesLock);
        // Preserve live instances until the entire engine load succeeds.
        if (rackDiffers)
            if (auto* chain = getUserModuleChain())
                chain->clear();

        // Resume only after the entire audio state is ready. Otherwise a host
        // callback can see the new engine with an empty or half-loaded rack,
        // and its first slot automation can be consumed before the module exists.
        attachUserModuleChain();   // also covers a load before the first prepare
        if (rackDiffers)
        {
#if ERRA_EXPLICIT_SLOT_WRITES
            if (auto* rack = vital::findUserModuleRack (vital->getEngine()))
                rack->resetSlotHistory();
#endif
            userModulesFromJson (std::move (entries));
        }
        // Legacy projects may have a newer automation base than the address
        // copy, even if the rack itself did not change. Apply the first-block
        // rule before an immediate save, leaving live modulated values alone.
        if (auto* chain = getUserModuleChain())
            chain->visitOwnedModules ([&] (errasynth::UserModuleHost& module) {
                restoreModuleBase (*this, module, module.slot());
            });
       #if ! ERRA_FX_ONLY
        if (adoptAiSession) vital->restorePitch (true);
       #endif
        vital->replaceTags (std::move (tags));
        replaceDemo (std::move (demo));
        if (adoptAiSession)
        {
            legacyMix_.store (legacy);
            setInternalRunning (legacy); // Only legacy sessions defaulted to a running local roll.
            patternPpq_ = 0.;
            locatePpq_.store (-1.);
            noteSequencer_.retireRoll ([this] (int pitch) { vital->getEngine()->noteOff (pitch, 0.f, 0, 0); });
        }
        // Legacy projects without a pattern retain the current piano roll.
        if (patternDiffers)
            setNotePattern (errasynth::NotePattern::fromString (pattern.toStdString()), false);
        // Host restore is not an edit. Internal history commits after resume.
        if (adoptAiSession && pattern.isNotEmpty())
            committedPattern_ = notePattern_.toString();
        // Different host projects can have identical notes. A same-session
        // no-op restore and an ordinary preset load keep the local history.
        if (adoptAiSession && (patternDiffers || aiId.isEmpty() || aiId != aiSessionId()))
            ++patternHistoryRev_;
#if ! ERRA_FX_ONLY
        // Editor undo and live state changes over held voices retain their ramps.
        if (adoptAiSession && vital->getEngine()->getNumActiveVoices() == 0)
            settleLoadedControls (*vital);
#endif
    }

    //  The conversation belongs to the project, so loading one loads the other.
    //  An empty id means the project predates this and gets a fresh session
    //  rather than inheriting whatever the last project left behind - except in
    //  the standalone, whose "project" is its own saved state and where resuming
    //  is the whole point. The page watches the session's generation, so a load
    //  with the window already open rebuilds the transcript instead of leaving
    //  the previous project's conversation on screen.
    //
    //  An undo is not a project load, which is why this is behind a flag rather
    //  than inferred from an empty id: it restores the sound the user had and
    //  leaves the conversation exactly where it is.
    if (adoptAiSession)
        aiSession_.adoptId (aiId, juce::JUCEApplicationBase::isStandaloneApp());

    refreshGui();
    return true;
}

// A verified single-tempo step never reloads the preset, modules, DEMO or
// unrelated controls. In particular, a preceding targeted AI edit must keep
// its own input generations when crossing this step in either direction.
bool ErraSynthAudioProcessor::replayBridgeTempo (float target)
{
    const std::string name = "beats_per_minute";
    if (! vital || ! (target > 0) || ! std::isfinite (target)) return false;
    const auto& controls = vital->getControls();
    const auto it = controls.find (name);
    if (it == controls.end() || ! it->second) return false;
    const auto deviceStopped = [&] {
       #if JUCE_WINDOWS
        return ! isNonRealtime() && juce::MessageManager::existsAndIsCurrentThread()
            && reaperPresetHost3_.audioStopped && reaperPresetHost3_.audioStopped();
       #else
        return false;
       #endif
    };
    const auto stopped = deviceStopped();
    const auto prepared = audioPrepared();
    const auto bpm = uiBpm();
    const auto input = presetInputEpoch (name);
    const auto resets = audioClockResets();
    const auto samples = audioSampleClock();
    const auto before = it->second->value();
    if (before != target)
    {
        const juce::ScopedValueSetter<bool> applying (applyingUndoSnapshot_, true);
        if (! applyControlValue (name, target, false)) return false;
    }
    // An active host can immediately take back the clock. A stopped REAPER
    // may still report its last BPM even though the new value is persistent.
    const auto actual = it->second->value();
    const bool changed = before != actual && actual == target && std::isfinite (before)
                      && input == presetInputEpoch (name) && prepared == audioPrepared()
                      && bpm == uiBpm() && resets == audioClockResets() && samples == audioSampleClock()
                      && (bpm <= 0 || (stopped && deviceStopped()));
    settleAfterUndoApply();
    commitPatternEdit (false, changed);
    return true;
}

bool ErraSynthAudioProcessor::applySnapshot (const osundo::Snapshot& state, bool fromPreset, bool fromEditor)
{
    // Bridge history can also cross a real preset import. The editor already
    // reports that via its existing program-change path. Compare the actual
    // result for a REAPER Bridge recall, without replaying parameter gestures.
    const bool compare = wrapperType == wrapperType_VST3 && supportsPresetEdit()
                      && (! fromPreset || (! fromEditor && reaperPresetHost3_.mark));
    ImportState before;
    if (compare) before.patch = snapshotNow (&before);
    {
        juce::ScopedValueSetter<bool> applying (applyingUndoSnapshot_, true);
        if (! applyProjectState (state.engine.toRawUTF8(), state.modules, state.pattern, {}, false, state.sample.get()))
            return false;
    }

    bool soundChanged = false;
    if (compare)
    {
        ImportState after;
        after.patch = snapshotNow (&after);
        const auto& a = before.patch.sample;
        const auto& b = after.patch.sample;
        soundChanged = ! before.sameEngine (after) || before.patch.modules != after.patch.modules
                    || (a != b && (! a || ! b || ! a->sameContent (*b)));
    }

    // Module cards can still re-seed their slots. Keep the existing settle
    // and issue at most one notice, after all history bookkeeping.
    settleAfterUndoApply();
    commitPatternEdit (fromEditor && fromPreset, soundChanged);
    return true;
}

void ErraSynthAudioProcessor::beginUndoGesture()
{
    ++bankEpoch_;
    if (applyingUndoSnapshot_)
        return;

    //  A settle that has not fired yet belongs to the edit *before* this one.
    //  Committing it here rather than letting the drag swallow it is what keeps
    //  "roll the wheel, then grab the knob" two steps instead of one. The one
    //  exception is a settle that is still putting a snapshot back: that is not
    //  an edit, so it is folded into the entry it belongs to.
    if (isTimerRunning())
    {
        stopTimer();
        if (undoAbsorbPending_)
        {
            undoAbsorbPending_ = false;
            absorbUndoTop();
        }
        else
        {
            commitUndoPoint();
        }
    }

    //  The baseline is the state before the press, taken here rather than at
    //  the first value write - that is what makes one sweep one step regardless
    //  of how many values the sweep produces.
    if (undoHistory_.empty())
        undoHistory_.reset (snapshotNow());

    undoGestureActive_ = true;
}

void ErraSynthAudioProcessor::endUndoGesture()
{
    undoGestureActive_ = false;

    //  Deliberately not committed here.
    //
    //  A gesture's tail writes arrive just *after* the call that made the
    //  change: a freshly loaded module pushes its slot values into the chain,
    //  the card that is then built fills its readouts back in, and both go
    //  through setControlValue(). Committing at the closing bracket left those
    //  writes to arm the settle timer of their own, so adding one module landed
    //  as two steps 124 ms apart - and the first Ctrl+Z then stepped onto the
    //  half-way state, where the card was still on the page and nothing looked
    //  undone.
    //
    //  Handing the step to the timer instead lets the whole burst settle into
    //  one commit: the deadline is pushed out by every write that arrives and
    //  the step lands 150 ms after the last one. For a drag nothing writes
    //  after mouseUp, so this is the same commit it always was, just measured
    //  from a slightly later zero.
    if (undoHistory_.empty())
    {
        commitUndoPoint();
        return;
    }

    armUndoCommit();
}

void ErraSynthAudioProcessor::noteUnchangedBridgeBatch (bool withTempo)
{
    if (wrapperType == wrapperType_VST3 && supportsPresetEdit() && ! moduleEditBusy()
        && isTimerRunning() && ! undoAbsorbPending_)
        undoCheckClock_.store (withTempo ? ClockCheck::repeatedTempo : ClockCheck::ordinary);
}

// The history entry can still say (cutoff 99, 126 BPM) after a host
// block moves the actual engine to (99, 120). An intentional return to 126
// must then get its own undo step, even though it equals the old entry.
void ErraSynthAudioProcessor::editBridgeTempo (float before, float target, double bpm,
                                             const std::function<bool()>& write)
{
    jassert (juce::MessageManager::existsAndIsCurrentThread());
   #if ERRA_FX_ONLY
    juce::ignoreUnused (before, target, bpm);
    UndoScope scope (*this);
    write();
   #else
    // Begin exactly as for any strict batch. This closes a previous verified
    // same-value gesture, so its pending timer cannot disqualify this edit.
    const bool eligible = canCheckBridgeClock() && ! undoAbsorbPending_ && ! dispatchingHostChanges_;
    UndoScope scope (*this);
    const auto ordinary = [&] { write(); };
    const auto* prior = undoHistory_.current();
    if (! eligible || wrapperType != wrapperType_VST3 || ! supportsPresetEdit() || ! vital || before == target
        || ! prior || ! (bpm > 0) || ! std::isfinite (bpm) || uiBpm() != bpm
        || (prior->capturedBps != before && static_cast<float> (bpm) / 60.0f != before)
        || ! undoGestureActive_ || inPresetLoad || applyingUndoSnapshot_ || isTimerRunning() || undoAbsorbPending_
        || dispatchingHostChanges_ || activeTempoWrite || isNonRealtime())
        return ordinary();

    // absorb() preserves the preceding step's identity and targeted lanes.
    // Keep that exact identity throughout the write, including null.
    const auto previousEdit = prior->presetEdit;
    const auto& input = vital->hostInputs;
    const auto inputTicket = input.beginInput();
    const auto processed = input.processed.load (std::memory_order_acquire);
    // A previous notification may legitimately wait until the device starts.
    // Never consume it here. The existing barrier still owns undo and redo.
    const auto backlogStable = [&] {
        if (input.beginInput() != inputTicket || input.processed.load (std::memory_order_acquire) != processed)
            return false;
        if (inputTicket == processed) return true;
       #if JUCE_WINDOWS
        return reaperPresetHost3_.audioStopped && reaperPresetHost3_.audioStopped();
       #else
        return false;
       #endif
    };
    const auto pending = [&] {
        const juce::SpinLock::ScopedLockType lock (hostNotifyLock);
        return ! pendingHostNotifications.empty();
    };
    if (! backlogStable() || pending())
        return ordinary();

    const auto stamp = presetStamp ("beats_per_minute");
    const auto position = undoHistory_.position();
    const auto resets = audioClockResets();
    const auto prepared = audioPrepared();
    const auto stable = [&] {
        return ! isTimerRunning() && ! undoAbsorbPending_ && ! applyingUndoSnapshot_ && ! inPresetLoad
            && ! dispatchingHostChanges_ && ! isNonRealtime() && backlogStable()
            && uiBpm() == bpm && audioClockResets() == resets && audioPrepared() == prepared
            && undoHistory_.position() == position
            && undoHistory_.current() && undoHistory_.current()->presetEdit == previousEdit;
    };
    const auto epoch = previewEditEpoch();
    TempoProbe start;
    const auto base = snapshotNow (nullptr, ClockCheck::none, &start);
    if (! start.matchesPrior || base.capturedBps != before || ! stable() || ! undoGestureActive_
        || previewEditEpoch() != epoch || ! (presetStamp ("beats_per_minute") == stamp) || pending())
        return ordinary();

    // Failure (including rollback) and any intervening input keep the normal
    // gesture end. Never stop a timer that could belong to another edit.
    TempoWrite watch { this, previewEditEpoch(), {} };
    const auto lastTempo = hostTempoBlock_.load (std::memory_order_acquire);
    {
        const juce::ScopedValueSetter<TempoWrite*> watching (activeTempoWrite, &watch);
        if (! write()) return;
    }
    const auto ours = [&] {
        const auto now = presetStamp ("beats_per_minute");
        return watch.ticket && *watch.ticket == previewEditEpoch() && stable() && undoGestureActive_
            && now.input == stamp.input && now.edit == stamp.edit + 1;
    };
    if (! ours()) return;
    TempoProbe end;
    end.readBack = target; // the writer already verified the actual engine readback
    auto after = snapshotNow (nullptr, ClockCheck::none, &end);
    if (! end.matchesPrior || ! ours()) return;
    if (after.capturedBps != target)
    {
        // The next block can restore the host tempo between readback and
        // snapshot. Keep the observed edit in local history only when every
        // other byte still matches. Never write it to the host a second time.
        if (end.atWrite.isEmpty() || hostTempoBlock_.load (std::memory_order_acquire) <= lastTempo || after != base
            || after.capturedBps != static_cast<float> (bpm) / 60.0f || ! ours()) return;
        after.engine = std::move (end.atWrite);
        after.capturedBps = target;
    }

    after.explicitTempo = true;
    undoHistory_.absorb (base);
    undoHistory_.commit (after);
    undoGestureActive_ = false;
    ++bankEpoch_;
    scope.settled = true;
   #endif
}

void ErraSynthAudioProcessor::commitUndoPoint()
{
    if (applyingUndoSnapshot_ || vital == nullptr)
        return;

    if (undoHistory_.empty())
    {
        undoHistory_.reset (snapshotNow());
        return;
    }

    //  commit() compares and drops an unchanged state, so calling this too often
    //  costs a string compare and never a bogus step. That is what lets the drag
    //  path and the timer path overlap without coordinating.
    undoHistory_.commit (snapshotNow (nullptr, undoCheckClock_.exchange (ClockCheck::none)));
}

void ErraSynthAudioProcessor::armUndoCommit()
{
    undoCheckClock_.store (ClockCheck::none); // any later write owns the next settle
   #if ERRA_FX_ONLY
    ++bankEpoch_;
   #else
    const auto previous = bankEpoch_.fetch_add (1);
    if (undoGestureActive_ && activeTempoWrite && activeTempoWrite->owner == this
        && activeTempoWrite->entry == previous)
        activeTempoWrite->ticket = previous + 1;
   #endif
    //  A snapshot written back into the engine is not a new edit, and a preset
    //  load has its own commit point. A drag owns its step until mouseUp.
    if (applyingUndoSnapshot_ || undoGestureActive_ || inPresetLoad)
        return;

    //  Between an applied snapshot and the settle that follows it the writes are
    //  the engine putting itself back together - see absorbUndoTop(). Folding
    //  them into that settle rather than starting a step of their own is the
    //  whole point, so this does not convert the pending absorb into a commit.
    if (undoAbsorbPending_)
    {
        startTimer (kUndoSettleMilliseconds);
        return;
    }

    //  Baseline first: this runs before the engine is written, which is the
    //  only moment the pre-edit state still exists. Only the first write of a
    //  burst needs it; the rest just push the deadline out.
    if (undoHistory_.empty())
        undoHistory_.reset (snapshotNow());

    startTimer (kUndoSettleMilliseconds);
}

//  Write the state the engine actually settled at into the entry the cursor is
//  on, instead of pushing it. An applied snapshot is the step, and everything
//  that arrives while it is being put back belongs to that step.
void ErraSynthAudioProcessor::absorbUndoTop()
{
    if (vital == nullptr || undoHistory_.empty())
        return;

    undoHistory_.absorb (snapshotNow());
}

void ErraSynthAudioProcessor::settleAfterUndoApply()
{
    undoCheckClock_.store (ClockCheck::none);
    undoAbsorbPending_ = true;
    startTimer (kUndoSettleMilliseconds);
}

void ErraSynthAudioProcessor::timerCallback()
{
    // JUCE timers repeat. Settle once, before snapshotting, so any new writes
    // during the snapshot can still request their own settle.
    stopTimer();
    //  The deadline is pushed out by every write, so reaching it means the edit
    //  stopped moving. A drag in flight holds the commit back: endUndoGesture()
    //  owns that step and will take it on mouseUp.
    if (undoGestureActive_)
        return;

    if (undoAbsorbPending_)
    {
        undoAbsorbPending_ = false;
        absorbUndoTop();
        return;
    }

    commitUndoPoint();
}

// Only successful VST3 performEdit calls can arm these tickets. Another
// performEdit would be a new write, not a cancellation of the original.
// Inspect the prospective target before settling a gesture or moving history.
bool ErraSynthAudioProcessor::rejectPendingHistory (bool forward)
{
    historyPendingAt_.store (0);
   #if ! ERRA_FX_ONLY
    if (wrapperType != wrapperType_VST3 || ! supportsPresetEdit() || ! vital || ! undoHistory_.current())
        return false;
    const auto& inputs = vital->hostInputs;
    if (inputs.beginInput() == inputs.processed.load (std::memory_order_acquire)) return false;

    auto* current = undoHistory_.current();
    auto* target = undoHistory_.adjacent (forward);
    const bool settling = isTimerRunning() && ! undoAbsorbPending_ && ! undoGestureActive_
                       && snapshotNow (nullptr, undoCheckClock_.load()) != *current;
    if (settling)
    {
        if (forward) return false; // Existing commit will discard the redo branch.
        target = current;
    }
    if (! target) return false;
    const auto refuse = [this]
    {
        historyPendingAt_.store (juce::jmax (1u, juce::Time::getMillisecondCounter()));
        return true;
    };
    const auto& controls = vital->getControls();
    const auto& step = forward ? target->presetEdit : current->presetEdit;
    if (! settling && step)
    {
        // replayPresetEdit touches only its write set, never a neighbouring lane.
        for (const auto& e : *step)
        {
            if (! hostEditPending (e.name) || presetInputEpoch (e.name) != e.inputEpoch) continue;
            const auto live = controls.find (e.name);
            if (live != controls.end() && live->second
                && live->second->value() == (forward ? e.before : e.after))
                return refuse();
        }
        return false;
    }

    // Ordinary history restores a whole document. A pending X must not
    // prevent a Y-only move that leaves X untouched.
    const auto doc = json::parse (target->engine.toRawUTF8(), nullptr, false);
    if (! doc.is_object() || ! doc.count ("settings")) return refuse();
    const auto& settings = doc.at ("settings");
    for (const auto& entry : bridgeLookup)
    {
        if (! inputs.awaitingInput (entry.second->getParameterIndex())) continue;
        const auto stored = settings.find (entry.first);
        const auto live = controls.find (entry.first);
        if (stored == settings.end() || ! stored->is_number() || live == controls.end()
            || ! live->second || live->second->value() != stored->get<float>())
            return refuse();
    }
   #else
    juce::ignoreUnused (forward);
   #endif
    return false;
}

juce::String ErraSynthAudioProcessor::historyNotice() const
{
    const auto now = juce::Time::getMillisecondCounter();
    if (const auto t = presetWriteRefusedAt(); t && now - t < 3500)
        return presetWriteReason();
    if (const auto t = historyPendingAt_.load(); t && now - t < 3500)
        return juce::SystemStats::getUserLanguage().startsWithIgnoreCase ("zh")
            ? juce::String::fromUTF8 ("恢复音频处理后重试") : "Resume audio. Retry.";
    return {};
}

bool ErraSynthAudioProcessor::undo (std::vector<std::string>* preserved) { return undoImpl (false, preserved); }
bool ErraSynthAudioProcessor::undoFromEditor() { return undoImpl (true); }
bool ErraSynthAudioProcessor::undoImpl (bool fromEditor, std::vector<std::string>* preserved)
{
    // History moves may apply full snapshots or a targeted preset edit. Refuse before
    // settling edits, invalidating a bank request, or moving the cursor.
    if (rejectPresetDuringWrite() || rejectPendingHistory (false)) return false;
    ++bankEpoch_;
    //  An edit still waiting to settle is part of what the user is looking at,
    //  so it lands on the stack before the cursor moves - otherwise this undo
    //  would step over it and lose the change they just made. A settle that is
    //  still putting an earlier snapshot back is not an edit and is folded in.
    if (isTimerRunning())
    {
        stopTimer();
        if (undoAbsorbPending_)
        {
            undoAbsorbPending_ = false;
            absorbUndoTop();
        }
        else if (! undoGestureActive_)
        {
            commitUndoPoint();
        }
    }

    const bool fromPreset = undoHistory_.current() && undoHistory_.current()->fromPreset;
    const bool explicitTempo = undoHistory_.current() && undoHistory_.current()->explicitTempo;
    const auto step = undoHistory_.current() ? undoHistory_.current()->presetEdit : nullptr;
    auto* target = undoHistory_.undo();
    if (target == nullptr)
        return false;
    if (step)
    {
        if (replayPresetEdit (*step, false, preserved)) return true;
        undoHistory_.redo();
        return false;
    }

    //  Copied, not referenced: applyProjectState() fires callbacks that could
    //  reach back into the stack, and a reference into a deque that is being
    //  written would be a dangling pointer waiting to happen.
    const osundo::Snapshot state = *target;

    if (! (explicitTempo ? replayBridgeTempo (state.capturedBps) : applySnapshot (state, fromPreset, fromEditor)))
    {
        undoHistory_.redo();
        return false;
    }
    return true;
}

bool ErraSynthAudioProcessor::redo (std::vector<std::string>* preserved) { return redoImpl (false, preserved); }
bool ErraSynthAudioProcessor::redoFromEditor() { return redoImpl (true); }
bool ErraSynthAudioProcessor::redoImpl (bool fromEditor, std::vector<std::string>* preserved)
{
    if (rejectPresetDuringWrite() || rejectPendingHistory (true)) return false;
    ++bankEpoch_;
    //  Same as undo(): settle first. A committed edit here also drops the redo
    //  branch, which is correct - there is nothing to redo towards once the user
    //  has changed something else.
    if (isTimerRunning())
    {
        stopTimer();
        if (undoAbsorbPending_)
        {
            undoAbsorbPending_ = false;
            absorbUndoTop();
        }
        else if (! undoGestureActive_)
        {
            commitUndoPoint();
        }
    }

    auto* target = undoHistory_.redo();
    if (target == nullptr)
        return false;
    if (auto step = target->presetEdit)
    {
        if (replayPresetEdit (*step, true, preserved)) return true;
        undoHistory_.undo();
        return false;
    }

    const osundo::Snapshot state = *target;

    if (! (state.explicitTempo ? replayBridgeTempo (state.capturedBps) : applySnapshot (state, state.fromPreset, fromEditor)))
    {
        undoHistory_.undo();
        return false;
    }
    return true;
}

// ================= the modulation matrix =================
// The connection list itself is the engine's, so these are thin. What they buy
// is that no UI file has to include vital's synthesis headers just to ask
// whether a knob can be modulated.
std::vector<std::string> ErraSynthAudioProcessor::modulationSources()
{
    std::vector<std::string> out;
    if (vital == nullptr || vital->getEngine() == nullptr)
        return out;

    // A std::map, so this comes out sorted and the source bar's order is stable
    // across runs without the UI having to sort anything.
    for (const auto& entry : vital->getEngine()->getModulationSources())
        out.push_back (entry.first);

    return out;
}

std::vector<std::string> ErraSynthAudioProcessor::modulationDestinations()
{
    std::vector<std::string> out;
    if (vital == nullptr || vital->getEngine() == nullptr)
        return out;

    auto* synth = vital->getEngine();

    // A set, because the two maps are not disjoint: a control can be driveable
    // both per voice and globally, and it must not appear twice in a menu.
    std::set<std::string> names;
    for (const auto& entry : synth->getMonoModulations())
        names.insert (entry.first);
    for (const auto& entry : synth->getPolyModulations())
        names.insert (entry.first);

    // The one name the engine publishes and will not connect: a slot's own
    // amount knob. Filtered here so a menu never offers it; the rule itself
    // lives in modulationPairIsLegal(), which is also what the connect path
    // enforces, so the list and the check cannot drift apart.
    for (auto it = names.begin(); it != names.end(); )
    {
        const std::string& name = *it;
        const bool isAmount = name.rfind ("modulation_", 0) == 0
                           && name.size() > 8
                           && name.compare (name.size() - 7, 7, "_amount") == 0;
        it = isAmount ? names.erase (it) : std::next (it);
    }

    out.assign (names.begin(), names.end());
    return out;
}

bool ErraSynthAudioProcessor::isModulationDestination (const std::string& name)
{
    if (vital == nullptr || vital->getEngine() == nullptr)
        return false;

    auto* synth = vital->getEngine();
    return synth->getMonoModulations().count (name) > 0
        || synth->getPolyModulations().count (name) > 0;
}

namespace
{
    // The one place that decides whether a pair of names may be connected.
    //
    //  Both connectModulation() and reassignModulation() need this, and they
    //  must not be able to disagree, because the engine's own guard is a
    //  VITAL_ASSERT and asserts are compiled out of a release build. Vital's
    //  connectModulation() therefore lets an unknown destination through as a
    //  null mono_destination, queues it, and the audio thread dereferences it on
    //  the next processModulationChanges() - a hard crash with no diagnostic.
    //  Checking here turns that into a clean refusal, and the cost is a walk of
    //  two maps we already keep.
    bool modulationPairIsLegal (ErraSynthAudioProcessor& proc, const std::string& source,
                                const std::string& destination)
    {
        if (source.empty() || destination.empty())
            return false;

        bool knownSource = false;
        for (const auto& name : proc.modulationSources())
            if (name == source) { knownSource = true; break; }
        if (! knownSource || ! proc.isModulationDestination (destination))
            return false;

        // A modulation slot's own amount knob is not a legal destination, even
        // though the engine publishes it as one: pointing a modulator at the
        // knob that says how much it modulates is a feedback loop. Vital
        // enforces this inside createConnection() by refusing the name
        // "modulation_<n>_amount" for its own slot (synth_types.cpp:60-63), so
        // this has to match that rule rather than just ask whether the name
        // appears in the destination map.
        if (destination.rfind ("modulation_", 0) == 0
            && destination.size() > 8
            && destination.compare (destination.size() - 7, 7, "_amount") == 0)
            return false;

        return true;
    }

    // The remap curve a slot owns, or nullptr when there is nothing there.
    //
    //  Reached through the connection rather than through a table of curves: the
    //  generator belongs to the connection's processor
    //  (ModulationConnectionProcessor::map_generator_), which is what makes a
    //  curve travel with its slot. The bank is indexed from 0 and the slot is
    //  numbered from 1, the same off-by-one the rest of this section keeps here.
    //
    //  "Nothing there" has to mean *no connection*, and that is not the same as
    //  "no processor": ModulationConnectionBank's constructor
    //  (synth_types.cpp:50-56) allocates all kMaxModulationConnections
    //  connections - each with a modulation_processor - before anything is
    //  plugged into any of them. So a test for the processor alone is never true
    //  for a slot in range, and the guard that was written to reject an empty
    //  slot could not fire: `mod action=curve op=get slot=64` on an untouched
    //  matrix answered with a linear identity curve and a real revision instead
    //  of refusing, and a `set` into that slot was accepted and would have been
    //  applied the moment a connection later landed there. The test below is the
    //  same one modulationLinks() uses to decide whether a row is connected
    //  (source_name/destination_name non-empty, :450-452), so the table and the
    //  curve can no longer disagree about whether a slot is in use.
    //
    //  A null answer is ordinary and expected: every setter below has to treat an
    //  empty slot as a refusal rather than as an error.
    LineGenerator* curveForSlot (ErraSynthAudioProcessor& proc, int slot)
    {
        if (slot < 1 || slot > (int) vital::kMaxModulationConnections)
            return nullptr;

        auto* engine = proc.engine().getEngine();
        if (engine == nullptr)
            return nullptr;

        auto* conn = proc.engine().getModulationBank().atIndex (slot - 1);
        if (conn == nullptr || conn->modulation_processor == nullptr)
            return nullptr;

        if (conn->source_name.empty() || conn->destination_name.empty())
            return nullptr;

        return conn->modulation_processor->lineMapGenerator();
    }

    // How hard a curve point may bend the segment that leaves it.
    //
    //  The engine's own limit, not one invented here: vital's line editor clamps
    //  every power it writes to +/-SynthLfo::kMaxPower (line_editor.cpp:254-261),
    //  which is 20 (synth_lfo.h:76). A larger exponent is not merely extreme -
    //  powerScale() is (exp(power*t) - 1) / (exp(power) - 1) (futils.h:360-369),
    //  so a power past ~90 overflows a float and the whole curve becomes inf.
    constexpr float kMaxCurvePointPower = 20.0f;
}

int ErraSynthAudioProcessor::connectModulation (const std::string& source,
                                                const std::string& destination)
{
    if (vital == nullptr || vital->getEngine() == nullptr)
        return 0;

    if (! modulationPairIsLegal (*this, source, destination))
        return 0;

    //  A matrix edit is one undo step, and none of this path goes through
    //  setControlValue(), so the settle timer would never see it. The baseline
    //  has to be taken before the engine moves.
    const bool undoable = juce::MessageManager::existsAndIsCurrentThread();
    if (undoable && undoHistory_.empty())
        undoHistory_.reset (snapshotNow());

    // Returns whether the connection is new rather than whether it worked, so
    // the result is not the thing to test - the slot is. Connecting a pair that
    // is already connected is how a second drop on the same control behaves, and
    // it has to leave the existing connection alone rather than fail.
    vital->connectModulation (source, destination);

    const int index = vital->getConnectionIndex (source, destination);

    if (undoable)
        commitUndoPoint();    // a no-op when the pair was already connected

    return index < 0 ? 0 : index + 1;
}

bool ErraSynthAudioProcessor::reassignModulation (const std::string& source,
                                                  const std::string& destination,
                                                  const std::string& newSource,
                                                  const std::string& newDestination)
{
    if (vital == nullptr || vital->getEngine() == nullptr)
        return false;

    // The index is also the slot: the bank is indexed by it and every parameter
    // this connection owns is named from it. getConnectionIndex() is the
    // authority - the active queue is in *insertion* order and has nothing to do
    // with slot numbers.
    const int index = vital->getConnectionIndex (source, destination);
    if (index < 0)
        return false;

    if (source == newSource && destination == newDestination)
        return true;                              // already what was asked for

    if (! modulationPairIsLegal (*this, newSource, newDestination))
        return false;

    const bool undoable = juce::MessageManager::existsAndIsCurrentThread();
    if (undoable && undoHistory_.empty())
        undoHistory_.reset (snapshotNow());

    auto* connection = vital->getModulationBank().atIndex (index);
    if (connection == nullptr)
        return false;

    // The same object, renamed. disconnectModulation() reads the names to build
    // its change *before* clearing them (synth_base.cpp:193-204), so this order
    // is required: the engine has to be told to drop the old pair, and only then
    // may the names change. Nothing else is touched - in particular the
    // processor's bipolar_ still points at modulation_<n>_bipolar
    // (modulation_connection_processor.cpp:40-41), which is the same control the
    // row's switch writes, so no setting needs re-applying.
    ++routeGenerations_[(size_t) index];
    vital->disconnectModulation (connection);
    connection->source_name = newSource;
    connection->destination_name = newDestination;
    vital->connectModulation (connection);

    if (undoable)
        commitUndoPoint();

    return true;
}

std::string ErraSynthAudioProcessor::modulationDestinationLabel (const std::string& name)
{
    // getDetails() has no guard but a VITAL_ASSERT, and that is compiled out of
    // a release build: calling it with a name the table does not have reads a
    // std::string out of a default-constructed ValueDetails, which is a
    // confident crash rather than a wrong caption. A connection's
    // destination_name can come from a preset, so it is not safe to assume.
    if (name.empty() || ! isModulationDestination (name))
        return name;

    const std::string& display = vital::Parameters::getDetails (name).display_name;
    return display.empty() ? name : display;
}

bool ErraSynthAudioProcessor::disconnectModulation (const std::string& source,
                                                    const std::string& destination)
{
    if (vital == nullptr || vital->getEngine() == nullptr)
        return false;

    // Whether anything was there is worth knowing: a menu item that removes a
    // connection and one that quietly does nothing are indistinguishable from
    // the outside otherwise.
    const int index = vital->getConnectionIndex (source, destination);
    if (index < 0)
        return false;

    const bool undoable = juce::MessageManager::existsAndIsCurrentThread();
    if (undoable && undoHistory_.empty())
        undoHistory_.reset (snapshotNow());

    ++routeGenerations_[(size_t) index];
    vital->disconnectModulation (source, destination);

    if (undoable)
        commitUndoPoint();

    return true;
}

std::vector<ErraSynthAudioProcessor::ModulationLink> ErraSynthAudioProcessor::modulationLinks()
{
    std::vector<ModulationLink> out;
    if (vital == nullptr)
        return out;

    auto& bank = vital->getModulationBank();
    auto& controls = vital->getControls();

    auto read = [&controls] (const std::string& name) -> float
    {
        auto it = controls.find (name);
        return it != controls.end() && it->second != nullptr ? it->second->value() : 0.0f;
    };

    for (size_t i = 0; i < bank.numConnections(); ++i)
    {
        auto* conn = bank.atIndex ((int) i);
        if (conn == nullptr || conn->source_name.empty() || conn->destination_name.empty())
            continue;

        ModulationLink link;
        link.slot = (int) i + 1;
        link.source = conn->source_name;
        link.destination = conn->destination_name;

        const std::string number = std::to_string (link.slot);
        link.amount = read ("modulation_" + number + "_amount");
        link.bipolar = read ("modulation_" + number + "_bipolar") > 0.5f;
        link.stereo = read ("modulation_" + number + "_stereo") > 0.5f;
        link.bypassed = read ("modulation_" + number + "_bypass") > 0.5f;
        out.push_back (std::move (link));
    }

    return out;
}

int ErraSynthAudioProcessor::modulationSlotCount()
{
    return (int) vital::kMaxModulationConnections;
}

// ---- the remap curve of a connection ----
//
//  The curve is the engine's (LineGenerator), and every write here renders it
//  once at the end. That is the contract the engine already has rather than one
//  invented here: vital's own editor mutates the model and calls render() per
//  gesture step (line_editor.cpp:190, 228, 274). The generator carries no lock
//  and the audio thread samples its buffer while a write is in flight - which is
//  also upstream's situation, and the reason a write is kept to one render
//  rather than one per point.
ErraSynthAudioProcessor::ModulationCurve
ErraSynthAudioProcessor::modulationCurve (int slot)
{
    ModulationCurve out;

    LineGenerator* gen = curveForSlot (*this, slot);
    if (gen == nullptr)
        return out;

    out.slot = slot;
    out.smooth = gen->smooth();
    out.linear = gen->linear();
    out.revision = gen->getRenderCount();

    const int count = gen->getNumPoints();
    if (count > 0)
    {
        out.points.reserve ((size_t) count);
        for (int i = 0; i < count; ++i)
        {
            const std::pair<float, float> p = gen->getPoint (i);
            out.points.push_back ({ p.first, p.second, gen->getPower (i) });
        }
    }

    return out;
}

bool ErraSynthAudioProcessor::setModulationCurve (
    int slot, const std::vector<ModulationCurvePoint>& points, bool smooth)
{
    LineGenerator* gen = curveForSlot (*this, slot);
    if (gen == nullptr)
        return false;

    if (points.size() < 2 || points.size() > (size_t) LineGenerator::kMaxPoints)
        return false;

    for (size_t i = 0; i < points.size(); ++i)
    {
        const ModulationCurvePoint& p = points[i];
        if (! (p.x >= 0.0f && p.x <= 1.0f) || ! (p.y >= 0.0f && p.y <= 1.0f))
            return false;
        if (! (std::abs (p.power) <= kMaxCurvePointPower))
            return false;
        // Non-decreasing rather than strictly increasing: two points may share
        // an x, which is how a step is written. render() divides by the width of
        // a segment but guards it with `if (current_point.first >
        // last_point.first)`, so a zero-width segment is well defined while a
        // backwards one silently stops meaning anything.
        if (i > 0 && p.x < points[i - 1].x)
            return false;
    }

    // The count first, then the points. setNumPoints() re-checks linearity on
    // its own, and running that check last would run it over a shape that is
    // still half the old one.
    gen->setNumPoints ((int) points.size());
    for (size_t i = 0; i < points.size(); ++i)
    {
        gen->setPoint ((int) i, { points[i].x, points[i].y });
        gen->setPower ((int) i, points[i].power);
    }

    // setSmooth() renders and is the only way to reach smooth_; the render()
    // after it covers the case where smooth_ was already what was asked for and
    // setSmooth() therefore had nothing to do. A render is 2048 samples, and
    // each one bumps render_count_ - the revision a poller reads - so "wrote the
    // same curve again" stays visible as a write instead of vanishing.
    gen->setSmooth (smooth);
    gen->render();
    return true;
}

bool ErraSynthAudioProcessor::setModulationCurvePreset (int slot, const std::string& preset)
{
    LineGenerator* gen = curveForSlot (*this, slot);
    if (gen == nullptr)
        return false;

    // vital's own six, each already a method on the generator and each already
    // ending in render(). Naming them here rather than re-deriving the point
    // lists keeps one author for what "a triangle" is.
    if (preset == "linear")            gen->initLinear();
    else if (preset == "triangle")     gen->initTriangle();
    else if (preset == "square")       gen->initSquare();
    else if (preset == "sin")          gen->initSin();
    else if (preset == "saw_up")       gen->initSawUp();
    else if (preset == "saw_down")     gen->initSawDown();
    else
        return false;

    return true;
}

bool ErraSynthAudioProcessor::resetModulationCurve (int slot)
{
    LineGenerator* gen = curveForSlot (*this, slot);
    if (gen == nullptr)
        return false;

    // initLinear() is both the identity shape and the thing that makes linear_
    // true again - which is the switch that puts the engine back on the cheap
    // path (modulation_connection_processor.cpp:76).
    gen->initLinear();
    return true;
}

bool ErraSynthAudioProcessor::flipModulationCurve (int slot, bool horizontal)
{
    LineGenerator* gen = curveForSlot (*this, slot);
    if (gen == nullptr)
        return false;

    if (horizontal)
        gen->flipHorizontal();
    else
        gen->flipVertical();
    return true;
}

std::vector<float> ErraSynthAudioProcessor::modulationCurveSamples (int slot, int count)
{
    std::vector<float> out;

    LineGenerator* gen = curveForSlot (*this, slot);
    if (gen == nullptr || count < 2)
        return out;

    out.reserve ((size_t) count);
    for (int i = 0; i < count; ++i)
    {
        const float phase = (float) i / (float) (count - 1);
        out.push_back (juce::jlimit (0.0f, 1.0f, gen->valueAtPhase (phase)));
    }

    return out;
}

std::string ErraSynthAudioProcessor::drivenReadoutState (const std::string& name)
{
    // Deliberately does its own lookup rather than reusing the cached maps, so
    // it reports what the engine has *now* - which is the question when the
    // cache was taken before the module tree finished building.
    if (vital == nullptr)
        return "no-vital";
    auto* engine = vital->getEngine();
    if (engine == nullptr)
        return "no-engine";

    const auto& mono = engine->getMonoModulations();
    auto found = mono.find (name);
    if (found == mono.end())
        return "none(mono " + std::to_string (mono.size()) + " entries)";
    const vital::Output* out = found->second;
    if (out == nullptr)
        return "null-output";

    const bool cr = out->isControlRate();
    const float slot = out->buffer[0][0];
    const float trig = out->trigger_value[0];
    //  `own` is the flag drivenControlValue gates on: an owner that is switched
    //  off means the readout is not being written and the fallback applies. It
    //  is printed here because "the reading is zero" and "the reading is stale"
    //  are otherwise the same three characters in a log.
    const char* own = (out->owner != nullptr && out->owner->enabled()) ? "on" : "off";
    return std::string (cr ? "cr" : "audio")
        + " buf=" + std::to_string (slot)
        + " trig=" + std::to_string (trig)
        + " own=" + own;
}

float ErraSynthAudioProcessor::drivenControlValue (const std::string& name, float fallback)
{
    // The engine's readout maps are built by merging every submodule's own map
    // into the engine's, so the first call writes as much as it reads. Doing that
    // once and keeping the result is what Vital does for its own editor; doing it
    // per frame would be a race against the audio thread filling the same values
    // in as we copy them out.
    if (! modulationReadoutsFetched && vital != nullptr)
    {
        modulationReadoutsFetched = true;
        if (auto* engine = vital->getEngine())
        {
            modulationReadouts = engine->getMonoModulations();
            polyModulationReadouts = engine->getPolyModulations();
        }
    }

    auto found = modulationReadouts.find (name);
    if (found == modulationReadouts.end())
        return fallback;

    const vital::Output* output = found->second;
    if (output == nullptr || output->owner == nullptr)
        return fallback;

    // The gate Vital's own editor uses, and the reason a readout of zero is
    // not the same thing as "the value is zero".
    //
    // A control with no modulator connected is *not computed*: createBaseModControl
    // wires base_val and the summing readout into a ValueSwitch and swaps it to
    // the base value, so the readout processor never runs and its buffer stays
    // zero for the life of the session. Reading it anyway is what pinned every
    // control-rate readout at 0 - the engine was right, the readout simply had
    // nothing in it, and the two are indistinguishable from the number alone.
    //
    // Vital resolves this by falling back to the slider's own value when the
    // modulator is inactive (getOutputsTotal's `!outputs.first->owner->enabled()
    // || !animate` branch), so an unmodulated parameter reads as itself and the
    // picture sits on the value the user dialled. `fallback` is that value here.
    if (! output->owner->enabled())
        return fallback;

    // When a modulator *is* connected the readout does run, and the value is
    // `buffer[0]`: vital::cr::Output sets `buffer = &trigger_value` with
    // buffer_size 1, so for a control-rate output the buffer slot and the
    // trigger word are the same address. Reading trigger_value directly is fine
    // for that case but wrong for the inactive one above, which is why the gate
    // comes first. An audio-rate output would need a sample index instead of
    // lane 0; nothing here asks for one.
    const float mono = output->buffer[0][0];

#if !ERRA_FX_ONLY
    // Vital publishes the active voice count as a status output and its own
    // pictures check it before trusting the polyphonic half. With no voice
    // playing those per-voice sums are not being computed, and adding them would
    // report the base value twice.
    //
    //  FX build: this whole block is compiled out, and that is not an
    //  optimisation - it is the fix. See the note on the gate below.
    float voices = 0.0f;
    if (vital != nullptr)
        if (auto* engine = vital->getEngine())
            if (auto* status = engine->getStatusOutput ("num_voices"))
                voices = status->value()[0];
#endif

    // Nothing is playing, so the readout has to hand back the value the user
    // dialled rather than whatever the readout happens to hold.
    //
    // For a per-voice parameter those are the same number: the modulator is
    // summed into the polyphonic half, which is not being computed here, and
    // `mono` is already the base - an oscillator's transpose reads back as
    // itself. For a global one they are not, and that difference is the whole
    // bug: an effect's parameters live in the *mono* chain, so an LFO driving
    // one is summed into `mono` itself. When the last voice releases, the mono
    // chain stops recomputing that slot and the buffer keeps the LFO's final
    // value forever - measured on the shipped build, `distortion_drive` set to
    // 12 with lfo_1 attached and amount 0.6 read back 32.77 eight seconds after
    // note off, while `osc_1_transpose` under the same LFO returned to 7. The
    // dial then sat at 32.77 with the collar's base tick still at 12, which is
    // the "the modulation value and the knob value are fighting" report: two
    // readings of one control, disagreeing, with nothing left to resolve them.
    //
    // `fallback` is that dialled value (see the gate above), so returning it
    // here is the same answer the no-modulator case gives.
    //
    //  OpenSynth fork patch -- the gate is SYNTH-ONLY, because its premise is
    //  false in an effect.
    //
    //  The premise is "no voice ⇒ the mono chain stopped recomputing and the
    //  buffer is stale". An effect has no voices at all, and its whole audio
    //  chain is mono: `EffectsModulationHandler` lives in the global router and
    //  every effect parameter is summed by a `mono_total` that runs every block,
    //  notes or no notes. So in the FX build the mono readout is the *only*
    //  correct reading, and this gate threw it away on every single frame.
    //
    //  What that looked like (measured after the modulation layer itself was
    //  fixed): the LFO panel sweeps, the connection processor carries it, the
    //  effect audibly moves - and the knob beside it sits still, because the one
    //  function the dials call returned `fallback` (= the dialled value) before
    //  ever reading `mono`. "The LFO looks alive but the knob does not follow"
    //  is exactly this line, not the engine.
    //
    //  The staleness it guards against cannot happen here: there is no last
    //  voice to release, so there is no moment when the mono chain stops
    //  recomputing. Keeping the polyphonic half out is still right - per-voice
    //  sums are not computed without voices, and the owner-enabled check above
    //  plus the zero check below already drop them.
#if !ERRA_FX_ONLY
    if (voices <= 0.0f)
        return fallback;
#endif

    auto poly = polyModulationReadouts.find (name);
    float driven = mono;
    if (poly != polyModulationReadouts.end() && poly->second != nullptr
        && poly->second->owner != nullptr && poly->second->owner->enabled())
        driven += poly->second->buffer[0][0];

    //  Clamped here, not at every readout, because this is the one place that
    //  knows both the number and which parameter it belongs to.
    //
    //  Vital lets a modulation sum leave the parameter's range: the base value
    //  is clamped where it is set, but `mono_total` is a plain VariableAdd of
    //  base + every amount, and nothing downstream of it clips before the
    //  value reaches the caller. Measured on this build: `chorus_dry_wet` at
    //  base 1.0 with one source at +0.22 read back 1.22, and the FX page's mix
    //  bar printed "122%" beside a track whose fill and band had both already
    //  stopped at the right-hand end - one control, two answers.
    //
    //  The engine is safe without this. Every effect the modulation can reach
    //  clips its own mix on the way in (chorus_module.cpp:132, delay.cpp:78,
    //  phaser.cpp:85, reverb.cpp:110, compressor.cpp:132,
    //  frequency_shifter.cpp:143, distortion_module.cpp:80,
    //  equalizer_module.cpp:171), so 122% already *sounds* like 100%. What was
    //  wrong was only what the readouts said, and every readout that goes
    //  through juce::Slider was being clipped by its range anyway - the bar is
    //  the one that draws its own number and so the one that leaked.
    //
    //  Clamping the sum rather than the display keeps those two from drifting:
    //  the control server's `driven` field and every painter get the same
    //  number the engine will actually use.
    if (! vital::Parameters::isParameter (name))
        return driven;

    //  A reading of exactly zero beside a dial that is not on zero is a buffer
    //  nobody has written, not a value.
    //
    //  The readout these come from is the summing reader, which is registered
    //  with the module *unowned* (vital-src/src/synthesis/framework/
    //  synth_module.cpp:65, `addMonoProcessor(mono_total, false)`). A module's
    //  enable(false) therefore never clears its flag, and the gate above - whose
    //  only question is that flag - cannot tell "nothing is modulating this"
    //  from "nothing is running this". A switched-off effect goes on reporting
    //  the zero its buffer was allocated with.
    //
    //  Measured with this build, every pedal off, one note sounding:
    //    filter_fx_cutoff        8 (its minimum) where the dial says 60
    //    distortion_filter_cutoff 8               where the dial says 80
    //    filter_fx_formant_x/y   0                where the dial says 0.5
    //  and all four read correctly again on silence, because the voices gate
    //  below hands back the dialled value while nothing is playing.
    //
    //  Clamping is the wrong answer here: a modulation sum is allowed to leave
    //  the parameter's range and is meant to be clamped (see the note above).
    //  From the number alone the two cases are identical; beside the dial they
    //  are not. A sum that reaches zero has a dial being driven towards zero,
    //  and a stale buffer has a dial saying something else. So zero next to a
    //  non-zero dial means "never written", and the dial wins.
    //
    //  Audio-rate only: a control-rate reader runs on the idle router and is
    //  recomputed every frame whether or not its effect is on, which is why
    //  chorus_filter_cutoff and the reverb's readouts were never wrong.
    if (driven == 0.0f && ! output->isControlRate()
        && std::abs (fallback) > 1.0e-6f)
        return fallback;

    const vital::ValueDetails& details = vital::Parameters::getDetails (name);
    return juce::jlimit (details.min, details.max, driven);
}

// ================= real-time playhead data =================
float ErraSynthAudioProcessor::lfoPhase (int index)
{
    if (vital == nullptr)
        return -1.0f;
    auto* engine = vital->getEngine();
    if (engine == nullptr)
        return -1.0f;
    const auto* status = engine->getStatusOutput ("lfo_" + std::to_string (index) + "_phase");
    if (status == nullptr)
        return -1.0f;

    const float encoded = status->value()[0];
    if (status->isClearValue (encoded))
        return -1.0f;

    // encodePhaseAndVoice packs the playing voice into the integer part and the
    // cycle position times 0.9 into the fraction; undo exactly that. The floor
    // also strips the voice, so the same decode works with and without a note.
    const float fraction = encoded - std::floor (encoded);
    return juce::jlimit (0.0f, 1.0f, fraction / 0.9f);
}

int ErraSynthAudioProcessor::lfoPhaseNote (int index)
{
    if (vital == nullptr)
        return -1;
    auto* engine = vital->getEngine();
    if (engine == nullptr)
        return -1;
    const auto* status = engine->getStatusOutput ("lfo_" + std::to_string (index) + "_phase");
    if (status == nullptr)
        return -1;

    const float encoded = status->value()[0];
    if (status->isClearValue (encoded))
        return -1;

    //  The integer part lfoPhase floors away. It is (note count & 0xf) + 1, so
    //  it is a serial for "the voice behind this readout was just given a new
    //  note" - which is exactly the event that makes a retriggered LFO's phase
    //  fall without anything having been swept.
    return (int) std::floor (encoded);
}

float ErraSynthAudioProcessor::envPhase (int index)
{
    if (vital == nullptr)
        return -1.0f;
    auto* engine = vital->getEngine();
    if (engine == nullptr)
        return -1.0f;
    const auto* status = engine->getStatusOutput ("env_" + std::to_string (index) + "_phase");
    if (status == nullptr)
        return -1.0f;

    const float phase = status->value()[0];
    if (status->isClearValue (phase))
        return -1.0f;

    // The integer part is a vital::VoiceState, and the numbers are the ones in
    // framework/common.h's VoiceEvent enum - kInvalid 0, kVoiceIdle 1,
    // kVoiceOn 2, kVoiceHold 3, kVoiceDecay 4, kVoiceOff 5, kVoiceKill 6. So
    // 1 is the *delay* segment, where the engine already has the note and
    // ramps its own position through it (envelope.cpp:49-58), 2 attack, 3 hold,
    // 4 decay, 5 release, and 6 is the 50ms kill ramp. Reading the enum as
    // "1 attack, 2 hold, 3 decay, 4 release" is what puts every cursor one
    // segment ahead of the shape it is drawn on.
    //
    // The window is vital's own, exactly: attack through release and nothing
    // else (its EnvelopeEditor::getPosition drops the delay with
    // `phase < vital::kVoiceOn` and the kill with `phase >= vital::kVoiceKill`).
    // The delay is therefore the one stage that carries no cursor - the shape
    // has not begun to evolve there, and vital draws it the same way.
    if (phase < 2.0f || phase >= 6.0f)
        return -1.0f;
    return phase;
}

float ErraSynthAudioProcessor::randomValue (const std::string& source)
{
    if (vital == nullptr)
        return -1.0f;
    auto* engine = vital->getEngine();
    if (engine == nullptr)
        return -1.0f;
    const auto* status = engine->getStatusOutput (source);
    if (status == nullptr)
        return -1.0f;

    const float value = status->value()[0];
    if (status->isClearValue (value))
        return -1.0f;

    return value;
}

void ErraSynthAudioProcessor::showModulator (const std::string& name)
{
    if (vital != nullptr)
        vital->forceShowModulation (name, true);
}

float ErraSynthAudioProcessor::samplePhase()
{
    if (vital == nullptr)
        return -1.0f;
    auto* engine = vital->getEngine();
    if (engine == nullptr)
        return -1.0f;
    const auto* status = engine->getStatusOutput ("sample_phase");
    if (status == nullptr)
        return -1.0f;

    const float encoded = status->value()[0];
    if (status->isClearValue (encoded))
        return -1.0f;

    // Same packed word as the LFO phases, so the same undo: the integer part is
    // the playing voice and the fraction is the position times 0.9. The floor
    // strips the voice, and it also makes a note-free but still-running sample
    // decode unchanged - the sample source writes the word whether or not a key
    // is held, and a bouncing sample is mirrored, so the position travels back
    // down the same way vital's SampleViewer draws it.
    const float fraction = encoded - std::floor (encoded);
    const float phase = fraction * (1.0f / 0.9f);

    // Exactly zero is the idle word, not a playhead resting on the first
    // sample: the source holds sample_index_ at 0 with nothing playing, which
    // is indistinguishable from "at the start" in the fraction. Vital's viewer
    // draws nothing there for the same reason. A transient zero at a real
    // sample start costs one poll of the cursor, not a wrong reading.
    if (phase <= 0.0f)
        return -1.0f;
    return juce::jlimit (0.0f, 1.0f, phase);
}

bool ErraSynthAudioProcessor::voicesActive()
{
    if (vital == nullptr)
        return false;
    auto* engine = vital->getEngine();
    if (engine == nullptr)
        return false;
    const auto* status = engine->getStatusOutput ("num_voices");
    if (status == nullptr)
        return false;
    const float voices = status->value()[0];
    return ! status->isClearValue (voices) && voices > 0.5f;
}

// ---- the SAMPLE page's audition ------------------------------------------
//
//  Holding the picture down plays the selected zone. This function decides
//  *what* to play; SamplePreview.h decides how it is played and why it is not
//  a note. Three things are settled here, and each of them is a fact about the
//  engine rather than a preference:
//
//    - which zone: the selected one, because that is the waveform on screen
//    - which window: [play_start, play_end), the same integers the audio
//      thread plays, so the result of a trim drag is what gets heard
//    - selectedSamples() starts at the first native-rate frame, past
//      the resampler padding, with no upsample multiplier.
std::uint64_t ErraSynthAudioProcessor::startSamplePreview()
{
    if (vital == nullptr || ! vitalInitialised || ! audioPrepared() || isSuspended() || isNonRealtime())
        return 0;

    auto* sample = vital->getEngine()->getSample();
    if (sample == nullptr)
        return 0;

    const int zoneIndex = sample->selectedZone();
    if (sample->zoneSampleLength (zoneIndex) < 2)
    {
        // Interpolation needs a pair of samples. An empty zone also stops
        // the previous audition without borrowing its audio.
        samplePreview_.reset();
        return 0;
    }

    const auto& zone = sample->zone (zoneIndex);

    const int total = sample->originalLength();
    const int from  = juce::jlimit (0, total - 2, zone.play_start);
    const int to    = juce::jlimit (from + 2, total, zone.play_end);

    // The player copies both channels on this thread. A null right channel
    // preserves mono playback. The callback never borrows a bank.
    const float* begin = sample->selectedSamples (false) + from;
    const float* right = sample->selectedSamples (true);
    if (right != nullptr) right += from;
    const int count = to - from;

    //  A last look at what is about to be played, on the thread that owns it.
    //  This is the check that found the bug above: a wrong offset into the
    //  engine's PCM does not sound like a wrong offset, it sounds like a click
    //  or like silence, and the preview's own peak-to-zero test passes either
    //  way. Reading 0.7 here and 3.4e38 there is the difference between "the
    //  clip is quiet" and "the clip is not the clip".
    float worst = 0.0f;
    if (osui::moddrag::traceEnabled())
        for (int i = 0; i < count; ++i)
            worst = juce::jmax (worst, std::abs (begin[i]), right ? std::abs (right[i]) : 0.0f);

    samplePreview_.setSource (begin, count, (double) sample->sampleRate(), right);

    //  The window, as fractions of the picture, for the played-region highlight.
    //  Recorded before start() so a tick that lands between the two cannot see
    //  a stale pair on a live audition.
    previewFrom_ = total > 0 ? (float) from / (float) total : 0.0f;
    previewTo_   = total > 0 ? (float) to   / (float) total : 1.0f;

    samplePreview_.start();

    if (osui::moddrag::traceEnabled())
        osui::moddrag::trace ("samplepreview src zone " + juce::String (zoneIndex)
                        + " from " + juce::String (from)
                        + " to " + juce::String (to)
                        + " rate " + juce::String (sample->sampleRate())
                        + " peak " + juce::String (worst, 5));
    return samplePreview_.sourceId();
}

//  The REC page's half of the same gesture: a take has no engine behind it, so
//  the PCM comes from the copy the picture owns and the shape comes from the
//  edit that picture is drawing. Nothing here reads the recorder: by the time
//  the take is on screen it has been handed over (RecordingPage::finishTake).
std::uint64_t ErraSynthAudioProcessor::startTakePreview (const juce::AudioBuffer<float>& take,
                                                        double sampleRate,
                                                        const osui::sampleedit::Edit& shape)
{
    if (! audioPrepared() || isSuspended() || isNonRealtime())
        return 0;
    const int length = take.getNumSamples();
    if (length < 2 || take.getNumChannels() < 1 || ! std::isfinite (sampleRate) || sampleRate <= 0.0)
    {
        samplePreview_.reset();
        return 0;
    }

    // Use exactly the trimmed stereo edit that SAVE AS and drag-out use,
    // including their common gain reduction when either channel exceeds 1.
    int first = 0;
    auto edited = osui::sampleedit::bake (take, shape, first);
    previewFrom_ = (float) first / (float) length;
    previewTo_ = (float) (first + edited.getNumSamples()) / (float) length;
    samplePreview_.setPreparedSource (std::move (edited), sampleRate);

    samplePreview_.start();

    if (osui::moddrag::traceEnabled())
    {
        const float worst = take.getMagnitude (0, length);

        osui::moddrag::trace ("samplepreview src take samples " + juce::String (length)
                        + " rate " + juce::String (sampleRate)
                        + " in " + juce::String (shape.in, 4)
                        + " out " + juce::String (shape.out, 4)
                        + " gain " + juce::String (shape.levelGain(), 4)
                        + " peak " + juce::String (worst, 5));
    }
    return samplePreview_.sourceId();
}

std::uint64_t ErraSynthAudioProcessor::startWavePreview (const juce::AudioBuffer<float>& clip, int rate)
{
    return startSlicePreview (clip, rate, false);
}

std::uint64_t ErraSynthAudioProcessor::startSlicePreview (const juce::AudioBuffer<float>& clip, int rate, bool repeat)
{
    if (! audioPrepared() || isSuspended() || isNonRealtime() || clip.getNumChannels() < 1
        || clip.getNumSamples() < 2 || rate <= 0)
        return 0;
    previewFrom_ = 0.0f;
    previewTo_ = 1.0f;
    samplePreview_.setSource (clip.getReadPointer (0), clip.getNumSamples(), rate,
                              clip.getNumChannels() > 1 ? clip.getReadPointer (1) : nullptr, repeat);
    samplePreview_.start();
    return samplePreview_.sourceId();
}

void ErraSynthAudioProcessor::stopSamplePreview()
{
    samplePreview_.stop();
}

float ErraSynthAudioProcessor::samplePreviewPhase() const
{
    if (! samplePreview_.isActive())
        return -1.0f;

    const float p = juce::jlimit (0.0f, 1.0f, samplePreview_.progress());
    return previewFrom_ + p * (previewTo_ - previewFrom_);
}

void ErraSynthAudioProcessor::previewTranscribeSegment (const float* pcm, int length, double sourceRate)
{
    //  setSource() overwrites whatever the SAMPLE page last pushed, including
    //  its length, so a press here after a press there cannot leave the two
    //  spliced together. It also clears the "active" flag before the copy, so
    //  the audio thread stops reading the old buffer before it is replaced.
    if (pcm == nullptr || length < 2 || sourceRate <= 0.0)
    {
        samplePreview_.reset();
        return;
    }

    samplePreview_.setSource (pcm, length, sourceRate);

    //  The segment is the whole buffer here, so its progress is 0..1 of the
    //  buffer. samplePreviewPhase() reports position in the source's own
    //  coordinates, which for the SAMPLE page means "where in the sample" - the
    //  two spans kept from that page would put the playhead in the wrong place.
    //  Reset, so a press here always starts the reported phase at 0.
    previewFrom_ = 0.0f;
    previewTo_   = 1.0f;

    samplePreview_.start();
}

// ================= external control =================
void ErraSynthAudioProcessor::ensureControlServer()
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

int ErraSynthAudioProcessor::getControlPort() const
{
    return controlServer != nullptr ? controlServer->getPort() : 0;
}

// A control was written by the external interface. The host has to be told, but
// setValueNotifyingHost is a message-thread operation, so park the change and let
// handleAsyncUpdate() flush it.
void ErraSynthAudioProcessor::queueHostNotification (const std::string& name, float value, unsigned epoch)
{
   #if ERRA_FX_ONLY
    // Finish the host edit before acknowledging a Bridge bypass change.
    // Do not flush other parameters or call the host while holding the lock.
    if (name == "bypass" && juce::MessageManager::existsAndIsCurrentThread())
    {
        {
            const juce::SpinLock::ScopedLockType lock (hostNotifyLock);
            pendingHostNotifications.erase (name);
        }
        if (auto* bridge = findBridge (name))
            bridge->setValueNotifyHost (bridge->convertToPluginValue (value));
        return;
    }
   #endif
    {
        const juce::SpinLock::ScopedLockType lock (hostNotifyLock);
        // A delayed producer must not replace a newer entry for this parameter.
        if (auto* p = dynamic_cast<QueuedParameter*> (findBridge (name)); p && p->revision != epoch)
            return;
        pendingHostNotifications[name] = { value, epoch };
    }
    triggerAsyncUpdate();
}

void ErraSynthAudioProcessor::handleAsyncUpdate()
{
    finishBankTrial();
    const juce::ScopedValueSetter<bool> dispatch (dispatchingHostChanges_, true);
    decltype (pendingHostNotifications) pending;
    {
        const juce::SpinLock::ScopedLockType lock (hostNotifyLock);
        pending.swap (pendingHostNotifications);
    }

    for (auto& change : pending)
        if (auto* bridge = findBridge (change.first))
        {
            const auto value = bridge->convertToPluginValue (change.second.value);
           #if ! ERRA_FX_ONLY
            if (auto* lane = vital->wheelFor (change.first))
            {
                // The previous listener can start another gesture after swap.
                if (lane->notifyEpoch == change.second.epoch)
                    bridge->sendValueChangedMessageToListeners (value);
                continue;
            }
           #endif
            // Already applied. A host write during a listener callback must still land.
            if (auto* p = dynamic_cast<QueuedParameter*> (bridge); p && p->revision == change.second.epoch)
                p->sendValueChangedMessageToListeners (value);
        }
}

// The host wrote a parameter (automation or a preset it restored). Route it into
// the engine the same way Vital does, so mod wheel / pitch wheel keep working.
void ErraSynthAudioProcessor::parameterChanged (std::string name, vital::mono_float value)
{
    if (vital == nullptr || inPresetLoad)
        return;
   #if ! ERRA_FX_ONLY
    if (name == "oversampling")
    {
        // Store the request only. No callback allocation or engine work here.
        vital->valueChanged (name, value);
        return;
    }
   #endif
    vital->valueChangedExternal (name, value);
   #if ! ERRA_FX_ONLY
    if (auto* wheel = vital->wheelFor (name)) ++wheel->inputEpoch;
    vital->wheelWrite (name, value);
   #endif
    recordModuleWrite (userChain.get(), name);

    //  The host wrote the switch - automation, a project being restored, or a
    //  preset the DAW applied. valueChangedExternal only moves the control;
    //  the MIDI layer keeps its own copy, which is the one that decides whether
    //  a master channel's bend and pedal reach the zone.
    //
    //  Deliberately not inside valueChangedExternal: that is in the engine fork,
    //  and this belongs to us.
    if (name == "mpe_enabled" || name == "mpe_bend_range")
        syncMpeFromControls();
}

#if ! ERRA_FX_ONLY
void ErraSynthAudioProcessor::publishRate()
{
    // Vital stores the requested factor. The instrument rack sees the
    // reduced factor at high base rates, including when no WASM is loaded.
    auto* engine = vital->getEngine();
    const int nominal = engine->getOversamplingAmount();
    if (auto* rack = vital::findUserModuleRack (engine))
        rateFactor_.store (rack->getOversampleAmount());
    rateIndex_.store (nominal > 0 ? std::ilogb ((double) nominal) : -1);
}

const char* ErraSynthAudioProcessor::rateWaitReason() const noexcept
{
    if (! audioPrepared()) return "not prepared";
    if (isNonRealtime()) return "offline processing";
    if (internalRunning() || projectPreviewActive()) return "internal playback";
    switch (rateUse_.load (std::memory_order_relaxed))
    {
        case RateUse::play:   return "host playing";
        case RateUse::record: return "host recording";
        case RateUse::bypass: return "bypassed";
        case RateUse::demo:   return "DEMO";
        case RateUse::voices: return "notes active";
        case RateUse::tail:   return "tail or module output";
        case RateUse::idle:   return "awaiting audio restart";
    }
    return "awaiting audio restart";
}
#endif

void ErraSynthAudioProcessor::ensureVitalReady (double sampleRate)
{
    if (vital == nullptr || vitalInitialised)
        return;

    if (sampleRate <= 0.0)
        sampleRate = getSampleRate();
    if (sampleRate <= 0.0)
        sampleRate = 44100.0;              // editor opened before the host started playback

    vital->getEngine()->setSampleRate ((int) sampleRate);
    // ValueBridge writes directly into the controls, even before a host starts
    // playback. initEngine resets them to defaults while creating the tables.
    // Preserve the early edits here, without doing setup in parameterChanged.
    std::vector<std::pair<vital::Value*, float>> earlyValues;
    for (const auto& entry : vital->getControls())
    {
        auto* control = entry.second;
        if (control && vital::Parameters::isParameter (entry.first)
            && control->value() != vital::Parameters::getDetails (entry.first).default_value)
            earlyValues.emplace_back (control, control->value());
    }
    vital->initEngine();
    for (const auto& entry : earlyValues)
        entry.first->set (entry.second);
    if (! earlyValues.empty())
        vital->getEngine()->checkOversampling();
    vital->getEngine()->setBpm (120.0f);
    vitalInitialised = true;
    lastRate = sampleRate;
}

#if ERRA_FX_ONLY
void ErraSynthAudioProcessor::publishFxClock (bool active) noexcept
{
    static_assert (std::atomic<std::uint32_t>::is_always_lock_free);
    if (! trackFxClock_) return;
    auto epoch = fxClockEpoch_.load (std::memory_order_relaxed);
    if (bool (epoch & 1u) != active)
        fxClockEpoch_.compare_exchange_strong (epoch, epoch + 1u, std::memory_order_release,
                                               std::memory_order_relaxed);
}

void ErraSynthAudioProcessor::reset()
{
    publishFxClock (false);
    // A reset starts a new stream. Never play the previous dry tail on bypass.
    fxBypassPos_ = 0;
    for (auto& tail : fxBypassTail_)
        tail[0] = tail[1] = 0.0f;
    if (vital != nullptr && vitalInitialised)
        vital->getEngine()->resetAudioHistory();
    juce::AudioProcessor::reset();
}

void ErraSynthAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    publishFxClock (false);
    juce::AudioProcessor::processBlockBypassed (buffer, midi);
}
#endif

void ErraSynthAudioProcessor::releaseResources()
{
    const juce::ScopedLock boundary (getCallbackLock());
    samplePreview_.interruptPlayback();
    projectRequest_.store (false);
    projectHostBusy_.store (false);
    releaseProjectKeys();
    audioPrepared_.store (false);
   #if ERRA_FX_ONLY
    publishFxClock (false);
   #endif
    recorder_.stop();
   #if ! ERRA_FX_ONLY
    // REAPER toggles VST2 mains when starting its transport. Do not
    // dismantle the same rack and voices during a brief off/on pair.
    vital->zoneInput.clear();
    if (demoPlayer_->parkVst2 (*this)) return;
   #endif
    stopDemoPreview();
    retireLiveDemo();
   #if ! ERRA_FX_ONLY
    detachUserModuleChain();
   #else
    if (userChain != nullptr) userChain->reset();
   #endif
}

void ErraSynthAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
   #if ! ERRA_FX_ONLY
    // A repeated prepare can occur inside the same stream. Only a new
    // stream (initial prepare or a real release) may adopt a pending rate.
    const bool newStream = ! audioPrepared();
   #endif
    {
        const juce::ScopedLock boundary (getCallbackLock());
        audioPrepared_.store (false);
       #if ! ERRA_FX_ONLY
        vital->zoneInput.clear();
       #endif
       #if ERRA_FX_ONLY
        publishFxClock (false);
       #endif
       #if ! ERRA_FX_ONLY
        if (demoPlayer_->resumeVst2 (*this, sampleRate, samplesPerBlock))
        {
            audioPrepared_.store (true);
            return;
        }
       #endif
        stopDemoPreview();
        retireLiveDemo();
    }
   #if ! ERRA_FX_ONLY
    instrumentMidi_.prepare();
    bypassQuietFrames_ = 0;
   #endif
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

   #if ! ERRA_FX_ONLY
    // Do not infer transport from BPM availability. A release detaches the
    // old rack; reattaching below is the rack's normal preparation boundary.
    const auto use = rateUse_.load (std::memory_order_relaxed);
    auto* rateEngine = vital->getEngine();
    if (newStream && sampleRate > 0 && ! internalRunning()
        && use != RateUse::play && use != RateUse::record && use != RateUse::demo && use != RateUse::bypass
        && rateEngine->getNumActiveVoices() == 0 && rateEngine->getNumPressedNotes() == 0)
    {
        rateEngine->checkOversampling();
        rateUse_.store (RateUse::idle, std::memory_order_relaxed);
    }
    publishRate();
   #else
    // Rate changes can alter the effective factor. Also honour a pending
    // host edit here, outside processBlock, before the next stream starts.
    vital->getEngine()->checkOversampling();
   #endif

    //  Back to zero with the engine's own buffers. setSampleRate above rebuilds
    //  every effects ring (delay.cpp:46-49 makes a fresh StereoMemory, whose
    //  offset starts at 0), so the counter has to start there too or the delay
    //  picture would keep a phase the engine has thrown away.
    audioSampleClock_.store (0, std::memory_order_relaxed);
    hostTempoBlock_.store (0, std::memory_order_relaxed);
    ++audioClockResets_; // distinguish a new clock even if it has passed the old sample count

    //  The engine's MIDI layer keeps its own copy of the MPE flags, and both
    //  paths that set them - a host restoring a project, and a brand new
    //  instance - write parameter values without ever reaching
    //  parameterChanged. This is the one point every one of them passes
    //  through. Miss it and a reopened project comes back with MPE off, which
    //  sounds exactly like "the bend range is wrong": the member channel falls
    //  back to the 2-semitone zoned path.
    syncMpeFromControls();

    // Idempotent, and not the first branch's job alone: a host calls
    // prepareToPlay() again after releaseResources(), and the chain has to be
    // re-attached then too.  setChain() re-prepares only on an actual change.
#if ERRA_FX_ONLY
    //  The effect build's rack is a submodule of its engine rather than a routed
    //  processor (effects_engine/sound_engine.cpp), so nothing propagates the
    //  block rate to it - and getSampleRate() is what setChain() prepares every
    //  module at.  Oversample is 1 because this chain runs after the engine's
    //  oversampling has been decimated away; the oversampled rate here would run
    //  every LFO and delay inside a module at the wrong speed.
    //
    //  Cached here rather than looked up per block: findUserModuleRack() takes a
    //  mutex, which has no business on the audio thread.
    slotsRack_ = vital::findUserModuleRack (vital->getEngine());
    if (slotsRack_ != nullptr)
    {
        slotsRack_->setSampleRate (juce::roundToInt (sampleRate));
        slotsRack_->setOversampleAmount (1);
    }
#endif

    //  Both products: the synth's rack lives inside its engine, the effect
    //  build's is the submodule created just above.  This used to be
    //  synth-only because the effects engine had no rack at all - which is
    //  exactly why the FX product's MODULES page had 64 parameters that no
    //  control answered to.
    attachUserModuleChain();

#if ERRA_FX_ONLY
    //  The chain's measured latency is 2 samples (§2.7 of the plan).  Report the
    //  integer part so a host can compensate; the rest is the decimator's IIR
    //  dispersion, which PDC cannot express anyway.
    setLatencySamples (2);
    fxBypassPos_ = 0;
    for (auto& tail : fxBypassTail_)
        tail[0] = tail[1] = 0.0f;

    // The host buffer is always split into engine-sized chunks.
    fxInput_.resize ((size_t) vital::kMaxBufferSize);

    //  The wasm module chain.  Created here because nothing else in this build
    //  does it: in the synth the rack lives inside the engine and its setChain()
    //  is what brings the chain up, while the effects SoundEngine has no rack to
    //  hand it to.  So the processor owns it and drives it directly, after the
    //  effect chain - see processBlockFx.
    //
    //  prepare() takes the base rate.  The engine's oversampling happens inside
    //  processAudioWithInput, so samples are back at the host's rate by the time
    //  this chain sees them; passing the oversampled rate here would run every
    //  LFO and delay in a module at the wrong speed.
    {
        const int modBlock = juce::jmax (samplesPerBlock, (int) vital::kMaxBufferSize);

        if (userChain == nullptr)
            userChain = std::make_unique<errasynth::WasmModuleChain>();

        userChain->prepare (sampleRate, modBlock, 1);
        userChain->reset();

        //  Two buffers, not one: process(in, out, n) is allowed to memcpy
        //  out <- in, and the empty-chain path does exactly that.
        fxModuleIn_.setSize (2, modBlock, false, false, true);
        fxModuleOut_.setSize (2, modBlock, false, false, true);
    }
#endif

    // The REC page's buffer, sized here because this is the message thread and
    // the size depends on the rate. Two channels at most: the page records what
    // leaves the synth, and a take wider than stereo has no consumer - the
    // sample oscillator is mono or stereo and the baker writes what it is given.
    recorder_.prepare (sampleRate, juce::jmin (2, getTotalNumOutputChannels()));

    //  The `listen` stream's ring, sized here for the same reason: this is the
    //  message thread and the size depends on the rate. The tap copies nothing
    //  until a connection asks for the stream.
    audioTap_.prepare (sampleRate, juce::jmin (2, getTotalNumOutputChannels()));

    audioPrepared_.store (sampleRate > 0);
    ensureControlServer();
}

// ================= user modules (wasm DSP) =================
//  The rack lives in the engine (sound_engine.cpp, position B2) and knows only
//  vital::UserModuleChain.  The runtime that implements it is ErraSynth's, so
//  the wiring happens here: build the chain once the engine exists, hand it
//  over, and take it back before either object dies.
//
//  Message thread.  setChain() stores the pointer and prepares the chain at the
//  rate the engine is already running at (see UserModuleRack), so there is
//  nothing to size here.
//
//  The rack is looked up BY ENGINE POINTER, not through a SoundEngine member.
//  This tree contains two classes called vital::SoundEngine with different
//  member layouts -- one in effects_engine/, one in synth_engine/ -- and both
//  which header a file sees and which implementation links are accidents of
//  include order and archive member order respectively.  Calling a member on it
//  from here would compile against one layout and run against the other.  The
//  pointer is only ever an identity key, so no layout is involved.  See the note
//  in modules/user_module_rack.h.
void ErraSynthAudioProcessor::attachUserModuleChain()
{
    if (vital == nullptr)
        return;

    vital::UserModuleRack* rack = vital::findUserModuleRack (vital->getEngine());
    if (rack == nullptr)
        return;

    if (userChain == nullptr)
        userChain = std::make_unique<errasynth::WasmModuleChain>();

    //  ERRA_NO_USER_RACK=1: leave the rack a wire for this run.  The rack sits
    //  on the whole output, so a project that carries user modules makes every
    //  render a measurement of those modules rather than of the synth.  This
    //  switches that off without touching the saved project or the module files,
    //  which is what makes it usable as a control in an A/B run.
    //
    //  ERRA_SYNTH_MATCH_CLEAN=1 is the same thing under the name the MATCH
    //  scripts use, and it is the one that has to exist.  Bypassing the rack at
    //  render time (RackBypass below) is not enough, and that was measured
    //  rather than assumed: with seven real modules beside the exe and the
    //  bypass confirmed to hit on the audio thread, swell16 still read 5.9600
    //  while the same exe with no modules read 5.1540.  Deleting the modules
    //  from the directory, or replacing them with seven files of random bytes
    //  that fail to parse, brings 5.1540 back.  So the 0.81 dB is not the rack
    //  processing the audio - it is the engine having had a module instantiated
    //  inside it, which a per-render flag cannot undo.  The only state that is
    //  provably clean is a chain that was never attached, which is this branch.
    //  See docs 18.13.8.
    const bool cleanEngine = std::getenv ("ERRA_NO_USER_RACK") != nullptr
                          || std::getenv ("ERRA_SYNTH_MATCH_CLEAN") != nullptr;

    if (cleanEngine)
    {
        rack->setChain (nullptr);
        return;
    }

    rack->setChain (userChain.get());
}

void ErraSynthAudioProcessor::detachUserModuleChain()
{
    // Reachable with vital == nullptr: releaseResources() can run before the
    // first prepareToPlay().
    if (vital == nullptr)
        return;

    if (vital::UserModuleRack* rack = vital::findUserModuleRack (vital->getEngine()))
        rack->setChain (nullptr);
}

// ================= preset import =================
bool ErraSynthAudioProcessor::failImport (const juce::String& why)
{
    lastImportOk = false;
    setImportMessage (why, true, ImportKind::failed);
    return false;
}

void ErraSynthAudioProcessor::replaceDemo (errasynth::demo::Data demo)
{
   #if ! ERRA_FX_ONLY
    publishRate();
   #endif
    // Successful project, preset or history replacement supersedes older edits.
    for (const auto& entry : bridgeLookup)
        if (auto* p = dynamic_cast<QueuedParameter*> (entry.second))
            ++p->revision;

   #if ! ERRA_FX_ONLY
    {
        const juce::ScopedLock lock (getCallbackLock());
        // Invalidate older gestures. Undo / redo also arrive here, without
        // the whole-project pitch reset.
        if (vital->mousePitch.exchange (-1.f) >= 0.f)
        {
            vital->pitchWheelGuiChanged (0.f);
            vital->bend.external (0.f);
        }
        else ++vital->bend.revision;
        ++vital->bend.notifyEpoch;
        ++vital->modulation.notifyEpoch;
        if (vital->getControls().at ("pitch_wheel")->value() != 0.f)
            ++vital->bend.parameterWrites;
        // Refresh the control and retire stale mouse writes. A recalled
        // value is not an external input taking over the running PROJECT.
        ++vital->modulation.parameterWrites;
        vital->modulation.display.store (vital->getControls().at ("mod_wheel")->value());
    }
   #endif
    stopDemoPreview();
    auto current = presetDemo();
    if (current && demo && current->smf == demo->smf) return;
    std::atomic_store (&demo_, std::move (demo));
}

bool ErraSynthAudioProcessor::projectPreviewActive() const noexcept
{
    return projectRequest_.load (std::memory_order_acquire)
           || (! hostClockAvailable() && internalRunning());
}

bool ErraSynthAudioProcessor::startProjectPreview()
{
   #if ERRA_FX_ONLY
    return false;
   #else
    if (! vital || notePattern_.count == 0 || projectHostBusy()) return false;
    if (demoPreviewActive()) stopDemoPreview();
    using Access = vital::LiveDemoAccess;
    const auto available = [this] {
        return audioPrepared() && ! isSuspended() && ! isNonRealtime() && ! projectHostBusy()
               && ! demoPreviewActive() && ! demoPlayer_->rateChangeBusy();
    };
    Access::Sizes sizes;
    {
        const juce::ScopedLock lock (getCallbackLock());
        if (projectRequest_.load()) return true;
        // Stop followed by Play without an audio callback in between.
        demoPlayer_->retireStopped (*this);
        releaseProjectKeys();
        if (! available()) return false;
        sizes = Access::sizes (*vital->getEngine());
    }
    // Prepare silent FX storage outside the callback lock.
    auto lease = std::make_unique<ProjectLease> (sizes);
    {
        const juce::ScopedLock lock (getCallbackLock());
        auto& engine = *vital->getEngine();
        if (! available() || sizes != Access::sizes (engine) || ! lease->access.claim (engine))
            return false;
        projectLease_.swap (lease);
        noteSequencer_.beginProjectPreview();
        if (hostClockAvailable())
        {
            // A DAW's stopped PPQ is unrelated to the start of this phrase.
            patternPpq_ = 0.;
            locatePpq_.store (-1.);
        }
        rollWheelStart_.store (vital->modulation.revision.load());
        projectRequest_.store (true, std::memory_order_release);
    }
    return true;
   #endif
}

void ErraSynthAudioProcessor::stopProjectPreview() noexcept
{
    dismissProjectPreview();
    if (! hostClockAvailable()) internalRunning_.store (false, std::memory_order_release);
}

void ErraSynthAudioProcessor::releaseProjectKeys() noexcept
{
   #if ! ERRA_FX_ONLY
    // Callback lock held. Retire only preview voices and their wet tail before
    // the first host event. Do not send a channel panic or change the pedal.
    if (! projectLease_ || ! projectLease_->access.owned || ! vital) return;
    auto& lease = *projectLease_;
    // Stop is not Pause. Rewind just the local audition. A deliberate ruler
    // locate still wins on the next audio block, even after Stop then Play.
    patternPpq_ = 0.;
    noteSequencer_.retireRoll ([&] (int pitch)
    {
        if (juce::isPositiveAndBelow (pitch, 128)) lease.held[0][(size_t) pitch] = true;
    });
    if (lease.access.retire (*vital->getEngine(), lease.held))
        if (auto* chain = getUserModuleChain()) chain->reset();
    rollWheelManual_.store (false, std::memory_order_relaxed);
   #endif
}

ErraSynthAudioProcessor::DemoStart ErraSynthAudioProcessor::tryStartDemoPreview (
    errasynth::demo::Data demo, std::optional<unsigned>& ticket, juce::String& error)
{
    if (demo && ! ticket && projectPreviewActive()) stopProjectPreview();
    return demoPlayer_->start (*this, std::move (demo), ticket, error);
}

ErraSynthAudioProcessor::DemoStart ErraSynthAudioProcessor::tryStartLiveDemoPreview (
    errasynth::demo::Data demo, std::optional<unsigned>& ticket, juce::String& error)
{
    if (demo && ! ticket && demo == presetDemo() && projectPreviewActive())
        stopProjectPreview();
    return demoPlayer_->start (*this, std::move (demo), ticket, error, true);
}

void ErraSynthAudioProcessor::retireLiveDemo()
{
   #if ! ERRA_FX_ONLY
    // suspendProcessing does not retain the lock after it returns. A
    // simultaneous editor Stop must not retire the same lease twice.
    const juce::ScopedLock boundary (getCallbackLock());
    projectRequest_.store (false);
    releaseProjectKeys();
    demoPlayer_->retireForEngineChange (*this);
   #endif
}

// Non-UI callers retain the original, synchronous one-shot contract.
bool ErraSynthAudioProcessor::startDemoPreview (juce::String& error)
{
    std::optional<unsigned> ticket;
    const auto result = tryStartDemoPreview (presetDemo(), ticket, error);
    if (result == DemoStart::retry)
    {
        stopDemoPreview();
        error = "Instrument busy. Try again.";
    }
    return result == DemoStart::started;
}

void ErraSynthAudioProcessor::stopDemoPreview (bool manual)
{
    demoPlayer_->stop (manual);
   #if ! ERRA_FX_ONLY
    demoPlayer_->retireStopped (*this);
   #endif
}
bool ErraSynthAudioProcessor::demoPreviewActive() const { return demoPlayer_->active(); }
juce::String ErraSynthAudioProcessor::demoPreviewStatus() const { return demoPlayer_->status(); }

double ErraSynthAudioProcessor::demoPreviewPpq() const
{
    auto demo = presetDemo();
    auto seconds = demoPlayer_->seconds();
    if (! demo || seconds < 0.) return -1.;
    return juce::jmin (demo->pattern.patternLengthPpq(), demo->ppq (seconds));
}

bool ErraSynthAudioProcessor::succeedImport (const juce::String& what, errasynth::demo::Data demo,
                                             VitalEngine::Tags tags)
{
    vital->replaceTags (std::move (tags));
    replaceDemo (std::move (demo));
    lastImportOk = true;
    //  Not spoken. An import that worked has nothing the bar needs to add: the
    //  report button right beside it carries the count, and the report panel has
    //  the detail. The sentence it used to put there - "Serum 2   (15 mapping
    //  note(s))" - was that same fact a second time, 12px away, and the source
    //  word ("Serum 1" / "Serum 2" / ".vital") was nothing the preset field does
    //  not already show. `what` is still recorded: the control port reports it,
    //  and so does the forked editor's own status label.
    setImportMessage (what, false, ImportKind::loaded);
    return true;
}

void ErraSynthAudioProcessor::setImportMessage (const juce::String& text, bool spoken,
                                                ImportKind kind)
{
    lastImportMessage = text;
    lastImportMessageQuiet = ! spoken;
    lastImportKind = kind;
    ++lastImportSeq;
}

// Serum keeps wavetables and noise samples in an external library ("Tables" and
// "Noises" under the "Serum Presets" folder) - a preset stores a path, never the
// audio. Find that folder on demand, preferring the SETTINGS override, then an
// explicit env hook, then the usual install locations. Returning a missing
// folder is fine: every reference is then reported as unresolved and the preset
// still loads, just without that layer.
//
// The result is remembered but re-derived every call against what the settings
// now say, so editing the SETTINGS path takes effect without a restart - the
// comparison is a couple of string compares, cheaper than a directory scan.
const juce::File& ErraSynthAudioProcessor::serumPresetsDir()
{
    juce::StringArray candidates;
    const juce::String& setting = osui::UiSettings::get().serumDir();
    if (setting.isNotEmpty())
        candidates.add (setting);
    const auto envDir = juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_SERUM_DIR", {});
    if (envDir.isNotEmpty()) candidates.add (envDir);
    candidates.add(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                       .getChildFile("Xfer").getChildFile("Serum Presets").getFullPathName());

    static juce::File dir;
    static juce::String resolved;
    for (const auto& c : candidates)
    {
        const juce::File f(c);
        if (f.getChildFile("Tables").isDirectory() || f.getChildFile("Noises").isDirectory())
        {
            if (resolved != c)
            {
                dir = f;
                resolved = c;
            }
            return dir;
        }
    }
    dir = juce::File();
    resolved = juce::String();
    return dir;
}

// Serum 2 has its own library of the same shape ("Tables", with the newer tables
// in a "S2 Tables" folder inside it). Its presets reference tables the same way.
const juce::File& ErraSynthAudioProcessor::serum2PresetsDir()
{
    juce::StringArray candidates;
    const juce::String& setting = osui::UiSettings::get().serum2Dir();
    if (setting.isNotEmpty())
        candidates.add (setting);
    const auto envDir = juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_SERUM2_DIR", {});
    if (envDir.isNotEmpty()) candidates.add (envDir);
    candidates.add(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                       .getChildFile("Xfer").getChildFile("Serum 2 Presets").getFullPathName());

    static juce::File dir;
    static juce::String resolved;
    for (const auto& c : candidates)
    {
        const juce::File f(c);
        if (f.getChildFile("Tables").isDirectory())
        {
            if (resolved != c)
            {
                dir = f;
                resolved = c;
            }
            return dir;
        }
    }
    dir = juce::File();
    resolved = juce::String();
    return dir;
}

// Vital's library ("Wavetables" under its factory folder, packs beside it) is
// the one the synth speaks natively - a .vitaltable file is already the JSON
// the engine eats. No folder shape to verify, so the override wins outright
// and the default is just where Vital puts it.
const juce::File& ErraSynthAudioProcessor::vitalPresetsDir()
{
    static juce::File dir;
    static juce::String resolved;

    juce::String want = osui::UiSettings::get().vitalDir();
    if (want.isEmpty())
        want = juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_VITAL_DIR", {});
    if (want.isEmpty())
        want = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                   .getChildFile("Vital").getFullPathName();

    if (resolved != want)
    {
        dir = juce::File(want);
        resolved = want;
    }
    return dir;
}

// The synth's own content tree under Documents, laid out the way the Serum /
// Vital libraries are: Presets, Wavetables, Samples, Skins, Modules, Mascots.
// (Agent\skills is added by erraSynthAgentSkillsDir, which owns that shape.)
// Created on first use and re-derived if Documents ever moves. Machine state
// (settings, instance cards, traces) stays in AppData; this tree is the user's
// content - the thing a backup copies and a release later ships factory
// material into.
//
// The location is a preference, resolved the same way the three library roots
// are: what was typed in SETTINGS, then the env hook, then the usual Documents
// folder. That chain exists because userDocumentsDirectory is not one folder
// across machines - a sandboxed macOS host resolves it inside the host's own
// container, so the tree the user can see in Finder and the tree this scans
// would otherwise be different directories with the same name.
const juce::File& ErraSynthAudioProcessor::erraSynthContentDir()
{
    static juce::File dir;
    static juce::String resolved;

    const juce::String fallback =
        juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
            .getChildFile ("ErraSynth").getFullPathName();

    juce::String want = osui::UiSettings::get().contentDir();
    if (want.isEmpty())
        want = juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_CONTENT_DIR", {});
    if (want.isEmpty())
        want = fallback;

    // Build one level, and only when the parent already exists. createDirectory()
    // walks the whole chain, so a mistyped path in SETTINGS would otherwise leave a
    // tree somewhere nobody asked for - and since every sub-folder here is created
    // by whoever writes into it (MascotPack, the agent skills, a save), refusing
    // the root is the only place that refusal can be made once.
    //
    // A path that fails the test is not used at all: the default is, because a
    // plugin with a broken content root is a plugin whose wavetable browser is
    // empty, and "your typo is not in force" is a better answer than that. SETTINGS
    // reports which of the two is in use.
    juce::File candidate (want);
    if (! candidate.isDirectory() && ! candidate.getParentDirectory().isDirectory())
        candidate = juce::File (fallback);

    if (resolved != candidate.getFullPathName() || ! dir.isDirectory())
    {
        dir = candidate;
        resolved = candidate.getFullPathName();
        // this JUCE has no createDirectoryIfMissing, so guard explicitly -
        // createDirectory() on an existing folder is the one thing to avoid
        if (! dir.isDirectory() && dir.getParentDirectory().isDirectory())
            dir.createDirectory();
        // A sandboxed host can refuse even a folder whose parent exists, and
        // letting the sub-folders' createDirectory() run would rebuild the chain
        // this guard just declined to build.
        if (dir.isDirectory())
        {
            for (const char* sub : { "Presets", "Wavetables", "Samples", "Skins", "Modules", "Mascots" })
            {
                const juce::File f = dir.getChildFile (sub);
                if (! f.isDirectory())
                    f.createDirectory();
            }
        }
    }
    return dir;
}

// The subfolders; each asks the content tree first, so a first call on any
// of them still builds the whole layout.
const juce::File& ErraSynthAudioProcessor::erraSynthPresetsDir()
{
    static juce::File dir;
    const juce::File f = erraSynthContentDir().getChildFile ("Presets");
    if (dir.getFullPathName() != f.getFullPathName())
        dir = f;
    return dir;
}

const juce::File& ErraSynthAudioProcessor::erraSynthWavetablesDir()
{
    static juce::File dir;
    const juce::File f = erraSynthContentDir().getChildFile ("Wavetables");
    if (dir.getFullPathName() != f.getFullPathName())
        dir = f;
    return dir;
}

// Samples are content, not machine state.  The sample browser used to fall back
// to a folder under AppData, which meant a user who backed up their content -
// the one thing the README tells them to back up - lost every sample they had
// ever recorded.  It is created with the rest of the tree so the folder exists
// to be found before the user has anything to put in it.
const juce::File& ErraSynthAudioProcessor::erraSynthSamplesDir()
{
    static juce::File dir;
    const juce::File f = erraSynthContentDir().getChildFile ("Samples");
    if (dir.getFullPathName() != f.getFullPathName())
        dir = f;
    return dir;
}

const juce::File& ErraSynthAudioProcessor::erraSynthSkinsDir()
{
    static juce::File dir;
    const juce::File f = erraSynthContentDir().getChildFile ("Skins");

    // Every skin path comes through here - the editor's bootstrap asks for the
    // folder, and so does the SKIN menu - which makes it the one place that can
    // guarantee the shipped example has had its chance to exist before anything
    // lists what is in the folder. Same reasoning as presetRoots() calling
    // ensureFactoryPreset(), and the same shape: idempotent, once per session.
    //
    // Reentrant by construction, not by luck: the seeding exchanges its own
    // once-only flag before it asks for this folder, so the inner call returns
    // immediately and the outer call then finds `dir` already resolved.
   #if ! JUCE_LINUX
    ensureFactorySkin();
   #endif

    if (dir.getFullPathName() != f.getFullPathName())
        dir = f;
    return dir;
}

// One folder per character, the same shape Modules uses.  Created with the rest
// of the tree, and the shipped character is seeded from here - for the same
// reason the shipped skin is seeded in erraSynthSkinsDir: every path that lists
// characters comes through this function, which makes it the one place that can
// guarantee the shipped example has had its chance to exist before anything
// enumerates the folder.
//
// Reentrant by construction, not by luck - ensureFactoryMascot exchanges its
// own once-only flag before it asks for this folder, so the inner call returns
// immediately and this call then finds `dir` already resolved.
const juce::File& ErraSynthAudioProcessor::erraSynthMascotsDir()
{
    static juce::File dir;
    const juce::File f = erraSynthContentDir().getChildFile ("Mascots");

    ensureFactoryMascot();

    if (dir.getFullPathName() != f.getFullPathName())
        dir = f;
    return dir;
}

// User wasm modules live here, one .wasm per module with a same-named .json
// beside it (Faust emits the pair).  The folder is created with the rest of the
// tree; nothing else is done to it, because a scan is cheap and the folder is
// allowed to be empty - that is the correct state before the user writes one.
const juce::File& ErraSynthAudioProcessor::erraSynthModulesDir()
{
    static juce::File dir;
    const juce::File f = erraSynthContentDir().getChildFile ("Modules");
    if (dir.getFullPathName() != f.getFullPathName())
        dir = f;
    return dir;
}

// The AI's user layer: documents the user writes themselves, laid out beside
// their presets rather than hidden in AppData.  Same reasoning as Modules - it
// is content, it belongs in the tree a backup copies, and the user has to be
// able to open it, edit it and delete it without being told where to look.
//
// Agent/skills is created even though it starts empty, and that is the point:
// an empty folder named after the feature is the only documentation it gets.
const juce::File& ErraSynthAudioProcessor::erraSynthAgentSkillsDir()
{
    static juce::File dir;
    const juce::File f = erraSynthContentDir().getChildFile ("Agent").getChildFile ("skills");
    if (dir.getFullPathName() != f.getFullPathName())
        dir = f;
    if (! dir.isDirectory())
        dir.createDirectory();
    return dir;
}

// Factory modules ship beside whichever binary is running: the standalone exe,
// the VST2 dll, or the VST3 bundle.  Only the OS can say which of those it is -
// inside a host, juce::File::currentApplicationFile is the *host's* exe, so JUCE
// has no answer here.
//
// The folder is deliberately not created when absent.  An install that ships no
// factory modules is a valid install; creating an empty folder would turn "not
// shipped" into "shipped, empty", and the override rule would then report on a
// folder that was only ever a side effect.
const juce::File& ErraSynthAudioProcessor::erraSynthFactoryModulesDir()
{
    static const juce::File dir = []
    {
#if JUCE_WINDOWS
        HMODULE module = nullptr;
        // FROM_ADDRESS wants an address inside *this* module.  The function's own
        // address is the shortest way to say that; the UNCHANGED_REFCOUNT flag
        // means nothing has to be released afterwards.
        if (::GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                                      | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  reinterpret_cast<LPCWSTR> (&erraSynthFactoryModulesDir),
                                  &module) != 0)
        {
            wchar_t path[4096] = {};
            if (::GetModuleFileNameW (module, path, (DWORD) (sizeof (path) / sizeof (path[0]))) > 0)
                return juce::File (juce::String (path))
                           .getParentDirectory()
                           .getChildFile ("Modules");
        }
#elif JUCE_LINUX
        // The host executable is not the VST3 bundle. Only use the loaded image.
        if (juce::JUCEApplicationBase::isStandaloneApp())
            return juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                       .getSiblingFile ("Modules");
        Dl_info info {};
        if (::dladdr (reinterpret_cast<const void*> (&erraSynthFactoryModulesDir), &info)
            && info.dli_fname && info.dli_fname[0] == '/')
        {
            const auto contents = juce::File (juce::String::fromUTF8 (info.dli_fname))
                                      .getParentDirectory().getParentDirectory();
            if (contents.getFileName() == "Contents")
                return contents.getChildFile ("Resources").getChildFile ("Modules");
        }
#elif JUCE_MAC
        // dladdr is the macOS answer to GetModuleHandleEx: hand it an address
        // inside a module and it reports the file that address came from.  Same
        // address used as on Windows - this function's own.
        //
        // Inside a VST3 bundle that file is Contents/MacOS/ErraSynth, so the
        // Modules folder resolves to Contents/MacOS/Modules: the binary's
        // neighbour, which is exactly what the Windows branch above finds and
        // what pack-release.sh has to copy the factory modules into.
        Dl_info info {};
        if (::dladdr (reinterpret_cast<const void*> (&erraSynthFactoryModulesDir), &info) != 0
            && info.dli_fname != nullptr)
            return juce::File (juce::String (info.dli_fname))
                       .getParentDirectory()
                       .getChildFile ("Modules");
#endif
        return juce::File();
    }();
    return dir;
}

// Characters ship beside the binary for the same reason the modules do, and are
// found by the same OS-only lookup: inside a host, currentApplicationFile is the
// *host's* exe, so JUCE has no answer here.
//
// Not compiled in through BinaryData, where the shipped skin lives.  A skin is
// one file nobody is expected to open; a character is a folder of frames whose
// whole purpose as an example is to be looked at, copied and edited, and
// pack-release.sh already walks these folders to place them beside each format.
// That is the same argument faust/README.md makes for the modules being files.
//
// The folder is deliberately not created when absent, for the same reason the
// factory Modules folder is not: an install that ships no characters is a valid
// install, and creating an empty folder would turn "not shipped" into "shipped,
// empty".
const juce::File& ErraSynthAudioProcessor::erraSynthFactoryMascotsDir()
{
    static const juce::File dir = []
    {
#if JUCE_WINDOWS
        HMODULE module = nullptr;
        // FROM_ADDRESS wants an address inside *this* module; this function's own
        // address is the shortest way to say that, and UNCHANGED_REFCOUNT means
        // nothing has to be released afterwards.
        if (::GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                                      | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  reinterpret_cast<LPCWSTR> (&erraSynthFactoryMascotsDir),
                                  &module) != 0)
        {
            wchar_t path[4096] = {};
            if (::GetModuleFileNameW (module, path, (DWORD) (sizeof (path) / sizeof (path[0]))) > 0)
                return juce::File (juce::String (path))
                           .getParentDirectory()
                           .getChildFile ("mascots");
        }
#elif JUCE_MAC
        // Inside a VST3 bundle that file is Contents/MacOS/ErraSynth, so this
        // resolves to Contents/MacOS/mascots - the binary's neighbour, which is
        // what the Windows branch finds and what pack-release.sh copies into.
        Dl_info info {};
        if (::dladdr (reinterpret_cast<const void*> (&erraSynthFactoryMascotsDir), &info) != 0
            && info.dli_fname != nullptr)
            return juce::File (juce::String (info.dli_fname))
                       .getParentDirectory()
                       .getChildFile ("mascots");
#endif
        return juce::File();
    }();
    return dir;
}

// A module's path, as recorded in a project, is absolute.  That makes moving or
// renaming the folder it lived in break every project that used it, and the only
// repair is a file picker per module.  The layout, though, is a rule, and a rule
// can be asked: a module called X lives at <Modules>/X/X.wasm.  So when a
// recorded path no longer resolves, this runs before the module is written off -
// it is the difference between "I reorganised my modules" and "I have to
// re-point forty projects".
juce::File ErraSynthAudioProcessor::findUserModuleByName (const juce::String& name)
{
    if (name.isEmpty())
        return {};

    // User first, factory second - the order collectFrom() resolves a name in,
    // so a lookup and a scan can never disagree about which file a name means.
    const juce::File roots[] = { erraSynthModulesDir(), erraSynthFactoryModulesDir() };

    for (const auto& root : roots)
    {
        if (! root.isDirectory())
            continue;

        const juce::File f = root.getChildFile (name)
                                 .getChildFile (name)
                                 .withFileExtension ("wasm");
        if (f.existsAsFile())
            return f;
    }

    return {};
}

// The preset library, defined once.  Three things about it are not obvious and
// each was wrong at some point:
//
//   * It is scanned recursively.  A "library" folder is subfolders all the way
//     down - the Serum 1, Serum 2 and Vital packs each keep their own - so a
//     top-level-only scan of this folder finds exactly nothing.  Pointing the
//     browser at the library and seeing the library are not the same change.
//
//   * A preset is *named* by its root and its path within it.  Two packs can
//     both contain a "Bass", and a menu of bare file names would offer two
//     identical entries with no way to tell which is which.
//
//   * There is more than one root.  The Serum and Vital libraries hold thousands
//     of presets the browser never showed, because this scanned one folder and
//     the three external-directory helpers were wired to the AI's `library`
//     command instead.  The roots are found where those libraries live, not
//     copied here: Serum's own folder is 1.4 GB and a copy would be stale the
//     next time Xfer shipped anything.
namespace
{
    const juce::StringArray& presetExtensionList()
    {
        static const juce::StringArray exts { ".fxp", ".SerumPreset", ".vital", ".errasynth" };
        return exts;
    }

    bool hasPresetExtension (const juce::String& fileName)
    {
        for (const auto& ext : presetExtensionList())
            if (fileName.endsWithIgnoreCase (ext))
                return true;

        return false;
    }
}

juce::StringArray ErraSynthAudioProcessor::presetExtensions()
{
    return presetExtensionList();
}

// Strip only an extension we actually list.  A dot in a folder name is not an
// extension, and upToLastOccurrenceOf cannot tell the difference.
juce::String ErraSynthAudioProcessor::stripPresetExtension (juce::String s)
{
    for (const auto& ext : presetExtensionList())
        if (s.endsWithIgnoreCase (ext))
            return s.dropLastCharacters (ext.length());

    return s;
}

namespace { thread_local bool indexReader = false; }

std::vector<ErraSynthAudioProcessor::PresetRoot> ErraSynthAudioProcessor::presetRoots()
{
    // Every listing path goes through here - the browser, `preset list`, `preset
    // load`, the AI's library command - which makes it the one place that can
    // guarantee the factory preset has had its chance to exist before anyone
    // asks what is in the library.  Seeding after the roots were built would be
    // too late: a root whose folder does not exist yet is dropped from the list.
    if (! indexReader) ensureFactoryPreset();

    std::vector<PresetRoot> roots;

    auto add = [&roots] (const juce::String& name, const juce::File& dir)
    {
        if (! dir.isDirectory())
            return;                    // not installed, or a stale SETTINGS path

        for (const auto& r : roots)
            if (r.dir == dir)
                return;                // two libraries pointed at one folder

        roots.push_back ({ name, dir });
    };

    // First and never conditional: this is the folder the synth owns and the one
    // the AI writes into, so "the library" is never an empty list.
    add ("ErraSynth", erraSynthPresetsDir());
    add ("Serum",     serumPresetsDir());     // Serum 1's library, not Serum 2's
    add ("Serum 2",   serum2PresetsDir());
    add ("Vital",     vitalPresetsDir());

    return roots;
}

// Same shape as presetRoots(), one level down: presets are found where each
// library keeps them, and so are the samples the oscillator can play.  Nothing
// is copied into Documents/ErraSynth/Samples - that folder is the user's own,
// not a mirror - which is also why the browser groups by these names rather
// than by whatever folder a file happens to sit in.
//
// Five roots, and only the imported three are folders worth naming:
//   * Root is the user's own Samples/ tree, Gen is where the synth writes
//     (Generated\, or wherever SETTINGS' GENERATED row points).  Both are ours,
//     and they are two entries rather than one because they answer two
//     different questions: "what did I put here" and "what did the synth make".
//   * Serum 1 keeps its one-shots under Noises/ - the same folder its presets'
//     noise oscillator reads, so a name found here is a name a preset can mean.
//   * Serum 2 has a Samples/ of its own.  Its Multisamples/ (the slices a
//     multisample set is cut into) and Impulses/ (reverb IRs) are deliberately
//     not here: neither is a file a player picks out of a list, and 3977 slices
//     would bury the 848 samples that are.
//   * Vital ships its 22 under the factory pack, not at the root of the tree.
std::vector<ErraSynthAudioProcessor::SampleRoot> ErraSynthAudioProcessor::sampleRoots()
{
    std::vector<SampleRoot> roots;

    auto add = [&roots] (const juce::String& name, const juce::File& dir)
    {
        if (! dir.isDirectory())
            return;                    // not installed, or a stale SETTINGS path

        for (const auto& r : roots)
            if (r.dir == dir)
                return;                // two libraries pointed at one folder

        roots.push_back ({ name, dir });
    };

    add ("Root",   erraSynthSamplesDir());
    //  The synth's own output: generated clips, baked takes, the crosshair's
    //  writes. It was outside this list until now, which made the SAMPLE page's
    //  strip a one-shot door - the file that had just been loaded was the only
    //  one of yours you could get back to, because everything written into
    //  Generated\ was invisible to the browser. Asking generatedAudioDir() for
    //  the folder means the SETTINGS override follows automatically, and the one
    //  folder the browser lists is the one the writers write into.
    add ("Gen",    generatedAudioDir());
    add ("Serum1", serumPresetsDir().getChildFile ("Noises"));
    add ("Serum2", serum2PresetsDir().getChildFile ("Samples"));
    add ("Vital",  vitalPresetsDir().getChildFile ("Factory").getChildFile ("Samples"));

    return roots;
}

// Same shape again, for the tables the oscillator's strip browses.  The one
// difference is that a table's extensions depend on which library it came from,
// so each root carries its own pattern:
//
//   * the synth's own Wavetables tree takes all three formats loadTable reads -
//     a .errawt this build wrote, a .vitaltable from before the envelope
//     existed, and a .wav copied in;
//   * Vital has no Tables/ folder: its tables sit under each pack as
//     <pack>/Wavetables/, and every one of them is .vitaltable;
//   * Serum 1 and Serum 2 both keep theirs under Tables/ as .wav, one file per
//     frame set - walking the preset tree instead would collect the presets.
//
// The libraries are read where they live rather than mirrored into the content
// tree, for the reason sampleRoots() gives: a table Xfer ships tomorrow is in
// the menu then, and a copy is stale the moment it is made.
std::vector<ErraSynthAudioProcessor::WavetableRoot> ErraSynthAudioProcessor::wavetableRoots()
{
    std::vector<WavetableRoot> roots;

    auto add = [&roots] (const juce::String& name, const juce::File& dir, const char* pattern)
    {
        if (! dir.isDirectory())
            return;                    // not installed, or a stale SETTINGS path

        for (const auto& r : roots)
            if (r.dir == dir)
                return;                // two libraries pointed at one folder

        roots.push_back ({ name, dir, pattern });
    };

    // First and never conditional: this is the folder the synth writes into, so
    // the strip is never an empty list.
    add ("ErraSynth", erraSynthWavetablesDir(),                       errawt::pickerPattern());
    add ("Serum",     serumPresetsDir().getChildFile ("Tables"),      "*.wav");
    add ("Serum 2",   serum2PresetsDir().getChildFile ("Tables"),     "*.wav");
    add ("Vital",     vitalPresetsDir(),                              "*.vitaltable");

    return roots;
}

namespace
{
    //  The author and description a preset carries, for the two formats that
    //  carry them at all.  This is the one thing the browser cannot get from the
    //  filesystem: unlike size and date it lives inside the file.
    //
    //  .SerumPreset puts a JSON header in front of its zstd body, so the first
    //  few hundred bytes are all that is read - no decompression, no CBOR.
    //  .vital and .errasynth are plain JSON from byte zero.  .fxp emits a zlib
    //  stream, so its three strings cost an inflate - but only as far as the
    //  metadata block ends, not the whole 28 KB chunk.
    //
    //  Cost, measured on this machine: +540 ms for the 626 .SerumPreset headers
    //  and +308 ms for the 117 .vital files, on top of the ~840 ms walk.  That
    //  is once per cache window, not per frame - a paint that read the file
    //  would make scrolling a disk-bound operation, which is why the result
    //  goes into the entry instead.
    //
    //  .fxp is the expensive one: reading and inflating the 3559 in the two
    //  Serum 1 libraries measured 3.4 s in Python (2.7 read + 0.75 inflate),
    //  which is why the on-disk cache below exists - that price is paid once
    //  per file edit, not once per scan.
    //  What a preset's own bytes say about it, before the path gets a word in.
    struct PresetMeta
    {
        juce::String author;
        juce::String description;      // one line, for the foot line
        juce::String descriptionFull;  // as written, newlines kept, for the AI
        juce::String style;            // only .vital states one
        juce::StringArray tags;        // native labels and third-party metadata
    };

    //  The foot line is one line; the full text keeps its newlines for the AI.
    //  One function for both paths - the read below and the cache restore in
    //  scanPresetLibrary() - so a description cannot come out of the cache
    //  shaped differently from one read off the file.
    juce::String oneLine (const juce::String& s)
    {
        return s.replaceCharacter ('\n', ' ').replaceCharacter ('\r', ' ');
    }

    PresetMeta readPresetMeta (const juce::File& file, bool* readable = nullptr)
    {
        PresetMeta meta;

        const auto ext = file.getFileExtension().toLowerCase();

        juce::var root;

        if (ext == ".serumpreset")
        {
            juce::FileInputStream in (file);
            if (! in.openedOk())
            {
                if (readable) *readable = false;
                return meta;
            }

            char magic[9] = {};
            if (in.read (magic, 9) != 9 || std::strncmp (magic, "XferJson", 8) != 0)
                return meta;                // not one of Xfer's own containers

            const auto jsonLen = in.readInt64();
            if (jsonLen <= 0 || jsonLen > 4 * 1024 * 1024)
                return meta;                // a header is a few hundred bytes

            juce::MemoryBlock block ((size_t) jsonLen);
            if (in.read (block.getData(), (int) jsonLen) != (int) jsonLen)
                return meta;

            root = juce::JSON::parse (block.toString());
        }
        else if (ext == ".vital" || ext == ".errasynth")
        {
            const auto text = file.loadFileAsString();
            if (readable && text.isEmpty()) *readable = false;
            root = juce::JSON::parse (text);
        }
        else if (ext == ".fxp")
        {
            //   Serum 1 does have a metadata block - three fixed-width strings
            //   wedged between the parameter array and the macro names. It is
            //   read here rather than in parse() because the chunk has to be
            //   inflated only as far as 0x4A10, not all 28 KB.
            //
            //   0x49D0 is the only free-text slot in the format, so whatever it
            //   holds is the closest thing a .fxp has to a description. The
            //   library uses it for advice ("Turn off the filter fx and reverb
            //   to use") and our own exports put the first line of the preset's
            //   notes there. Either way it belongs on the description line,
            //   which is the wide one - the style stays with the folder guess,
            //   since a .fxp that fills its one text slot has nothing left to
            //   state a style with.
            if (readable && ! juce::FileInputStream (file).openedOk())
            {
                *readable = false;
                return meta;
            }
            serum::Meta m;
            if (! serum::readMeta (file, m))
                return meta;

            meta.author = m.author;

            if (m.notes.isNotEmpty())
            {
                meta.descriptionFull = m.notes;
                meta.description     = oneLine (m.notes);
            }

            return meta;
        }
        else
        {
            return meta;                    // anything else: no metadata
        }

        auto* obj = root.getDynamicObject();
        if (obj == nullptr)
            return meta;

        //  Serum 2's header and Vital's document name the same two things
        //  differently; ErraSynth's own files follow Vital, which is where its
        //  schema came from.
        for (const char* key : { "presetAuthor", "author" })
        {
            const auto v = obj->getProperty (juce::Identifier (key));
            if (v.isString() && v.toString().trim().isNotEmpty())
            {
                meta.author = v.toString().trim();
                break;
            }
        }

        for (const char* key : { "presetDescription", "comments" })
        {
            const auto v = obj->getProperty (juce::Identifier (key));
            if (v.isString() && v.toString().trim().isNotEmpty())
            {
                const auto raw = v.toString().trim();

                //  One line: the foot line is one line.  Vital's comments are
                //  written as notes to the user and carry newlines.
                meta.descriptionFull = raw;
                meta.description = oneLine (raw);
                break;
            }
        }

        //  Vital states the category outright - the same field its own browser
        //  groups by.  ErraSynth's files use Vital's schema, so this covers
        //  both; Serum 2 has no such field and gets its style from the path.
        for (const char* key : { "preset_style", "style" })
        {
            const auto v = obj->getProperty (juce::Identifier (key));
            if (v.isString() && v.toString().trim().isNotEmpty())
            {
                meta.style = v.toString().trim();
                break;
            }
        }

        //  Serum 2's tags describe how the patch is built, not what it is for:
        //  "Wavetable", "Mono", "Granular", "Arp".  Kept separate from style on
        //  purpose - the two answer different questions and only one of them
        //  belongs in a column.
        if (const auto* tagArray = obj->getProperty (juce::Identifier ("tags")).getArray())
            for (const auto& t : *tagArray)
                if (t.isString() && t.toString().trim().isNotEmpty())
                    meta.tags.addIfNotAlreadyThere (t.toString().trim());

        return meta;
    }

    //  Which of the nine roles a preset plays, when its own bytes do not say.
    //  Serum 1's .fxp states a series label but no role, and Serum 2's factory
    //  packs are foldered by role, so the path is the signal left.  It is a
    //  guess and is labelled as one (styleFromPath) - a genre pack called
    //  "Neuro D&B" is not a role, and force-fitting it would put a fact-shaped
    //  value in a column the reader is entitled to trust.
    //
    //  Two signals, in order: the folder the patch was filed in, then the word
    //  in front of the dash in its own name.  The second is what makes this
    //  worth doing at all - the Serum 1 packs on this machine name their
    //  patches "Bass - Ace Of Wands" while the folder above them is
    //  "ghost hank-Presets", so the folder alone labels 43% of that library and
    //  the folder plus the prefix labels most of it.
    //  The nine roles, one row each: { role, words matched as substrings... }.
    //  Hoisted out of inferStyleFromPath() because the same nine names are now
    //  also the answer to "is this a style?" - a preset the AI saves states its
    //  role, and a role the browser's filter cannot offer is not a role. Two
    //  copies of this list would drift, and the drift would show up as presets
    //  filed under a style that no button can reach.
    //
    //  Row 0 is the style, the rest are words matched as substrings, most
    //  specific role first so "Future Bass" reads as a bass pack before it
    //  reads as anything else.  "Arp" sits under Sequence rather than Lead
    //  because that is what an arp folder holds in this library, and
    //  "chord" under Keys because a chord patch is played, not led.
    const char* const kStyleRows[][7] =
    {
        { "Bass",       "bass", "sub", "wub", "808", "reese", "growl" },
        { "Keys",       "key",  "piano", "organ", "rhodes", "chord", "bell" },
        { "Pad",        "pad",  "atmos", "ambient", "texture", "drone", "choir" },
        { "Percussion", "percussion", "perc", "drum", "kick", "snare", "clap" },
        { "Sequence",   "sequence", "seq", "arp", "rhythm", "gate", "ostinato" },
        { "SFX",        "sfx",  "noise", "impact", "riser", "sweep", "foley" },
        { "Experiment", "experiment", "weird", "glitch", "chaos", "random" },
        { "Template",   "template", "init preset" },
        { "Lead",       "lead", "pluck", "stab", "synth" },
    };

    juce::String inferStyleFromPath (const juce::String& relPath)
    {
        auto match = [] (const juce::String& hay) -> juce::String
        {
            if (hay.isEmpty())
                return {};

            for (const auto& row : kStyleRows)
                for (size_t i = 1; i < 7 && row[i] != nullptr; ++i)
                    if (hay.contains (row[i]))
                        return row[0];

            return {};
        };

        //  The folder first: it is the pack's own filing decision.
        if (const auto byDir = match (relPath.upToLastOccurrenceOf ("/", false, false).toLowerCase());
            byDir.isNotEmpty())
            return byDir;

        //  Then the patch name's own prefix.  Serum 1's packs ship patches
        //  called "Bass - Ace Of Wands", "Drum - Central Perc", "CHORDS -
        //  Eternal", where the word before the dash is the author's own name for
        //  the role - and the folder above it is often just "ghost hank-Presets",
        //  which says nothing.  Only the prefix is read: inside the rest of the
        //  name "chords" describes the patch, and matching the whole name would
        //  file every chord patch under whatever word it happened to contain.
        const auto leaf = relPath.fromLastOccurrenceOf ("/", false, false).toLowerCase();
        const auto dash = leaf.indexOfChar ('-');

        return dash > 0 ? match (leaf.substring (0, dash).trim()) : juce::String();
    }

    //  What one directory read already tells us about a file.  juce's
    //  DirectoryEntry carries the size and modification time because they come
    //  back with the read itself (FindFirstFile/FindNextFile on Windows).
    //
    //  Asking File for them afterwards is three extra round trips per file:
    //  existsAsFile() issues a GetFileAttributes, and getSize() and
    //  getLastModificationTime() each issue their own GetFileAttributesEx
    //  (juce_Files_windows.cpp).  Measured on this machine (7938 presets):
    //  those three calls cost 6.6-12.8 s depending on how busy the filter
    //  drivers are, against 0.4 s for an enumeration that already had the
    //  answers.  Same data, no second question.
    struct PresetFileHit
    {
        juce::File  file;
        juce::int64 size       = 0;
        juce::int64 modifiedMs = 0;
    };

    // Preserve distinct native names on case-sensitive volumes.
    juce::String canonicalPath (const juce::File& f)
    {
       #if JUCE_MAC || JUCE_LINUX
        return f.getFullPathName();
       #else
        return f.getFullPathName().replaceCharacter ('\\', '/').toLowerCase();
       #endif
    }

    //  File::getRelativePathFrom() parses both paths and walks their parent
    //  chains; 4400 calls measured 205 ms here (47 us each, 2026-11-04), which
    //  was the largest single item in a warm scan - more than the directory walk
    //  itself. Every file reaching this point came out of collectPresets()
    //  below root, so cutting the root's prefix off the absolute path answers
    //  the same question without the parsing. The separator is only dropped when
    //  it is there, which keeps a drive root ("D:\") from eating a character.
    juce::String relativeTo (const juce::File& file, const juce::File& root)
    {
        const auto full = file.getFullPathName();
        const auto rootFull = root.getFullPathName();

       #if JUCE_MAC || JUCE_LINUX
        if (! full.startsWith (rootFull + "/"))
       #else
        if (! full.startsWithIgnoreCase (rootFull))
       #endif
            return file.getRelativePathFrom (root);      // not under it: ask properly

        auto rest = full.substring (rootFull.length());
        if (rest.startsWithChar ('\\') || rest.startsWithChar ('/'))
            rest = rest.substring (1);

        return rest;
    }

    bool isInsideAnyRoot (const juce::String& path, const juce::StringArray& canonRoots)
    {
        for (const auto& r : canonRoots)
            if (path == r || path.startsWith (r + "/"))
                return true;

        return false;
    }

    //  Presets under one root, with size and date taken from the same directory
    //  read that found them - see PresetFileHit for why.
    //
    //  A link pointing back inside a root we are already walking is skipped.
    //  Serum 2's installer puts one at Presets/S1 Presets aimed at the Serum 1
    //  library, so without this the 3553 Serum 1 presets are enumerated and
    //  described twice, listed twice (once under each library), and the browser
    //  then has to work out which copy is the real one (markDuplicates).  On
    //  this machine that is 7938 entries for 4385 files - 45% of the scan spent
    //  on the same files, under a name ("Serum 2/Presets/S1 Presets/...") that
    //  describes where a link points, not where the preset is.
    //
    //  A link pointing outside every root is still followed: that is the user's
    //  own arrangement, and dropping it would hide presets nothing else reaches.
    void collectPresets (const juce::File& dir,
                         std::vector<PresetFileHit>& out,
                         const juce::StringArray& canonRoots,
                         std::set<juce::String>& linksFollowed,
                         int depth)
    {
        if (depth > 32)
            return;                    // pathological nesting, not a library

        for (const auto& entry : juce::RangedDirectoryIterator (
                                     dir, false, "*",
                                     juce::File::findFilesAndDirectories))
        {
            const auto file = entry.getFile();

            if (entry.isDirectory())
            {
                if (file.isSymbolicLink())
                {
                    const auto target = canonicalPath (file.getLinkedTarget());

                    if (isInsideAnyRoot (target, canonRoots))
                        continue;      // already reachable through its own root

                    if (! linksFollowed.insert (target).second)
                        continue;      // a link leading back to one already taken
                }

                collectPresets (file, out, canonRoots, linksFollowed, depth + 1);
                continue;
            }

            if (hasPresetExtension (file.getFileName()))
                out.push_back ({ file,
                                 entry.getFileSize(),
                                 entry.getModificationTime().toMilliseconds() });
        }
    }

    // The scan is cached because it is expensive and answered constantly: four
    // roots and ~7900 presets is 12.4 s cold on this machine (2026-10-24,
    // measured through the control port) and the preset bar asks for it on
    // every click - once for the menu, once for each press of prev/next.
    // Almost all of that 12.4 s was the three attribute calls per file that
    // collectPresets() above no longer makes.
    //
    // The key is the roots, so editing a SETTINGS path takes effect on the very
    // next call rather than after a timeout.  A file appearing inside an
    // unchanged root is not observable that way, which is what the age limit is
    // for - it is seconds rather than minutes on purpose.  Saving a preset is
    // the one change the synth makes itself, and goes through
    // invalidatePresetLibraryCache().
    struct PresetCache
    {
        juce::CriticalSection lock;
        std::vector<ErraSynthAudioProcessor::PresetEntry> entries;
        juce::String key;
        juce::uint32 scannedAt = 0;
        bool menuOnly = false;

        //  Bumped by every invalidate.  A scan reads it before it walks and
        //  publishes only if it has not moved: a walk that started before a save
        //  cannot know about that save, so its answer is discarded rather than
        //  shown.  Cleared keys alone are not enough - two scans can be in the
        //  air at once, and the older one must not win because it finished last.
        std::atomic<int> generation { 0 };
    };

    PresetCache& presetCache()
    {
        static PresetCache c;      // thread-safe init; both threads reach this
        return c;
    }

    constexpr juce::uint32 kPresetCacheMs = 5000;

    // ---- preset metadata cache -----------------------------------------------
    //  What a preset says about itself - author, note, style, tags - costs a read
    //  to learn: a Serum 1 .fxp needs an inflate as far as 0x4A10, a .vital or
    //  .errasynth is a JSON document of up to several MB, a Serum 2 .SerumPreset
    //  is a header plus a JSON blob. None of it can change without the file's
    //  size or modification time changing first, and the directory read that
    //  found the file carries both already (PresetFileHit). So that pair is the
    //  key: same size, same mtime, same author and note.
    //
    //  Measured here (2026-11-04, 4385 presets under four roots): a scan that
    //  reads all four formats takes 1.2 s, of which ~1.0 s is these reads -
    //  146 .vital/.errasynth documents (118 MB between them) and 626 Serum 2
    //  headers. Every hit leaves the 0.10 s walk plus loading this file.
    //
    //  On disk rather than in memory, because the scan itself is only cached for
    //  kPresetCacheMs: a memory-only store would pay the full price again on
    //  every scan that happens more than five seconds after the last one, which
    //  is every scan a user actually asks for.
    //
    //  Nothing here is authoritative. A miss re-reads the file, and a cache file
    //  that will not parse is the same as an empty one - so a stale or corrupt
    //  cache costs time, never a wrong name on screen.
    //
    //  The file name is a leftover: this began as a Serum 1-only cache and keeps
    //  its name so an existing one is found and migrated where it lies, rather
    //  than paid for again.
    struct MetaCacheEntry
    {
        juce::int64 size = -1;
        juce::int64 modifiedMs = 0;
        juce::String author;
        //  Only the text as written is stored; the single-line form is derived
        //  by oneLine() on the way out. Storing both would double the largest
        //  field for a value that is a pure function of the other.
        juce::String descriptionFull;
        juce::String style;
        juce::StringArray tags;
    };

    juce::File metaCacheFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("ErraSynth")
                  #if JUCE_MAC || JUCE_LINUX
                   .getChildFile ("fxp-meta-exact.json");
                  #else
                   .getChildFile ("fxp-meta.json");
                  #endif
    }

    // Serialize cache-file access across simultaneous library requests.
    juce::CriticalSection& metaCacheLock()
    {
        static juce::CriticalSection lock;
        return lock;
    }

    std::map<juce::String, MetaCacheEntry> loadMetaCache()
    {
        const juce::ScopedLock guard (metaCacheLock());

        std::map<juce::String, MetaCacheEntry> out;

        const auto file = metaCacheFile();
        if (! file.existsAsFile())
            return out;

        //  Read as bytes rather than through juce::String: the file is UTF-8 and
        //  nlohmann wants UTF-8, so going via String would be a round trip
        //  through UTF-16 and back for ~1 MB - the very cost this cache exists
        //  to avoid.
        juce::MemoryBlock block;
        if (! file.loadFileAsData (block) || block.getSize() == 0)
            return out;

        //  non-throwing parse: a half-written file from a crash is a cache
        //  miss, not an exception on the message thread.
        const auto* begin = static_cast<const char*> (block.getData());
        const auto doc = nlohmann::json::parse (begin, begin + block.getSize(),
                                                nullptr, false);

        if (doc.is_discarded() || ! doc.is_object())
            return out;
        if (doc.count ("v") == 0 || ! doc["v"].is_number_integer())
            return out;

        //  v1 held Serum 1 only: [size, mtime, author, notes]. Those are the
        //  same four values in the same order, so a v1 file reads as v2 entries
        //  with style and tags empty - which is exactly what it knew.
        const auto version = doc["v"].get<int>();
        if (version != 1 && version != 2)
            return out;
        if (doc.count ("m") == 0 || ! doc["m"].is_object())
            return out;

        for (auto it = doc["m"].begin(); it != doc["m"].end(); ++it)
        {
            const auto& v = it.value();
            if (! v.is_array() || v.size() < 4
                || ! v[0].is_number() || ! v[1].is_number())
                continue;

            // A missing tag column is not an empty tag list. Rebuild only
            // affected native rows. Only the extension is case-insensitive.
            if (juce::String (it.key()).endsWithIgnoreCase (".errasynth")
                && (v.size() <= 5 || ! v[5].is_array()
                    || ! std::all_of (v[5].begin(), v[5].end(),
                                      [] (const auto& tag) { return tag.is_string(); })))
                continue;

            MetaCacheEntry e;
            e.size       = (juce::int64) v[0].get<double>();
            e.modifiedMs = (juce::int64) v[1].get<double>();
            if (v[2].is_string()) e.author          = juce::String (v[2].get<std::string>());
            if (v[3].is_string()) e.descriptionFull = juce::String (v[3].get<std::string>());
            if (v.size() > 4 && v[4].is_string())
                e.style = juce::String (v[4].get<std::string>());
            if (v.size() > 5 && v[5].is_array())
                for (const auto& t : v[5])
                    if (t.is_string())
                        e.tags.add (juce::String (t.get<std::string>()));

            out[it.key()] = std::move (e);
        }

        return out;
    }

    void saveMetaCache (const std::map<juce::String, MetaCacheEntry>& m)
    {
        const juce::ScopedLock guard (metaCacheLock());

        nlohmann::json doc;
        doc["v"] = 2;
        doc["m"] = nlohmann::json::object();

        for (const auto& entry : m)
        {
            auto tags = nlohmann::json::array();
            for (const auto& t : entry.second.tags)
                tags.push_back (t.toStdString());

            doc["m"][entry.first.toStdString()] =
                nlohmann::json::array ({ (double) entry.second.size,
                                         (double) entry.second.modifiedMs,
                                         entry.second.author.toStdString(),
                                         entry.second.descriptionFull.toStdString(),
                                         entry.second.style.toStdString(),
                                         tags });
        }

        const auto file = metaCacheFile();
        file.getParentDirectory().createDirectory();

        //  Written whole or not at all: a partial cache would be read back as a
        //  set of misses, which is the correct outcome anyway. replaceWithData
        //  writes a temp file and renames it, so a reader can never see half.
        const auto bytes = doc.dump();
        file.replaceWithData (bytes.data(), bytes.size());
    }
}

namespace
{
    using PresetEntry = ErraSynthAudioProcessor::PresetEntry;

    std::vector<PresetEntry> scanPresetLibraryNow (
        const juce::String& key,
        const std::vector<ErraSynthAudioProcessor::PresetRoot>& roots,
        int gen, bool menuOnly, bool reread = false);
}

//  At global scope, not with the table: a member of a class can only be defined
//  in a namespace that encloses the class, and the anonymous namespace above
//  does not.  kStyleRows is still reachable - the unnamed namespace injects its
//  names into this one.
juce::StringArray ErraSynthAudioProcessor::presetStyleNames()
{
    juce::StringArray names;

    for (const auto& row : kStyleRows)
        names.add (row[0]);

    return names;
}

bool ErraSynthAudioProcessor::isPresetStyle (const juce::String& style)
{
    const auto asked = style.trim();

    return asked.isNotEmpty() && presetStyleNames().contains (asked, true);
}

std::vector<ErraSynthAudioProcessor::PresetEntry> ErraSynthAudioProcessor::scanPresetLibrary (bool menuOnly, bool reread)
{
    reread = reread && ! menuOnly;
    const auto roots = presetRoots();

    juce::String key;
    for (const auto& r : roots)
        key << r.name << '\n' << r.dir.getFullPathName() << '\n';

    // A fresh full scan also serves the menu. Never return a names-only
    // result to a caller that needs authors, styles or tags.
    int gen = 0;
    {
        auto& c = presetCache();
        const juce::ScopedLock sl (c.lock);
        gen = c.generation.load();

        if (! reread && c.key == key && (menuOnly || ! c.menuOnly)
            && juce::Time::getMillisecondCounter() - c.scannedAt < kPresetCacheMs)
            return c.entries;
    }

    // The request owns all disk work. No file opens or metadata workers
    // remain for the host to drain on editor close or JUCE shutdown.
    return scanPresetLibraryNow (key, roots, gen, menuOnly, reread);
}

namespace
{
    //  Where reading metadata stopped getting faster here: four threads turn
    //  2.3 s of .fxp inflates into 0.62 s, and eight turn it into 0.69 s,
    //  because by then they are queueing on the same disk.
    constexpr int kMetaReadThreads = 4;

    //  Below this many misses the threads cost more than they save: they are
    //  only worth starting when there is real work to divide.  The steady state
    //  is zero misses, so this is the branch a warm library always takes.
    constexpr int kMetaReadMinFiles = 24;


std::vector<ErraSynthAudioProcessor::PresetEntry> scanPresetLibraryNow (
    const juce::String& key,
    const std::vector<ErraSynthAudioProcessor::PresetRoot>& roots,
    int gen, bool menuOnly, bool reread)
{
    //  One flat list of what the walk found, tagged with the root each file came
    //  from.  The assembly can no longer happen during the walk itself: the
    //  reads that follow are handed to several threads, so every entry has to
    //  exist, and be in a known order, before they start.
    struct Located
    {
        int rootIndex = 0;
        PresetFileHit hit;
    };

    std::vector<Located> located;

    //  Folded once, so the per-directory link test is a string compare rather
    //  than a filesystem call.
    juce::StringArray canonRoots;
    for (const auto& r : roots)
        canonRoots.add (canonicalPath (r.dir));

    for (int ri = 0; ri < (int) roots.size(); ++ri)
    {
        // One walk per root, not one per extension: the Serum library is 1.4 GB
        // and four recursive passes over it answer the same question four times.
        std::vector<PresetFileHit> hits;
        std::set<juce::String> linksFollowed;
        collectPresets (roots[(size_t) ri].dir, hits, canonRoots, linksFollowed, 0);

        for (auto& h : hits)
            located.push_back ({ ri, std::move (h) });
    }

    std::vector<PresetEntry> out;
    out.reserve (located.size());

    //  The metadata cache, read once per scan. `metaSeen` is rebuilt from what
    //  this scan actually finds, so a deleted preset drops out of the cache
    //  instead of lingering in it for ever.
    const auto metaCache = (menuOnly || reread) ? decltype (loadMetaCache()){} : loadMetaCache();
    std::map<juce::String, MetaCacheEntry> metaSeen;
    bool metaCacheDirty = reread; // Also replace a stale on-disk cache if the library is now empty.

    //  The entries whose metadata is not in the cache, by index into `out`, and
    //  the key each answer is written back under.  Two vectors rather than a map
    //  because they are filled and consumed in order and never looked up.
    std::vector<int> needRead;
    std::vector<juce::String> needKey;

    for (const auto& loc : located)
    {
        const auto& hit  = loc.hit;
        const auto& f    = hit.file;
        const auto& root = roots[(size_t) loc.rootIndex];

        PresetEntry e;
        e.file    = f;
        e.library = root.name;
        // Forward slashes: the name is shown in a menu, sent to an AI and
        // used as a load argument, so it should not change shape per platform.
        e.relPath = relativeTo (f, root.dir).replaceCharacter ('\\', '/');
        e.name    = root.name + "/"
                    + ErraSynthAudioProcessor::stripPresetExtension (e.relPath);

        //  Size and date for the browser's two right-hand columns, taken
        //  from the directory read that found the file - the enumeration
        //  had them, so nothing here asks the filesystem again.
        e.size       = hit.size;
        e.modifiedMs = hit.modifiedMs;
        if (menuOnly)
        {
            out.push_back (std::move (e));
            continue;
        }

        //  Everything the file says about itself comes from the cache: all
        //  four formats cost a read to describe, and the file's size and
        //  modification time arrived with the directory read, so unchanged
        //  on both means unchanged author, note, style and tags.
        const juce::String canon = canonicalPath (f);
        const auto cached = metaCache.find (canon);

        if (cached != metaCache.end()
            && cached->second.size == hit.size
            && cached->second.modifiedMs == hit.modifiedMs)
        {
            const auto& c = cached->second;
            e.author          = c.author;
            e.description     = oneLine (c.descriptionFull);
            e.descriptionFull = c.descriptionFull;
            e.style           = c.style;
            e.tags            = c.tags;
            metaSeen[canon]   = c;
        }
        else
        {
            needRead.push_back ((int) out.size());
            needKey.push_back (canon);
        }

        out.push_back (std::move (e));
    }

    //  Read the misses, several at a time.  A .fxp costs an open plus an
    //  inflate, a .vital a JSON parse of a megabyte; none of them touch anything
    //  shared, so the only thing a thread needs is its own index - each writes
    //  exactly one slot of `read` and reads nothing else.
    if (! needRead.empty())
    {
        std::vector<PresetMeta> read (needRead.size());

        auto readOne = [&] (size_t i)
        {
            read[i] = readPresetMeta (located[(size_t) needRead[i]].hit.file);
        };

        //  Below the threshold a thread costs more than the work it takes: a
        //  spawn is ~0.1 ms and the queue would be longer than the job.
        const int workers = (int) needRead.size() < kMetaReadMinFiles
                                ? 1
                                : juce::jmin (kMetaReadThreads, (int) needRead.size());

        if (workers <= 1)
        {
            for (size_t i = 0; i < needRead.size(); ++i)
                readOne (i);
        }
        else
        {
            std::atomic<int> next { 0 };
            std::vector<std::thread> pool;
            pool.reserve ((size_t) workers);

            for (int t = 0; t < workers; ++t)
                pool.emplace_back ([&]
                {
                    for (;;)
                    {
                        const int i = next.fetch_add (1);
                        if (i >= (int) needRead.size())
                            return;
                        readOne ((size_t) i);
                    }
                });

            for (auto& t : pool)
                t.join();
        }

        for (size_t i = 0; i < needRead.size(); ++i)
        {
            const auto& meta = read[i];
            const auto& hit  = located[(size_t) needRead[i]].hit;
            auto& e = out[(size_t) needRead[i]];

            e.author          = meta.author;
            e.description     = meta.description;
            e.descriptionFull = meta.descriptionFull;
            e.style           = meta.style;
            e.tags            = meta.tags;

            metaSeen[needKey[i]] = { hit.size, hit.modifiedMs, meta.author,
                                     meta.descriptionFull, meta.style, meta.tags };
            metaCacheDirty = true;
        }
    }

    for (auto& e : out)
    {
        if (menuOnly) break;
        if (e.style.isNotEmpty())
            e.styleFrom = PresetEntry::styleInFile;

        //  Nothing in the file stated a style, so fall back to the folder
        //  it was filed in - and say so, so the UI can grey it and the AI
        //  layer knows it is a guess.
        if (e.styleFrom == PresetEntry::styleNone)
        {
            e.style = inferStyleFromPath (e.relPath);

            if (e.style.isNotEmpty())
                e.styleFrom = PresetEntry::styleFromPath;
        }
    }

    std::sort (out.begin(), out.end(),
               [] (const PresetEntry& a, const PresetEntry& b)
               { return a.name.compareNatural (b.name) < 0; });

    //  Written only when this scan learned something: the steady state is every
    //  entry hitting, and 3500 stat calls that agree with the file on disk must
    //  not cost a disk write.  A count change is written too, which is how a
    //  preset deleted outside the synth leaves the cache.
    if (! menuOnly && (metaCacheDirty || metaSeen.size() != metaCache.size()))
        saveMetaCache (metaSeen);

    {
        auto& c = presetCache();
        const juce::ScopedLock sl (c.lock);

        //  A save or an import landed while this scan was walking.  The list it
        //  just built is older than the question it would answer, so it is
        //  dropped rather than published: the next caller finds a key that does
        //  not match and scans again.  Publishing it would show the user a
        //  library without the preset they saved two seconds ago.
        if (c.generation.load() == gen)
        {
            c.menuOnly = menuOnly;
            c.entries = out;
            c.key = key;
            c.scannedAt = juce::Time::getMillisecondCounter();
        }
    }

    return out;
}
}

#if JUCE_WINDOWS
 #include "PresetIndex.inc"
#endif

int ErraSynthAudioProcessor::presetLibraryGeneration() noexcept
{
    return presetCache().generation.load();
}

void ErraSynthAudioProcessor::invalidatePresetLibraryCache()
{
    // Lives next to the scanner so the key it builds and the thing this throws
    // away cannot drift apart.  Only the key is cleared, not the entries: a
    // reader that gets in between will find a mismatched key and rescan, which
    // is correct, whereas clearing the entries would hand it an empty library.
    //
    //  The generation bump is what also disowns a scan that is already walking.
    //  Without it, that walk - which started before the preset being saved
    //  existed - would finish a moment later and publish a list missing it.
    auto& c = presetCache();
    const juce::ScopedLock sl (c.lock);
    c.key = juce::String();
    c.generation.fetch_add (1);
}

// Generated material gets its own folder rather than sharing Wavetables or
// Presets: it is the one kind of content the synth wrote on the user's behalf
// and the one kind a user may well want to sweep out in one go.
//
// SETTINGS' GENERATED row can point it somewhere else - a second, larger disk is
// the reason - and that is an *extra* answer, not a replacement: empty means the
// content tree's Generated\, which is what every build before the row existed
// used, so a settings file with no such key keeps behaving exactly as it did.
//
// The guard on a typed path is erraSynthContentDir()'s: a folder that exists is
// used, one whose parent exists is created, and one that is neither is ignored
// in favour of the default. The last case matters here more than there - a take
// that silently lands in a folder the user was not looking at is worse than a
// take that lands in the default one, because at least the default is findable.
const juce::File& ErraSynthAudioProcessor::generatedAudioDir()
{
    static juce::File dir;

    juce::File want;
    const juce::String typed = osui::UiSettings::get().generatedDir().trim();
    if (typed.isNotEmpty())
    {
        const juce::File candidate (typed);
        if (candidate.isDirectory() || candidate.getParentDirectory().isDirectory())
            want = candidate;
    }
    if (want.getFullPathName().isEmpty())
        want = erraSynthContentDir().getChildFile ("Generated");

    if (dir.getFullPathName() != want.getFullPathName())
        dir = want;
    if (! dir.isDirectory() && dir.getParentDirectory().isDirectory())
        dir.createDirectory();
    return dir;
}

// MIDI goes to its own folder, not into Generated\: that directory is where
// the AI-written clips land, and it fills fast - scores mixed into it were
// finding a needle in a waveform haystack. One folder per kind of content is
// also the rule the rest of the tree already follows (Samples, Wavetables,
// Presets), so this is less a new idea than the rule finally being applied to
// the newest kind of file the synth writes.
const juce::File& ErraSynthAudioProcessor::generatedMidiDir()
{
    static juce::File dir;
    const juce::File f = erraSynthContentDir().getChildFile ("MIDI");
    if (dir.getFullPathName() != f.getFullPathName())
        dir = f;
    if (! dir.isDirectory())
        dir.createDirectory();
    return dir;
}

// append-only breadcrumb trail for preset loads, so a crash that takes the
// process down still tells us which stage it reached
static void traceImport (const juce::String& what)
{
    static const juce::File log (juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                     .getChildFile ("ErraSynth").getChildFile ("import_trace.log"));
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

// Where the Serum 2 pack keeps its noise samples. Not under a `Noises` folder at
// the pack root - they sit in Samples/Factory Non-Tonal/Noises, as .flac. A
// trimmed-down pack may not carry the non-tonal folder, so Samples/ is the
// fallback: the basename index still finds whatever is actually there.
static juce::File serum2NoiseRoot (const juce::File& s2root)
{
    const juce::File noises = s2root.getChildFile ("Samples")
                                    .getChildFile ("Factory Non-Tonal")
                                    .getChildFile ("Noises");
    return noises.isDirectory() ? noises : s2root.getChildFile ("Samples");
}

// The converter marks a name that resolved to several files with a prefix in the
// same vector it reports missing ones in, so the count stays honest. Splitting
// them here keeps the two apart for the bar and the control port: "not found" and
// "found twice, refused" are different problems and want different fixes.
static void splitMissingRefs (const std::vector<std::string>& missing,
                              std::vector<juce::String>& outMissing,
                              std::vector<juce::String>& outAmbiguous)
{
    outMissing.clear();
    outAmbiguous.clear();
    const juce::String prefix (fxp2vital::kAmbiguousPrefix);
    for (const auto& m : missing)
    {
        const juce::String s (m);
        if (s.startsWith (prefix))
            outAmbiguous.push_back (s.substring (prefix.length()));
        else
            outMissing.push_back (s);
    }
}

// Serum 1 .fxp: VST2 preset with a zlib parameter block.
bool ErraSynthAudioProcessor::importFxp (const juce::File& f)
{
    ensureVitalReady();
    if (vital == nullptr)
        return failImport ("engine not ready");

    serum::Preset sp;
    if (! serum::parse (f, sp))
        return failImport ("not a readable .fxp");

    const juce::File& root = serumPresetsDir();
    // The reverse of the fallback the Serum 2 import gets, and the reason it is
    // here is the same one: a preset's reference is a path as the *authoring*
    // machine saw it, and that machine's library layout is not necessarily ours.
    // A Serum 1 pack authored after Serum 2 shipped can name its tables the way
    // the Serum 2 library stores them ("/FM/Dinosaurs.wav" for a file that sits
    // in "S2 Tables/Digital/"), and then nothing below Serum Presets/Tables
    // matches even though the file is on this disk. Measured over this machine's
    // 8657 Serum 1 refs: 15 of them, across 13 presets of one pack, resolve only
    // out of the Serum 2 Tables tree - and each name is unique there, so the
    // basename rung cannot land on the wrong table. The noise root comes along
    // for symmetry; today it rescues nothing.
    const juce::File& s2root = serum2PresetsDir();
    std::vector<std::string> missing, dropped;
    auto state = fxp2vital::convert (sp, root.getChildFile ("Tables"),
                                     root.getChildFile ("Noises"), &dropped, &missing,
                                     s2root.getChildFile ("Tables"),
                                     serum2NoiseRoot (s2root));
    traceImport ("  tables " + wavetableSummary (state["settings"]));
    lastImportNotes.clear();
    lastImportDropped.clear();
    lastImportMissing.clear();
    lastImportAmbiguous.clear();
    for (const auto& d : dropped) lastImportDropped.push_back (juce::String (d));
    splitMissingRefs (missing, lastImportMissing, lastImportAmbiguous);

    //  Serum has no concept of wasm modules, so the converter emits nothing for
    //  them - and loadControls() reads that silence as "reset to default", which
    //  zeroes every module parameter.  Same fill-in as loadPresetFile(): the rack
    //  keeps whatever it holds.  This path never went through the preset reader.
    keepUserModuleState (state, vital->getControls());

    bool ok = false;
    juce::String why;
    traceImport ("  engine load begin");
    try
    {
        if (auto* readVolume = playingReadVolume())
            state["settings"]["volume"] = readVolume->value();
        ok = vital->loadFromJson (state);
    }
    catch (const std::exception& e) { why = e.what(); ok = false; }
    catch (...) { why = "unknown exception"; ok = false; }
    traceImport ("  engine load end ok=" + juce::String (ok ? 1 : 0));

    if (! ok)
        return failImport ("engine rejected the converted preset"
                           + (why.isNotEmpty() ? ": " + why : juce::String()));

   #if ! ERRA_FX_ONLY
    {
        const juce::ScopedLock boundary (getCallbackLock());
        vital->restorePitch (false);
    }
   #endif
    vital->setPresetName (sp.name.isNotEmpty() ? sp.name : f.getFileNameWithoutExtension());
    lastPresetDir = f.getParentDirectory();
    refreshGui();

    // a preset names wavetables that ship outside it, so some may be absent here
    missingWavetables = (int)missing.size();
    // No file name in this line. The bar's preset field shows the name right
    // next to it, so the two used to say the same word side by side (reported
    // 2026-10-08). What is left is what the field cannot say: where the preset
    // came from, and what the import could not find. Anything that does need
    // the file name has it - the control port echoes `file` alongside this, and
    // the engine keeps it as the preset's own name.
    juce::String msg = "Serum 1";
    if (! missing.empty())
    {
        msg << "  [" << (int)missing.size() << " wavetable/sample ref(s) unresolved";
        if (! lastImportAmbiguous.empty())
            msg << " (" << (int)lastImportAmbiguous.size() << " ambiguous)";
        if (! lastImportMissing.empty() && root.getChildFile ("Tables").isDirectory())
            msg << ", closest: " << lastImportMissing.front();
        msg << "]";
    }
    return succeedImport (msg);
}

// Serum 2 .SerumPreset: XferJson container, zstd frame, CBOR body.
static fxp2vital::LibraryRoots serumImportRoots()
{
    // A preset names its wavetables and its noise sample.  Wavetables live under
    // the pack's Tables/.  The noise samples do NOT live directly under Samples/:
    // that folder is the whole sample browser (Factory/, Factory Non-Tonal/,
    // User/), and pointing the noise root at it indexed 847 files where only 214
    // are noises, so a reference resolved by file name could land on an
    // instrument sample.  They sit in Samples/Factory Non-Tonal/Noises, and
    // Serum 2's references are written relative to that folder - some of them
    // climbing out of it with ".." - which is what LibraryRoots::boundary bounds.
    // The samples a preset does not ship are in the Serum 1 library.
    const juce::File& s2root = ErraSynthAudioProcessor::serum2PresetsDir();
    const juce::File& s1root = ErraSynthAudioProcessor::serumPresetsDir();
    fxp2vital::LibraryRoots roots;
    roots.tables = s2root.getChildFile ("Tables");
    roots.noises = serum2NoiseRoot (s2root);
    roots.fallbackTables = s1root.getChildFile ("Tables");
    roots.fallbackNoises = s1root.getChildFile ("Noises");
    roots.boundary = s2root;
    traceImport ("  noise root " + roots.noises.getFullPathName());

    return roots;
}

struct ErraSynthAudioProcessor::SerumImport
{
    juce::File file;
    serum2::Ctx ctx;
    std::vector<std::string> missing;
    json state;
    std::unique_ptr<vital::Sample> prepared;
    std::unique_ptr<erra::PreparedTables> tables;
    juce::String error;
    ImportCallback complete;
    BankReview review;
    BankApproval approved;
    serum2::BankOffer offer;
    std::shared_ptr<std::atomic<bool>> claim;
    std::atomic<bool> ready { false };
    uint64_t epoch = 0;

    void read (const fxp2vital::LibraryRoots&, serum2::instrument::BankTrial*);
};

void ErraSynthAudioProcessor::SerumImport::read (const fxp2vital::LibraryRoots& roots,
                                                 serum2::instrument::BankTrial* trial)
{
    const auto& f = file;
    serum2::Patch patch;
    if (! serum2::parse (f, patch))
    {
        error = patch.error.isNotEmpty() ? patch.error : juce::String ("not a readable .SerumPreset");
        return;
    }
    // Conversion and rendering can overlap another instance or a live edit.
    vital::FFT<vital::WaveFrame::kWaveformBits>::ScopedScratch scratch;
    ctx = serum2::convert (patch, roots, &missing, trial);
    if (trial && trial->cancelled()) return;
    if (trial && trial->inspect)
    {
        offer = trial->offer;
        offer.file = file;
        offer.epoch = epoch;
        return;
    }
    if (approved && (! trial || trial->bytes == 0 || ! approved->sameCostAndLayer (trial->offer)))
    {
        error = "Sample bank changed or unavailable. Review this preset again.";
        return;
    }
    state = nlohmann::json::object();
    state["synth_version"] = "99999.9.9";   // same trick the .fxp path uses
    state["preset_name"] = f.getFileNameWithoutExtension().toStdString();
    state["preset_style"] = "";
    //  The header's author and description, which is the same pair of things a
    //  Serum 1 .fxp states in its fixed-width slots. They were written as empty
    //  strings here, so every Serum 2 preset arrived with both blank and the
    //  browser's author column and description line said nothing about a patch
    //  that had said both itself. Style is deliberately not taken from `tags`:
    //  those describe how a patch is built (Wavetable, Mono, Granular), not what
    //  it is for, which is the question the style column answers.
    state["author"] = patch.presetAuthor().toStdString();
    state["comments"] = patch.presetDescription().toStdString();
    state["settings"] = std::move (ctx.settings);
    if (! state["settings"].count ("wavetables"))
        state["settings"]["wavetables"] = nlohmann::json::array();
    if (! state["settings"].count ("modulations"))
        state["settings"]["modulations"] = nlohmann::json::object();
    if (! state["settings"].count ("sample"))
        state["settings"]["sample"] = nlohmann::json::object();
    if (! state["settings"].count ("lfos"))
        state["settings"]["lfos"] = nlohmann::json::array();

    // Build ordinary Serum 2 samples on the same worker as expanded banks.
    // The converter writes current-format PCM for both. Remove prepared PCM
    // before migrating controls so that migration never copies the entire bank.
    auto& settings = state.at ("settings");
    auto& sample = settings.at ("sample");
    if (sample.count ("zones") || sample.value ("length", 0) > 0)
    {
        const auto count = sample.count ("zones") ? sample.at ("zones").size() : size_t { 1 };
        prepared = std::make_unique<vital::Sample>();
        prepared->jsonToState (std::move (sample));
        settings.erase ("sample");
        if (count == 0 || prepared->zoneCount() != (int) count)
            throw std::runtime_error ("incomplete sample bank");
    }
    if (trial && trial->cancelled()) return;
    if (! settings.count ("frequency_shifter_on") || settings.count ("sub_octave"))
        state = LoadSave::updateFromOldVersion (std::move (state));

    const auto& sources = state.at ("settings").at ("wavetables");
    if (! sources.is_array() || sources.size() != vital::kNumOscillators)
        throw std::runtime_error ("incomplete Serum 2 wavetable set");
    tables = std::make_unique<erra::PreparedTables>();
    for (size_t i = 0; i < sources.size(); ++i)
    {
        if (trial && trial->cancelled()) return;
        // jsonToState already renders the converted wavetable.
        tables->slots[i].creator.jsonToState (sources.at (i));
    }
}

bool ErraSynthAudioProcessor::canQueueSerum2 (const juce::File& file) const
{
   #if ERRA_FX_ONLY
    juce::ignoreUnused (file);
    return false;
   #else
    return serum2::looksLikeSerum2 (file);
   #endif
}

void ErraSynthAudioProcessor::cancelBankTrial()
{
    ++bankEpoch_;
    if (auto job = std::move (queuedBank_))
    {
        auto callback = std::move (job->complete);
        if (! job->claim->exchange (true) && callback) callback (false, true);
    }
}

void ErraSynthAudioProcessor::requestSerum2 (const juce::File& file, ImportCallback done,
                                             std::shared_ptr<std::atomic<bool>> claim,
                                             BankReview review, BankApproval approved)
{
    if (! review && rejectPresetDuringWrite())
    {
        if (done) done (false, false);
        return;
    }
    if (approved && (approved->file != file || approved->epoch != bankEpoch_.load()
                     || approved->zones <= 0 || review))
    {
        if (done) done (false, true);
        return;
    }
    cancelBankTrial();
    if (! bankPool_) bankPool_ = std::make_unique<juce::ThreadPool> (1);
    auto job = std::make_shared<SerumImport>();
    job->file = file;
    job->complete = std::move (done);
    job->review = std::move (review);
    job->approved = std::move (approved);
    job->claim = claim ? std::move (claim) : std::make_shared<std::atomic<bool>> (false);
    job->epoch = bankEpoch_.load();
    const auto roots = serumImportRoots();
    queuedBank_ = job;
    if (! job->review) setImportMessage ("Preparing " + file.getFileNameWithoutExtension());
    // Only the larger sample budget is opt-in. Both paths use one worker per instance.
    const bool expand = juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_EXPERIMENTAL_BANKS", {}) == "1";
    const bool inspect = (bool) job->review;
    bankPool_->addJob ([this, job, roots, expand, inspect]
    {
        serum2::instrument::BankTrial trial;
        trial.expand = expand || inspect || job->approved;
        trial.inspect = inspect;
        trial.approved = job->approved.get();
        trial.cancelled = [this, &job] { return bankEpoch_.load() != job->epoch || job->claim->load(); };
        try
        {
            const auto modified = job->file.getLastModificationTime();
            if (job->approved && modified != job->approved->modified)
                job->error = "Preset changed. Review the sample bank again.";
            else if (! trial.cancelled())
                job->read (roots, &trial);
            if (inspect || job->approved)
            {
                job->offer.modified = modified;
                if (modified != job->file.getLastModificationTime())
                    job->error = "Preset changed during import.";
            }
        }
        catch (const std::exception& e) { job->error = juce::String (e.what()); }
        catch (...) { job->error = "Could not prepare Serum 2 preset"; }
        job->ready.store (true, std::memory_order_release);
        triggerAsyncUpdate();
    });
}

void ErraSynthAudioProcessor::finishBankTrial()
{
    if (! queuedBank_ || ! queuedBank_->ready.load (std::memory_order_acquire)) return;
    auto job = std::move (queuedBank_);
    auto done = std::move (job->complete);
    if (job->review)
    {
        if (! job->claim->exchange (true) && job->epoch == bankEpoch_.load() && ! moduleEditBusy())
            job->review (job->error.isEmpty() && job->offer.zones > 0
                         ? std::make_shared<const serum2::BankOffer> (job->offer) : nullptr);
        return;
    }
    if (job->claim->exchange (true))
    {
        setImportMessage ("Preset load cancelled");
        return;
    }
    if (job->epoch != bankEpoch_.load() || moduleEditBusy())
    {
        setImportMessage ("Preset load cancelled");
        if (done) done (false, true);
        return;
    }
    if (rejectPresetDuringWrite())
    {
        if (done) done (false, false);
        return;
    }
    bool ok = false;
    try
    {
        if (job->approved && job->error.isNotEmpty())
            failImport (job->error);
        else
        {
            const auto before = beginImport();
            ok = applySerumImport (*job);
            if (ok) commitImportedPreset (before);
        }
    }
    catch (...) { ok = failImport ("Could not finish Serum 2 import. Check the current patch."); }
    if (done) done (ok, false);
}

bool ErraSynthAudioProcessor::importSerum2 (const juce::File& f)
{
    SerumImport job;
    job.file = f;
    try { job.read (serumImportRoots(), nullptr); }
    catch (const std::exception& e) { return failImport (juce::String (e.what())); }
    catch (...) { return failImport ("Could not prepare Serum 2 preset"); }
    return applySerumImport (job);
}

bool ErraSynthAudioProcessor::applySerumImport (SerumImport& job)
{
    if (job.error.isNotEmpty()) return failImport (job.error);
    ensureVitalReady();
    if (! vital) return failImport ("engine not ready");
    const auto& f = job.file;
    auto& state = job.state;
    const auto& ctx = job.ctx;
    const auto& missing = job.missing;
    traceImport ("  tables " + wavetableSummary (state["settings"]));
    lastImportNotes.clear();
    lastImportDropped.clear();
    lastImportMissing.clear();
    lastImportAmbiguous.clear();
    for (const auto& n : ctx.notes) lastImportNotes.push_back (juce::String (n));
    for (const auto& d : ctx.dropped) lastImportDropped.push_back (juce::String (d));
    splitMissingRefs (missing, lastImportMissing, lastImportAmbiguous);
    if (! missing.empty())
        traceImport ("  missing refs " + juce::String ((int) missing.size()));

    //  Serum has no concept of wasm modules, so the converter emits nothing for
    //  them - and loadControls() reads that silence as "reset to default", which
    //  zeroes every module parameter.  Same fill-in as loadPresetFile(): the rack
    //  keeps whatever it holds.  This path never went through the preset reader.
    keepUserModuleState (state, vital->getControls());

    bool ok = false;
    juce::String why;
    traceImport ("  engine load begin");
    try
    {
        std::string detail;
        ok = vital->applyWithRollback (state, detail, job.prepared.get(), job.tables.get());
        why = juce::String (detail);
    }
    catch (const std::exception& e) { why = e.what(); ok = false; }
    catch (...) { why = "unknown exception"; ok = false; }
    traceImport ("  engine load end ok=" + juce::String (ok ? 1 : 0));

    if (! ok)
        return failImport ("engine rejected the converted preset"
                           + (why.isNotEmpty() ? ": " + why : juce::String()));

    vital->setPresetName (f.getFileNameWithoutExtension());
    lastPresetDir = f.getParentDirectory();

    missingWavetables = (int) missing.size();
    // As in importFxp: the name is in the preset field already, so this carries
    // only what the field cannot - the source and the damage.
    juce::String msg = "Serum 2";
    // ctx.notes holds four kinds of compromise and only one of them is
    // "unsupported" (see ImportReport.h for the vocabulary), so the old
    // "(n unsupported)" here was wrong four times out of five. The editor shows
    // the breakdown; this line only has to be honest about being a count.
    if (! ctx.notes.empty())
        msg += "   (" + juce::String ((int) ctx.notes.size()) + " mapping note(s))";
    if (! missing.empty())
        msg << "   [" << (int) missing.size() << " wavetable ref(s) unresolved"
            << (lastImportAmbiguous.empty()
                    ? juce::String()
                    : " (" + juce::String ((int) lastImportAmbiguous.size()) + " ambiguous)")
            << "]";
    refreshGui();
    return succeedImport (msg);
}

// a .vital preset goes straight in - the engine speaks that format natively
bool ErraSynthAudioProcessor::importVital (const juce::File& f)
{
    ensureVitalReady();
    if (vital == nullptr)
        return failImport ("engine not ready");

    std::string error;
    traceImport ("  engine loadFile begin");
    // loadPresetFile, not loadFromFile: same document, but it also pulls the
    // sample audio back in when the preset keeps it in a folder beside itself
    // (M3). For a preset that carries its samples inline the two are identical.
    errasynth::demo::Data demo;
    VitalEngine::Tags tags;
    const bool loaded = vital->loadPresetFile (f, error, &lastImportNotes, &lastImportDropped, &demo, &tags);
    traceImport ("  engine loadFile end ok=" + juce::String (loaded ? 1 : 0));
    if (! loaded)
        return failImport (error.empty() ? juce::String ("could not load .vital") : juce::String (error));

    lastPresetDir = f.getParentDirectory();
    refreshGui();
    // As in importFxp: the engine has just taken this file's name as the preset
    // name, so repeating it here is the same word twice on one bar. The
    // extension is read off the file rather than written as ".vital": this path
    // serves .errasynth too, and a status bar that renames the file it just
    // loaded is the kind of small lie that costs an hour later.
    return succeedImport (f.getFileExtension().toLowerCase(), std::move (demo), std::move (tags));
}

// dispatch on content, not on the extension: presets get renamed constantly
ErraSynthAudioProcessor::ImportState ErraSynthAudioProcessor::beginImport()
{
    // The last gesture may still be waiting for its settle timer. Keep that
    // edit reachable when the next operation is a preset change.
    if (isTimerRunning() && ! undoGestureActive_)
        timerCallback();

    //  A preset switch is one undo step. Measured on Serum 2: switching presets
    //  lands on the undo stack like any other edit, and undoing it comes back to
    //  the previous preset with its "modified" star intact. The baseline has to
    //  be read before the engine moves, and none of the import paths go through
    //  setControlValue(), so nothing else would take it.
    // Host writes can bypass editor history. Compare to the live patch even
    // if an older undo entry already exists.
    ImportState before;
    before.patch = snapshotNow (&before);
    if (undoHistory_.empty())
        undoHistory_.reset (before.patch);

    // Each path fills these in; clear them first so a .vital import - or a failed
    // one - cannot leave the previous preset's approximations on the record.
    lastImportNotes.clear();
    lastImportDropped.clear();
    lastImportMissing.clear();
    lastImportAmbiguous.clear();
    missingWavetables = 0;
    return before;
}

bool ErraSynthAudioProcessor::importPreset (const juce::File& f)
{
    if (rejectPresetDuringWrite()) return false;
    cancelBankTrial();
    if (! f.existsAsFile())
        return failImport ("file not found");

    traceImport ("start  " + f.getFileName());

    const auto before = beginImport();

    bool result = false;
    if (serum2::looksLikeSerum2 (f))
        result = importSerum2 (f);
    else if (f.hasFileExtension ("vital;errasynth"))   // .errasynth is the same state document, plainly written
        result = importVital (f);
    else
        result = importFxp (f);

    traceImport ("done   " + f.getFileName() + "  ok=" + juce::String (result ? 1 : 0));

    //  Only a landed import is a step; a failed one leaves the engine where the
    //  baseline already describes, and commit() would drop it as unchanged.
    if (result)
        commitImportedPreset (before);

    return result;
}

void ErraSynthAudioProcessor::commitImportedPreset (const ImportState& original)
{
    // Keep identity-based history, but do not dirty a project just because
    // reloading the same sound allocated a new sample bank.
    undoCheckClock_.store (ClockCheck::none);
    const auto& before = original.patch;
    ImportState current;
    auto& after = current.patch;
    after = snapshotNow (&current);
    lastImportChanged_ = ! original.sameEngine (current)
        || before.modules != after.modules || before.pattern != after.pattern
        || (before.sample != after.sample
            && (! before.sample || ! after.sample || ! before.sample->sameContent (*after.sample)));
    after.fromPreset = lastImportChanged_;
    if (! applyingUndoSnapshot_ && vital != nullptr)
    {
        // The host can change controls without adding an editor undo point.
        // Only a successful switch should update the state we return to.
        if (lastImportChanged_) undoHistory_.absorb (before);
        undoHistory_.commit (after);
    }
}

juce::VST2ClientExtensions* ErraSynthAudioProcessor::getVST2ClientExtensions()
{
    return wrapperType == wrapperType_VST && juce::PluginHostType().isReaper()
        ? &reaperPresetHost_ : nullptr;
}

juce::VST3ClientExtensions* ErraSynthAudioProcessor::getVST3ClientExtensions()
{
    return wrapperType == wrapperType_VST3 && juce::PluginHostType().isReaper()
        ? &reaperPresetHost3_ : nullptr;
}

void ErraSynthAudioProcessor::ReaperPresetHost3::setIHostApplication (Steinberg::FUnknown* app)
{
    mark = {};
    readingVolume = {};
   #if JUCE_WINDOWS
    stepSafety = {};
    writingPreset = {};
    audioStopped = {};
   #endif
   #if ERRA_FX_ONLY
    clockRouted = {};
   #endif
   #if ERRA_REAPER_HOST3
    void* raw = nullptr;
    if (app && app->queryInterface (erraReaper::IReaperHostApplication_iid, &raw) == Steinberg::kResultOk && raw)
    {
        auto host = Steinberg::owned (static_cast<erraReaper::IReaperHostApplication*> (raw));
       #if ! ERRA_FX_ONLY
        // REAPER can run audio with the transport stopped. A gap between
        // process calls, or a missing host function, cannot prove shutdown.
        audioStopped = [host]
        {
            auto running = reinterpret_cast<int (*) ()> (host->getReaperApi ("Audio_IsRunning"));
            return running && host->getReaperParent (3) && running() == 0;
        };
       #endif
       #if ERRA_FX_ONLY
        clockRouted = [host]
        {
            struct MediaTrack;
            auto* track = static_cast<MediaTrack*> (host->getReaperParent (1));
            const auto slot = reinterpret_cast<uintptr_t> (host->getReaperParent (6));
            if (! track || ! host->getReaperParent (3) || host->getReaperParent (2)
                || slot == 0 || slot >= 0x1000000)
                return false;
            auto info = reinterpret_cast<double (*) (MediaTrack*, const char*)> (host->getReaperApi ("GetMediaTrackInfo_Value"));
            auto enabled = reinterpret_cast<bool (*) (MediaTrack*, int)> (host->getReaperApi ("TrackFX_GetEnabled"));
            return info && enabled && info (track, "I_FXEN") == 1.0
                && enabled (track, static_cast<int> (slot) - 1);
        };
       #endif
        writingPreset = [host]
        {
            struct MediaTrack;
            struct TrackEnvelope;
            auto* track = static_cast<MediaTrack*> (host->getReaperParent (1));
            const auto slot = reinterpret_cast<uintptr_t> (host->getReaperParent (6));
            if (! track || ! host->getReaperParent (3) || host->getReaperParent (2)
                || slot == 0 || slot >= 0x1000000)
                return false;

            // Inspect existing lanes only. Never create an envelope or scan the
            // synth's parameter list. Touch/Latch may simply be playing back.
            auto count = reinterpret_cast<int (*) (MediaTrack*)> (host->getReaperApi ("CountTrackEnvelopes"));
            auto get = reinterpret_cast<TrackEnvelope* (*) (MediaTrack*, int)> (host->getReaperApi ("GetTrackEnvelope"));
            auto parent = reinterpret_cast<MediaTrack* (*) (TrackEnvelope*, int*, int*)> (host->getReaperApi ("Envelope_GetParentTrack"));
            auto state = reinterpret_cast<int (*) (TrackEnvelope*)> (host->getReaperApi ("GetEnvelopeUIState"));
            if (! count || ! get || ! parent || ! state) return false;

            const int fx = static_cast<int> (slot) - 1;
            for (int i = 0, n = count (track); i < n; ++i)
            {
                auto* lane = get (track, i);
                int owner = -1, parameter = -1;
                if (! lane || parent (lane, &owner, &parameter) != track || owner != fx || parameter < 0)
                    continue;
                const int flags = state (lane);
                if (flags >= 0 && (flags & 2) != 0)
                    return true;
            }
            return false;
        };
        stepSafety = [host]
        {
            struct ReaProject;
            struct MediaTrack;
            auto* project = static_cast<ReaProject*> (host->getReaperParent (3));
            auto* track = static_cast<MediaTrack*> (host->getReaperParent (1));
            auto current = reinterpret_cast<ReaProject* (*) (int, char*, int)> (host->getReaperApi ("EnumProjects"));
            auto mode = reinterpret_cast<int (*) (MediaTrack*)> (host->getReaperApi ("GetTrackAutomationMode"));
            auto global = reinterpret_cast<int (*) ()> (host->getReaperApi ("GetGlobalAutomationOverride"));
            if (project && current && current (-1, nullptr, 0) != project)
                return StepSafety::inactive;
            if (! project || ! current || ! track || host->getReaperParent (2) || ! mode || ! global)
                return StepSafety::retry;
            // A write can begin and end between UI ticks, even at the same value.
            // Only ordinary read modes are safe for a delayed step.
            const int over = global();
            const int effective = over == -1 ? mode (track) : over;
            return effective == 0 || effective == 1 ? StepSafety::ready : StepSafety::retry;
        };
        readingVolume = [host] (int index)
        {
            // REAPER track FX only. Never infer automation from a zero
            // control, the focused track, or another instance of this synth.
            struct ReaProject;
            struct MediaTrack;
            struct TrackEnvelope;
            auto* project = static_cast<ReaProject*> (host->getReaperParent (3));
            auto* track = static_cast<MediaTrack*> (host->getReaperParent (1));
            const auto slot = reinterpret_cast<uintptr_t> (host->getReaperParent (6));
            if (! project || ! track || host->getReaperParent (2) || slot == 0 || slot >= 0x1000000)
                return false;
            auto play = reinterpret_cast<int (*) (ReaProject*)> (host->getReaperApi ("GetPlayStateEx"));
            auto mode = reinterpret_cast<int (*) (MediaTrack*)> (host->getReaperApi ("GetTrackAutomationMode"));
            auto global = reinterpret_cast<int (*) ()> (host->getReaperApi ("GetGlobalAutomationOverride"));
            auto ident = reinterpret_cast<bool (*) (MediaTrack*, int, int, char*, int)> (host->getReaperApi ("TrackFX_GetParamIdent"));
            auto envelope = reinterpret_cast<TrackEnvelope* (*) (MediaTrack*, int, int, bool)> (host->getReaperApi ("GetFXEnvelope"));
            auto state = reinterpret_cast<int (*) (TrackEnvelope*)> (host->getReaperApi ("GetEnvelopeUIState"));
            if (! play || ! mode || ! global || ! ident || ! envelope || ! state || play (project) != 1)
                return false;
            const int overrideMode = global();
            const int effectiveMode = overrideMode == -1 ? mode (track) : overrideMode;
            // Trim/Read, Read, Touch and Latch still require playback without writing below.
            if (effectiveMode != 0 && effectiveMode != 1 && effectiveMode != 2 && effectiveMode != 4)
                return false;
            // Check the actual host parameter identifier as well as the
            // ordinal. Unsupported mappings fall back to normal preset recall.
            const int fx = static_cast<int> (slot) - 1;
            const auto ordinal = juce::String (index);
            const auto expected = ordinal + ":" + juce::String (juce::VST3ClientExtensions::convertJuceParameterId (ordinal));
            char id[128] {};
            if (! ident (track, fx, index, id, sizeof (id)) || expected != id)
                return false;
            auto* lane = envelope (track, fx, index, false);
            const int flags = lane ? state (lane) : -1;
            return flags >= 0 && (flags & 3) == 1;
        };
        // REAPER may defer its VST3 undo checkpoint until after a quick
        // close. Mark the owning project synchronously, without a gesture.
        mark = [host]
        {
            struct ReaProject;
            using MarkDirty = void (*) (ReaProject*);
            auto* project = static_cast<ReaProject*> (host->getReaperParent (3));
            if (project)
                if (auto fn = reinterpret_cast<MarkDirty> (host->getReaperApi ("MarkProjectDirty")))
                {
                    fn (project);
                    return true;
                }
            return false;
        };
    }
   #else
    juce::ignoreUnused (app);
   #endif
}

#if JUCE_WINDOWS
ErraSynthAudioProcessor::StepSafety ErraSynthAudioProcessor::deferredStepSafety() const
{
    jassert (juce::MessageManager::getInstance()->isThisTheMessageThread());
    if (wrapperType != wrapperType_VST3 || ! juce::PluginHostType().isReaper())
        return StepSafety::ready;
    return reaperPresetHost3_.stepSafety ? reaperPresetHost3_.stepSafety() : StepSafety::retry;
}
#endif

void ErraSynthAudioProcessor::notifyBridgeParameterEdit()
{
    // Ordinary writes retain their existing host gestures. While the host is
    // writing automation it owns the edit; do not raise a second dirty signal
    // or use the refusal check (which would change the history notice).
    if (wrapperType != wrapperType_VST3 || ! supportsPresetEdit()
        || ! juce::MessageManager::existsAndIsCurrentThread()) return;
   #if JUCE_WINDOWS
    if (reaperPresetHost3_.writingPreset && reaperPresetHost3_.writingPreset()) return;
   #endif
    notifyHostStateChange();
}

bool ErraSynthAudioProcessor::rejectPresetDuringWrite()
{
   #if JUCE_WINDOWS
    if (juce::MessageManager::existsAndIsCurrentThread() && reaperPresetHost3_.writingPreset
        && reaperPresetHost3_.writingPreset())
    {
        historyPendingAt_.store (0); // writing supersedes any earlier pending-edit notice
        presetWriteRefusedAt_.store (juce::jmax (1u, juce::Time::getMillisecondCounter()));
        return true;
    }
    presetWriteRefusedAt_.store (0);
   #endif
    return false;
}

juce::String ErraSynthAudioProcessor::presetWriteReason()
{
    return juce::SystemStats::getUserLanguage().startsWithIgnoreCase ("zh")
        ? juce::String::fromUTF8 ("正在写入自动化，结束后重按")
        : "Stop writing automation. Retry.";
}

vital::Value* ErraSynthAudioProcessor::playingReadVolume() const
{
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    if (! reaperPresetHost3_.readingVolume || ! mm || ! mm->isThisTheMessageThread())
        return nullptr;
    auto* volume = findBridge ("volume");
    if (! volume || ! reaperPresetHost3_.readingVolume (volume->getParameterIndex()))
        return nullptr;
    auto& controls = vital->getControls();
    auto it = controls.find ("volume");
    return it != controls.end() ? it->second : nullptr;
}

void ErraSynthAudioProcessor::notifyEditorPresetLoaded()
{
    if (! std::exchange (lastImportChanged_, false)) return;
    notifyEditorPresetChange();
}

void ErraSynthAudioProcessor::notifyEditorPresetChange()
{
    // Refresh the REAPER VST3 controller before marking the project dirty.
    // A preset recall must not write individual automation gestures.
    if (wrapperType == wrapperType_VST3 && juce::PluginHostType().isReaper())
        updateHostDisplay (juce::AudioProcessorListener::ChangeDetails{}.withProgramChanged (true));

    notifyHostStateChange();
}

std::uint32_t ErraSynthAudioProcessor::commitPatternEdit (bool presetRecall, bool soundChanged)
{
    auto saved = notePattern_.toString();
    const bool changed = saved != committedPattern_;
    if (! presetRecall && ! soundChanged && ! changed) return patternHistoryRevision();
    committedPattern_ = std::move (saved); // before any re-entrant host callback
    const auto ownRevision = changed ? ++patternHistoryRev_ : patternHistoryRevision();
    if (presetRecall) notifyEditorPresetChange();
    else notifyHostStateChange();
    return ownRevision;
}

void ErraSynthAudioProcessor::notifyHostStateChange()
{
    // A second, deferred VST3 notification can mark an intervening save
    // dirty again. Prefer the synchronous call when REAPER accepts it.
    if (reaperPresetHost3_.mark && reaperPresetHost3_.mark()) return;
    // Non-parameter state includes e.g. the wavetable, sample bank and demo.
    // VST2 only forwards program/parameter-info changes as UpdateDisplay.
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails{}
        .withNonParameterStateChanged (true)
        .withProgramChanged (wrapperType == wrapperType_VST));

    // REAPER VST2 refreshes its display but does not mark the project dirty.
    // Resolve this effect's own project at edit time, never the active tab.
    // https://www.reaper.fm/sdk/vst/vst_ext.php (Host Functions / Host Context)
    if (auto& host = reaperPresetHost_.callback)
    {
        constexpr auto extension = static_cast<juce::int32> (0xdeadbeef);
        constexpr auto context = static_cast<juce::int32> (0xdeadf00e);
        constexpr auto lookup = static_cast<juce::int32> (0xdeadf00d);
        struct ReaProject;
        auto* project = reinterpret_cast<ReaProject*> (host (extension, context, 3, nullptr, 0));
        if (project == nullptr) return;
        char name[] = "MarkProjectDirty";
        using MarkDirty = void (*) (ReaProject*);
        if (auto mark = reinterpret_cast<MarkDirty> (host (extension, lookup, 0, name, 0)))
            mark (project);
    }
}

bool ErraSynthAudioProcessor::loadFactoryDefaultPreset()
{
    if (rejectPresetDuringWrite()) return false;
    //  Automatic seeding only fills an EMPTY library. A library with a few
    //  presets the user collected - or with MATCH's reference .vital files - has
    //  no Default.errasynth at all, so DEF used to return silently and read as
    //  a dead button. Clicking the button is an explicit request for the
    //  factory patch, so give it a target when there is none. A Default the
    //  user wrote is still preferred: this only fills the gap.
    ensureFactoryPreset();

    const juce::File dir = erraSynthPresetsDir();
    juce::File def = dir.getChildFile ("Default.errasynth");

    if (! def.existsAsFile())
    {
        if (! dir.isDirectory() && dir.createDirectory().failed())
            return failImport ("could not create the preset folder for Default.errasynth");

        //  The same compiled-in bytes ensureFactoryPreset writes, so the file
        //  on disk and the one a fresh install gets cannot be two versions.
        if (def.replaceWithData (BinaryData::Default_errasynth,
                                 (size_t) BinaryData::Default_errasynthSize))
            invalidatePresetLibraryCache();
    }

    //  A read-only folder still gets a real answer instead of a click that
    //  does nothing: the bar shows this in the same place as a failed import.
    if (! def.existsAsFile())
        return failImport ("could not create Default.errasynth in " + dir.getFullPathName());

    return importPreset (def);
}

void ErraSynthAudioProcessor::ensureFactoryPreset()
{
    // Once per session.  The answer could only change if the user empties the
    // library while the plugin is loaded, and re-arming on the next load is
    // soon enough - while re-listing a folder on every preset menu click is not.
    static std::atomic<bool> done { false };
    if (done.exchange (true))
        return;

    // No engine, no GUI, no host: this is reached from the scanner, which the
    // control server's thread calls as well as the message thread.
    const juce::File dir = erraSynthPresetsDir();      // builds the tree if needed
    const juce::File target = dir.getChildFile ("Default.errasynth");

    if (target.existsAsFile())
        return;

    // Empty means no preset of any kind - not "no file called Default".  A user
    // who renamed ours, or imported their own, owns that library and does not
    // need seeding; this is also the case that shuts the door on the factory
    // patch coming back after it was deleted.
    //
    // Recursive, because the library itself is scanned recursively: a user who
    // files everything under Bass/ and Leads/ has a full library and an empty
    // top level, and a top-level-only check would drop a Default into it.
    // Editor startup only needs the first match. Leave the full walk to the index.
    for (const auto& entry : juce::RangedDirectoryIterator (dir, true, "*", juce::File::findFiles))
        if (hasPresetExtension (entry.getFile().getFileName()))
            return;

    if (! dir.isDirectory() && dir.createDirectory().failed())
        return;

    // The bytes are the accepted Default.errasynth, compiled in verbatim: the
    // file a release ships and the file the plugin writes cannot drift apart,
    // because there is only one of them.
    if (target.replaceWithData (BinaryData::Default_errasynth,
                                (size_t) BinaryData::Default_errasynthSize))
        invalidatePresetLibraryCache();
}

namespace
{
    //  A factory skin's content revision, or 0 when it names none.
    //
    //  Distinct from the file format's own "version" field, which says what shape
    //  the JSON is in and is refused when it is newer than the build. This one
    //  says how many times the shipped *tuning* has changed, and is only ever
    //  compared against the copy compiled into this binary.
    //
    //  Zero is the right default for a missing field: a file that predates the
    //  field is by definition older than anything this build ships, and a file
    //  written by the skin designer - which does not write this key - is the
    //  author's own, so letting the factory copy replace it is the one thing to
    //  be careful about. See the backup below.
    int skinRevision (const juce::String& jsonText)
    {
        return (int) juce::JSON::parse (jsonText).getProperty ("revision", 0);
    }

    juce::String factorySkinText()
    {
        return juce::String::fromUTF8 (BinaryData::NeuLight_erratheme,
                                       (int) BinaryData::NeuLight_errathemeSize);
    }
}

void ErraSynthAudioProcessor::ensureFactorySkin()
{
    // Once per session, and for the same reason ensureFactoryPreset is: the
    // answer cannot change except by the user emptying the folder while the
    // plugin is loaded, and re-arming on the next load is soon enough.
    static std::atomic<bool> done { false };
    if (done.exchange (true))
        return;

    const juce::File dir = erraSynthSkinsDir();
    const juce::File target = dir.getChildFile ("NeuLight.erratheme");

    // Keep the legacy NeuLight example on disk for existing users. Mist
    // and the other factory looks are also available from the binary.
    // A missing example is restored. Existing versioned factory files may
    // be upgraded, with a backup alongside the original.
    // Older designers did not write a revision. Preserve those user files.
    // Only replace an older revision after a successful backup.
    if (target.existsAsFile())
    {
        const int shipped = skinRevision (factorySkinText());
        const int onDisk  = skinRevision (target.loadFileAsString());

        if (onDisk <= 0 || onDisk >= shipped)
            return;

        //  copyFileTo rather than moveFileTo: the backup is a courtesy, and a
        //  courtesy that fails must not take the original with it.
        const auto stamp = juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S");
        const auto backup = target.getSiblingFile (target.getFileName() + ".bak-" + stamp);
        if (backup.exists() || ! target.copyFileTo (backup))
            return;
    }

    if (! dir.isDirectory() && dir.createDirectory().failed())
        return;

    // Verbatim from resources/skins/, so the file a release ships and the file
    // the plugin writes cannot drift: there is only one of them.
    target.replaceWithData (BinaryData::NeuLight_erratheme,
                            (size_t) BinaryData::NeuLight_errathemeSize);
}

namespace
{
    //  The stage the character is drawn into, in logical pixels: the 120x120
    //  window reduced by 6 on each side, less the 20px BPM strip along the
    //  bottom (ErraSynthEditor.cpp:24-26, 125-126).  A frame carries the stage
    //  and nothing else - the panel and the readout belong to the window, not
    //  to the character.
    constexpr int kMascotStageW     = 108;
    constexpr int kMascotStageH     = 88;
    constexpr int kMascotStageScale = 2;      // frames are delivered at 2x

    //  One frame's worth of geometry, character for character what
    //  MascotBody::paint computes.  bodyW / bodyH / eyeH / ground / lift are in
    //  logical units inside the stage.
    void paintCharacter (juce::Graphics& g, float bodyW, float bodyH, float eyeH,
                         float ground, float lift)
    {
        const float cx = (float) kMascotStageW * 0.5f;

        // Feet first, so the body sits on them rather than over them.
        g.setColour (osui::kAccentVoice.base.withAlpha (0.7f));
        {
            const float footW = bodyW * 0.26f;
            const float footY = ground - lift - 2.5f;
            g.fillRoundedRectangle (cx - bodyW * 0.30f - footW * 0.5f, footY, footW, 3.5f, 1.75f);
            g.fillRoundedRectangle (cx + bodyW * 0.30f - footW * 0.5f, footY, footW, 3.5f, 1.75f);
        }

        const juce::Rectangle<float> body (cx - bodyW * 0.5f,
                                           ground - lift - bodyH - 4.0f,
                                           bodyW, bodyH);
        g.setColour (osui::kAccentVoice.base);
        g.fillRoundedRectangle (body, bodyW * 0.34f);

        // The only expression there is: the eyes close as it lands.
        const float eyeW = bodyW * 0.17f;
        const float eyeY = body.getY() + bodyH * 0.30f;
        g.setColour (osui::kPageBg);
        g.fillRoundedRectangle (cx - bodyW * 0.20f - eyeW * 0.5f, eyeY, eyeW, eyeH, eyeW * 0.5f);
        g.fillRoundedRectangle (cx + bodyW * 0.20f - eyeW * 0.5f, eyeY, eyeW, eyeH, eyeW * 0.5f);
    }

    //  The two motions, again straight off the vector version: one beat of sine
    //  for the jump (zero on the beat, one halfway through) and a slow 3.5%
    //  breath for the idle.  hop / breath is the only thing that differs between
    //  the frames of a clip.
    void paintActiveFrame (juce::Graphics& g, float hop)
    {
        const float bodyH = (float) kMascotStageH * 0.46f * (0.86f + 0.20f * hop);

        paintCharacter (g,
                        (float) kMascotStageW * 0.42f * (1.0f + 0.16f * (1.0f - hop)),
                        bodyH,
                        bodyH * (0.09f + 0.17f * (1.0f - hop)),
                        (float) kMascotStageH - 5.0f,
                        hop * 10.0f);
    }

    void paintIdleFrame (juce::Graphics& g, float breath)
    {
        const float bodyH = (float) kMascotStageH * 0.46f * 0.86f * breath;

        paintCharacter (g,
                        (float) kMascotStageW * 0.42f * 1.16f,
                        bodyH,
                        bodyH * 0.19f,
                        (float) kMascotStageH - 5.0f,
                        0.0f);
    }

    //  Writes frames + manifest into `packDir`.  Best effort: a folder that
    //  cannot be created is left alone, and the built-in drawing covers for it
    //  (see MascotBody), which is why nothing here reports a failure the caller
    //  would have to decide about.
    void writeCharacterPack (const juce::File& packDir)
    {
        if (! packDir.isDirectory() && packDir.createDirectory().failed())
            return;

        const int pxW = kMascotStageW * kMascotStageScale;
        const int pxH = kMascotStageH * kMascotStageScale;

        struct StateJob { const char* dirName; int frames; bool active; };

        for (const StateJob job : { StateJob { "active", 8, true },
                                    StateJob { "idle",   8, false } })
        {
            const juce::File stateDir = packDir.getChildFile (job.dirName);

            if (! stateDir.isDirectory() && stateDir.createDirectory().failed())
                continue;

            juce::PNGImageFormat png;

            for (int i = 0; i < job.frames; ++i)
            {
                //  Frame *centres*, not frame starts.  Sampling at i/n would put
                //  the first frame exactly on the beat and the last one exactly
                //  on the next beat, so the clip would spend two frames at the
                //  bottom of the jump and none at the top.
                const double phase = ((double) i + 0.5) / (double) job.frames;

                juce::Image img (juce::Image::ARGB, pxW, pxH, true);

                {
                    juce::Graphics g (img);

                    //  Drawn in logical units through one transform, so the
                    //  geometry above is exactly the geometry the editor draws.
                    g.addTransform (juce::AffineTransform::scale ((float) kMascotStageScale));

                    if (job.active)
                        paintActiveFrame (g, std::sin ((float) phase
                                                       * juce::MathConstants<float>::pi));
                    else
                        paintIdleFrame (g, 1.0f + 0.035f * std::sin ((float) phase
                                                                     * juce::MathConstants<float>::twoPi));
                }

                const juce::File out = stateDir.getChildFile (
                                           juce::String (i).paddedLeft ('0', 2) + ".png");

                if (auto stream = std::unique_ptr<juce::FileOutputStream> (out.createOutputStream()))
                    png.writeImageToStream (img, *stream);
            }
        }

        //  The manifest.  This file is the one thing a user copies when they
        //  make their own character, so it is written out indented, with the
        //  keys spelled the way docs/MASCOT_FORMAT.md spells them - an example
        //  a human can read is the whole point of seeding one at all.
        juce::Array<juce::var> canvas;
        canvas.add (kMascotStageW);
        canvas.add (kMascotStageH);

        juce::DynamicObject::Ptr activeClip = new juce::DynamicObject();
        activeClip->setProperty ("dir", "active");
        {
            juce::DynamicObject::Ptr loop = new juce::DynamicObject();
            loop->setProperty ("unit", "beats");
            loop->setProperty ("value", 1);
            activeClip->setProperty ("loop", juce::var (loop.get()));
        }

        juce::DynamicObject::Ptr idleClip = new juce::DynamicObject();
        idleClip->setProperty ("dir", "idle");
        {
            juce::DynamicObject::Ptr loop = new juce::DynamicObject();
            loop->setProperty ("unit", "seconds");
            loop->setProperty ("value", 2.6);
            idleClip->setProperty ("loop", juce::var (loop.get()));
        }

        juce::DynamicObject::Ptr states = new juce::DynamicObject();
        states->setProperty ("active", juce::var (activeClip.get()));
        states->setProperty ("idle",   juce::var (idleClip.get()));

        juce::DynamicObject::Ptr root = new juce::DynamicObject();
        root->setProperty ("format", "erramascot");
        root->setProperty ("version", 1);
        root->setProperty ("name", "Default");
        root->setProperty ("author", "ErraSynth");
        root->setProperty ("description",
                           "The shipped character: the built-in drawing, baked into frames. "
                           "Copy this folder to make your own. See docs/MASCOT_FORMAT.md.");
        root->setProperty ("canvas", juce::var (canvas));
        root->setProperty ("states", juce::var (states.get()));

        packDir.getChildFile ("mascot.json")
               .replaceWithText (juce::JSON::toString (juce::var (root.get()), false) + "\n");
    }

    //  The manual, written next to the characters.  Not compiled in and not
    //  shown in a dialog: the user who wants to make a character is already
    //  going to be looking at this folder, and a folder with nothing in it
    //  teaches nobody anything.  Kept short enough to read in one screen -
    //  the long version is docs/MASCOT_AUTHORING.md, which only the source
    //  tree has.
    const char* const kMascotReadmeText = R"MASCOT(ErraSynth  ——  自己做一个小人（mascot）

这个文件夹里，每个子文件夹就是一个小人。
首次运行会铺进来 %SHIPPED%（删掉其中一个，它不会自己长回来；
把整个文件夹清空，下次启动会重新铺一遍）。

Default 是插件用代码画出来的 —— 画布跟你自己画的一样，最适合当模板复制。
其余几套是图片素材，风格可能和 Default 不同，也一样可以改。

换小人：右键点小人，选 Character，再选一个。不用重启。


【自己做】

1. 把 Default 整个复制一份，改成你想要的名字。
   文件夹名就是菜单里显示的名字。

2. 画一套帧，替换里面的 PNG：

   尺寸   画布 216 x 176 像素，透明背景
          角色宽 <= 112、高 <= 116
          落地那一帧，脚底离画布底边 8 像素

   命名   00.png  01.png  02.png  …
          扩展名之前必须全是数字，否则会被忽略

   active\   播放中 —— 跟着拍子跳，通常 8 张
   idle\     停着时 —— 慢慢呼吸，这个文件夹必须有
             （只做 idle 也能跑：播放时也用它的图）

3. 放回这个文件夹，右键切换，当场生效。

   不想导出 8 个文件？把一拍的帧横着拼成一张图也行：

     active.png   8 格横排，每格 216 x 176
     idle.png     4 格横排

   再把 mascot.json 里对应的那段换成（另一个状态照这个写）：

     "active": { "source": "sheet", "file": "active.png",
                 "cols": 8, "rows": 1,
                 "loop": { "unit": "beats", "value": 1 } }

   格子按阅读顺序排：先左到右，再上到下。每格必须正好是画布的整数倍
   （216 x 176 就是 2 倍）。cols / rows 必须是整数，写 8.0 或 true 都不行。

mascot.json 平时不用动。菜单里显示的是**文件夹名**，所以改名就改文件夹名。
（json 里的 "name" 只给 validate / preview 显示用，不影响菜单。）


【自查】

插件装好后，安装目录下有个 tools\mascot\（绿色便携包是发布目录里的同一份）。
用 Python 3 跑，不需要装任何额外的库：

  python "安装目录\tools\mascot\validate.py" "这个文件夹\你的角色"
  python "安装目录\tools\mascot\preview.py"  "这个文件夹\你的角色"

validate 会说哪里不合规 —— 帧尺寸不一致会点名第几张。
preview 会在角色文件夹里生成 preview.html，双击就看见它动起来，
还能拖 BPM、逐帧看，确认每一张真的都被播到。


【两点容易踩的】

· 画布不是正方形（108 x 88），因为窗口底部有一条 BPM 字条。
  按方图导出不会报错，但左右会留空，角色显得小。

· 跳跃要画进帧里 —— 引擎不帮你抬、不帮你变形，它只负责挑第几张。
  你画成什么样，它就跑成什么样。
)MASCOT";

    //  `shipped` is the list of characters this install carries, already spelled
    //  for a reader ("Default / Pip").  Passed in rather than worked out here so
    //  this stays a function about writing one file, and so the answer comes from
    //  the place that had to determine it anyway.  Substituted rather than
    //  concatenated because the sentence has to stay readable in the source -
    //  %SHIPPED% is visible where it sits, a string built from three pieces is
    //  not.
    void writeMascotReadme (const juce::File& rootDir, const juce::String& shipped)
    {
        const juce::File readme = rootDir.getChildFile ("README.txt");

        if (readme.existsAsFile())
            return;

        readme.replaceWithText (juce::String::fromUTF8 (kMascotReadmeText)
                                    .replace ("%SHIPPED%", shipped));
    }
} // namespace

void ErraSynthAudioProcessor::ensureFactoryMascot()
{
    // Once per session, and for the same reason the other two are: the answer
    // can only change if the user empties the folder while the plugin is
    // loaded, and re-arming on the next load is soon enough.  The flag is
    // exchanged *first*, because erraSynthMascotsDir() calls back in here.
    static std::atomic<bool> done { false };
    if (done.exchange (true))
        return;

    const juce::File dir = erraSynthMascotsDir();

    if (! dir.isDirectory() && dir.createDirectory().failed())
        return;

    //  Which characters this install carries, worked out first and used twice:
    //  the readme names them, and the seeding below copies them.  Determined
    //  before the readme is written because the file that says "these are the
    //  ones you got" has to be written by whoever knows the answer.
    //
    //  A folder counts as a character only if it carries a mascot.json, so a
    //  stray directory in the shipped tree is neither named in the readme nor
    //  copied into the user's folder.
    juce::Array<juce::File> packs;
    {
        const juce::File factory = erraSynthFactoryMascotsDir();

        if (factory.isDirectory())
        {
            factory.findChildFiles (packs, juce::File::findDirectories, false);

            //  Backwards, because remove() shifts everything after the index.
            for (int i = packs.size(); --i >= 0;)
                if (! packs[i].getChildFile ("mascot.json").existsAsFile())
                    packs.remove (i);
        }
    }

    //  The readme goes down before the "is this library in use" test below, and
    //  that is deliberate: it is for whoever opens this folder, and the user who
    //  has already drawn a character is exactly the one who might come back to
    //  it for a detail.  It is also the one thing here that *is* restored - a
    //  missing manual is a missing manual, not a statement about the library.
    {
        //  Default is listed whether or not this install ships it, because it is
        //  in the folder by the time anyone reads this either way (drawn below),
        //  and a readme that named only the shipped packs would leave unexplained
        //  the one character everybody copies.
        juce::StringArray names;
        names.add (osui::mascot::kDefaultPackName);

        for (const auto& pack : packs)
            if (! pack.getFileName().equalsIgnoreCase (osui::mascot::kDefaultPackName))
                names.add (pack.getFileName());

        writeMascotReadme (dir, names.joinIntoString (" / "));
    }

    //  Any character folder at all means the folder is in use - a user who drew
    //  one, or renamed ours, owns it and does not need seeding.  This is also
    //  what makes deleting one of the shipped characters a real deletion rather
    //  than something that comes back next launch.
    {
        juce::Array<juce::File> existing;
        dir.findChildFiles (existing, juce::File::findDirectories, false);

        if (! existing.isEmpty())
            return;
    }

    //  Default first, and always drawn rather than shipped: it is the one the
    //  readme points at when it says "copy this folder and rename it", and the
    //  one thing an install that carries no characters still has to end up with.
    //  A release that ships characters of its own adds them below; a hand-built
    //  tree, or an older package, is left with exactly the one character it had
    //  before this existed.
    writeCharacterPack (dir.getChildFile (osui::mascot::kDefaultPackName));

    //  Then the characters this build carries.  Whole folders, copied one at a
    //  time so a character cannot arrive as a mascot.json with no frames - the
    //  loader reads a short pack as a broken one and drops to the built-in
    //  vector, which would look like "the shipped character is blank" rather than
    //  like a copy that did not finish.
    //
    //  Skipping an existing target cannot normally fire: this whole block is only
    //  reached when the library was empty.  It is here so that moving this call
    //  to somewhere less exclusive stays safe.
    for (const auto& pack : packs)
    {
        const juce::File target = dir.getChildFile (pack.getFileName());

        if (! target.exists())
            pack.copyDirectoryTo (target);
    }
}

//  A .vital written by this build has always been unopenable in real Vital, and
//  the reason is one string in the JSON.
//
//  The engine stamps every preset it saves with `synth_version` from
//  ProjectInfo::versionString, which this fork points at a sentinel:
//  "99999.9.9" (Source/vital_compat/JuceHeader.h).  That is deliberate on our
//  side - the fork's own loader opens with
//
//      if (compareFeatureVersionStrings(version, ProjectInfo::versionString) > 0)
//        return false;
//
//  so the sentinel makes "this preset came from a newer build" unreachable for
//  files we wrote.  Vital itself runs exactly the same check (load_save.cpp,
//  LoadSave::jsonToState), so a real Vital reads 99999.9.9, decides the preset
//  is from the future and returns false: the file does not load at all.  It is
//  not a parse error and not a missing field - the loader never gets that far.
//
//  So the export path rewrites the string to 1.0.6, the upstream Vital this
//  engine forked from (vital-src/plugin/JuceLibraryCode/JuceHeader.h).  That
//  number is chosen, not copied:
//
//    * compareFeatureVersionStrings() only looks at major.minor, so "1.0" is
//      accepted by 1.0.6 (equal) and by 1.5.5 (older than it) alike;
//    * every migration in LoadSave::updateFromOldVersion() is gated below
//      0.9.0 (highest threshold in that function), so a 1.0.6 stamp triggers no
//      migration in any Vital that can open the file - our settings are read as
//      written instead of being re-interpreted as an older encoding.
//
//  .errasynth keeps the sentinel: it is our own format and nothing else reads
//  it.
static bool stampVitalVersionForForeignHosts (const juce::File& file)
{
    const juce::String text = file.loadFileAsString();
    const juce::String key ("\"synth_version\":\"");
    const int at = text.indexOf (key);
    if (at < 0)
        return false;

    const int from = at + key.length();
    const int to = text.indexOfChar (from, '"');
    if (to <= from)
        return false;

    return file.replaceWithText (text.substring (0, from) + "1.0.6" + text.substring (to));
}

#if ! ERRA_FX_ONLY
juce::Result ErraSynthAudioProcessor::savePresetCopyWithProjectDemo (const juce::File& out,
                                                                     std::uint32_t expectedPatternRevision,
                                                                     std::uint64_t expectedEditEpoch)
{
    using Result = juce::Result;
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    if (! mm || ! mm->isThisTheMessageThread() || ! vital)
        return Result::fail ("Save a DEMO copy from the instrument editor.");
    const auto stale = [&] {
        return notePatternRevision() != expectedPatternRevision || previewEditEpoch() != expectedEditEpoch;
    };
    constexpr auto changed = "PROJECT or the sound changed. Check both and save again.";
    if (stale()) return Result::fail (changed);
    if (out == juce::File() || ! out.hasFileExtension ("errasynth")
        || out.getFileNameWithoutExtension().trim().isEmpty() || out.getFileName().containsChar (':'))
        return Result::fail ("Choose a new .errasynth filename.");
    if (out.exists() || out.isSymbolicLink())
        return Result::fail ("That name is taken. Choose a new file to keep the original.");
    if (! out.getParentDirectory().isDirectory())
        return Result::fail ("Choose an existing folder for the new preset.");

    try
    {
        // One pass at the current tempo. The published copy is already sorted
        // by the swung note starts, including edits made in reverse time order.
        const auto pattern = noteSequencer_.lastPublished();
        const auto host = uiBpm();
        const double bpm = host > 0. ? host : internalBpm();
        if (! std::isfinite (bpm) || bpm < 20. || bpm > 300.)
            return Result::fail ("A DEMO needs a tempo between 20 and 300 BPM.");
        if (pattern.count <= 0) return Result::fail ("Add notes to PROJECT before saving a DEMO.");
        if (pattern.count > pattern.kMaxNotes || pattern.length != pattern.clampedLength()
            || ! std::isfinite (pattern.swing) || pattern.swing != pattern.clampedSwing())
            return Result::fail ("Check the PROJECT note count, length and swing.");
        const int micros = juce::roundToInt (60000000. / bpm);
        if (std::int64_t (micros) * pattern.length > 60000000LL * pattern.kPpq)
            return Result::fail ("Shorten PROJECT to 60 seconds or less, including trailing rests.");
        int ends[128] {};
        for (int i = 0; i < pattern.count; ++i)
        {
            const auto& n = pattern.notes[i];
            if (n.pitch < 0 || n.pitch > 127 || ! std::isfinite (n.velocity)
                || n.velocity < 0.f || n.velocity > 1.f
                || ! juce::MidiMessage::noteOn (1, n.pitch, n.velocity).isNoteOn())
                return Result::fail ("Check PROJECT pitches and raise any zero MIDI velocities.");
            if (n.start < 0 || n.start >= pattern.length || n.length < 1 || n.length > pattern.length
                || pattern.noteEndTicks (n) > pattern.length)
                return Result::fail ("Fit all notes inside the PROJECT loop, including swing.");
            // JUCE would silently truncate an overlapping note at the retrigger.
            if (pattern.noteStartTicks (n) < ends[n.pitch])
                return Result::fail ("Separate overlapping notes of the same pitch in PROJECT.");
            ends[n.pitch] = pattern.noteEndTicks (n);
        }

        // Validate through the actual loader and the live player before any
        // file exists. Do not replace demo_, even temporarily, during capture.
        auto candidate = std::make_shared<PresetDemo>();
        {
            juce::MemoryOutputStream midi (candidate->smf, false);
            if (! errasynth::writePatternMidiStream (pattern, midi, micros))
                return Result::fail ("Could not encode the PROJECT notes.");
        }
        json check;
        errasynth::demo::encode (check, candidate);
        const auto demo = errasynth::demo::decode (check);
        if (! demo || demo->pattern.count != pattern.count || demo->pattern.length != pattern.length)
            return Result::fail ("This PROJECT cannot be replayed as a DEMO.");
        if (pattern.wheel.count)
        {
            errasynth::PatternWheel checkWheel;
            if (demo->projectWheel (checkWheel) != PresetDemo::WheelCopy::available || ! (checkWheel == pattern.wheel))
                return Result::fail ("Could not preserve every PROJECT mod wheel point.");
        }
        if (! errasynth::demo::Live::bounded (*demo, 8000)) // minimum supported preview rate
            return Result::fail ("Reduce the number of simultaneous or closely spaced DEMO notes.");

        // The portable snapshot path embeds every sample and names only the
        // serialized copy. No rename, live demo change, or sidecar to roll back.
        juce::String unused;
        const auto text = serialisePreset (*vital, {}, unused, nullptr, out.getFileNameWithoutExtension(), demo);
        if (stale()) return Result::fail (changed);
        if (! preset_assets::AssetWriter::publishNew (out, text.toRawUTF8(), text.getNumBytesAsUTF8()))
            return Result::fail ("Choose a new name in a writable folder that supports hard links.");
    }
    catch (...) { return Result::fail ("Could not create the DEMO copy."); }
    invalidatePresetLibraryCache();
    return Result::ok();
}
#endif

bool ErraSynthAudioProcessor::savePreset (const juce::File& f){
    if (vital == nullptr)
        return failImport ("engine not ready");
    if (f == juce::File())
        return false;

    // .vital goes through the engine's own writer, which also sets the preset
    // name and remembers the file so a later save can go back to it. .errasynth
    // is the same state document written plainly: a patch you can read, diff
    // and commit, which is the whole reason it exists alongside .vital.
    // .fxp is the Serum 1 format, assembled by hand from the live state - see
    // FxpExporter.h for what survives the trip and what is approximated.
    juce::File out = f;
    if (! f.hasFileExtension ("errasynth") && ! f.hasFileExtension ("fxp"))
        out = f.withFileExtension ("vital");

    bool ok = false;
    // Set by the .fxp path when the table needs a word of its own: where it was
    // written, or why it was not. Empty is the normal case and says nothing.
    juce::String tableNote;
    if (out.hasFileExtension ("fxp"))
    {
        // Collect everything the exporter reads straight off the engine: the
        // control map is the whole 785-name live state, the connection bank is
        // the same list the matrix UI shows, and LFO shapes come off the
        // LineGenerators the curve editor draws from.
        vital2fxp::Input in;
        for (const auto& entry : vital->getControls())
            if (entry.second != nullptr)
                in.controls[entry.first] = entry.second->value();

        for (const auto& link : modulationLinks())
            in.modulations.push_back ({ link.slot, link.source, link.destination,
                                        link.amount, link.bipolar, link.bypassed });

        for (int i = 0; i < vital::kNumLfos; ++i)
        {
            vital2fxp::LfoShape shape;
            if (auto* line = vital->getLfoSource (i))
            {
                const int n = line->getNumPoints();
                for (int p = 0; p < n; ++p)
                {
                    const auto pt = line->getPoint (p);
                    shape.x.push_back (pt.first);
                    shape.y.push_back (pt.second);
                    shape.power.push_back (line->getPower (p));
                }
            }
            in.lfoShapes.push_back (std::move (shape));
        }

        // ---- the wavetables, written where Serum will look for them ----------
        // A Serum .fxp names its tables by path, never by content (FxpImporter.h
        // reads the three 512-byte slots). Measured over this machine's 3689
        // Serum presets: 2669 of them are filled, and all but two are a path
        // *relative to Serum Presets/Tables* - "Analog/Basic Shapes.wav" - while
        // Tables/ itself holds no .wav at the root, only subfolders. So the bare
        // `table name.wav` this used to write resolved nowhere, every time, and
        // Serum opened the patch on its default table.
        //
        // The engine's table is a generator description with no file behind it,
        // so the export makes one. serumPresetsDir() decides where:
        //   * a Serum library is installed -> <Serum Presets>/Tables/ErraSynth/,
        //     referenced as "ErraSynth/<name>.wav": relative, so the pair can be
        //     moved to another machine inside the library and still resolve;
        //   * no library -> "ErraSynth Tables/" beside the .fxp, referenced by
        //     absolute path (Serum takes those too: 21 of the library's own
        //     noise references are absolute).
        // Keep the old preset and all of its assets intact on any failure.
        preset_assets::AssetWriter assets;
        {
            juce::File tableDir;
            bool refIsAbsolute = false;
            const juce::File& serumRoot = serumPresetsDir();
            if (serumRoot.isDirectory())
            {
                tableDir = serumRoot.getChildFile ("Tables").getChildFile ("ErraSynth");
            }
            else
            {
                tableDir = out.getParentDirectory().getChildFile ("ErraSynth Tables");
                refIsAbsolute = true;
            }

            juce::String refOf[2];

            for (int slot = 0; slot < 2; ++slot)
            {
                auto* t = vital->getWavetable (slot);
                if (t == nullptr)
                    continue;

                const juce::String fileName =
                    errawt_export::fileNameFor (t->getName(), slot) + ".wav";
                juce::File wav;
                juce::String why;
                if (! errawt_export::writeSerumTableWav (assets, tableDir.getChildFile (fileName), *t, wav, why))
                    return failImport ("table not written: " + why);

                // The leading separator is part of the format, not style noise:
                // 295 of the 304 filled osc-A slots sampled from the installed
                // library start with '/', the other 9 are bare names (which are
                // exactly the ones that never resolve, since Tables/ has no .wav
                // at its root).  Writing a bare relative path is how the first
                // attempt at this shipped, and Serum silently kept its default
                // table for every export - the reference read back fine, it was
                // simply never matched.
                refOf[slot] = refIsAbsolute ? wav.getFullPathName()
                                            : "/ErraSynth/" + wav.getFileName();
                if (refOf[slot].getNumBytesAsUTF8() > 511)
                    return failImport ("Serum wavetable path exceeds 511 UTF-8 bytes.");
                traceImport ("  table " + juce::String (slot == 0 ? "A" : "B")
                             + " -> " + refOf[slot]);
            }

            in.wavetableRefA = refOf[0];
            in.wavetableRefB = refOf[1];

            if (refIsAbsolute)
                tableNote = "table beside the preset (no Serum library)";
        }

        in.programName = out.getFileNameWithoutExtension();

        // ---- what the preset says about itself -------------------------------
        // The .fxp container carries exactly two metadata strings: an author
        // slot at 0x49A0 and one free-text slot at 0x49D0. The free-text slot
        // is 64 bytes wide on disk and 62 usable - 20 Chinese characters.
        //
        // It is Serum's category column, but what the library actually puts
        // there is advice, not taxonomy: "Turn off the filter fx and reverb to
        // use", "Adjust the chorus fx mix to your liking!", "It's time to
        // shred". 2366 of 2373 presets fill it. So what crosses into Serum is
        // the FIRST LINE of the preset's own notes, clipped on a character
        // boundary; the whole note stays in the document under "comments",
        // which is what the browser reads and what .errasynth/.vital
        // round-trip through the engine's save_info.
        //
        // Empty notes leave the defaults alone. "ErraSynth" / "Init" is what has
        // been shipping and is known to load, and inventing text the user never
        // wrote is worse than a dull one.
        if (const auto author = vital->getAuthor().trim(); author.isNotEmpty())
            in.author = author;
        {
            constexpr int kSerumTextBytes = 62;

            juce::String note = vital->getComments().trim();
            const int lineBreak = note.indexOfAnyOf ("\r\n");
            if (lineBreak >= 0)
                note = note.substring (0, lineBreak).trim();

            while (note.isNotEmpty() && note.getNumBytesAsUTF8() > kSerumTextBytes)
                note = note.dropLastCharacters (1);

            if (note.isNotEmpty())
                in.notes = note;
        }

        juce::MemoryBlock data;
        juce::String error;
        if (! vital2fxp::build (in, data, error))
            return failImport (error.isEmpty() ? juce::String ("fxp build failed") : error);

        if (! out.getParentDirectory().exists())
            out.getParentDirectory().createDirectory();
        ok = assets.publish (out, data.getData(), data.getSize());
    }
    else if (out.hasFileExtension ("errasynth"))
    {
        if (! out.getParentDirectory().exists())
            out.getParentDirectory().createDirectory();

        // The rename has to happen *before* the state is serialised: preset_name
        // is one of the fields stateToString() writes, so setting it afterwards
        // stamps the document with whatever preset was loaded when it was saved.
        // That is how the first save used to land in the library under the
        // previous preset's name - and why the menu then showed two entries with
        // one name.  If the write fails, put the name back: a name with no file
        // behind it is worse than the old one.
        const juce::String previous = vital->getPresetName();
        vital->setPresetName (out.getFileNameWithoutExtension());

        // M3. Two or more zones and the audio does not go inside the document:
        // it becomes <name>_samples/ beside it, and this file keeps a reference.
        // The rule is a count (Source/PresetAssets.h says why a count and not a
        // size), which is also why PresetBar::startSave can ask about it before
        // we get here - the question is answerable from the zone table alone.
        //
        // A failure to fold is not a failure to save. `text` then holds the
        // whole-table document, which is exactly what this path wrote before
        // M3 existed, and the note says so on the status bar.
        juce::String assetNote;
        preset_assets::AssetWriter assets;
        const auto text = serialisePreset (*vital, out, assetNote, &assets, {}, presetDemo());
        ok = assets.publish (out, text.toRawUTF8(), text.getNumBytesAsUTF8());

        if (! ok)
            vital->setPresetName (previous);
        else if (assetNote.isNotEmpty())
            tableNote = "samples left inside the preset (" + assetNote + ")";
    }
    else
    {
        ok = vital->saveToFile (out);

        //  The same rule as the .errasynth branch, applied after the fact: the
        //  engine's writer has no notion of user modules, so the keys are still
        //  in the file it just wrote.  Before the version stamp, so a failure
        //  here is reported as what it is rather than as a bad stamp.
        if (ok && ! stripUserModuleKeysFromFile (out))
            return failImport ("could not drop module settings from " + out.getFileName());

        //  A .vital we hand to someone else has to be loadable by *their*
        //  Vital, and the engine stamps it with a version string no real Vital
        //  will accept - see stampVitalVersionForForeignHosts() below.
        if (ok && ! stampVitalVersionForForeignHosts (out))
            return failImport ("could not stamp a Vital-loadable version into " + out.getFileName());
    }

    if (! ok)
        return failImport ("could not write " + out.getFileName());

    // A saved preset is a new file in the library, and the browser is usually
    // opened right after saving.  Nothing else in this change can see a file
    // appear inside an unchanged root, so this is the one place that says so.
    invalidatePresetLibraryCache();

    lastPresetDir = out.getParentDirectory();
    lastImportOk = true;
    // savePreset has just named the preset after this file (see the
    // setPresetName above), so the name is in the field already. The one word
    // left here is the verb - it is the only thing the field cannot say.
    // The .fxp path may add one clause about its table: where it went when that
    // is not the Serum library, or why there is none. Nothing otherwise.
    setImportMessage (tableNote.isEmpty() ? juce::String ("saved")
                                          : juce::String ("saved  " + tableNote));
    refreshGui();
    return true;
}

juce::String ErraSynthAudioProcessor::loadSampleFile (const juce::File& wav,
                                                      const juce::String& name,
                                                      int zoneIndex)
{
    //  Swapping a zone's sample is an edit like any other and it is part of the
    //  project blob, so the snapshot already carries it. Bracketed for the whole
    //  body: the refusals below all leave early, and none of them changed
    //  anything for commit() to keep.
    UndoScope undoScope (*this);

    //  Every refusal leaves through here, and that is the point of it. The
    //  returned string reaches the callers that check it - the AI chain, the
    //  control server - but the two file-drop doors ignore it, so a refused drop
    //  used to be a drop that did nothing at all, with the reason sitting in a
    //  value nobody read. lastImportMessage is the one place every kind of
    //  caller already shares, and the status bar follows it, so a refusal that
    //  is not silent costs nothing here and is the difference between "it did
    //  not work" and "it did not work because the file is 54 seconds long".
    auto refuse = [this] (juce::String reason)
    {
        lastImportOk = false;
        setImportMessage (reason, true, ImportKind::failed);
        return reason;
    };

    if (vital == nullptr)
        return refuse ("the engine is not ready");

    vital::Sample* sample = vital->getSample();
    if (sample == nullptr)
        return refuse ("this build has no sample oscillator");

    //  Refused rather than folded onto the last row. Which rows exist is the
    //  engine's, and the zone map is the only door that adds one - a caller
    //  naming a zone it does not have is a caller working from a stale count,
    //  and silently writing the wrong zone is the one outcome it cannot debug.
    if (zoneIndex >= sample->zoneCount())
        return refuse ("no zone " + juce::String (zoneIndex + 1) + " in this sample");

    if (! wav.existsAsFile())
        return refuse ("the generated file is gone: " + wav.getFileName());

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (wav));
    if (reader == nullptr)
        return refuse ("could not read the generated audio");

    //  The engine's own ceiling, in samples - and the reason this is a refusal
    //  where it used to be a silent cut. Sample::setZoneSample clamps to 1764000
    //  samples (40 s at 44.1k) and reports nothing; the fork's own note says the
    //  interface "still cannot say it happened". What sat here instead was a
    //  400 s entry ceiling, ten times the engine's, so anything longer arrived
    //  as its own first 40 seconds with nothing said about the rest. A clip
    //  whose tail is missing is a clip the user reports as "the end is gone",
    //  and a clamp explains that at no point after it happens.
    //
    //  The clamp is on the sample *count*, not the seconds, so this compares
    //  counts: a 96 kHz file reaches the ceiling three times sooner than the
    //  44.1 kHz one this figure was picked for.
    static constexpr juce::int64 kMaxZoneSamples = 1764000;

    if (reader->lengthInSamples > kMaxZoneSamples)
        return refuse ("longer than the sampler holds: " + juce::String (reader->lengthInSamples)
                       + " samples / "
                       + juce::String ((double) reader->lengthInSamples / reader->sampleRate, 1)
                       + " s, the limit is " + juce::String (kMaxZoneSamples) + " samples");

    const int length = (int) reader->lengthInSamples;
    if (length <= 0)
        return refuse ("the generated audio is empty");

    juce::AudioBuffer<float> buffer ((int) juce::jmax (1u, reader->numChannels), length);
    reader->read (&buffer, 0, length, 0, true, true);

    //  Where the clip goes. -1 is a plain load, and a plain load has always
    //  meant zone 0: setZoneSample(0, ...) is exactly what loadSample forwarded
    //  to, so that path is unchanged to the byte.
    //
    //  The hand-off is the same one too. setZoneSample publishes through the
    //  same publishBank loadSample used, with the same "this is a new clip"
    //  flag, so Sample::getVersion still moves and the editor's new-file branch
    //  still fires. It also carries the selection to the zone it wrote, which is
    //  what makes the reset below land on the clip that just arrived instead of
    //  on whichever zone happened to be selected before it.
    const int target = zoneIndex >= 0 ? zoneIndex : 0;

    if (buffer.getNumChannels() > 1)
        sample->setZoneSample (target, buffer.getReadPointer (0), buffer.getReadPointer (1),
                               length, (int) reader->sampleRate);
    else
        sample->setZoneSample (target, buffer.getReadPointer (0),
                               length, (int) reader->sampleRate);

    //  The name goes on the zone, and on the sample only while the two are the
    //  same thing. A one-zone sample *is* its clip, so the name strip has to
    //  follow the drop or it keeps announcing the file that was there before. A
    //  multisample's name is the kit: dropping a snare onto zone 2 must not
    //  rename the kit "snare_take3". The rows of the zone map are where a zone
    //  is named, and this is the same name arriving through its other door.
    if (sample->zoneCount() <= 1)
        sample->setName (name.toStdString());

    sample->setZoneName (target, name.toStdString());
    // A different file is a different file, and the edit describes the one it
    // was made on. The edit now travels inside the sample (vital::Sample) so a
    // preset can carry a trim, which means a plain load has to clear it here:
    // without this the previous sample's handles would sit over the new one -
    // the reset the editor used to do, moved to the only place that knows a
    // *new file* arrived rather than that *a different path* was read.
    sample->setEdit (vital::Sample::Edit());
    // Remembering the file is what lets a later save or a browsed-again sample
    // point at it; the sample editor does the same after its own load.
    sample->setLastBrowsedFile (wav.getFullPathName().toStdString());

    // A generated clip that cannot be heard is a clip the user reports as "it
    // did nothing". Two things stand between the file and the speakers, and
    // each one defaults to closed:
    //
    //   sample_on       - the sample oscillator is off by default
    //   sample_level    - and its level is only 0.707 by default
    //
    // Routing needs no help from here. producers_module.cpp decides where a
    // source goes from sample_destination alone (filter1_sample =
    // sample_destination == kFilter1), and it already covers the closed-filter
    // case by folding the sample into the raw output when the filter it was
    // routed at is off - so writing sample_destination is the whole of the
    // routing story. There is no per-source filter input to open at runtime:
    // filter_1_*_input exists in the preset loader but never became a control,
    // so a set() against one is refused rather than obeyed.
    //
    // Filter 1 is deliberately *not* opened here, and that is a reversal. This
    // used to end with setControlValue("filter_1_on", 1.0f) - "opened last and
    // unconditionally" - on the theory that the clip has to be audible. It does
    // not need it: the fold above is what makes a clip routed at a closed
    // filter audible, so the write bought no sound. What it did buy was one
    // visible effect the user reported as a bug: picking a sample lit Filter 1
    // up on the OSC page and turned its readout from OFF to ON, in a patch they
    // had not asked to change. A load may add its own source; it may not reach
    // over and switch on somebody else's module.
    //
    // The level written is the engine's own default rather than a number chosen
    // here, so this cannot drift from what a fresh sample oscillator sounds
    // like. getDetails().default_value is engine-domain, which is the domain
    // setControlValue takes - the bridge's getDefaultValue() is 0..1 plugin
    // domain and would land a different value entirely.
    setControlValue ("sample_on", 1.0f);
    if (vital::Parameters::isParameter ("sample_level"))
        setControlValue ("sample_level", vital::Parameters::getDetails ("sample_level").default_value);
    // 0 is Filter 1, which is where a default routing sends a source; the
    // constant lives in vital's own header so it is not spelled as a literal.
    // Writing it is all a load does about routing - and with Filter 1 off, the
    // engine folds the clip into the raw output, so this cannot make it silent.
    setControlValue ("sample_destination", (float) vital::constants::kFilter1);

    lastImportOk = true;
    //  Which zone took the clip, but only when there is more than one to be
    //  wrong about: a single-zone sample saying "zone 1" is noise on a line that
    //  otherwise reads as the file's name, and it is the string the AI chain and
    //  the control server have always reported. Spoken: a clip the user asked the
    //  AI to make is not a preset import, and nothing else on the bar says the
    //  generation landed.
    setImportMessage (sample->zoneCount() > 1
                          ? "zone " + juce::String (target + 1) + "  "
                              + wav.getFileNameWithoutExtension()
                          : "generated  " + wav.getFileNameWithoutExtension());
    refreshGui();
    return {};
}

// ================= one recording, cut into a kit =================
namespace
{
    //  A cut's keys are reported the way the zone table labels them, not the way
    //  this file names notes elsewhere: the table asks the on-screen keyboard,
    //  which spells MIDI 36 "C1" because its octaveNumForMiddleC is 3
    //  (SampleZoneOverlay.h:2247). "C2-A#4" arriving in the status bar next to a
    //  table whose first row says C1 is the same drift that comment was written
    //  about, and the two are one click apart.
    juce::String kitKeyName (int key)
    {
        return juce::MidiMessage::getMidiNoteName (key, true, true, 3);
    }
}

namespace
{
    //  A kit is one hit per key, so the whole point of the cut is that the
    //  material has hits. Two minutes is where a *loop* stops being a loop and
    //  becomes a song - and a song sliced into 64 keys is not a kit, it is 64
    //  arbitrary moments. Refused rather than truncated, because truncating
    //  would hand back a table built from the intro.
    //
    //  One number and one sentence, because there are now two doors into the
    //  cut and they must not disagree about either.
    constexpr double kMaxKitSourceSeconds = 120.0;

    juce::String tooLongForAKit (double seconds)
    {
        return "longer than a kit can be cut from: " + juce::String (seconds, 1)
             + " s, the limit is " + juce::String (kMaxKitSourceSeconds, 0) + " s";
    }
}

//  Whole file: the control port's door, and the one _notes/docs/SLICE_TO_KIT.md
//  describes. lengthSeconds 0 means "to the end".
ErraSynthAudioProcessor::SliceKitReport
ErraSynthAudioProcessor::sliceSampleToKit (const juce::File& wav, int firstKey, int maxKeys,
                                           float sensitivity, bool force,
                                           bool onePerSound, float soundMergeDb)
{
    return sliceFileSpanToKit (wav, 0.0, 0.0, wav.getFileNameWithoutExtension(),
                               firstKey, maxKeys, sensitivity, force, onePerSound, soundMergeDb);
}

ErraSynthAudioProcessor::SliceKitReport
ErraSynthAudioProcessor::sliceFileSpanToKit (const juce::File& wav, double startSeconds,
                                             double lengthSeconds, const juce::String& label,
                                             int firstKey, int maxKeys, float sensitivity,
                                             bool force, bool onePerSound, float soundMergeDb, KitDraft* draft)
{
    SliceKitReport report;

    auto refuse = [&report] (juce::String reason)
    {
        report.ok = false;
        report.message = reason;
        return report;
    };

    if (! wav.existsAsFile())
        return refuse ("no such file: " + wav.getFileName());

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (wav));

    if (reader == nullptr)
        return refuse ("could not read " + wav.getFileName());

    const double sourceRate = reader->sampleRate;

    if (! (sourceRate > 0.0))
        return refuse ("could not read " + wav.getFileName());

    const juce::int64 total = reader->lengthInSamples;

    if (total <= 0)
        return refuse (wav.getFileName() + " is empty");

    //  The span, in samples, clamped to the file rather than trusted: the caller
    //  is a selection that the user dragged, and a drag can end past the end by
    //  a pixel.
    const juce::int64 from = juce::jlimit ((juce::int64) 0, total,
                                           (juce::int64) std::llround (juce::jmax (0.0, startSeconds) * sourceRate));

    juce::int64 span = total - from;

    if (lengthSeconds > 0.0)
        span = juce::jmin (span, (juce::int64) std::llround (lengthSeconds * sourceRate));

    span = juce::jmin (span, (juce::int64) 0x7fffffff);

    if (span <= 0)
        return refuse ("the selection is empty");

    const double spanSeconds = (double) span / sourceRate;

    //  Before the read, not after: a three-minute file is 46 MB of stereo float
    //  and there is no point loading it only to say no.
    if (spanSeconds > kMaxKitSourceSeconds)
        return refuse (tooLongForAKit (spanSeconds));

    const int sourceChannels = juce::jmax (1, (int) reader->numChannels);
    juce::AudioBuffer<float> audio (sourceChannels, (int) span);
    if (! reader->read (&audio, 0, (int) span, from, true, true))
        return refuse ("Audio read failed. No kit was applied.");

    report = sliceBufferToKit (std::move (audio), sourceRate,
                               label.isNotEmpty() ? label : wav.getFileNameWithoutExtension(),
                               firstKey, maxKeys, sensitivity, force, onePerSound, soundMergeDb, draft);

    //  Where the sample came from, so SAMPLE's browser shows the file the kit was
    //  cut out of rather than nothing. Set here and not in the core because the
    //  core does not know about files - a span is what it was handed.
    if (draft != nullptr)
        draft->source = wav;
    else if (report.ok)
        if (auto* s = vital->getSample())
            s->setLastBrowsedFile (wav.getFullPathName().toStdString());

    return report;
}

ErraSynthAudioProcessor::SliceKitReport
ErraSynthAudioProcessor::sliceBufferToKit (juce::AudioBuffer<float> audio, double sampleRate,
                                           const juce::String& label,
                                           int firstKey, int maxKeys, float sensitivity,
                                           bool force, bool onePerSound, float soundMergeDb, KitDraft* draft)
{
    SliceKitReport report;

    auto refuse = [&report] (juce::String reason)
    {
        report.ok = false;
        report.message = reason;
        return report;
    };

    if (vital == nullptr)
        return refuse ("the engine is not ready");

    vital::Sample* sample = vital->getSample();
    if (sample == nullptr)
        return refuse ("this build has no sample oscillator");

    const double sourceRate = sampleRate;
    const int length = audio.getNumSamples();
    const int sourceChannels = juce::jmax (1, audio.getNumChannels());

    if (! (sourceRate > 0.0) || length <= 0)
        return refuse ("there is no audio to cut");

    const double sourceSeconds = (double) length / sourceRate;

    if (sourceSeconds > kMaxKitSourceSeconds)
        return refuse (tooLongForAKit (sourceSeconds));

    //  A one-pole DC blocker on every channel. The slicer's two decisions -
    //  "is this frame above the local median" and "is this piece louder than
    //  -80 dBFS" - both assume the noise floor sits at zero, and an interface
    //  with an offset puts it somewhere else. Cheap, and it cannot change a hit.
    for (int c = 0; c < sourceChannels; ++c)
    {
        auto* data = audio.getWritePointer (c);
        float previousIn = 0.0f, previousOut = 0.0f;
        constexpr float kPole = 0.995f;

        for (int i = 0; i < length; ++i)
        {
            const float in = data[i];
            previousOut = in - previousIn + kPole * previousOut;
            previousIn = in;
            data[i] = previousOut;
        }
    }

    //  How many keys this cut may use. The ceiling is the engine's, so the clamp
    //  happens here rather than being discovered by replaceZones dropping specs.
    maxKeys = juce::jlimit (1, vital::Sample::kMaxZones,
                            juce::jmin (maxKeys, vital::Sample::kMaxZones - firstKey));

    osslice::Options options;
    options.sensitivity = juce::jlimit (0.0f, 1.0f, sensitivity);
    options.maxSlices = maxKeys;
    options.force = force;
    options.onePerSound = onePerSound;
    options.soundMergeDb = juce::jlimit (1.0f, 12.0f, soundMergeDb);

    const double started = juce::Time::getMillisecondCounterHiRes();

    if (draft != nullptr) *draft = {};
    const osslice::Result sliced = osslice::slice (audio, sourceRate, options);

    report.detail = sliced.note;
    report.onsetsFound = sliced.onsetsFound;
    report.forcePieces = sliced.forcedPieces;
    report.forced = sliced.forced;
    report.frames = sliced.frames;
    report.fluxP50 = sliced.fluxP50;
    report.fluxP90 = sliced.fluxP90;
    report.fluxPeak = sliced.fluxPeak;
    report.threshold = sliced.threshold;
    report.aboveLine = sliced.aboveLine;
    report.localMaxima = sliced.localMaxima;
    report.density = sliced.density;
    report.droppedOver = sliced.droppedOver;
    report.sounds = sliced.soundsFound;
    report.foldedHits = sliced.hitsFolded;
    report.seconds = sourceSeconds;
    report.sampleRate = (int) sourceRate;
    report.channels = sourceChannels;

    if (! sliced.ok || sliced.pieces.empty())
    {
        //  The slicer writes its refusals as "headline: evidence" (Slicer.cpp:369
        //  is the one that carries numbers). Split once, here, so the page can
        //  set the headline in the row's larger type and the evidence under it -
        //  printing the whole sentence in both sizes is what the first run of
        //  this did, and it read as the page repeating itself.
        const juce::String note = sliced.note.isNotEmpty() ? sliced.note
                                                           : juce::String ("could not find anything to cut");
        const int colon = note.indexOf (": ");

        report.headline = colon > 0 ? note.substring (0, colon) : note;
        report.detail   = colon > 0 ? note.substring (colon + 2) : juce::String();

        return refuse (note);
    }

    //  Copy each piece out with its edges shaped, then hand the whole table over
    //  once. The fade lengths are not decoration: a cut lands wherever the next
    //  transient was, which is almost never a zero crossing, and a step from
    //  mid-sample to zero is a click on every key.
    //
    //  1 ms in keeps the attack (a longer fade-in removes the very thing that
    //  makes a drum sound like a drum); 6 ms out is short enough to leave a hi-hat
    //  sounding open and long enough that the step is gone.
    const int fadeIn  = juce::jmax (1, (int) std::lround (0.001 * sourceRate));
    const int fadeOut = juce::jmax (1, (int) std::lround (0.006 * sourceRate));

    std::vector<std::vector<float>> leftStorage;
    std::vector<std::vector<float>> rightStorage;
    leftStorage.reserve (sliced.pieces.size());
    rightStorage.reserve (sliced.pieces.size());

    std::vector<vital::Sample::ZoneSpec> specs;
    specs.reserve (sliced.pieces.size());

    for (size_t i = 0; i < sliced.pieces.size(); ++i)
    {
        const osslice::Piece& piece = sliced.pieces[i];
        const int from = juce::jlimit (0, juce::jmax (0, length - 1), piece.start);
        const int to   = juce::jlimit (from + 1, length, piece.end);
        const int pieceLength = to - from;

        if (pieceLength < 8)
            continue;

        const int in  = juce::jmin (fadeIn, pieceLength / 4);
        const int out = juce::jmin (fadeOut, pieceLength / 4);

        leftStorage.emplace_back ((size_t) pieceLength);
        if (sourceChannels > 1)
            rightStorage.emplace_back ((size_t) pieceLength);

        for (int c = 0; c < juce::jmin (2, sourceChannels); ++c)
        {
            auto& dest = (c == 0) ? leftStorage.back() : rightStorage.back();
            const float* src = audio.getReadPointer (c) + from;
            std::copy (src, src + pieceLength, dest.begin());

            for (int k = 0; k < in; ++k)
                dest[(size_t) k] *= (float) k / (float) in;
            for (int k = 0; k < out; ++k)
                dest[(size_t) (pieceLength - 1 - k)] *= (float) k / (float) out;
        }

        vital::Sample::ZoneSpec spec;
        spec.name = osslice::pieceName ((int) i, (int) sliced.pieces.size()).toStdString();
        //  One key per piece, and the piece is rooted on that key so it plays
        //  back at its recorded pitch. Transposing a kick is how a kit becomes a
        //  sound effect, and it is not what a kit is for.
        spec.low_key = firstKey + (int) specs.size();
        spec.high_key = spec.low_key;
        spec.root = spec.low_key;
        spec.gain = 1.0f;
        spec.left = leftStorage.back().data();
        spec.right = (sourceChannels > 1) ? rightStorage.back().data() : nullptr;
        spec.length = pieceLength;
        spec.sample_rate = (int) sourceRate;

        specs.push_back (spec);
        if (draft != nullptr)
        {
            draft->starts.push_back (from);
            auto& clip = draft->clips.emplace_back (juce::jmin (2, sourceChannels), pieceLength);
            clip.copyFrom (0, 0, spec.left, pieceLength);
            if (spec.right != nullptr)
                clip.copyFrom (1, 0, spec.right, pieceLength);
        }
    }

    if (specs.empty())
        return refuse ("every piece came out too short to play");

    if (draft != nullptr)
    {
        if (! onePerSound)
            draft->sourceAudio = std::move (audio);
        draft->label = label;
        draft->rate = (int) sourceRate;
        draft->firstKey = firstKey;
        report.ok = true;
        report.pieces = (int) specs.size();
        report.firstKey = firstKey;
        report.lastKey = firstKey + report.pieces - 1;
        report.milliseconds = juce::Time::getMillisecondCounterHiRes() - started;
        return report;
    }

    //  The one hand-over. Everything above is offline work on this thread; this
    //  line is the only thing the audio thread ever sees change.
    report.replacedZones = sample->zoneCount();
    const int built = sample->replaceZones (specs);

    if (built <= 0)
        return refuse ("the zone table refused the kit");

    //  The clip is now the kit, so the name follows it - a sample's name strip is
    //  what a saved preset calls this thing.
    sample->setName ((label.isNotEmpty() ? label : juce::String ("kit")).toStdString());

    //  Same three controls loadSampleFile opens, for the same reason: a kit that
    //  cannot be heard is a kit the user reports as "it did nothing". Filter 1 is
    //  deliberately not switched on here either - see the note there.
    setControlValue ("sample_on", 1.0f);
    if (vital::Parameters::isParameter ("sample_level"))
        setControlValue ("sample_level", vital::Parameters::getDetails ("sample_level").default_value);
    setControlValue ("sample_destination", (float) vital::constants::kFilter1);

    report.ok = true;
    report.pieces = built;
    report.firstKey = firstKey;
    report.lastKey = firstKey + built - 1;
    report.milliseconds = juce::Time::getMillisecondCounterHiRes() - started;

    //  "Sounds" only when the grouping ran: one key per hit is still the honest
    //  word for a kit that is one key per hit, and calling that "9 sounds" would
    //  claim a grouping the user turned off.
    report.message = juce::String (built)
                   + (sliced.soundsFound > 0 ? (built == 1 ? " sound" : " sounds")
                                             : (built == 1 ? " piece" : " pieces"))
                   + "  " + kitKeyName (report.firstKey) + "-" + kitKeyName (report.lastKey)
                   + "  " + (label.isNotEmpty() ? label : juce::String ("kit"));

    //  A forced cut is not the same product as an ordinary one, and the status
    //  line is where that is recorded: 64 of 280 is a texture across the whole
    //  selection, not a kit of the first 64 hits.
    if (sliced.forced)
        report.message += "  (cut anyway: " + juce::String (built) + " of "
                        + juce::String (report.onsetsFound) + " cuts spread over "
                        + juce::String (report.seconds, 1) + " s)";

    setImportMessage (report.message);
    refreshGui();
    return report;
}

ErraSynthAudioProcessor::KitTarget ErraSynthAudioProcessor::kitTarget() const
{
    const auto* sample = vital != nullptr ? vital->getSample() : nullptr;
    if (! sample) return {};
    const int zones = sample->zoneCount();
    return { sample, sample->getBankVersion(), zones, previewEditEpoch(),
             zones == 1 && sample->zoneSampleLength (0) == 0 };
}

ErraSynthAudioProcessor::KitResult ErraSynthAudioProcessor::publishKit (
    const KitDraft& draft, const KitTarget& seen, bool replaceConfirmed, bool slicesOnly)
{
    auto* sample = vital != nullptr ? vital->getSample() : nullptr;
    const auto current = [&]
    {
        const auto now = kitTarget();
        return ! moduleEditBusy() && now.sameBank (seen) && now.epoch == seen.epoch
               && (now.empty || replaceConfirmed);
    };
    if (! current()) return KitResult::targetChanged;
    if (draft.clips.empty() || draft.rate <= 0 || draft.firstKey < 0 || draft.firstKey >= 128
        || draft.clips.size() > (size_t) juce::jmin (128 - draft.firstKey, (int) vital::Sample::kMaxZones))
        return KitResult::invalid;
    std::vector<vital::Sample::ZoneSpec> specs;
    specs.reserve (draft.clips.size());
    for (const auto& clip : draft.clips)
    {
        if (clip.getNumChannels() < 1 || clip.getNumSamples() < 8
            || clip.getNumSamples() > 1764000) return KitResult::invalid; // Vital clamps longer zones
        vital::Sample::ZoneSpec spec;
        spec.name = osslice::pieceName ((int) specs.size(), (int) draft.clips.size()).toStdString();
        spec.low_key = spec.high_key = spec.root = draft.firstKey + (int) specs.size();
        spec.gain = 1.0f;
        spec.left = clip.getReadPointer (0);
        spec.right = clip.getNumChannels() > 1 ? clip.getReadPointer (1) : nullptr;
        spec.length = clip.getNumSamples();
        spec.sample_rate = draft.rate;
        specs.push_back (spec);
    }
    // Prepare all clips before touching the old zones. A single gesture restores
    // the bank and the playback switches together, including the previous layers.
    if (! current()) return KitResult::targetChanged;
    UndoScope gesture (*this);
    if (! seen.sameBank (kitTarget())) return KitResult::targetChanged;
    if (sample->replaceZones (specs) != (int) specs.size()) return KitResult::invalid;
    sample->setName (draft.label.toStdString());
    sample->setLastBrowsedFile (draft.source.getFullPathName().toStdString());

    const auto& controls = vital->getControls();
    const auto setIfChanged = [&] (const char* name, float value)
    {
        auto it = controls.find (name);
        if (it != controls.end() && it->second->value() != value)
            setControlValue (name, value);
    };
    setIfChanged ("sample_loop", 0.0f);
    setIfChanged ("sample_bounce", 0.0f);
    setIfChanged ("sample_random_phase", 0.0f);
    auto level = controls.find ("sample_level");
    if (level != controls.end() && level->second->value() <= 0.0f)
        setIfChanged ("sample_level", vital::Parameters::getDetails ("sample_level").default_value);
    if (slicesOnly)
    {
        for (const auto* layer : { "osc_1_on", "osc_2_on", "osc_3_on", "legato" })
            setIfChanged (layer, 0.0f);
    }
    setIfChanged ("sample_on", 1.0f);
    setImportMessage ("Applied kit: " + draft.label);
    refreshGui();
    return KitResult::ok;
}

//  The render, separated from the numbers taken off it. See the declaration for
//  why there are two callers; the split is mechanical and was checked by
//  comparing the `analyze` reply before and after byte for byte.
bool ErraSynthAudioProcessor::installPredefinedTable (int slot, juce::String& error)
{
    //  A table install replaces what the oscillator plays and it lives in the
    //  engine state, not in a control, so it needs its own bracket.
    UndoScope undoScope (*this);

    if (vital == nullptr || ! vitalInitialised)
    {
        error = "engine not ready";
        return false;
    }

    auto* creator = vital->getWavetableCreator (slot);

    if (creator == nullptr)
    {
        error = "no wavetable slot " + juce::String (slot);
        return false;
    }

    //  The audio thread may be reading slot 0's frames while this replaces them.
    //  Suspended around the swap, and released again - the engine's own hand-over
    //  waits for the audio thread to let go of the old table, so holding the
    //  callback lock across it would be the deadlock a preset load avoids by
    //  going through pauseProcessing.
    const bool wasSuspended = isSuspended();
    suspendProcessing (true);

    //  initPredefinedWaves() clears the group, puts one WaveSource keyframe per
    //  built-in shape into it and renders - so the slot ends up holding the
    //  engine's own shapes, not anything that came from a file.
    creator->initPredefinedWaves();
    creator->setName ("ErraSynth Shapes");

    if (! wasSuspended)
        suspendProcessing (false);

    return true;
}

//  The shapes, warped. See the declaration for what each knob does and why the
//  caller has to have parked the audio thread first.
bool ErraSynthAudioProcessor::installShapedTable (float warpH, float warpV, float fold,
                                                  bool smooth, juce::String& error)
{
    //  Same as installPredefinedTable: a rebuilt table is engine state, and the
    //  only caller is the control port, so one call is one step.
    UndoScope undoScope (*this);

    if (vital == nullptr || ! vitalInitialised)
    {
        error = "engine not ready";
        return false;
    }

    auto* creator = vital->getWavetableCreator (0);

    if (creator == nullptr)
    {
        error = "no wavetable slot 0";
        return false;
    }

    //  Normally already parked by renderLoadedNote's prepare hook, which is the
    //  only caller that may rebuild mid-measurement. Suspending again when it is
    //  not keeps the standalone `table` command honest.
    const bool wasSuspended = isSuspended();

    if (! wasSuspended)
        suspendProcessing (true);

    //  Everything in the group goes, modifiers included - so a genome that turns
    //  folding off really does hear an unfolded wave rather than inheriting the
    //  fold of whichever candidate rendered before it.
    creator->initPredefinedWaves();
    creator->setName ("ErraSynth Shaped");

    warpH = juce::jlimit (-1.0f, 1.0f, warpH);
    warpV = juce::jlimit (-1.0f, 1.0f, warpV);
    fold  = juce::jlimit (0.0f, 3.0f, fold);

    auto* group = creator->getGroup (0);

    if (group == nullptr)
    {
        if (! wasSuspended)
            suspendProcessing (false);

        error = "no wavetable group in slot 0";
        return false;
    }

    //  A power below the engine's own 0.01 cutoff is a no-op, so zero means "do
    //  not add the component at all" - an added modifier renders the whole table
    //  through it for nothing, and 46 ms per candidate is not free.
    const bool wantsWarp = std::abs (warpH) > 0.01f || std::abs (warpV) > 0.01f;
    const bool wantsFold = fold > 0.01f;

    //  Six shapes into 257 frames, smoothly. `initPredefinedWaves` asks for kNone,
    //  which makes the frame axis six shelves wide: measured, a 17-point sweep of
    //  0..256 returned six plateaus and a step every 48 frames, and FRAME, DEPTH,
    //  F-ATK, F-POW and L-AMT - five of the genome's genes - all landed under
    //  0.01 dB because they were moving inside one of those plateaus.
    //
    //  The component is first in the group because initPredefinedWaves() adds
    //  the WaveSource before anything else, and the two modifiers below are
    //  appended after it.
    if (smooth)
        if (auto* source = group->getComponent (0))
            source->setInterpolationStyle (WavetableComponent::kLinear);

    if (wantsWarp)
    {
        auto* warp = new WaveWarpModifier();
        group->addComponent (warp);

        auto* key = static_cast<WaveWarpModifier::WaveWarpModifierKeyframe*>
                        (warp->insertNewKeyframe (0));

        key->setHorizontalPower (warpH);
        key->setVerticalPower (warpV);
    }

    if (wantsFold)
    {
        auto* foldMod = new WaveFoldModifier();
        group->addComponent (foldMod);

        auto* key = static_cast<WaveFoldModifier::WaveFoldModifierKeyframe*>
                        (foldMod->insertNewKeyframe (0));

        key->setWaveFoldBoost (fold);
    }

    //  initPredefinedWaves() already rendered the six shapes, so with no
    //  modifier and no interpolation change the table is current and this costs
    //  nothing. Changing the style does need a render: the frames between two
    //  shapes are different frames under kLinear.
    if (wantsWarp || wantsFold || smooth)
        creator->render();

    if (! wasSuspended)
        suspendProcessing (false);

    return true;
}

juce::String ErraSynthAudioProcessor::probeShapeRebuild (int rounds)
{
    if (vital == nullptr || ! vitalInitialised)
        return "{\"error\":\"engine not ready\"}";

    auto* creator = vital->getWavetableCreator (0);

    if (creator == nullptr)
        return "{\"error\":\"no wavetable slot 0\"}";

    rounds = juce::jlimit (1, 60, rounds);

    const bool wasSuspended = isSuspended();
    suspendProcessing (true);

    const auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };

    nlohmann::json out = nlohmann::json::object();

    //  What the shapes branch already pays once, before any gene moves.
    double t = now();

    for (int i = 0; i < rounds; ++i)
        creator->initPredefinedWaves();

    out["initShapesMs"] = (now() - t) / rounds;

    auto* group = creator->getGroup (0);

    if (group != nullptr)
    {
        out["frames"] = group->getLastKeyframePosition() + 1;

        //  Modifiers are added in the order a genome would stack them, so each
        //  figure is "the table with everything above it on" - a configuration
        //  that actually occurs - rather than a sum of parts that never coexist.
        auto* warp = new WaveWarpModifier();
        group->addComponent (warp);
        auto* warpKey = static_cast<WaveWarpModifier::WaveWarpModifierKeyframe*>
                            (warp->insertNewKeyframe (0));

        t = now();

        for (int i = 0; i < rounds; ++i)
        {
            warpKey->setHorizontalPower (0.15f + 0.01f * (float) i);
            warpKey->setVerticalPower (0.10f + 0.005f * (float) i);
            creator->render();
        }

        out["warpMs"] = (now() - t) / rounds;

        auto* fold = new WaveFoldModifier();
        group->addComponent (fold);
        auto* foldKey = static_cast<WaveFoldModifier::WaveFoldModifierKeyframe*>
                            (fold->insertNewKeyframe (0));

        t = now();

        for (int i = 0; i < rounds; ++i)
        {
            foldKey->setWaveFoldBoost (0.55f + 0.01f * (float) i);
            creator->render();
        }

        out["warpFoldMs"] = (now() - t) / rounds;

        auto* filter = new FrequencyFilterModifier();
        group->addComponent (filter);
        auto* filterKey = static_cast<FrequencyFilterModifier::FrequencyFilterModifierKeyframe*>
                              (filter->insertNewKeyframe (0));
        filterKey->setStyle (FrequencyFilterModifier::kLowPass);

        t = now();

        for (int i = 0; i < rounds; ++i)
        {
            filterKey->setCutoff (2.0f + 0.05f * (float) i);
            filterKey->setShape (0.3f + 0.01f * (float) i);
            creator->render();
        }

        out["warpFoldFilterMs"] = (now() - t) / rounds;

        //  The floor: one frame, which is what the oscillator actually reads
        //  while a note sounds. Anything that only needs the frame under the
        //  playhead could pay this instead of the whole table.
        t = now();

        for (int i = 0; i < rounds; ++i)
            creator->render (64 + i);

        out["singleFrameMs"] = (now() - t) / rounds;
    }

    //  A measurement, not an edit: slot 0 goes back to what it was.
    creator->initPredefinedWaves();

    if (! wasSuspended)
        suspendProcessing (false);

    out["rounds"] = rounds;
    return juce::String (out.dump());
}

bool ErraSynthAudioProcessor::renderLoadedNote (double seconds, int note, float velocity,
                                                const juce::File& dumpTo,
                                                juce::AudioBuffer<float>& out,
                                                const std::function<bool ()>& prepare)
{
    if (vital == nullptr || ! vitalInitialised)
        return false;

    const double rate = getSampleRate() > 0.0 ? getSampleRate() : 44100.0;
    const int wanted = juce::jlimit (1, (int) (rate * 30.0),
                                     (int) std::lround (juce::jlimit (0.05, 30.0, seconds) * rate));

    // Park the audio thread, then take the same lock the host holds around
    // processBlock.  Together they give this render the engine to itself:
    // AudioProcessorPlayer skips processBlock once suspended, and locks around
    // the call it may already be inside, so taking that lock waits for it.
    //
    // Unlike a preset load this touches no wavetables, so holding the callback
    // lock cannot deadlock on the engine's "wait for the audio thread to let go
    // of the old table" spins - there is nothing to let go of.
    // Resume processing and restore the rack before doing any filesystem I/O.
    {
        const bool wasSuspended = isSuspended();
        struct ResumeAudio
        {
            ErraSynthAudioProcessor& owner;
            bool suspended;
            ~ResumeAudio() { owner.suspendProcessing (suspended); }
        } resumeAudio { *this, wasSuspended };
        suspendProcessing (true);
        retireLiveDemo(); // This diagnostic renders on the real instrument.

        //  A measurement of the synth has to be a measurement of the synth.  The
        //  user module rack sits on the whole output, so a project that carries
        //  modules makes every number below a number about those modules: two
        //  persistent ones (ColorMotion, saturator) turned a flat wavetable into a
        //  -29 dB tilt at the eighth harmonic, and that tilt was chased through the
        //  match path twice before it was attributed to something outside it.
        //
        //  Bypassed here and nowhere else: playing the patch back still goes through
        //  the chain, which is what a render should do.  Only the diagnostic looks
        //  past it, and the analysis reply says so.
        //
        //  ERRA_RACK_IN_RENDER=1 turns that off for one run.  Without it there is no
        //  way to measure a user module at all: every render skips the rack, so a
        //  module whose parameter does nothing and a module that is working sound
        //  exactly alike, and "is the automation reaching the wasm" has no answer.
        //  The default stays bypassed - the match path depends on these numbers
        //  describing the synth and not whatever the project has loaded.
        struct RackBypass
        {
            explicit RackBypass (vital::UserModuleRack* r) : rack (r)
            {
                const bool includeRack = std::getenv ("ERRA_RACK_IN_RENDER") != nullptr;

                if (rack != nullptr && ! includeRack)
                    rack->setBypassed (true);

                //  ERRA_RACK_DIAG=<path>: say which rack the diagnostic found and
                //  whether it is the one carrying a chain. A render that ignores the
                //  bypass can only mean the message thread flagged an object the
                //  audio path does not run.
                if (const char* path = std::getenv ("ERRA_RACK_DIAG"))
                {
                    if (FILE* f = std::fopen (path, "a"))
                    {
    #if ERRA_HAVE_MXCSR
                        const unsigned int now = _mm_getcsr();
                        const unsigned int boot = erraBootMxcsr();
                        std::fprintf (f, "rack_bypass rack=%p chain=%p bypassed=%d mxcsr=%08x boot=%08x\n",
                                      (void*) rack, (void*) (rack != nullptr ? rack->chain() : nullptr),
                                      rack != nullptr ? 1 : 0, now, boot);
    #else
                        std::fprintf (f, "rack_bypass rack=%p chain=%p bypassed=%d\n",
                                      (void*) rack, (void*) (rack != nullptr ? rack->chain() : nullptr),
                                      rack != nullptr ? 1 : 0);
    #endif
                        std::fclose (f);
                    }
                }
            }

            ~RackBypass()
            {
                if (rack != nullptr)
                    rack->setBypassed (false);
            }

            vital::UserModuleRack* rack;
        };

        const RackBypass rackBypass (vital::findUserModuleRack (vital->getEngine()));

        //  The one window where a wavetable may be rebuilt during a measurement.
        //  Parked above, unlocked below: rebuilding earlier races the audio thread's
        //  read of the frames, rebuilding inside the lock deadlocks on the engine's
        //  hand-over spin. Restoring the suspension on the way out matters - an
        //  abandoned render must not leave the instance parked.
        if (prepare != nullptr && ! prepare())
        {
            return false;
        }

        {
            const juce::ScopedLock lock (getCallbackLock());

            const int numChannels = juce::jmax (1, getTotalNumOutputChannels());

            if (! erra_analysis::renderNote (vital.get(), rate, wanted, numChannels,
                                             note, velocity, lastSecondsTime, out))
                return false;
        }
    }

    if (dumpTo != juce::File())
    {
        if (dumpTo.getParentDirectory().createDirectory().failed()) return false;
        juce::TemporaryFile temp (dumpTo);
        {
            juce::WavAudioFormat wav;
            auto stream = temp.getFile().createOutputStream();
            if (! stream || stream->failedToOpen()) return false;
            std::unique_ptr<juce::AudioFormatWriter> writer (
                wav.createWriterFor (stream.get(), rate, (unsigned int) out.getNumChannels(), 24, {}, 0));
            if (! writer) return false;
            auto* file = stream.release(); // now owned by writer
            if (! writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples())
                || ! writer->flush() || file->getStatus().failed()) return false;
        }
        if (! temp.overwriteTargetFileWithTemporary()) return false;
    }
    return true;
}

juce::String ErraSynthAudioProcessor::analyseLoadedPreset (double seconds, int note, float velocity,
                                                          const juce::File& dumpTo,
                                                          const std::function<bool ()>& prepare)
{
    using Json = nlohmann::json;
    Json failure = Json::object();
    failure["ok"] = false;

    juce::AudioBuffer<float> scratch;

    if (! renderLoadedNote (seconds, note, velocity, dumpTo, scratch, prepare))
    {
        failure["error"] = dumpTo == juce::File() ? "engine not ready" : "render or WAV write failed";
        return juce::String (Json (failure).dump());
    }

    const double rate = getSampleRate() > 0.0 ? getSampleRate() : 44100.0;

    auto out = erra_analysis::noteReport (scratch, rate, seconds, note, velocity);
    out["preset"] = vital->getPresetName().toStdString();
    return juce::String (Json (out).dump());
}

// ================= audio =================
#if ! ERRA_FX_ONLY
void VitalEngine::processBypassRelease (const juce::MidiMessageMetadata& event, int position)
{
    if (event.numBytes != 3) return;
    const auto msg = event.getMessage();
    const int channel = msg.getChannel() - 1;
    if (msg.isNoteOff())
        getEngine()->noteOff (msg.getNoteNumber(), msg.getFloatVelocity(), position, channel);
    else if (msg.isSustainPedalOff())
        midi_manager_->processSustain (msg, position, channel);
    else if (msg.isSostenutoPedalOff())
        midi_manager_->processSostenuto (msg, position, channel);
    else if (msg.isPitchWheel() && msg.getPitchWheelValue() == 8192)
    {
        // Consume only the physical release. Use the existing per-zone path
        // but do not post a Vital UI callback from a bypassed audio block.
        bendChannel = channel;
        const juce::ScopedValueSetter<bool> release (bypassBendRelease, true);
        midi_manager_->processPitchBend (msg, position, channel);
    }
    else if (msg.isAllNotesOff() || msg.isResetAllControllers())
        midi_manager_->processAllNotesOff (msg, position, channel);
    else if (msg.isAllSoundOff() && getEngine()->getNumActiveVoices() != 0)
        midi_manager_->processAllSoundsOff();
}

void ErraSynthAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midi)
{
    buffer.clear();
    if (! vitalInitialised || ! audioPrepared()) return;
    rateUse_.store (RateUse::bypass, std::memory_order_relaxed);
    juce::ScopedNoDenormals noDenormals;
    samplePreview_.interruptPlayback();
    vital->zoneInput.clear();
    projectRequest_.store (false);
    releaseProjectKeys();
    demoPlayer_->beginLive (*this, midi, true, 0);
    demoPlayer_->mix (buffer, getSampleRate(), true); // existing non-blocking interruption

    // No new attacks, MIDI learn or deferred keyboard events. Keep held
    // host voices independent, and let releases elapse behind the mute.
    auto* engine = vital->getEngine();
    rollWheelManual_.store (false, std::memory_order_relaxed);
    noteSequencer_.retireRoll ([engine] (int pitch) { engine->noteOff (pitch, 0.f, 0, 0); });
    const int frames = buffer.getNumSamples();
    // Use the normal preallocated scratch and keyboard lock so the displayed
    // key state follows host releases too. Never append to the host buffer.
    auto& events = instrumentMidi_.beginBlock (midi);
    vital->processKeyboardEvents (events, juce::jmax (1, frames));
    errasynth::MidiChunkCursor cursor (events);
    auto release = [this] (const juce::MidiMessageMetadata& event, int pos) {
        vital->processBypassRelease (event, pos);
    };
    for (int offset = 0; offset < juce::jmax (1, frames); offset += vital::kMaxBufferSize)
    {
        const int count = juce::jmin (frames - offset, (int) vital::kMaxBufferSize);
        cursor.dispatch (offset, juce::jmax (1, count), release);
        if (count <= 0) continue;
        if (engine->getNumActiveVoices() != 0)
        {
            bypassQuietFrames_ = 0;
            engine->process (count);
        }
        else if (bypassQuietFrames_ >= 0)
            bypassQuietFrames_ = engine->advanceBypassTails (bypassQuietFrames_, count)
                                     ? bypassQuietFrames_ + count : -1;
    }
}
#endif

void ErraSynthAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    errasynth::CallbackMeter::Block timing (callbackMeter_, buffer.getNumSamples(), AudioProcessor::getSampleRate());
    // One relaxed add per block.  The stall watchdog reports this counter next
    // to its thread table, so "the audio thread is gone" stops looking like
    // "the audio thread is alive and the message thread is still waiting".
    erratrace::countAudioBlock();

#if ERRA_FX_ONLY
    processBlockFx (buffer, midi);
    return;
#endif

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
   #if ! ERRA_FX_ONLY
    if (buffer.getNumSamples() > 0) bypassQuietFrames_ = 0;
    if (wrapperType == wrapperType_VST3) vital->zoneInput.begin (vital->wheelMpe.load());
   #endif

    const int totalSamples = buffer.getNumSamples();
    const int numChannels = getTotalNumOutputChannels();

    //  One relaxed add per block, next to countAudioBlock and for a different
    //  reader: FxDelayView derives the phase of the delay's write head from it
    //  (see audioSampleClock in the header). Added before the block is
    //  processed, because the head moves while it is being processed and the
    //  picture must not be a block behind.
    const auto blockStart = audioSampleClock_.fetch_add ((std::uint64_t) totalSamples, std::memory_order_relaxed);

    // host transport -> engine bpm / song position (tempo-synced LFOs and delays)
    bool hostPlaying = false;
    [[maybe_unused]] bool rawPlaying = false, hostRecording = false;
    if (auto* head = getPlayHead())
    {
        if (auto position = head->getPosition())
        {
            rawPlaying = position->getIsPlaying();
            hostRecording = position->getIsRecording();
            const auto bpm = position->getBpm();
            if (bpm.hasValue() && *bpm > 0.0)
            {
                vital->getEngine()->setBpm ((vital::mono_float) *bpm);
                uiBpm_.store (*bpm, std::memory_order_relaxed);
                // getPosition() can span a message-thread edit. Publish the
                // existing frame number after setBpm, never at callback entry.
                if (totalSamples > 0 && wrapperType == wrapperType_VST3)
                    hostTempoBlock_.store (blockStart + (std::uint64_t) totalSamples, std::memory_order_release);
                if (position->getIsPlaying())
                {
                    hostPlaying = true;
                    if (auto ppq = position->getPpqPosition())
                        lastSecondsTime = *ppq * 60.0 / *bpm;
                }
            }

            // The song position is read whether or not the transport is rolling.
            // A stopped host still reports where the playhead sits, and the
            // mascot tells playing from stopped by watching this number move -
            // which it could not do from a value it only ever received while the
            // value was already moving. See uiPpq().
            if (auto ppq = position->getPpqPosition())
                uiPpq_.store (*ppq, std::memory_order_relaxed);
        }
    }

    // connect/disconnect modulation requested from the GUI (the matrix)
    vital->processModulationChanges();

    // the on-screen keyboard lives in the interface, not in MIDI
    const auto* scratch = timing.active() ? instrumentMidi_.storage() : nullptr;
    auto& events = instrumentMidi_.beginBlock (midi);
    if (totalSamples > 0)
        vital->processKeyboardEvents (events, totalSamples);

    // ---- the piano roll's notes ----
    //  The third writer of this buffer, right after the on-screen keyboard and
    //  before the engine reads it below - the same place, the same shape, so the
    //  engine needs no change at all (_notes/docs/PIANO_ROLL_PLAN.md §1.1, ADR-4).
    //
    //  The clock is the one already computed above. lastSecondsTime at the top
    //  of the block is the block's start position, so ppq0 is that times
    //  bpm/60, and ppq1 follows from the block's length - a block is a straight
    //  line in ppq, which is why bpm changes landing only on block boundaries
    //  is an assumption worth writing down rather than one worth testing.
    //
    //  With no host clock (standalone, where uiBpm() stays 0) the internal
    //  tempo is used instead; nothing resets lastSecondsTime from ppq in that
    //  case, so it is already a wall clock and the same arithmetic gives a
    //  free-running position at the internal tempo. See §7 of the plan.
    //
    //  This is deliberately NOT a second call to processMidi: the events go
    //  into the buffer the chunk loop below already hands the engine, so a note
    //  is fed once and not twice (§2.9 约束 2).
    {
        hostPlaying_.store (hostPlaying, std::memory_order_relaxed);

        const double hostBpm = uiBpm_.load (std::memory_order_relaxed);
        const double bpm     = hostBpm > 0.0 ? hostBpm : internalBpm_;

        // ★ 2026-11-16：把速度送给用户模块（duck_shape 的 `tempo` 参数）。
        //   同一个 bpm 上面已经喂给引擎了（setBpm → beats_per_minute 控制量，
        //   tempo 同步的 LFO / delay 读的就是它）；这里是同一条路上的第二个
        //   消费者，所以模块和 LFO 的"一拍"完全一致。
        //
        //   放在这里而不是块尾：chain->process() 在这次 processBlock 更深处
        //   （engine → UserModuleRack::processWithInput → chain->process），
        //   chain 里的 process 只读这一个原子，所以只要在渲染之前写进去就行。
        //
        //   读 userChain.get() 与 attachUserModuleChain() 用的是同一个前提：
        //   那个 unique_ptr 只在音频停着的时候被 reset（见 ~/prepareToPlay）。
        if (auto* chain = getUserModuleChain())
            chain->setHostTempo ((float) bpm);

        const double rate    = juce::jmax (1.0, AudioProcessor::getSampleRate());
        const double blockPpq = (double) totalSamples * bpm / 60.0 / rate;
        // FL and other hosts continue to report a tempo and a stationary
        // PPQ while stopped. An explicit PROJECT audition uses its own clock.
        // A transport edge wins even when the host supplies no tempo.
        const bool busy = rawPlaying || hostRecording || isNonRealtime();
        projectHostBusy_.store (busy, std::memory_order_relaxed);
        bool preview = projectRequest_.load (std::memory_order_acquire);
       #if ! ERRA_FX_ONLY
        if (preview)
        {
            auto& engine = *vital->getEngine();
            auto& access = projectLease_->access;
            bool interrupt = busy || demoPreviewActive() || ! access.owned
                             || access.noteId (engine) != access.through;
            // MIDI transport clocks may continue even while the DAW is stopped.
            // Notes, pedals and panic must go to the real player immediately.
            for (const auto event : events)
            {
                if (event.numBytes < 1) continue;
                const int type = event.data[0] & 0xf0;
                if (type == 0x80 || type == 0x90
                    || (type == 0xb0 && event.numBytes >= 2
                        && (event.data[1] == 64 || event.data[1] == 66 || event.data[1] >= 120)))
                {
                    interrupt = true;
                    break;
                }
            }
            if (interrupt)
            {
                projectRequest_.store (false, std::memory_order_release);
                preview = false;
            }
        }
        if (! preview) releaseProjectKeys();
       #endif
        const bool playing = preview || (hostBpm > 0.0 ? hostPlaying
                                         : internalRunning_.load (std::memory_order_acquire));

        //  Where the pattern is, as opposed to what time it is.
        //
        //  These used to be one number: the sequencer took its position from
        //  lastSecondsTime, which is also the engine's clock - the one
        //  correctToTime() drives the LFO and oscillator phases from. That made
        //  "put the playhead here" impossible without dragging every LFO's phase
        //  with it, so the two are separated here. lastSecondsTime still belongs
        //  to the engine and never jumps; patternPpq_ belongs to the sequencer
        //  and jumps whenever the user asks it to.
        double ppq0;
        if (hostBpm > 0.0 && ! preview)
        {
            // The host owns the position: it may loop, seek or restart between
            // any two blocks, so follow it exactly - and drop a locate queued
            // before a host appeared, because a plugin cannot move a host's
            // transport and pretending otherwise would fight it every block.
            locatePpq_.store (-1.0, std::memory_order_relaxed);

            // The host's own number, not lastSecondsTime * bpm / 60. The two
            // agree while the transport rolls, but lastSecondsTime is the
            // engine's clock and keeps free-running when the host stops - which
            // put the pattern a whole silence further along and showed up as a
            // playhead that swept by itself in a stopped project. A stopped host
            // still reports where its playhead sits, so a scrub is followed too.
            ppq0 = uiPpq_.load (std::memory_order_relaxed);
        }
        else
        {
            const double want = locatePpq_.exchange (-1.0, std::memory_order_acq_rel);
            if (want >= 0.0)
                patternPpq_ = want;         // a jump; NoteSequencer sees it as one

            ppq0 = patternPpq_;

            // Only while rolling. A stopped pattern keeps its place, which is
            // what makes "click the ruler, then press play" start where the
            // click landed rather than after however long the hand took.
            if (playing)
                patternPpq_ = ppq0 + blockPpq;
        }

        const double ppq1 = ppq0 + blockPpq;

        // Published for the grid's playhead. A rolling block reports its end, so
        // a page polling at 30 Hz draws where the sound has got to rather than
        // behind it; a stopped one reports where it stands, so a locate made
        // while stopped is visible as a line that stays put.
        seqPpq_.store (playing ? ppq1 : ppq0, std::memory_order_relaxed);

        // A host clock is not permission to perform a newly authored roll.
        // Standalone retains its explicit local transport.
        if (preview || hostBpm <= 0.0 || legacyMix_.load())
        {
           #if ! ERRA_FX_ONLY
            const auto revision = vital->modulation.revision.load();
            const bool manual = vital->modulation.touched.load()
                             || ((preview || hostBpm <= 0.) && revision != rollWheelStart_.load());
            noteSequencer_.process (events, totalSamples, ppq0, ppq1, playing, revision, manual,
                                    playing && ! noteSequencer_.wheel.running && vital->getEngine()->getNumPressedNotes() > 0,
                                    preview);
           #else
            noteSequencer_.process (events, totalSamples, ppq0, ppq1, playing);
           #endif
        }
        else
            noteSequencer_.retireRoll ([this] (int pitch) { vital->getEngine()->noteOff (pitch, 0.f, 0, 0); });
    }

    const double sampleTime = 1.0 / juce::jmax (1.0, AudioProcessor::getSampleRate());
   #if ! ERRA_FX_ONLY
    if (rollWheelManual_.load (std::memory_order_relaxed) != noteSequencer_.wheel.yielded)
        rollWheelManual_.store (noteSequencer_.wheel.yielded, std::memory_order_relaxed);
    const int demoFrames = demoPlayer_->beginLive (*this, events, isNonRealtime(), totalSamples);
    if (auto* chain = getUserModuleChain())
        chain->beginTailProbe (! hostRecording && ! isNonRealtime() && demoFrames == 0);
   #endif
    errasynth::MidiChunkCursor cursor (events);
    for (int offset = 0; offset < totalSamples; )
    {
        int numSamples = juce::jmin (totalSamples - offset, (int) vital::kMaxBufferSize);
       #if ! ERRA_FX_ONLY
        if (offset < demoFrames)
        {
            numSamples = demoPlayer_->renderLive (*this, buffer, numChannels, offset,
                                                 juce::jmin (numSamples, demoFrames - offset));
            if (offset + numSamples == demoFrames && demoFrames < totalSamples)
                demoPlayer_->handOver (*this, buffer, demoFrames);
        }
        else
       #endif
        {
           #if ! ERRA_FX_ONLY
            auto& wheel = noteSequencer_.wheel;
            const float expression = wheel.lane ? wheel.span (offset, numSamples, vital->modulation.revision.load()) : -1.f;
           #endif
            vital->getEngine()->correctToTime (lastSecondsTime);
            vital->processMidiChunk (cursor, offset, numSamples);
           #if ! ERRA_FX_ONLY
            if (expression >= 0.f) vital::LiveDemoAccess::projectWheel (*vital->getEngine(), expression);
           #endif
            vital->processAudio (&buffer, numChannels, numSamples, offset);
           #if ! ERRA_FX_ONLY
            if (expression >= 0.f) vital::LiveDemoAccess::projectWheel (*vital->getEngine(), -1.f);
           #endif
        }
        lastSecondsTime += numSamples * sampleTime;
        offset += numSamples;
    }
   #if ! ERRA_FX_ONLY
    if (demoFrames == totalSamples && totalSamples > 0) demoPlayer_->endLive (*this, buffer);
    if (demoFrames < totalSamples)
    {
        if (projectLease_ && projectLease_->access.owned)
        {
            // Mark what was actually played before the next callback can
            // hand control to the host, even if Stop was clicked mid-block.
            auto& engine = *vital->getEngine();
            auto& access = projectLease_->access;
            access.mark (engine);
            access.effectsUsed |= access.activeEffects (engine);
        }
        else
            demoPlayer_->observeUser (*this, buffer);
        demoPlayer_->finishStop (buffer, events, isNonRealtime());
    }
    // Diagnostic only. Never change the clock, defer MIDI or drop a block.
    rateUse_.store (hostRecording ? RateUse::record : rawPlaying ? RateUse::play
        : demoFrames > 0 ? RateUse::demo
        : vital->getEngine()->getNumActiveVoices() || vital->getEngine()->getNumPressedNotes() ? RateUse::voices
        : demoPlayer_->rateChangeBusy() ? RateUse::tail : RateUse::idle, std::memory_order_relaxed);
   #endif

    // ---- the SAMPLE page's audition ----
    //  After the engine has written the block, and before the REC tap, for the
    //  same reason the tap comes last: what gets recorded is what the room
    //  hears, and the preview is part of that. It also puts the preview on the
    //  far side of every gain in the engine - envelope, filters, effects, the
    //  master volume - which is the whole point of it (SamplePreview.h).
    //
    //  One or two channels only: a mono host track still gets the preview, on
    //  the channel it has.
    const int previewChannels = juce::jmin (numChannels, buffer.getNumChannels());
    // Audition is monitor-only. A held press must not print to a host
    // offline bounce or restart when the host returns to live processing.
    if (isNonRealtime())
        samplePreview_.interruptPlayback();
    else if (previewChannels > 0 && totalSamples > 0)
        samplePreview_.render (buffer.getWritePointer (0),
                               previewChannels > 1 ? buffer.getWritePointer (1) : nullptr,
                               totalSamples, AudioProcessor::getSampleRate());

    // The REC page's tap: the finished block, once the engine has written all of
    // it. Read-only, and the last thing this function does - so what gets
    // recorded is what the synth actually output rather than an intermediate of
    // it, and no channel index moves, which is why the VST3 and VST builds
    // behave exactly as they did before this line existed.
    //
    // Nothing is copied unless a take is running, and the copy is a plain
    // loop over a preallocated buffer - no allocation, no lock and no file on
    // this thread. See TakeRecorder.h.
    recorder_.write (buffer.getArrayOfReadPointers(),
                     juce::jmin (numChannels, buffer.getNumChannels()),
                     totalSamples);

    // The `listen` stream's tap: the same finished block as the recorder, at
    // the same point and with the same discipline (read-only, no channel index
    // moves). It copies only while a connection is listening; a load and a
    // compare when none is. See AudioTap.h.
    audioTap_.write (buffer.getArrayOfReadPointers(),
                     juce::jmin (numChannels, buffer.getNumChannels()),
                     totalSamples);
    // Monitor-only playback after the REC and agent taps.
    demoPlayer_->mix (buffer, AudioProcessor::getSampleRate(), isNonRealtime());
    if (timing.active())
    {
        timing.voices = vital->getEngine()->getNumActiveVoices();
        timing.midiBytes = events.data.size();
        timing.moved = scratch != instrumentMidi_.storage();
    }
}

#if ERRA_FX_ONLY
//  The effect's whole audio path, and deliberately only that.
//
//  Three things: read the host's block into the engine's input layout, let the
//  chain run, write the result back.  Everything the synth does around that -
//  notes, the on-screen keyboard, the piano roll, the sample preview, the REC
//  tap - is gone because there is no oscillator here for it to play.  MIDI is
//  still consumed, but only for CC / pitch bend / aftertouch: they reach the
//  matrix, so a mod wheel can sweep a cutoff, and note-ons simply find no voice.
//
//  The input layout is the one place this can go silently wrong.  `poly_float(l,
//  r)` copies L and R into all four lanes, so the chain sees two stereo pairs:
//  measured as gain 1.98 with crosstalk between the channels, and nothing about
//  the build warns (_notes/docs/FX_PLUGIN_PLAN.md §10-3).  Lanes 2 and 3 must be zeroed
//  explicitly, which is what frame.set(2/3, 0) below is for.
void ErraSynthAudioProcessor::processBlockFx (juce::AudioBuffer<float>& buffer,
                                             juce::MidiBuffer& midi)
{
    if (vital == nullptr || ! vitalInitialised)
    {
        publishFxClock (false);
        buffer.clear();
        return;
    }

    const int totalSamples = buffer.getNumSamples();
    const int numChannels  = juce::jmin (2, buffer.getNumChannels());
    if (totalSamples <= 0 || numChannels <= 0)
    {
        publishFxClock (false);
        buffer.clear();
        return;
    }

    if (bypassParameter != nullptr && bypassParameter->getValue() > 0.5f)
    {
        publishFxClock (false);
        //  Delay by the same 2 samples the chain costs, or the host's latency
        //  compensation pulls the bypassed audio early.  JUCE's own
        //  processBypassed copies straight through and jasserts on non-zero
        //  latency, so this is written out instead of delegated.
        for (int ch = 0; ch < numChannels; ++ch)
        {
            int pos = fxBypassPos_;
            const float* in  = buffer.getReadPointer (ch);
            float*       dst = buffer.getWritePointer (ch);
            for (int i = 0; i < totalSamples; ++i)
            {
                const float x = in[i];
                dst[i] = fxBypassTail_[ch][pos];
                fxBypassTail_[ch][pos] = x;
                pos = (pos + 1) & 1;
            }
        }
        // Advance once per stereo frame, including odd-sized host blocks.
        fxBypassPos_ = (fxBypassPos_ + totalSamples) & 1;

        for (int ch = numChannels; ch < buffer.getNumChannels(); ++ch)
            buffer.clear (ch, 0, totalSamples);
        return;
    }

    // Keep only the final two dry samples while wet. Re-entering bypass must
    // not replay a previous bypass segment. A one-frame block retains one.
    for (int i = juce::jmax (0, totalSamples - 2); i < totalSamples; ++i)
        for (int ch = 0; ch < numChannels; ++ch)
            fxBypassTail_[ch][(fxBypassPos_ + i) & 1] = buffer.getSample (ch, i);
    fxBypassPos_ = (fxBypassPos_ + totalSamples) & 1;

    audioSampleClock_.fetch_add ((std::uint64_t) totalSamples, std::memory_order_relaxed);

    bool hostTempoActive = false;
    //  Host transport -> engine bpm.  The tempo-synced delays and the LFOs read
    //  this; with no transport (standalone) the engine keeps its own value.
    if (auto* head = getPlayHead())
        if (auto position = head->getPosition())
            if (auto bpm = position->getBpm())
                if (*bpm > 0.0 && *bpm <= std::numeric_limits<float>::max())
                {
                    vital->getEngine()->setBpm ((vital::mono_float) *bpm);

                    hostTempoActive = true;
                    //  A module with a tempo parameter has no other way to learn
                    //  the host's speed: in the synth the rack pushes it, and
                    //  there is no rack here.
                    if (userChain != nullptr)
                        userChain->setHostTempo ((float) *bpm);
                }

    publishFxClock (hostTempoActive);
    vital->processModulationChanges();

    const double sampleTime = 1.0 / juce::jmax (1.0, AudioProcessor::getSampleRate());

    errasynth::MidiChunkCursor cursor (midi);
    for (int offset = 0; offset < totalSamples; )
    {
        // the engine renders fixed 128-sample blocks; chunk the host block to match
        const int numSamples = juce::jmin (totalSamples - offset, (int) vital::kMaxBufferSize);

        jassert ((size_t) numSamples <= fxInput_.size());

        for (int i = 0; i < numSamples; ++i)
        {
            const int s = offset + i;
            vital::poly_float frame;
            frame.set (0, buffer.getSample (0, s));
            frame.set (1, numChannels > 1 ? buffer.getSample (1, s) : buffer.getSample (0, s));
            frame.set (2, 0.0f);
            frame.set (3, 0.0f);
            fxInput_[(size_t) i] = frame;
        }

        vital->getEngine()->correctToTime (lastSecondsTime);
        vital->processMidiChunk (cursor, offset, numSamples);
        vital->processAudioWithInput (&buffer, fxInput_.data(), numChannels, numSamples, offset);

        //  Push the slot table before the chain runs, and after the engine has
        //  processed: the modulation handler lives inside
        //  processAudioWithInput, so this is the first moment a slot's
        //  base+modulation sum is this block's rather than last block's.
        //
        //  In the synth the rack does this from its own process(), because there
        //  it sits on the audio path.  Here it is a submodule with no audio, so
        //  nobody ticks it unless we do - and a slot that is never pushed is a
        //  MODULES knob whose LFO and DAW automation stop at the control table:
        //  the dial moves, the module never hears it.
        if (slotsRack_ != nullptr)
            slotsRack_->processSlotsOnly (numSamples);

        //  User modules, after the effect chain - the same place the rack has in
        //  the synth (sound_engine.cpp, position B2, downstream of
        //  output_total_), so a module hears what the pedals did to the signal
        //  rather than the raw input.
        //
        //  An empty chain is not special-cased on purpose: process() copies
        //  in -> out and returns, which is two memcpys of at most 128 samples -
        //  cheaper than an atomic the audio thread would have to poll to learn
        //  the same thing.
        if (userChain != nullptr && fxModuleIn_.getNumSamples() >= numSamples)
        {
            for (int ch = 0; ch < 2; ++ch)
                fxModuleIn_.copyFrom (ch, 0, buffer, juce::jmin (ch, numChannels - 1),
                                      offset, numSamples);

            const float* inPtrs[2]  = { fxModuleIn_.getReadPointer (0),
                                        fxModuleIn_.getReadPointer (1) };
            float*       outPtrs[2] = { fxModuleOut_.getWritePointer (0),
                                        fxModuleOut_.getWritePointer (1) };

            userChain->process (inPtrs, outPtrs, numSamples);

            for (int ch = 0; ch < numChannels; ++ch)
                buffer.copyFrom (ch, offset, fxModuleOut_, ch, 0, numSamples);
        }

        lastSecondsTime += numSamples * sampleTime;
        offset += numSamples;
    }
}
#endif

// ================= host state =================
//
//  The blob is three length-prefixed strings: the engine state first, exactly
//  what this used to write, then the user module rack, then the piano roll's
//  pattern.  JUCE's writeString carries a length, so a project saved before a
//  segment existed reads back with an empty string there and behaves exactly as
//  it did - the empty string is the signal, no version probe needed.
namespace
{
    // Fixed shape, exactly one field that can hold a quote or a backslash (a
    // path), and mini_json.h parses but does not write - so a small hand-rolled
    // emitter rather than a general one.
    void appendJsonString (juce::String& out, const juce::String& s)
    {
        out << '"';
        for (auto c : s)
        {
            if (c == '"' || c == '\\')  out << '\\' << c;
            else if (c == '\n')         out << "\\n";
            else if (c == '\r')         out << "\\r";
            else if (c == '\t')         out << "\\t";
            else                        out << c;
        }
        out << '"';
    }
}

juce::String ErraSynthAudioProcessor::userModulesToJson (json* snapshotSettings) const
{
    auto* chain = getUserModuleChain();
    if (chain == nullptr)
        return {};

    juce::String out ("{\"version\":1,\"modules\":[");
    bool firstModule = true;
#if ERRA_EXPLICIT_SLOT_WRITES
    // Audio consumes the mask before it stores the slot values. Sample it
    // at a callback boundary so a first write cannot look like a stale lane.
    // Never hold the callback lock during rack traversal or JSON work.
    uint64_t pendingWrites = 0;
    if (chain->ownedModuleCount() != 0)
    {
        const juce::ScopedLock lock (getCallbackLock());
        pendingWrites = chain->pendingSlotWrites();
    }
#endif
    const juce::ScopedLock rackLock (missingModulesLock);
    const auto& pending = missingModules;
    size_t next = 0;
    int position = 0;
    auto emitPending = [&] (bool flush) {
        while (next < pending.size() && (flush || pending[next].position <= position))
        {
            if (! firstModule) out << ',';
            firstModule = false;
            const auto& entry = pending[next++];
            const auto writes = chain->missingWrites (entry.slot);
            if (writes == 0)
                out << entry.savedEntry;
            else
            {
                // Preserve unknown v1 fields. The values themselves remain
                // in engine settings. The mask distinguishes zero from unset.
                auto saved = json::parse (entry.savedEntry.toStdString());
                saved["writtenParams"] = entry.writtenParams | writes;
                out << juce::String (saved.dump());
            }
            ++position;
        }
    };

    chain->visitOwnedModules ([&] (const errasynth::UserModuleHost& module) {
        const auto* host = &module;
        // Loaded straight from bytes with no file behind it: there is nothing a
        // project could point back at, so it is not saved.
        // A fading host is still owned for audio cleanup, but has left the project.
        if (host->isRemoveRequested() || host->sourcePath().empty())
            return;

        emitPending (false);
        ++position;
        if (! firstModule) out << ',';
        firstModule = false;

        out << "{\"path\":";
        // Forward slashes: a backslash would need escaping, and Windows accepts
        // either separator when the path is read back.
        appendJsonString (out, juce::String (host->sourcePath()).replaceCharacter ('\\', '/'));
        out << ",\"name\":";
        appendJsonString (out, juce::String (host->info().name));
        //  Which user_mod_<k>_param_<n> family this module answers to.  It is not
        //  the chain position - see UserModuleHost::slot() - and it has to be in
        //  the file: a project saved after its cards were dragged around would
        //  otherwise reopen with every module back in chain order, i.e. in
        //  different slots than the automation lanes were written against, and
        //  the mix-up would be waiting for the next play.
        out << ",\"slot\":" << host->slot();
        out << ",\"params\":{";

        bool firstParam = true;
        for (int i = 0; i < host->numParameters(); ++i)
        {
            const auto& p = host->parameterInfo (i);
            if (p.address.empty())
                continue;
            if (! firstParam) out << ',';
            firstParam = false;
            // Keyed by address, never by index: an index is a byte offset into
            // the DSP struct and moves whenever the module is recompiled.
            appendJsonString (out, juce::String (p.address));
            // The rack delivers the modulated value to DSP. Saving it here
            // would make a moving LFO look like a rack edit on every undo.
            // Unclaimed slots default to zero, even for nonzero Faust defaults.
            const auto parameter = host->pendingParameter (i);
            float base = parameter.value;
            using Rack = vital::UserModuleRack;
            if (host->slot() >= 0 && host->slot() < Rack::kSlotModuleCount && i < Rack::kSlotParamCount)
            {
                bool useSlot = parameter.from_slot != 0;
#if ERRA_EXPLICIT_SLOT_WRITES
                useSlot |= (pendingWrites & Rack::slotBit (host->slot(), i)) != 0;
#endif
                const auto key = moduleSlotKey (host->slot(), i);
                if (snapshotSettings != nullptr && snapshotSettings->count (key))
                {
                    // Read both halves of the project from the same captured
                    // control. Do not re-read a moving automation lane here.
                    auto& saved = snapshotSettings->at (key);
                    const float raw = saved.get<float>();
                    const float slotValue = p.constrained (p.fromNormalized (raw));
                    if (useSlot)
                        base = slotValue;
                    else if (raw != 0.f && std::abs (base - slotValue) > 1.e-6f)
                    {
                        // A write to an empty slot or a direct module edit can
                        // leave a stale nonzero control. On recall the rack
                        // would replay it over the saved address. Only adjust
                        // this snapshot, never a routed base or the live lane.
                        const auto& links = snapshotSettings->at ("modulations");
                        const bool routed = std::any_of (links.begin(), links.end(), [&] (const json& link) {
                            return link.count ("destination") && link.at ("destination") == key;
                        });
                        if (! routed)
                            saved = juce::jlimit (0.f, 1.f, p.toNormalized (base));
                    }
                }
                else if (useSlot)
                    if (auto* bridge = findBridge (key))
                        base = p.constrained (p.fromNormalized (bridge->getValue()));
            }
            out << ':' << juce::String (base, 6);
        }
        out << "}}";
    });

    emitPending (true);
    out << "]}";
    return out;
}

static uint32_t missingSlotMask (const std::vector<ErraSynthAudioProcessor::MissingUserModule>& entries)
{
    uint32_t mask = 0;
    for (const auto& entry : entries)
        if (entry.slot >= 0 && entry.slot < errasynth::WasmModuleChain::kMaxModules)
            mask |= uint32_t{1} << entry.slot;
    return mask;
}

void ErraSynthAudioProcessor::userModulesFromJson (std::vector<MissingUserModule> entries)
{
    // A project states its whole rack, so this call restates the list of things
    // it could not find as well: entries from the previously loaded project must
    // not survive into this one.
    {
        const juce::ScopedLock sl (missingModulesLock);
        missingModules.clear();
    }

    auto* chain = getUserModuleChain();
    if (chain == nullptr)
        return;

    int restored = 0, missing = 0;
    for (auto& entry : entries)
    {
        const auto path = entry.path;
        auto remember = [&] (const juce::String& reason)
        {
            entry.reason = reason;
            if (entry.name.isEmpty())
                entry.name = juce::File (path).getFileNameWithoutExtension();
            const juce::ScopedLock sl (missingModulesLock);
            missingModules.push_back (std::move (entry));
        };

        juce::File wasm (path);
        juce::File meta (wasm.withFileExtension ("json"));

        // A module the user moved or deleted must not stop the project from
        // opening - the rest of the rack still comes back.  But "moved" and
        // "deleted" are worth telling apart before writing it off: the layout is
        // a rule (a module called X lives at <Modules>/X/X.wasm), so when the
        // recorded path is gone, ask the rule.  A project file records an
        // absolute path, so reorganising the folder used to mean re-pointing
        // every project by hand - which is exactly the chore that stops people
        // from reorganising.
        if (! wasm.existsAsFile() || ! meta.existsAsFile())
        {
            const juce::File found = findUserModuleByName (wasm.getFileNameWithoutExtension());
            if (found != juce::File() && found.withFileExtension ("json").existsAsFile())
            {
                wasm = found;
                meta = found.withFileExtension ("json");
                traceImport ("user modules: relocated " + path + " -> "
                             + found.getFullPathName());
            }
        }

        if (! wasm.existsAsFile() || ! meta.existsAsFile())
        {
            ++missing;
            remember ("file not found");
            traceImport ("user modules: missing " + path);
            continue;
        }

        auto host = std::make_unique<errasynth::UserModuleHost>();
        if (! host->loadFromFile (wasm.getFullPathName().toStdString(),
                                  meta.getFullPathName().toStdString()))
        {
            // The file is there but will not load.  Same card either way: from
            // the user's seat both mean "this slot needs a working module", and
            // the reason line is what tells the two apart.
            ++missing;
            remember (juce::String (host->lastError()));
            traceImport ("user modules: load failed " + path + " - "
                         + juce::String (host->lastError()));
            continue;
        }

        for (const auto& kv : entry.params)
            host->setParameterByName (kv.first.toStdString(), kv.second);

        // The missing file may have returned before this project reopened.
        if (entry.slot >= 0 && entry.slot < errasynth::WasmModuleChain::kMaxModules)
            for (int i = 0; i < host->numParameters() && i < vital::UserModuleRack::kSlotParamCount; ++i)
                if (entry.writtenParams & (uint32_t{1} << i))
                    if (auto* bridge = findBridge (moduleSlotKey (entry.slot, i)))
                        host->setParameterNormalized (i, bridge->getValue());

        //  The slot this module owned when the project was saved, so its
        //  automation lanes find it again after a reorder.
        //
        //  A project written before slots travelled with modules has no such
        //  key, and the fallback is not "any free slot" but `restored` - the
        //  number of modules already put back.  That is precisely the slot this
        //  module used to get under the old position-based rule, including the
        //  case where an earlier module was missing: that one never reached the
        //  rack, so it never took a position, and the next module moved up.  So
        //  an old project reproduces its old layout bit for bit, and a new one
        //  is exact even when something is missing.
        if (chain->addModule (std::move (host), -1, entry.slot < 0 ? restored : entry.slot) >= 0)
            ++restored;
        else
        {
            ++missing;
            remember (juce::String (chain->lastError()));
        }
    }

    chain->reserveMissingSlots (missingSlotMask (missingModules));
    if (restored > 0 || missing > 0)
        traceImport ("user modules: restored " + juce::String (restored)
                     + ", missing " + juce::String (missing));
}

std::vector<ErraSynthAudioProcessor::MissingUserModule>
ErraSynthAudioProcessor::missingUserModules() const
{
    const juce::ScopedLock sl (missingModulesLock);
    return missingModules;
}

void ErraSynthAudioProcessor::discardMissingUserModule (const juce::String& path, int position)
{
    const juce::ScopedLock sl (missingModulesLock);
    for (auto it = missingModules.begin(); it != missingModules.end(); ++it)
        if (it->path == path && (position < 0 || it->position == position))
        {
            const int slot = it->slot;
            for (auto later = missingModules.erase (it); later != missingModules.end(); ++later)
                --later->position;
            if (auto* chain = getUserModuleChain())
            {
                const auto reserved = missingSlotMask (missingModules);
                if (slot >= 0 && slot < errasynth::WasmModuleChain::kMaxModules
                    && (reserved & (uint32_t{1} << slot)) == 0)
                {
                    // Older projects may already share a slot with a live
                    // module. Never disconnect that module's modulation.
                    bool occupied = false;
                    chain->visitOwnedModules ([&] (const errasynth::UserModuleHost& host) {
                        occupied |= host.slot() == slot && ! host.isRemoveRequested();
                    });
                    if (! occupied)
                        for (const auto& link : modulationLinks())
                            for (int i = 0; i < vital::UserModuleRack::kSlotParamCount; ++i)
                                if (link.destination == moduleSlotKey (slot, i))
                                {
                                    vital->disconnectModulation (link.source, link.destination);
                                    break;
                                }
                }
                chain->reserveMissingSlots (reserved);
            }
            return;
        }
}

juce::String ErraSynthAudioProcessor::relocateMissingUserModule (const juce::String& path,
                                                                 const juce::File& wasm, int position)
{
    auto* chain = getUserModuleChain();
    if (chain == nullptr)
        return "engine not ready - cannot relocate yet";

    if (! wasm.existsAsFile())
        return "missing: " + wasm.getFileName();

    const juce::File meta = wasm.withFileExtension ("json");
    if (! meta.existsAsFile())
        return "missing metadata: " + meta.getFileName();

    // Take the claim out under the lock, but build the new module outside it -
    // wasmtime instantiation is slow, and the UI's timer reads this list.
    MissingUserModule claim;
    {
        const juce::ScopedLock sl (missingModulesLock);
        bool found = false;
        for (const auto& m : missingModules)
            if (m.path == path && (position < 0 || m.position == position))
            {
                claim = m;
                found = true;
                break;
            }
        if (! found)
            return "no such missing module";
    }

    auto host = std::make_unique<errasynth::UserModuleHost>();
    if (! host->loadFromFile (wasm.getFullPathName().toStdString(),
                              meta.getFullPathName().toStdString()))
        return "load failed: " + juce::String (host->lastError());

    // The replacement is usually a different build of the same module but not
    // always the same module.  Apply by address, count what took, and say so:
    // "5/5 restored" and "0/5 restored" are different outcomes and a silent
    // success for the second one is how a wrong file goes unnoticed.
    int applied = 0;
    for (const auto& kv : claim.params)
        if (host->setParameterByName (kv.first.toStdString(), kv.second))
            ++applied;

    {
        const juce::ScopedLock sl (missingModulesLock);
        const auto it = std::find_if (missingModules.begin(), missingModules.end(), [&] (const auto& entry) {
            return entry.position == claim.position && entry.savedEntry == claim.savedEntry;
        });
        if (it == missingModules.end())
            return "missing module changed while loading; select it again";

        // An automation lane can move while its module is missing. The audio
        // side has already consumed that move, so seed the replacement now.
        using Chain = errasynth::WasmModuleChain;
        const bool assigned = claim.slot >= 0 && claim.slot < Chain::kMaxModules;
        const auto written = claim.writtenParams | chain->missingWrites (claim.slot);
        restoreModuleBase (*this, *host, claim.slot, written);

        const auto index = claim.position - (int) std::distance (missingModules.begin(), it);
        const auto policy = assigned ? Chain::SlotPolicy::repair : Chain::SlotPolicy::prefer;
        if (chain->addModule (std::move (host), index, claim.slot, policy) < 0)
            return "add failed: " + juce::String (chain->lastError());
#if ERRA_EXPLICIT_SLOT_WRITES
        // The lane may have moved again during WASM preparation. Replay it
        // only after the insertion command is visible to the audio thread.
        if (const auto writes = chain->missingWrites (claim.slot); writes != 0)
            chain->markSlotWrite (uint64_t { writes } << (8 * claim.slot));
#endif
        missingModules.erase (it);
        chain->reserveMissingSlots (missingSlotMask (missingModules));
    }

    traceImport ("user modules: relocated " + path + " -> " + wasm.getFullPathName());

    juce::String report = "relocated to " + wasm.getFileName();
    if (! claim.params.empty())
        report << " - " << applied << "/" << (int) claim.params.size() << " settings restored";
    return report;
}

void ErraSynthAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (vital == nullptr)
        return;

    // never let an exception out here: the host calls this on the message thread
    // while saving a project, and a throw takes the host down with it
    try
    {
        // Hosts can call from a different thread. Never consult undo state.
        // JSON dump is already UTF-8. Write the same four NUL-terminated
        // fields without converting megabytes of PCM through juce::String.
        auto doc = captureEngineState (*vital);
        errasynth::demo::encode (doc, presetDemo());
       #if ! ERRA_FX_ONLY
        doc["erra_pattern_source"] = legacyMix_.load() ? "legacy" : "host";
       #endif
        const auto modules = userModulesToJson (&doc["settings"]);
        const auto engine = doc.dump();
        juce::MemoryBlock block;
        {
            juce::MemoryOutputStream stream (block, false);
            stream.preallocate (engine.size() + modules.getNumBytesAsUTF8() + 1024);
            stream.write (engine.c_str(), engine.size() + 1);
            stream.writeString (modules);
            stream.writeString (juce::String (notePattern_.toString()));
            // Only the AI session id travels with a project.
            stream.writeString (aiSession_.id());
        }
        destData.swapWith (block);
    }
    catch (...)
    {
    }
}

void ErraSynthAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    historyPendingAt_.store (0);
   #if JUCE_WINDOWS
    presetWriteRefusedAt_.store (0);
    ++restoreSerial_;
   #endif
    ++bankEpoch_;
    if (vital == nullptr || data == nullptr || sizeInBytes <= 0)
        return;

    if (static_cast<const char*> (data)[sizeInBytes - 1] != 0)
        return;
    // The first field can be tens of MiB. Parse its bounded UTF-8 bytes
    // directly. Older projects may lack the pattern or session fields.
    const auto* start = static_cast<const char*> (data);
    const auto* end = static_cast<const char*> (std::memchr (start, 0, (size_t) sizeInBytes));
    if (! end || end == start) return;
    const std::string_view text (start, (size_t) (end - start));
    juce::MemoryInputStream stream (end + 1, (size_t) sizeInBytes - text.size() - 1, false);
    const juce::String modules = stream.readString();
    const juce::String pattern = stream.readString();
    const juce::String session = stream.readString();

    //  The rebuild itself lives in applyProjectState(), which undo also calls:
    //  a project load and an undo must not be two slightly different rebuilds,
    //  or "undo sounds right but a saved project does not" becomes a bug class
    //  nobody can bisect.
    if (! applyProjectState (text, modules, pattern, session, true))
        return;

    //  A host restore replaces the engine wholesale, so every snapshot taken
    //  before it points at state that no longer exists - and undoing into it
    //  would sound like a different project. Start again from where the project
    //  actually is. The stack has nothing to offer across that boundary, which
    //  is why canUndo() is false right after a load.
    stopTimer();
    undoCheckClock_.store (ClockCheck::none);
    undoAbsorbPending_ = false;
    undoHistory_.reset (snapshotNow());
}

#if JUCE_STANDALONE_APPLICATION
//==============================================================================
//  "I plugged the keyboard in and nothing happens."
//
//  That is JUCE's desktop default rather than our bug: in
//  juce_audio_plugin_client_Standalone.cpp, autoOpenMidiDevices is true only on
//  mobile, so the `if (autoOpenMidiDevices) startTimer (500)` in
//  juce_StandaloneFilterWindow.h never runs - and the timerCallback it would
//  have started is the only code in JUCE that ever calls
//  setMidiInputDeviceEnabled (id, true).  Until someone opens
//  Options -> Audio/MIDI Settings and ticks an input by hand, the standalone is
//  deaf to hardware; from outside that looks like ErraSynth.settings carrying an
//  empty audioSetup and no MIDIINPUT line at all.
//
//  So open them here, and stay out of the way afterwards - the rule is "any
//  input this file has not made a decision about yet gets switched on":
//    * first run: nothing decided, so every input the OS reports is opened;
//    * later: a keyboard bought three months from now is also nothing we have
//      decided about, so it works too, without another trip to the dialog;
//    * an input the user turned off by hand has been decided about, so it stays
//      off - which is the entire point of honouring a saved choice.
//
//  "Decided about" is a key in the holder's own PropertiesFile, the same
//  ErraSynth.settings that carries audioSetup, holding one device identifier per
//  line.  An identifier is added only after the OS actually opened the port, so
//  a refusal - a port another application has taken, say - is not written down
//  as handled and the next launch tries again.  The key is written even when the
//  list comes out empty, because "scanned, nothing plugged in" and "never
//  scanned" are different states and an empty value says the first one: it is
//  the line to ask for when a user reports that their keyboard does nothing.
//
//  On the #if: this file is compiled once, as shared code, and JUCE builds that
//  target with JUCE_STANDALONE_APPLICATION=JucePlugin_Build_Standalone, which is
//  1 because Standalone is one of our formats.  The macro therefore says nothing
//  about where we are running - the VST3 and VST2 wrappers link this very object.
//  getInstance() returning nullptr is what actually decides, and it is the first
//  thing checked below.
static void enableMidiInputsWeHaveNotSeenBefore()
{
    auto* holder = juce::StandalonePluginHolder::getInstance();

    if (holder == nullptr || holder->settings == nullptr)
        return;                                 // inside a DAW: no holder, nothing to do

    auto& settings = *holder->settings;

    auto decided = juce::StringArray::fromLines (settings.getValue ("midiDecidedInputs"));

    bool changed = false;

    for (auto& device : juce::MidiInput::getAvailableDevices())
    {
        if (decided.contains (device.identifier))
            continue;

        holder->deviceManager.setMidiInputDeviceEnabled (device.identifier, true);

        if (holder->deviceManager.isMidiInputDeviceEnabled (device.identifier))
        {
            decided.add (device.identifier);
            changed = true;
        }
    }

    if (changed || ! settings.containsKey ("midiDecidedInputs"))
    {
        settings.setValue ("midiDecidedInputs", decided.joinIntoString ("\n"));
        holder->saveAudioDeviceState();         // one save for both keys, same file
    }
}
#endif

const juce::String ErraSynthAudioProcessor::getProgramName (int)
{
    return vital != nullptr ? vital->getPresetName() : juce::String ("Init");
}

juce::AudioProcessorEditor* ErraSynthAudioProcessor::createEditor()
{
#if ERRA_FX_ONLY
    ensureVitalReady();

#if JUCE_STANDALONE_APPLICATION
    //  Same reason as the synth build: the standalone has to be listening for
    //  CC before the window is usable, because the wheel is how an effect gets
    //  driven from a controller.
    enableMidiInputsWeHaveNotSeenBefore();
#endif

    //  No control server here on purpose: it is a second listener on a fixed
    //  port, and an effect is loaded many times per project.  Everything the
    //  window needs is on the processor.
    //
    //  ERRA_FX_CONTROL_PORT=1 is the one exception, and it exists because the
    //  window is not the only thing that needs to know a value. `readout`'s
    //  `driven` field is the only readable answer to "is the knob following the
    //  modulation", and without a door into the processor that question can only
    //  be settled by photographing the dial twice - which cannot tell a value
    //  that is stuck from one that happened to be sampled at the same place.
    //  Off unless the variable is set, so a loaded-in-a-project effect still
    //  opens no port.
#if JUCE_STANDALONE_APPLICATION
    if (std::getenv ("ERRA_FX_CONTROL_PORT") != nullptr)
        ensureControlServer();
#endif
    return new ErraSynthEditor (*this);
#else
    ensureVitalReady();
    ensureControlServer();

#if JUCE_STANDALONE_APPLICATION
    //  Before the window appears, so that the first note after launch already has
    //  somewhere to go.  Cheap and idempotent: reads one key, opens what is new.
    enableMidiInputsWeHaveNotSeenBefore();
#endif

    // The standalone has no project file to carry the AI session's id, so the
    // most recent one is resumed here - here and not in the constructor, which is
    // under a "no file IO" rule because host scanners instantiate plugins in a
    // sandbox. A DAW instance never reaches the load: the host's state call has
    // already claimed the session by the time an editor exists (AiSession.h).
    if (juce::JUCEApplicationBase::isStandaloneApp())
        aiSession_.resumeLast();

#if ERRA_SYNTH_OFFICIAL_UI
    return new ErraSynthAudioProcessorEditor (*this);
#else
    return new ErraSynthEditor (*this);
#endif
#endif  // ERRA_FX_ONLY
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ErraSynthAudioProcessor(); }
