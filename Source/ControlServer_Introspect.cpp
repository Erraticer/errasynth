// // The identity commands a new client asks for first: ping,
// hello/info, and help.
//
// One of the control server's command families. This used to be a section of a
// single dispatch() that held every command in one 1400-line body; it now lives
// in its own translation unit, and the router in ControlServer.cpp decides when
// it is asked. The helpers it calls (resolveControlName, writeControl, ...) are
// shared through ControlServerInternal.h.

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"
#include "ui/UiSettings.h"           // the editor preferences (settings command)
#include "erra_build_stamp.h"        // ERRA_VERSION: what this build calls itself

#include "FxpImporter.h"             // the library command reads foreign presets
#include "FxpVitalConverter.h"       // .wav -> vital wavetable JSON for loads
#include "FxBridge.h"                // the generate command's HTTP worker
#include "ui/AiPage.h"               // withDurationClause: one author for the wording
#include "Serum2Importer.h"          // serum 2's fxp shell
#include "SerumTables.h"

#include "synth_parameters.h"
#include "synth_types.h"
#include "sound_engine.h"
#include "synth_gui_interface.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

using namespace errasynth_control;

juce::String ControlServer::handleIntrospect (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    // ---- introspection ----
    if (cmd == "ping")
        return reply (Json::object(), envelope);

    if (cmd == "hello" || cmd == "info")
    {
        Json b;
        b["app"] = "ErraSynth";
       #if ERRA_FX_ONLY
        constexpr bool instrument = false;
       #else
        constexpr bool instrument = true;
       #endif
        b["pluginKind"] = instrument ? "instrument" : "effect";
        // ERRA_VERSION comes from the generated build stamp, i.e. the same
        // number the settings page and the update check compare against. It
        // used to be a literal here, which meant a 0.4.1 binary told every
        // client it was 0.4.0 - and the acceptance run prints this field, so
        // the lie showed up as "version=0.4.0" next to controls=852.
        b["version"] = ERRA_VERSION;
        b["pid"] = currentProcessId();
        b["port"] = port;
        b["instanceId"] = instanceId().toStdString();
        b["preset"] = processor.engine().getPresetName().toStdString();
        auto& controls = controlsOf (processor);
       #if ! ERRA_FX_ONLY
        const int requested = (int) controls.at ("oversampling")->value();
        const int applied = processor.appliedOversampling();
        b["oversamplingStatus"] = Json { { "requested", requested }, { "applied", applied },
            { "factor", processor.effectiveOversampling() }, { "prepared", processor.audioPrepared() },
            { "pending", requested != applied } };
        if (requested != applied)
        {
            b["oversamplingStatus"]["reason"] = processor.rateWaitReason();
            b["oversamplingStatus"]["recovery"] = processor.rateRecovery();
        }
       #endif
        b["controls"] = (int) controls.size();
        b["engineParams"] = vital::Parameters::getNumParameters();
        b["protocol"] = 1;
        b["capabilities"] = Json{{"parameterPrefixes", true}, {"callbackMeter", true}, {"moduleRack", true}, {"moduleMeasure", true}, {"strictBatch", true}, {"parameterPreview", true}, {"physicalUnits", true}, {"saveSnapshot", true}, {"namedSnapshot", true}, {"analysisSegments", true}, {"wavetableStatus", instrument},
                                 {"oscillators", instrument}, {"effectChain", true}, {"wavetableSearch", true},
                                 {"waveFrame", instrument}, {"waveFrameEndpoint", instrument}, {"frameBlend", controls.count ("osc_1_frame_blend") != 0}, {"harmonics", instrument}, {"waveRank", true}, {"lfoShape", true}, {"lfoShapes", true},
                                 {"listen", instrument}};
       #if ! ERRA_FX_ONLY
        b["capabilities"]["isolatedAnalysis"] = true;
        b["capabilities"]["presetEdit"] = processor.supportsPresetEdit();
        b["capabilities"]["applyParameterPreview"] = processor.supportsPresetEdit();
        if (processor.supportsPresetEdit()) b["capabilities"]["parameterReadback"] = true;
        if (processor.wrapperType == juce::AudioProcessor::wrapperType_VST3)
            b["capabilities"]["previewAudioGuard"] = true;
        b["capabilities"]["waveAudition"] = true;
        b["capabilities"]["noteGrid"] = true;
        b["capabilities"]["phraseRender"] = true;
        b["capabilities"]["rollPhrase"] = true;
        b["capabilities"]["routeTrial"] = true;
        b["capabilities"]["patchTrial"] = true;
        b["capabilities"]["offerPatch"] = true;
        b["capabilities"]["waveRecipe"] = true;
       #endif
        //  How this connection was allowed in. Stated because the rule is
        //  otherwise invisible once you are past it: a client that inherited a
        //  connection, or one debugging a refusal, should be able to see that
        //  the port is token-gated rather than guess from the 401-shaped
        //  UNAUTHORIZED it got out of band.
        b["auth"] = "token";
        //  How many connections are on `listen` right now. Stated for the same
        //  reason as auth: a listener that disconnected must release its count
        //  (otherwise the audio thread keeps copying for nobody), and this is
        //  the number a probe can check instead of guessing from CPU.
        b["audioListeners"] = processor.audioTap().listenerCount();
        b["hint"] = "send {\"cmd\":\"help\"} for the command list";
        return reply (b, envelope);
    }

    if (cmd == "help")
    {
        Json b;
        b["commands"] = Json::array({
#if JUCE_MAC
            Json{{"cmd", "hello|info"}, {"args", "token"}, {"does", "identity, port, preset, control count. Every request on a socket must carry \"token\" - the value in this instance's discovery card (~/Library/ErraSynth/instances/<pid>*.json) - until that connection has been let in once; tools/errasynth_client.py reads the card for you, and the in-process AI page does not need it. A sandboxed host may use a container."}},
#else
            Json{{"cmd", "hello|info"}, {"args", "token"}, {"does", "identity, port, preset, control count. Every request on a socket must carry \"token\" - the value in this instance's discovery card (%APPDATA%/ErraSynth/instances/<pid>*.json) - until that connection has been let in once; tools/errasynth_client.py reads the card for you, and the in-process AI page does not need it"}},
#endif
            Json{{"cmd", "list"}, {"args", "prefix? or prefixes[1..8]?"}, {"does", "every control with range/units/enum labels/current value"}},
            Json{{"cmd", "get"}, {"args", processor.supportsPresetEdit() ? "name | names[] | checkId" : "name | names[]"}, {"does", "read current values"}},
            Json{{"cmd", "readout"}, {"args", "name"}, {"does", "diagnose why a driven read differs from its slider: raw, readout state, driven value"}},
            Json{{"cmd", "set"}, {"args", "name, value|label"}, {"does", "write one (clamped to its range)"}},
            Json{{"cmd", "previewParameters"}, {"args", "values{}, [presetEdit]"}, {"does", "strict dry run. With presetEdit on VST3 or standalone instruments, valid previews include a single-use previewId."}},
            Json{{"cmd", "applyParameterPreview"}, {"args", "previewId[, allowStoppedAudio]"}, {"does", "Apply the reviewed edit once. VST3 checks for new audio blocks. PREVIEW_NEEDS_AUDIO retains the preview without writing. Only allow a stopped edit if explicitly requested."}},
            Json{{"cmd", "setManyStrict"}, {"args", "values{}"}, {"does", "validate all names and ranges before writing a single undo group"}},
            Json{{"cmd", "setPresetParameters"}, {"args", "values{}"}, {"does", "strict instrument edit without automation points. Check presetEdit and read back through the bridge."}},
            Json{{"cmd", "setMany"}, {"args", "values{} | pairs[][name,value]"}, {"does", "write many"}},
            Json{{"cmd", "reset"}, {"args", "name? | prefix?"}, {"does", "back to the parameter default"}},
            Json{{"cmd", "undo|redo"}, {"does", "step the editor's undo stack; a drag is one step, a preset switch is one step, and the whole state (LFO shapes, routes, module rack) comes back with it"}},
            Json{{"cmd", "modules"}, {"args", "action=list|load|set|move|remove|measure"}, {"does", "List installed Faust effects and rack. Writes require expectedInstanceId. Load by key, edit by moduleId and exact address in native units. Position is 1-based. Measure one moduleId offline with input=tone|noise|note, optional wavDir."}},
            Json{{"cmd", "performance"}, {"args", "action=start|read|stop"}, {"does", "default off. start resets per-instance callback timings. stop freezes the report"}},
            Json{{"cmd", "undoInfo"}, {"does", "where the cursor stands without moving it: canUndo, canRedo, depth, position"}},
            Json{{"cmd", "mod"}, {"args", "action=lfo_shapes|lfo_shape|sources|destinations|list|connect|disconnect|set|curve, prefix?, slot?, source?, destination?, amount?, power?, bipolar?, stereo?, bypass?, index?, name?, axis?, op?, points?, smooth?, count?"}, {"does", "lfo_shapes reads all eight curves. lfo_shape lfo=1..8 op=get|preview|set points=[[phase,level,power?],...] phase 0..1 increasing, level 0..1 up. The modulation matrix; sources/destinations take an optional name prefix, connect takes source+destination and an optional amount (0 makes it inert; omitting it uses the target's default), set changes amount/power/bipolar/stereo/bypass of an existing link (power bends the remap curve), and curve reads or rewrites one link's remap shape (op=get|set|preset|reset|flip|samples|probe|list)"}},
            Json{{"cmd", "import"}, {"args", "path"}, {"does", "load .errasynth / .fxp / .SerumPreset / .vital - dispatched on content, so a renamed file still loads"}},
            Json{{"cmd", "saveSnapshot"}, {"args", "path [nameFromFile:bool]"}, {"does", "backup to a new .errasynth file without renaming the patch"}},
            Json{{"cmd", "save"}, {"args", "path, overwrite?"}, {"does", "write the live state as .vital / .errasynth / .fxp (Serum 1); refuses an existing file unless overwrite is true. Every command that writes a path you name - this, export, analyze's wav, generate's path, diagnostics collect, page snapshot - writes only audio (wav aif aiff flac mp3 ogg), patch (fxp vital errasynth errawt) or data (json mid midi zip png) files, and only inside your home folder, the temp folder or the content tree. Anything else comes back PATH_REFUSED"}},
            Json{{"cmd", "generate"}, {"args", "prompt, seconds?, name?, path?, endpoint?, model?, key?"},
                                     {"does", "ask the sound-generation service for a short clip and load it into the sample oscillator. endpoint overrides the configured one for this call, and may name a machine on this network - loopback, a private address, or a local name like 'tts-box' - and nothing else; a service on the internet goes in SETTINGS first (`settings genEndpoint=...`), and anything else comes back ENDPOINT_REFUSED. Only http and https are reachable at all: file: is refused, and so is a download address the service hands back that is not http(s)"}},
            Json{{"cmd", "preset"}, {"does", "current preset name"}},
            Json{{"cmd", "settings"}, {"args", "flagImportGaps? | serumDir? | serum2Dir? | vitalDir? | contentDir? | generatedDir? | genEndpoint? | genModel? | genKey? | genMaxSeconds? | aiSettingsOpen? | themeName?"}, {"does", "read (and optionally set) the editor preferences in settings.json"}},
            Json{{"cmd", "note"}, {"args", "action=on|off|allOff|chord|release, note, notes[], velocity, channel?"}, {"does", "play the built-in keyboard so you can audition; chord presses several notes at once; release lets go of every note still held from an earlier call and reports how many. There is no duration here: a hold is the caller's, so one that dies mid-hold is recovered with release or allOff"}},
            Json{{"cmd", "pattern"}, {"args", "action=get|set|clear|load|export, length?, swing?, notes[]?, data?, units?"}, {"does", "the piano roll's notes: read/replace/clear them, round-trip the serialised form, or export one pass as a .mid in the MIDI folder; action=set takes units=steps (default, sixteenth notes) or units=ticks (96 per quarter, what get returns) - omitting units on set means steps, and passing 'beats' is treated as steps, not beats. length runs 1..1024 steps or 1..24576 ticks (64 bars) and defaults to 64 steps (4 bars), but when length is omitted the pattern grows to fit the last note; a pattern holds at most 2048 notes. The reply's droppedOver counts notes dropped for starting at or past the final length and droppedFull counts notes the capacity refused - neither is silent"}},
            Json{{"cmd", "transcribe"}, {"args", "path, bpm?, maxSeconds?, startSeconds?, clear?, mergeHarmonics?, requireOnset?, frameThreshold?, onsetThreshold?"}, {"does", "an audio file in, notes onto the piano roll: the only command that both reads a file from disk and writes the roll, and the slowest ordinary one because it decodes the whole file. clear (default true) replaces the roll first; bpm anchors the grid, maxSeconds caps how much source is decoded, startSeconds moves the read window. The reply counts what landed and carries a capped preview of the first notes. The decoder overrides exist for reproducing the official numbers, not for ordinary use"}},
            Json{{"cmd", "diagnostics"}, {"args", "action=plan|collect|open, saveTo?, options{logsPerFamily, includeImportTrace, includeSettings, redactSecrets, includeInstanceCards, importTraceTailKb}"}, {"does", "what the SETTINGS page's SAVE BUNDLE does: plan lists every entry a bundle would carry (and writes nothing), collect writes it as a .zip, open reveals the log folder"}},
            Json{{"cmd", "skin"}, {"args", "action=list|get|set|setMany|reset|save|load|style|setStyle, name, names[], value, values{}, author?, description?, key?"}, {"does", "the editor's 59 colour slots and the shape block: list returns every name with the colour it holds now, the skins this build can wear, the current style and the style keys with their ranges; set writes one live; setMany writes a map with one apply; reset returns the stock table; save writes a .erratheme and wears it; load picks one by name; style reads the shape alone; setStyle writes shape/radius/shadow/depth/lightBias/light/dark live (font is read only)"}},
            Json{{"cmd", "analyzeIsolated"}, {"args", "note?, seconds?, velocity?, slot?, candidates?, grid? (notes and velocitiesMidi), phrase?, routeTrial?, patchTrial?, offerPatch?, keepReference?, comparePhrase?, wavDir?"}, {"does", "measure current instrument snapshot without suspending it; excludes user rack"}},
            Json{{"cmd", "analyze"}, {"args", "note?, seconds?, velocity?, wav?"}, {"does", "render one note offline and measure it: rms/peak/crest, attack time, spectral centroid and bandwidth, an eight-band energy profile, stereo width, and a fingerprint. `wav` keeps the render it measured, and a name with no extension gets .wav. Brief audio pause while it renders"}},
            Json{{"cmd", "export"}, {"args", "wav, preset?, json?, overwrite?, seconds?, note?, velocity?, genome?"}, {"does", "render once and write the three files that make the result portable: the audio, the preset that produced it, and a sidecar naming both - one render, so the pair that was measured is the pair that was saved. The other two files default to the wav's own name (.vital and .match.json); an existing file is refused before the render unless overwrite is true; ok is false only when the wav landed and the preset save did not"}},
            Json{{"cmd", "sample"}, {"args", "action=info|roots|zones|slice|selftest, path?, firstKey?, maxKeys?, sensitivity?, force?, onePerSound?, soundMergeDb?"}, {"does", "one audio file in: info measures it (level, f0, attack, centroid, an eight-band profile); roots lists every folder the sample strip offers with file counts; zones reads the zone table back from the engine, which is the check that a slice landed (slice's own reply only says what it built); slice cuts the file into a kit from firstKey (36 = C1) for at most maxKeys keys, with sensitivity moving the onset line and force standing in for the page's cut-anyway; selftest runs the analyser's eight cases"}},
            Json{{"cmd", "page"}, {"args", "name, snapshot?"}, {"does", "bring one editor tab to the front by name (AI, OSC, SAMPLE, FX, MODULES, MATRIX, ROLL, REC, TRANSCRIBE, PRESETS); snapshot also writes that page as a PNG via the component's own renderer. For screenshots, because PrintWindow returns black on this window. The SETTINGS overlay is not a tab: it has no name here and this command cannot open it"}},
            Json{{"cmd", "library"}, {"args", "action=list|wavetables|wavetable_frame|wavetable_generate|wavetable_apply|wavetable_status|wavetable_load|wavetable_save|preset_read, library=errasynth|serum|serum2|vital, path?, slot?, name?, query?, offset?, limit?, rank?, harmonics?, endHarmonics?, frames?, recipe?"}, {"does", "the four on-disk libraries. list walks folders; wavetable_frame reads, previews or edits a Wave Source by position 0..256 with revision guard; wavetable_generate builds a slot from sine harmonics and optional endHarmonics. rank=bright|dark|moving measures source frames. wavetable_status reads OSC 1-3 name, rendered frames and renderId. wavetables searches by query, pages using offset/limit and nextOffset, returns each match as a path relative to the library root (capped at 300, the synth's own .errawt first) and those are exactly the strings wavetable_load takes back; wavetable_load reads .errawt / .vitaltable / .wav (2048-sample frames) into slot 0-2; wavetable_save writes a slot out as .errawt and returns rel, the relative form to load it again (its absolute path cannot be loaded); preset_read summarises one foreign preset. Paths resolve under the library root and '..' is refused"}},
            Json{{"cmd", "watch"}, {"args", "on, hz?, prefix?"}, {"does", "push {\"event\":\"changed\"} lines as values move"}},
            Json{{"cmd", "listen"}, {"args", "on?, seconds?, hz?, format?, channels?"}, {"does", "push {\"event\":\"audio\"} frames of the live output over this connection: s16le (default) or f32le, base64, interleaved; channels 1 or 2. seconds defaults to 5 and caps at 30, hz defaults to 20 (1-60); the window ends with {\"event\":\"audio_end\"}. Only for a model that can hear audio - a text-only model must use analyze instead. Heavy commands (analyze/export/transcribe/generate) suspend audio, so a window overlapping one is silent"}},
            Json{{"cmd", "ping"}, {"does", "liveness"}}
        });
        //  Stated because it decides what a client may do in parallel, and
        //  there is no way to see the rule from a reply. Before this, every
        //  socket shared one service loop: a `generate` waiting on a remote
        //  service held every other client's `get` for up to 320 s, and nothing
        //  in the protocol said so. Now each connection is served on its own
        //  thread; one connection's requests stay in the order it sent them,
        //  connections do not wait for each other, and the five commands that
        //  touch the engine for seconds take turns with each other.
        b["concurrency"] = "one connection is served on its own thread: a slow command "
                           "(analyze, render, export, transcribe, generate) does not hold "
                           "other connections. Within one connection requests are answered "
                           "in order. Those five take turns with each other, because each "
                           "suspends or rewrites engine state; everything else runs "
                           "concurrently.";
        return reply (b, envelope);
    }

    return {};
}
