cmake_minimum_required(VERSION 3.22)

set(CMAKE_CXX_STANDARD 17)
project(ErraSynth VERSION 0.4.32)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Both archives and BinaryData are linked into the VST3 shared object.
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

if(NOT DEFINED ENV{JUCE_PATH})
    set(ENV{JUCE_PATH} "${CMAKE_CURRENT_SOURCE_DIR}/../JUCE")
endif()

# vital sources: a copy of ../vital-src with the OpenSynth fork patches applied.
# It lives *outside* the repo, which is why scripts/setup-vital.sh exists - that is
# the one command that regenerates it.  Override with -DVITAL_SRC=<path> or the
# VITAL_SRC environment variable.
#
# Windows keeps it at a short path (D:/vital) on purpose: MAX_PATH truncates the
# obj file names ninja derives from these deep source paths.  macOS has no such
# limit and gets the sibling directory the setup script defaults to.
if(NOT DEFINED VITAL_SRC)
    if(DEFINED ENV{VITAL_SRC})
        set(VITAL_SRC "$ENV{VITAL_SRC}")
    elseif(WIN32)
        set(VITAL_SRC "D:/vital")
    else()
        set(VITAL_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../vital")
    endif()
endif()

# External Vital trees survive product upgrades. Check both halves of the
# 0.4.17 sample bank lifetime change before compiling any targets.
set(ERRA_SAMPLE_HEADER "${VITAL_SRC}/src/synthesis/producers/sample_source.h")
file(STRINGS "${ERRA_SAMPLE_HEADER}" ERRA_ZONE_OFFSETS REGEX "bool setZoneOffsets")
if(NOT ERRA_ZONE_OFFSETS)
    message(FATAL_ERROR "Zone prototype needs new Sample headers and libraries. Run scripts/setup-vital.sh in a fresh VITAL_DST and configure a clean build with VITAL_SRC.")
endif()
set(ERRA_SAMPLE_SOURCE "${VITAL_SRC}/src/synthesis/producers/sample_source.cpp")
if(EXISTS "${ERRA_SAMPLE_HEADER}" AND EXISTS "${ERRA_SAMPLE_SOURCE}")
    file(STRINGS "${ERRA_SAMPLE_HEADER}" ERRA_SAMPLE_API REGEX "captureForAnalysis[(]")
    file(STRINGS "${ERRA_SAMPLE_HEADER}" ERRA_BANK_READ REGEX "class BankRead")
    file(STRINGS "${ERRA_SAMPLE_SOURCE}" ERRA_BANK_SWAP REGEX "published_[.]exchange[(]")
    file(STRINGS "${ERRA_SAMPLE_SOURCE}" ERRA_BANK_PROCESS REGEX "Sample::BankRead bank[(]")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ERRA_SAMPLE_HEADER}" "${ERRA_SAMPLE_SOURCE}")
endif()
if(NOT ERRA_SAMPLE_API OR NOT ERRA_BANK_READ OR NOT ERRA_BANK_SWAP OR NOT ERRA_BANK_PROCESS)
    message(FATAL_ERROR "Missing or outdated Vital fork at ${VITAL_SRC}. ErraSynth ${PROJECT_VERSION} requires safe sample bank publication. Rebuild with scripts/setup-vital.sh into a fresh VITAL_DST and configure VITAL_SRC to match. Preserve any local engine changes first.")
endif()

file(STRINGS "${ERRA_SAMPLE_SOURCE}" ERRA_SHARED_ZONES REGEX "ERRA_SYNTH_SHARED_SAMPLES")
if(NOT ERRA_SHARED_ZONES)
    message(FATAL_ERROR "Vital fork lacks shared multi-sample buffers. Run scripts/setup-vital.sh with a fresh VITAL_DST and set VITAL_SRC to that directory.")
endif()

# Older Vital builds restore an empty zone as four frames of user audio.
file(STRINGS "${ERRA_SAMPLE_SOURCE}" ERRA_EMPTY_ZONE_NAME REGEX "erra_empty_name")
file(STRINGS "${ERRA_SAMPLE_SOURCE}" ERRA_EMPTY_ZONE_READ REGEX "isEmptySlot[(]entry[)]")
if(NOT ERRA_EMPTY_ZONE_NAME OR NOT ERRA_EMPTY_ZONE_READ)
    message(FATAL_ERROR "The selected Vital fork cannot restore empty sample zones. Run scripts/setup-vital.sh with a fresh VITAL_DST and configure with that VITAL_SRC.")
endif()

# Real single-zone clips can retain a separate row label without duplicating PCM.
file(STRINGS "${ERRA_SAMPLE_SOURCE}" ERRA_ZONE_NAME_WRITE REGEX "erra_zone_name.*= view")
file(STRINGS "${ERRA_SAMPLE_SOURCE}" ERRA_ZONE_NAME_READ REGEX "erra_zone_name.*get<std::string>")
if(NOT ERRA_ZONE_NAME_WRITE OR NOT ERRA_ZONE_NAME_READ)
    message(FATAL_ERROR "The selected Vital fork cannot retain single-zone sample names. Run scripts/setup-vital.sh with a fresh VITAL_DST and configure with that VITAL_SRC.")
endif()

file(STRINGS "${ERRA_SAMPLE_SOURCE}" ERRA_EMPTY_ZONE_OVERLAP REGEX "data.*!= silent.*data.*== silent")
if(NOT ERRA_EMPTY_ZONE_OVERLAP)
    message(FATAL_ERROR "The selected Vital fork lets empty sample zones mask loaded audio. Run scripts/setup-vital.sh with a fresh VITAL_DST and configure with that VITAL_SRC.")
endif()

# The loop pyramid now starts at native rate. Mixing an old producer with
# the new reader (or vice versa) would select the wrong playback level.
file(STRINGS "${ERRA_SAMPLE_HEADER}" ERRA_SHARED_SAMPLE_READ REGEX "index -= kUpsampleTimes")
file(STRINGS "${ERRA_SAMPLE_SOURCE}" ERRA_DUPLICATE_SAMPLE_WRITE REGEX "loop_destination[.]insert")
if(NOT ERRA_SHARED_SAMPLE_READ OR ERRA_DUPLICATE_SAMPLE_WRITE)
    message(FATAL_ERROR "Vital fork needs matching shared sample buffers. Run scripts/setup-vital.sh with a fresh VITAL_DST and point VITAL_SRC to it.")
endif()

# Whole-state host saves still embed PCM. Private undo snapshots restore
# the bank separately and need both overloads from the same Vital fork.
set(ERRA_SAVE_HEADER "${VITAL_SRC}/src/common/load_save.h")
set(ERRA_SAVE_SOURCE "${VITAL_SRC}/src/common/load_save.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ERRA_SAVE_HEADER}" "${ERRA_SAVE_SOURCE}")
foreach(part IN ITEMS HEADER SOURCE)
    file(STRINGS "${ERRA_SAVE_${part}}" ERRA_UNDO_WRITE REGEX "stateToJson.*bool include_sample")
    file(STRINGS "${ERRA_SAVE_${part}}" ERRA_UNDO_READ REGEX "jsonToState.*bool restore_sample")
    if(NOT ERRA_UNDO_WRITE OR NOT ERRA_UNDO_READ)
        message(FATAL_ERROR "Vital fork lacks shared sample undo support. Rebuild with scripts/setup-vital.sh in a fresh VITAL_DST and point VITAL_SRC to it.")
    endif()
endforeach()

# Serum 2 imports publish editable tables prepared on a private worker.
foreach(header IN ITEMS common/wavetable/wavetable_creator.h synthesis/lookups/wavetable.h common/fourier_transform.h)
    set(ERRA_WT_HEADER "${VITAL_SRC}/src/${header}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ERRA_WT_HEADER}")
    file(STRINGS "${ERRA_WT_HEADER}" ERRA_WT_SUPPORT REGEX "void swapPrepared|class ScopedScratch")
    if(NOT ERRA_WT_SUPPORT)
        message(FATAL_ERROR "Vital fork lacks wavetable preparation support in ${header}. Rebuild with scripts/setup-vital.sh in a fresh VITAL_DST.")
    endif()
endforeach()

# A cached 0.4.17 dependency can have BankRead but still leave a master
# channel note running after the host's MIDI initialization.
set(ERRA_MIDI_SOURCE "${VITAL_SRC}/src/common/midi_manager.cpp")
file(STRINGS "${ERRA_MIDI_SOURCE}" ERRA_MASTER_CC123 REGEX "include_master = .*kAllNotesOff")
if(NOT ERRA_MASTER_CC123)
    message(FATAL_ERROR "Vital fork lacks the MPE master CC123 fix. Run scripts/setup-vital.sh with a fresh VITAL_DST and point VITAL_SRC to it.")
endif()
# Both MPE zones include their master, and pedal-up follows pedal-down targets.
file(STRINGS "${ERRA_MIDI_SOURCE}" ERRA_PEDAL_LO REGEX "isMpeChannelMasterLowerZone[(]channel[)] [?] lowerZoneEndChannel[(][)] : channel")
file(STRINGS "${ERRA_MIDI_SOURCE}" ERRA_PEDAL_HI REGEX "isMpeChannelMasterUpperZone[(]channel[)] [?] upperZoneStartChannel[(][)] : channel")
file(STRINGS "${ERRA_MIDI_SOURCE}" ERRA_PEDAL_UP REGEX "releaseSustain[(]sample_position, channel[)]")
file(STRINGS "${ERRA_MIDI_SOURCE}" ERRA_PEDAL_OFF REGEX "sustainOffRange[(]sample_position, start, i - 1[)]")
if(NOT ERRA_PEDAL_LO OR NOT ERRA_PEDAL_HI OR NOT ERRA_PEDAL_UP OR NOT ERRA_PEDAL_OFF)
    message(FATAL_ERROR "Vital fork lacks the MPE CC64 and CC121 recovery fix. Run scripts/setup-vital.sh with a fresh VITAL_DST and point VITAL_SRC to it.")
endif()
# setZonedPitchWheel uses an inclusive endpoint. MIDI channel 16 is index 15.
file(STRINGS "${ERRA_MIDI_SOURCE}" ERRA_UPPER_BEND REGEX "setZonedPitchWheel[(]value, upperMasterChannel[(][)], upperMasterChannel[(][)][)]")
if(NOT ERRA_UPPER_BEND)
    message(FATAL_ERROR "Vital fork lacks the MPE upper master pitch fix (last index 15). Run scripts/setup-vital.sh in a fresh VITAL_DST and point VITAL_SRC to it.")
endif()
# These three files share MidiManager state. A partially refreshed fork may
# still compile with incompatible allocation and dispatch code.
foreach(ERRA_ZONE_FILE IN ITEMS midi_manager.cpp midi_manager.h synth_base.cpp)
    set(ERRA_ZONE_PATH "${VITAL_SRC}/src/common/${ERRA_ZONE_FILE}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ERRA_ZONE_PATH}")
    file(READ "${ERRA_ZONE_PATH}" ERRA_ZONE_SOURCE)
    if(ERRA_ZONE_FILE STREQUAL "midi_manager.cpp")
        set(ERRA_ZONE_MARKERS "void MidiManager::setVst3Zone(int master, int count)"
                              "const Zone from = zone(channel, old_lower, old_upper)"
                              "setZonedPitchWheel(bends[to], channel, channel)"
                              "setZonedPitchWheel(global_bend_.load(), channel, channel)")
    elseif(ERRA_ZONE_FILE STREQUAL "midi_manager.h")
        set(ERRA_ZONE_MARKERS "void setVst3Zone(int master, int count)"
                              "void globalPitchChanged(float base)" "std::atomic<float> global_bend_"
                              "unsigned preparePitchLoad(bool project, unsigned ordinary_channels)")
    else()
        set(ERRA_ZONE_MARKERS "midi_manager_->globalPitchChanged(0.0f)" "midi_manager_->globalPitchChanged(value)")
    endif()
    foreach(ERRA_ZONE_MARKER IN LISTS ERRA_ZONE_MARKERS)
        string(FIND "${ERRA_ZONE_SOURCE}" "${ERRA_ZONE_MARKER}" ERRA_ZONE_POS)
        if(ERRA_ZONE_POS EQUAL -1)
            message(FATAL_ERROR "Stale Vital MPE zone support in ${ERRA_ZONE_FILE}. Regenerate with scripts/setup-vital.sh in a fresh VITAL_DST and rebuild all targets.")
        endif()
    endforeach()
endforeach()

# The master-channel fix alone still clears keys held by other zones.
set(ERRA_VOICE_SOURCE "${VITAL_SRC}/src/synthesis/framework/voice_handler.cpp")
set(ERRA_VOICE_HEADER "${VITAL_SRC}/src/synthesis/framework/voice_handler.h")
file(STRINGS "${ERRA_VOICE_SOURCE}" ERRA_PROJECT_WHEEL REGEX "project_mod_wheel_ : mod_wheel_values_")
file(STRINGS "${ERRA_VOICE_HEADER}" ERRA_PROJECT_WHEEL_FIELD REGEX "mono_float project_mod_wheel_")
if(NOT ERRA_PROJECT_WHEEL OR NOT ERRA_PROJECT_WHEEL_FIELD)
    message(FATAL_ERROR "Vital fork lacks isolated PROJECT CC1. Rebuild via scripts/setup-vital.sh in a fresh VITAL_DST and use a clean build directory.")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ERRA_VOICE_HEADER}")
file(STRINGS "${ERRA_VOICE_SOURCE}" ERRA_SCOPED_KEYS REGEX "pressed_notes_[.]size[(][)] > kept")
if(NOT ERRA_SCOPED_KEYS)
    message(FATAL_ERROR "Vital fork lacks per-channel held-key cleanup. Rebuild with scripts/setup-vital.sh into a fresh VITAL_DST and configure VITAL_SRC to match.")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ERRA_VOICE_SOURCE}")
foreach(engine IN ITEMS synth_engine effects_engine)
    set(kill_source "${VITAL_SRC}/src/synthesis/${engine}/sound_engine.cpp")
    file(STRINGS "${kill_source}" offline_kill REGEX "SoundEngine::beginOfflineKill")
    if(NOT offline_kill)
        message(FATAL_ERROR "Vital fork lacks offline voice cleanup. Rebuild with scripts/setup-vital.sh into a fresh VITAL_DST and configure VITAL_SRC to match.")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${kill_source}")
endforeach()

# Host resets and preview cleanup both rely on the modules resetting their own
# history. An older external tree can still compile but leave stale samples.
function(erra_require_reset path marker)
    set(source "${VITAL_SRC}/src/synthesis/${path}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(READ "${source}" code)
    string(FIND "${code}" "${marker}" match)
    if(match EQUAL -1)
        message(FATAL_ERROR "Outdated audio reset support in ${path}. Run scripts/setup-vital.sh with a fresh VITAL_DST and configure VITAL_SRC to match.")
    endif()
endfunction()
erra_require_reset(effects_engine/sound_engine.cpp "SoundEngine::resetAudioHistory()")
erra_require_reset(filters/decimator.cpp "num_stages_ = 0;")
erra_require_reset(filters/diode_filter.cpp "high_pass_feedback_.reset(constants::kFullMask)")
erra_require_reset(modules/chorus_module.cpp "ChorusModule::hardReset()")
erra_require_reset(modules/distortion_module.cpp "DistortionModule::hardReset()")
erra_require_reset(modules/reorderable_effect_chain.cpp "void hardReset() override")
erra_require_reset(modules/reverb_module.cpp "reverb_->clearOutputDelay()")

# The engine is built outside this repository.
file(STRINGS "${VITAL_SRC}/src/synthesis/producers/spectral_morph.h"
    ERRA_HARMONIC_TAIL REGEX "clearHarmonicTail[(]wave_start")
if(NOT ERRA_HARMONIC_TAIL)
    message(FATAL_ERROR "Vital fork lacks the 0.4.11 harmonic cutoff fix. Use scripts/setup-vital.sh with a fresh VITAL_DST and configure VITAL_SRC to match.")
endif()

set(ERRA_RACK_SOURCE "${VITAL_SRC}/src/synthesis/modules/user_module_rack")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ERRA_RACK_SOURCE}.h" "${ERRA_RACK_SOURCE}.cpp")
file(STRINGS "${ERRA_RACK_SOURCE}.cpp" ERRA_DYNAMIC_RACK_REGISTRY REGEX "^#define ERRA_DYNAMIC_RACK_REGISTRY 1")
if(NOT ERRA_DYNAMIC_RACK_REGISTRY)
    message(FATAL_ERROR "Vital fork lacks multi-instance rack registration. Rebuild with scripts/setup-vital.sh into a fresh VITAL_DST and point VITAL_SRC to it.")
endif()
file(STRINGS "${ERRA_RACK_SOURCE}.h" ERRA_RACK_WRITES_API REGEX "^#define ERRA_EXPLICIT_SLOT_WRITES 1")
file(STRINGS "${ERRA_RACK_SOURCE}.cpp" ERRA_RACK_WRITES_DSP REGEX "chain->takeSlotWrites[(][)]")
if(ERRA_RACK_WRITES_API AND ERRA_RACK_WRITES_DSP)
    set(ERRA_HAS_SLOT_WRITES_SOURCE 1)
endif()

set(ERRA_OSCILLATOR_SOURCE "${VITAL_SRC}/src/synthesis/producers/synth_oscillator.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ERRA_OSCILLATOR_SOURCE}")
file(STRINGS "${ERRA_OSCILLATOR_SOURCE}" ERRA_HAS_FRAME_REUSE_SOURCE
    REGEX "^#define ERRA_REUSE_PLAIN_FRAMES 1")
file(STRINGS "${ERRA_OSCILLATOR_SOURCE}" ERRA_FRAME_BLEND REGEX "input[(]kFrameBlend[)]")
if(NOT ERRA_FRAME_BLEND)
    message(FATAL_ERROR "Vital fork lacks Frame Blend. Refresh the patched Vital source before building.")
endif()

# ---- JUCE ----
#   A plain JUCE source tree with `patches/juce-errasynth.patch` applied.  Three
#   ways to point at one, in this order: the CMake variable (what the docs and
#   pack-vital-source.sh pass), the environment variable (what the build scripts
#   export), then the layout this project has always used, ../JUCE.  The order
#   matters: everything that worked before keeps working, and a fresh clone with
#   JUCE checked out beside it no longer needs any variable at all.
if(DEFINED JUCE_PATH AND NOT "${JUCE_PATH}" STREQUAL "")
    set(ERRA_JUCE_DIR "${JUCE_PATH}")
elseif(DEFINED ENV{JUCE_PATH} AND NOT "$ENV{JUCE_PATH}" STREQUAL "")
    set(ERRA_JUCE_DIR "$ENV{JUCE_PATH}")
else()
    set(ERRA_JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../JUCE")
endif()

if(NOT EXISTS "${ERRA_JUCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "JUCE not found at '${ERRA_JUCE_DIR}'.\n"
        "Point -DJUCE_PATH=<tree> at a JUCE 8.0.6 source tree with "
        "patches/juce-errasynth.patch applied, or check one out beside this "
        "repository as ../JUCE.")
endif()

# An older fork accepts the whitelist flag but silently sends CC120 to the
# shared sink. Check the actual wrapper and rerun configure if it changes.
set(ERRA_VST3_WRAPPER "${ERRA_JUCE_DIR}/modules/juce_audio_plugin_client/juce_audio_plugin_client_VST3.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ERRA_VST3_WRAPPER}")
if(EXISTS "${ERRA_VST3_WRAPPER}")
    file(STRINGS "${ERRA_VST3_WRAPPER}" ERRA_JUCE_WHITELIST REGEX "isEmulatedMidiController [(]i[)]")
    file(STRINGS "${ERRA_VST3_WRAPPER}" ERRA_JUCE_CC120 REGEX "^ *#if JUCE_VST3_APPEND_CC120$")
    file(STRINGS "${ERRA_VST3_WRAPPER}" ERRA_JUCE_PRESET_SYNC REGEX "param->refreshFromProcessor")
    file(STRINGS "${ERRA_VST3_WRAPPER}" ERRA_JUCE_CC120_REVERSE REGEX "parameterToMidiController.*kCtrlAllSoundsOff")
    file(STRINGS "${ERRA_VST3_WRAPPER}" ERRA_ZONE_HOOK REGEX "erra::zoneBlockFor")
    file(STRINGS "${ERRA_VST3_WRAPPER}" ERRA_HOST_POINT REGEX "hostInputsFor .*repeatedHostPoint")
    file(STRINGS "${ERRA_VST3_WRAPPER}" ERRA_HOST_EDIT REGEX "hostInputsFor .*sent [(]parameterIndex[)]")
    file(STRINGS "${ERRA_VST3_WRAPPER}" ERRA_HOST_PASS REGEX "erraInputs.endInput [(]editsBeforeBlock[)]")
    if(NOT ERRA_HOST_POINT OR NOT ERRA_HOST_EDIT OR NOT ERRA_HOST_PASS)
        message(FATAL_ERROR "Missing VST3 host input tracking. Apply patches/juce-errasynth.patch to a fresh JUCE 8.0.6 checkout.")
    endif()
    file(STRINGS "${ERRA_VST3_WRAPPER}" ERRA_ZONE_RESET REGEX "appendZoneController .*kCtrlResetAllCtrlers")
    if(NOT ERRA_ZONE_HOOK OR NOT ERRA_ZONE_RESET)
        message(FATAL_ERROR "Stale JUCE VST3 zone input. Apply patches/juce-errasynth.patch to a fresh JUCE checkout.")
    endif()
    file(STRINGS "${ERRA_VST3_WRAPPER}" ERRA_JUCE_CC120_IDLE REGEX "exactlyEqual [(]value, allSoundsOffIdle[)]")
endif()
if(NOT ERRA_JUCE_PRESET_SYNC OR NOT ERRA_JUCE_WHITELIST OR NOT ERRA_JUCE_CC120 OR NOT ERRA_JUCE_CC120_REVERSE OR NOT ERRA_JUCE_CC120_IDLE)
    message(FATAL_ERROR "Missing JUCE VST3 preset sync, MIDI whitelist or appended CC120 support at ${ERRA_JUCE_DIR}. Apply this revision's patches/juce-errasynth.patch to a fresh JUCE 8.0.6 tree and set JUCE_PATH to it.")
endif()

add_subdirectory("${ERRA_JUCE_DIR}" JUCE)

# ---- plugin formats ----
#   Windows: VST3 and standalone. Local VST2 builds require explicit opt-in.
#   macOS:   VST3 + AU + standalone, and deliberately no VST2 - new hosts there
#            read VST3 and Logic/GarageBand read AU only, so a plain .dll would
#            reach nothing, and leaving it out also keeps Steinberg's
#            non-redistributable headers out of the macOS bundle.
set(ERRA_PLUGIN_FORMATS VST3 AU Standalone)
option(ERRA_BUILD_VST2 "Enable local VST2 targets when SDK headers are available" OFF)
set(ERRA_VST2_ENABLED OFF)   # macOS: no VST2 by design; Windows sets it below

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(ERRA_PLUGIN_FORMATS Standalone VST3)
elseif(NOT APPLE AND ERRA_BUILD_VST2)
    # Register a developer-supplied SDK before juce_add_plugin. The headers
    # stay outside Git and release packages. See third_party/vst2sdk/README.md.
    set(ERRA_VST2_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst2sdk/pluginterfaces/vst2.x")
    if(EXISTS "${ERRA_VST2_HEADERS}/aeffect.h" AND EXISTS "${ERRA_VST2_HEADERS}/aeffectx.h")
        juce_set_vst2_sdk_path("${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst2sdk")
        list(APPEND ERRA_PLUGIN_FORMATS VST)
        set(ERRA_VST2_ENABLED ON)
    else()
        message(STATUS "ErraSynth: VST2 SDK headers not present (${ERRA_VST2_HEADERS}) - "
                       "building VST3 + Standalone only. See third_party/vst2sdk/README.md "
                       "to add the .dll build.")
        set(ERRA_VST2_ENABLED OFF)
    endif()
endif()

# Linux uses JUCE's HTTPS WebInputStream for update checks and optional AI.
# Ask JUCE for the matching pkg-config link in both instrument formats.
set(ERRA_LINUX_CURL 0)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(ERRA_LINUX_CURL 1)
endif()

juce_add_plugin(ErraSynth
    NEEDS_CURL                  ${ERRA_LINUX_CURL}
    PRODUCT_NAME                "ErraSynth"
    COMPANY_NAME                "Erraticer"
    BUNDLE_ID                   "com.erraticer.errasynth"
    IS_SYNTH                    TRUE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    PLUGIN_MANUFACTURER_CODE    Erra
    PLUGIN_CODE                 Opsn
    # VST = plain .dll (exports VSTPluginMain) for hosts that cannot read VST3.
    # AU = what Logic and GarageBand read; macOS only.  See ERRA_PLUGIN_FORMATS.
    FORMATS                     ${ERRA_PLUGIN_FORMATS}
    VST2_CATEGORY               kPlugCategSynth
    # Without this JUCE registers the AU as an effect and Logic never lists it.
    AU_MAIN_TYPE                kAudioUnitType_MusicDevice
    # The Windows shell icon - Explorer, the taskbar, the Add/Remove entry and
    # the installer's own wizard all read it out of this. A PNG, not the .ico
    # beside it: JUCE 8 ships loaders for GIF/JPEG/PNG only (there is no ICO
    # reader in juce_graphics/image_formats), so ICON_BIG has to hand juceaide
    # an image it can open and let it emit the .ico - which it does, at
    # 16/32/48/256. Pointing this at the .ico instead fails the configure step
    # with "Could not find icon file: .../JuceLibraryCode/icon.ico".
    #
    # Live in resources/branding/, not resources/icons/: the GLOB below pulls
    # every file under icons/ into BinaryData, and a shell icon is not a
    # resource the interface loads by name. Generated by _ws/_make_icon.py from
    # the editor palette, so it can follow the colours if they move.
    ICON_BIG                    "${CMAKE_CURRENT_SOURCE_DIR}/resources/branding/ErraSynth.png"
)

# Keep the command and UI available, but never load Windows ONNX binaries on Linux.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(ERRA_TRANSCRIBE_SOURCES Source/Transcribe/TranscribeLinux.cpp)
else()
    set(ERRA_TRANSCRIBE_SOURCES
        Source/Transcribe/OrtRuntime.cpp
        Source/Transcribe/OrtSession.cpp
        Source/Transcribe/TranscribePaths.cpp
        Source/Transcribe/BasicPitch.cpp
        Source/Transcribe/NoteDecoder.cpp
        Source/Transcribe/TranscribeEngine.cpp)
endif()

# ---- the application layer, as a list ----------------------------------------
# Written as a variable because there are two products sharing it now: ErraSynth
# (the synth) and ErraSynthFX (P1, behind ERRA_FX_PLUGIN).  Both compile the same
# translation units with different engine headers and archives; a copy of this
# list per target would drift the first time a file is added.
set(ERRA_APP_SOURCES
    Source/PluginProcessor.cpp
    Source/Audio/AudioAnalyzer.cpp
    Source/PluginEditor.cpp
    # loopback TCP interface so an external program / AI agent can drive every
    # engine control by name (see ControlServer.h for the wire format). The
    # router is ControlServer.cpp; each command family is its own translation
    # unit, so editing one no longer recompiles the other eight.
    Source/ControlServer.cpp
    Source/ControlServer_Introspect.cpp
    Source/ControlServer_Read.cpp
    Source/ControlServer_Write.cpp
    Source/ControlServer_Modules.cpp
    Source/ControlServer_Mod.cpp
    Source/ControlServer_Preset.cpp
    Source/ControlServer_Analyze.cpp
    # measures a *file* rather than a render: the numbers the MATCH page shows
    # before there is a patch to analyse (see SampleAnalyzer.h)
    Source/ControlServer_Sample.cpp
    Source/SampleAnalyzer.cpp
    # one recording -> a kit: transient detection and the cut boundaries. Not a
    # note detector - no model, no pitch (see Slicer.h for why a kit is the half
    # of "audio becomes an instrument" that can be promised)
    Source/Slicer.cpp
    Source/ControlServer_Library.cpp
    Source/ControlServer_Generate.cpp
    Source/ControlServer_Note.cpp
    # the live audio stream: `listen` pushes the output as PCM frames (s16le /
    # f32le base64) over the same connection, drained from AudioTap's ring on the
    # connection's own 20 ms tick (ControlServer_Audio.cpp).
    Source/ControlServer_Audio.cpp
    # the editor itself: `page` brings a tab to the front and renders it (the tab
    # bar has no seam a synthetic click can reach), and `shapetest` times a wave
    # shape rebuild. Both outlived the page they used to be filed under.
    Source/ControlServer_Page.cpp
    # the piano roll's note pattern over the port: get / set / clear / load /
    # export. Its own translation unit like the rest, and the only family that
    # marshals every write to the message thread - the pattern is the editor's
    # document (see the banner in ControlServer_Pattern.cpp).
    Source/ControlServer_Pattern.cpp
    # audio file -> notes on the roll; the only family that reads from disk and
    # runs the model, so it marshals a finished note list onto the message thread
    # rather than holding the roll while ONNX runs (ControlServer_Transcribe.cpp)
    Source/ControlServer_Transcribe.cpp
    # plan / collect / open a diagnostics bundle over the port, through the same
    # osui::diagnostics collector the SETUP page's button uses
    Source/ControlServer_Diagnostics.cpp
    # the editor's 59 colour slots over the port: list / get / set / setMany /
    # reset / save / load. The only family whose writes are not engine controls -
    # they are the skin table - so its writes go through ErraSynthEditor, which
    # is also what keeps them on the message thread (ControlServer_Skin.cpp).
    Source/ControlServer_Skin.cpp
    # the ErraSynth editor: every control on it is generated from the engine's
    # parameter table, so no parameter can be left without one
    Source/ui/ErraSynthEditor.cpp
    # the page an editor shows once per session: logo, update check, one fact.
    # Its own translation unit because it is the only thing in the tree that
    # speaks HTTP, and that is worth being able to point at (UpdateCheck.h).
    Source/ui/StartupCard.cpp
    Source/ui/UpdateCheck.cpp
    # ERRA_SYNTH_WT_EDIT=1: hosts Vital's own wavetable editor inside our
    # editor.  Its own translation unit, because it has to pull in Vital's
    # interface headers and those do `using namespace juce` / `juce::gl`.
    # Kept because it is the reproduction for the open_gl_component.cpp fork
    # patch - nothing else in the tree instantiates that path.  See the banner
    # in Source/ui/WavetableEditorOverlay.h.
    Source/ui/WavetableEditorOverlay.cpp
    # Turns a fault in that GL path into a nameable address. Separate TU because
    # windows.h declares a GDI Rectangle and Vital's headers do `using namespace
    # juce`.
    Source/ui/WavetableFaultTrap.cpp
    # O-3's speech side: the speech engine Windows already ships, behind a
    # plain-C++ seam and its own translation unit for the same reason as the
    # line above - <sapi.h> pulls in <windows.h>.
    Source/ui/SapiSpeech.cpp
    # The TRANSCRIBE page: a file in, notes on the roll. Its own translation unit
    # because it owns real state - the loaded PCM, the selection, a worker thread
    # - where every other page in this folder is a header the editor includes.
    Source/ui/TranscribePage.cpp

    # ---- Transcribe: the sample -> MIDI infrastructure ----
    # What survived the MATCH teardown, and what it is for now.  ONNX Runtime is
    # still NOT linked - OrtRuntime.cpp resolves OrtGetApiBase through
    # LoadLibrary, so a missing DLL degrades to "engine unavailable" instead of
    # the host refusing to load the plug-in (see OrtRuntime.h).  That property
    # mattered enough to keep the whole loader across the rewrite.
    #
    # The engine itself (audio -> posteriorgrams -> notes) lands here in P1; the
    # plan and its acceptance criteria are in _notes/docs/TRANSCRIBE_PLAN.md.
    ${ERRA_TRANSCRIBE_SOURCES}

    # "Which step of teardown froze the host".  Its own translation unit for
    # exactly the reason two lines up, and this one was learned by breaking the
    # build on 2026-10-07: ErraTrace.h is included from PluginProcessor.cpp and
    # from both editors, all of which reach D:/vital's interface tree, where
    # <windef.h>'s legacy `#define far` / `#define near` turns
    # look_and_feel/paths.h:238 into C2513 and its lineTo() calls into C2059,
    # and <wingdi.h>'s GDI Rectangle() makes juce::Rectangle ambiguous (C2872).
    Source/IndexSnapshotWin.cpp
    Source/ErraTrace.cpp

    # ---- user modules: wasm DSP the engine did not ship with ----
    # The vital-side wire is src/synthesis/modules/user_module_rack.* (compiled
    # into ErraSynthEngine); these two are the runtime behind it.  wasmtime is
    # linked statically further down, so no extra DLL travels with the plugin.
    Source/usermod/user_module_host.cpp
    Source/usermod/wasm_module_chain.cpp)

target_sources(ErraSynth PRIVATE ${ERRA_APP_SOURCES})

# ---- Vital's own editor (GPLv3, (c) Matt Tytel) ----
# Reused verbatim instead of hand-rolling a GUI: it already covers all 794 engine
# controls (wavetable editor, 8 LFO shape editors, 64-slot modulation matrix,
# 20 filter types, 3 FX racks, preset browser, drag-to-modulate).
# Vital ships these as unity translation units precisely so all 203 interface
# files compile without a build system; we just add the 5 entry points.
set(ERRA_VITAL_UI_SOURCES
    "${VITAL_SRC}/src/unity_build/interface_look_and_feel.cpp"
    "${VITAL_SRC}/src/unity_build/interface_editor_components.cpp"
    "${VITAL_SRC}/src/unity_build/interface_editor_sections.cpp"
    "${VITAL_SRC}/src/unity_build/interface_editor_sections2.cpp"
    "${VITAL_SRC}/src/unity_build/interface_wavetable.cpp")

target_sources(ErraSynth PRIVATE ${ERRA_VITAL_UI_SOURCES})

# ---- Vital synthesis engine (GPLv3, (c) Matt Tytel) ----
# everything in common/ and synthesis/ is compiled, including
# synth_gui_interface.cpp (which builds FullInterface) and
# border_bounds_constrainer.cpp (used by the editor window).
#
# ---- ErraSynth engine split into layers ----
# The engine is no longer one blob.  Each layer below is a real CMake archive, so
# "this layer does not depend on the layers above it" is checked by the linker on
# every build instead of being asserted in a comment.  No vital source file was
# moved or edited to get here; only the ownership in this file changed.
#
#   ErraSynthData         framework/ + lookups/ + utilities/
#   ErraSynthFilters      filters/                     17 files, largest leaf
#   ErraSynthProducers    producers/                    2 files
#   ErraSynthModulators   modulators/                   5 files
#   ErraSynthDsp          effects/                      6 files, sits on filters/
#   ErraSynthEngine       common/ + modules/ + effects_engine/ + synth_engine/
#   ErraSynth (main)      Source/ only - the plugin wrapper, the editor and the
#                         control server.  No vital code compiles here any more.
#
# The three DSP leaves (filters / producers / modulators) are separate archives
# because of a measured seam, not a guess: at the header level the entire DSP
# layer has exactly one cross-family edge - effects/ -> filters/ - and none
# between the three leaves.  Splitting there is what makes parallel work on them
# possible without stepping on each other.
#
# The top layer is one archive because it contains the engine's one real cycle
# (modules -> common -> {modules, effects_engine} -> back into modules).  The glue
# layer (modules/) is deliberately kept whole: it is the only place that knows how
# the pieces are wired together.
#
# ★★ THREE FILE LANDMINES.  Measured, not guessed - each one cost a build.
#
#  1. synthesis/synth_engine/sound_engine.{h,cpp} IS load-bearing.  There are two
#     SoundEngine implementations, and they are NOT interchangeable:
#
#       effects_engine/sound_engine.cpp  384 lines  overrides processWithInput()
#       synth_engine/sound_engine.cpp    407 lines  overrides process()          <-- the one that works
#
#     framework/processor.h:141 makes `process(int)` pure virtual, and :142 gives
#     `processWithInput` a default body that is a VITAL_ASSERT(false).  So a
#     SoundEngine that only overrides processWithInput never actually runs the
#     engine.  It still COMPILES - which is what makes this so easy to get wrong.
#
#     Excluding synth_engine/ (a plausible-looking "dead code" cleanup) built
#     cleanly, linked cleanly, and still reported 808 engine params - but the
#     live control map silently collapsed from 786 to 684: the whole osc_*,
#     sample_* and sub_* families were never created.  No warning anywhere.
#
#     ⇒ Keep synth_engine/ in the build.  Do NOT "deduplicate" these two files.
#
#  2. OBJECT ORDER.  MSVC links objects in the order CMake emits them, and this
#     list is the emission order.  Keep it the single-GLOB alphabetical order the
#     pre-split build used (common/, then synthesis/{effects, effects_engine,
#     filters, framework, lookups, modulators, modules, producers, synth_engine,
#     utilities}/).  Reordering it is not proven harmful on its own, but it was
#     not proven safe either - and it is free to preserve.
#
#  3. param_coverage.py's default output is OFFLINE.  It parses source text; it
#     does not run the engine, so it cannot see landmine 1 at all - both builds
#     printed identical numbers.  The only honest completeness check is live:
#         python tools/param_coverage.py --live
#     or read the `controls` field from the control server's hello reply.
#     Expect 808 params (engine table) and 786 controls (live map) on 0.4.0.

# One GLOB per synthesis subdirectory, named after the directory, so the layer a
# file belongs to is readable at a glance and the order stays trivial to keep.
# Grouping here (for reading) is separate from ordering below (which is
# load-bearing - see landmine 2).

# ---- errasynth_engine layer ----
file(GLOB_RECURSE ERRA_SYNTH_ENGINE_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/synthesis/modules/*.cpp")
file(GLOB_RECURSE ERRA_SYNTH_SYNTH_ENGINE_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/synthesis/synth_engine/*.cpp")

# ---- errasynth_dsp layer ----
file(GLOB_RECURSE ERRA_SYNTH_PRODUCERS_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/synthesis/producers/*.cpp")
file(GLOB_RECURSE ERRA_SYNTH_MODULATORS_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/synthesis/modulators/*.cpp")
file(GLOB_RECURSE ERRA_SYNTH_FILTERS_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/synthesis/filters/*.cpp")
file(GLOB_RECURSE ERRA_SYNTH_EFFECTS_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/synthesis/effects/*.cpp")

# ---- errasynth_data layer ----
file(GLOB_RECURSE ERRA_SYNTH_CORE_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/synthesis/framework/*.cpp")
file(GLOB_RECURSE ERRA_SYNTH_DATA_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/synthesis/lookups/*.cpp")
file(GLOB_RECURSE ERRA_SYNTH_UTILITIES_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/synthesis/utilities/*.cpp")
file(GLOB_RECURSE ERRA_SYNTH_EFFECTS_ENGINE_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/synthesis/effects_engine/*.cpp")

# common/ (synth_base, synth_parameters, load_save, synth_constants, wavetable/)
# belongs with the engine layer: it is the serialisation + parameter-name layer
# and is wired directly by PluginProcessor.
file(GLOB_RECURSE ERRA_SYNTH_COMMON_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/common/*.cpp")

# Every vital engine variable has now moved into an archive below:
#   ErraSynthData    framework/ lookups/ utilities/
#   ErraSynth*       filters/ producers/ modulators/ effects/
#   ErraSynthEngine  common/ modules/ effects_engine/ synth_engine/
# This target now compiles ONLY ErraSynth's own code: the plugin wrapper, the
# editor and the control server (added above), plus the zstd decoder and the
# generated resources (added further down).  There is no vital .cpp left here.
#
# Object order (landmine 2) still matters, but it is now expressed twice and both
# places have to stay consistent:
#   - inside each archive, the order the sources are listed in
#     erra_add_engine_library() decides the object order within that archive
#   - between archives, the order in target_link_libraries() below decides which
#     archive's objects are seen first
# The net effect matches the pre-split alphabetical order: data, then dsp leaves,
# then effects, then the engine layer.

# ---- zstd (decompress-only) ----
# Needed to inflate the zstd frame inside Serum 2's .SerumPreset container.
# Only the decoder is staged (10 .c + 21 .h from zstd 1.5.6, lib/decompress +
# lib/common); BSD/GPLv2 dual-licensed, see ZSTD_LICENSE in that directory.
file(GLOB ZSTD_DECOMPRESS_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/third_party/zstd/*.c")
target_sources(ErraSynth PRIVATE ${ZSTD_DECOMPRESS_SOURCES})
target_include_directories(ErraSynth PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/third_party/zstd")
# no .S units are staged, so force the portable C path
target_compile_definitions(ErraSynth PRIVATE ZSTD_DISABLE_ASM=1)

# ---- the revision this binary was built from -------------------------------
#
# The plugin used to be unable to say which commit it was. VERSION.txt is written
# by pack-release.sh into the *package*, not into the binary, so an installed
# plugin, a standalone run, or a pile of %APPDATA%\ErraSynth traces could not be
# mapped back to a source revision at all - which is the one thing
# 先读我-README.txt asks a tester to send along with a bug report.
#
# Stamped here and read by the SETUP page's diagnostics export
# (Source/ui/Diagnostics.h includes the generated header).
#
# Configure-time, so it is only as fresh as the last `cmake` run - which is why
# pack-release.sh compares this stamp against the revision it is about to label
# the package with and refuses to pack when the two disagree. The failure is
# meant to be loud: re-run the configure step after a commit rather than ship a
# binary whose self-report is a lie.
#
# site/ is excluded from the dirty marker for the same reason pack-release.sh
# excludes it: nothing under it is compiled in, so work in progress there cannot
# make the binary disagree with its own hash. (The skin-designer drafts this used
# to exclude now live in _notes/, which git ignores outright.)
execute_process (COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --short HEAD
                 OUTPUT_VARIABLE ERRA_GIT_COMMIT
                 OUTPUT_STRIP_TRAILING_WHITESPACE
                 ERROR_QUIET)
execute_process (COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" status --porcelain
                         -- ":(exclude)site"
                 OUTPUT_VARIABLE ERRA_GIT_STATUS
                 OUTPUT_STRIP_TRAILING_WHITESPACE
                 ERROR_QUIET)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git"
   AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/SOURCE_REVISION")
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/SOURCE_REVISION" pilot_revision LIMIT_COUNT 1)
    string(LENGTH "${pilot_revision}" pilot_revision_length)
    if(NOT pilot_revision MATCHES "^[a-f0-9]+$" OR NOT pilot_revision_length EQUAL 40)
        message(FATAL_ERROR "Invalid Linux source revision")
    endif()
    string(SUBSTRING "${pilot_revision}" 0 7 ERRA_GIT_COMMIT)
    set(ERRA_GIT_STATUS "")
endif()
if (NOT ERRA_GIT_COMMIT)
    set (ERRA_GIT_COMMIT "unknown")
endif ()
if (ERRA_GIT_STATUS)
    set (ERRA_GIT_DIRTY 1)
    set (ERRA_GIT_DIRTY_NAME "-dirty")
else ()
    set (ERRA_GIT_DIRTY 0)
    set (ERRA_GIT_DIRTY_NAME "")
endif ()
string (TIMESTAMP ERRA_BUILD_STAMP "%Y-%m-%d %H:%M")

# The version the plugin reports is the one in project(... VERSION ...) above,
# which is also the one pack-release.sh reads for the release folder name - the
# same number, taken from the same line, so a diagnostics bundle and a package
# can never disagree about which version they are.
set (ERRA_VERSION "${PROJECT_VERSION}")

set (ERRA_BUILD_STAMP_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/erra_build_stamp.h")
file (MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
configure_file ("${CMAKE_CURRENT_SOURCE_DIR}/cmake/ErraBuildStamp.h.in"
                "${ERRA_BUILD_STAMP_HEADER}"
                @ONLY)
# Ninja may miss localized MSVC /showIncludes output. Make the generated
# stamp an explicit dependency of the translation units that report it.
set_property(SOURCE Source/ControlServer_Introspect.cpp Source/ControlServer_Diagnostics.cpp
    Source/ControlServer_Library.cpp Source/PluginProcessor.cpp
    Source/ui/ErraSynthEditor.cpp Source/ui/StartupCard.cpp Source/ui/UpdateCheck.cpp
    APPEND PROPERTY OBJECT_DEPENDS "${ERRA_BUILD_STAMP_HEADER}")
message (STATUS "ErraSynth build stamp: ${ERRA_GIT_COMMIT}${ERRA_GIT_DIRTY_NAME} at ${ERRA_BUILD_STAMP}")
target_include_directories(ErraSynth PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

# ---- binary resources the interface needs (fonts, icons, presets, tunings, skin) ----
# List UI weights and Vital look-and-feel dependencies explicitly.
#
# resources/presets/ is the factory preset library.  The plugin writes it into the
# user's own Documents\ErraSynth\Presets on first run (ensureFactoryPreset in
# PluginProcessor.cpp), so a fresh install has something in the preset menu and a
# release has no second file to install.  The extension maps to '_' like every
# other character, so "Default.errasynth" is BinaryData::Default_errasynth.
#  resources/branding/ErraSynth.png is here for one caller: the startup card
#  draws the application icon beside the wordmark, and a plugin has no asset
#  folder beside it to read a picture from. Only the .png is listed - the .ico
#  beside it is the shell icon juceaide builds, and the *_source.png is the
#  working file the icon was cut from, neither of which any code wants.
file(GLOB ERRA_SYNTH_RESOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/branding/ErraSynth.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/presets/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/tunings/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/skins/*")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Do not embed arbitrary local presets in the Linux pilot.
    list(FILTER ERRA_SYNTH_RESOURCES EXCLUDE REGEX "/resources/presets/")
    # Upstream paths.h requires all four symbol names even with the stock UI off.
    # Use equal-size neutral shapes instead of embedding its brand artwork.
    list(FILTER ERRA_SYNTH_RESOURCES EXCLUDE REGEX "/resources/icons/vital_")
    foreach(icon vital_ring vital_v vital_word vital_word_ring)
        set(shape "${CMAKE_CURRENT_BINARY_DIR}/pilot-icons/${icon}.svg")
        file(WRITE "${shape}" [=[<svg xmlns="http://www.w3.org/2000/svg" width="8" height="8"><path d="M2 2h4v4H2Z"/></svg>]=])
        list(APPEND ERRA_SYNTH_RESOURCES "${shape}")
    endforeach()
    list(APPEND ERRA_SYNTH_RESOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/presets/Default.errasynth"
        "${CMAKE_CURRENT_SOURCE_DIR}/installer/Skins/Graphite.erratheme"
        "${CMAKE_CURRENT_SOURCE_DIR}/installer/Skins/Mist.erratheme"
        "${CMAKE_CURRENT_SOURCE_DIR}/installer/Skins/Porcelain.erratheme")
endif()

list(APPEND ERRA_SYNTH_RESOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Lato-Regular.ttf"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Lato-Bold.ttf"
    # Also referenced by Vital's Fonts constructor in interface_look_and_feel.cpp.
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Lato-Light.ttf"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Montserrat-Light.otf"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Montserrat-Regular.ttf"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/DroidSansMono.ttf"
    # Keep the corresponding licence texts embedded as well as packaged.
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/OFL.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Apache-2.0.txt")

# ---- the AI agent's knowledge: its persona and the documents it can load ----
#
# Source/ai/prompts/system.md is the persona that goes in front of every request;
# Source/ai/skills/**/*.md are the documents the model fetches by name through
# load_skill. They are compiled in like any other resource because the agent runs
# inside the plugin and has no filesystem of its own - docs/AI_AGENT_KNOWLEDGE.md
# has the reasoning, including why "compiled in" does not mean "hard to change".
#
# Two consequences of juce_add_binary_data, both enforced by
# tools/validate_agent_docs.py rather than remembered here:
#   - the symbol comes from the *file name* with everything outside [A-Za-z0-9_]
#     deleted, so `a-b.md` and `ab.md` collide, and so do
#     skills/reference/x.md and skills/howto/x.md - both become `x_md`;
#   - therefore base names must be unique across prompts/ and skills/, and the
#     directories are only there to sort the documents into kinds.
#
# GLOB_RECURSE, not GLOB: the documents are filed in a subdirectory per type.
# CONFIGURE_DEPENDS, which the resource list above deliberately does without,
# because documents get added far more often than fonts do and nobody should have
# to know that a new one needs a re-configure first.
file(GLOB_RECURSE ERRA_AGENT_DOCS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/ai/prompts/*.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/ai/skills/*.md")

juce_add_binary_data(ErraSynthBinaryData SOURCES
    ${ERRA_SYNTH_RESOURCES} ${ERRA_AGENT_DOCS})

# The table AgentKnowledge.h includes: one row per document, naming the symbol
# juce_add_binary_data invented for it. Generated from Source/ai/agent_manifest.json
# rather than written by hand, so that adding a document is "add the file, add a
# line to the manifest" and never "and remember a symbol name".
set(ERRA_AGENT_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/agent_knowledge")
set(ERRA_AGENT_EMBEDDED_HEADER "${ERRA_AGENT_GENERATED_DIR}/AgentKnowledge_embedded.h")
set(ERRA_AGENT_TOOLS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools")

# Python now appears twice in the build: generating that table, and validating the
# documents before they are compiled. Both are single-file scripts with no
# packages (tools/README.md). find_package is tried first because it knows about
# virtualenvs; the find_program fallback is what a Windows developer actually has.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(NOT Python3_EXECUTABLE)
    find_program(Python3_EXECUTABLE NAMES python python3 py)
endif()

if(NOT Python3_EXECUTABLE)
    message(FATAL_ERROR
        "Python 3 is required to build ErraSynth.\n"
        "  tools/gen_agent_embedded.py     turns Source/ai/agent_manifest.json into "
        "the table the AI page reads\n"
        "  tools/validate_agent_docs.py    checks the knowledge documents\n"
        "Install Python 3 (no packages needed) and re-run cmake.")
endif()

add_custom_command(
    OUTPUT "${ERRA_AGENT_EMBEDDED_HEADER}"
    COMMAND "${Python3_EXECUTABLE}" "${ERRA_AGENT_TOOLS_DIR}/gen_agent_embedded.py"
            --out "${ERRA_AGENT_EMBEDDED_HEADER}"
    DEPENDS "${ERRA_AGENT_TOOLS_DIR}/gen_agent_embedded.py"
            "${ERRA_AGENT_TOOLS_DIR}/validate_agent_docs.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/Source/ai/agent_manifest.json"
            ${ERRA_AGENT_DOCS}
    COMMENT "Generating AgentKnowledge_embedded.h from the agent manifest"
    VERBATIM)

# Always runs, and is cheap: it reads a handful of small text files. It is the
# gate that turns "someone edited a document" into a build error *before* the
# compile, where the message can name the file and the reason, instead of into a
# wrong answer at run time - see docs/AI_AGENT_KNOWLEDGE.md, section 6.
add_custom_target(ErraSynthAgentDocs
    COMMAND "${Python3_EXECUTABLE}" "${ERRA_AGENT_TOOLS_DIR}/validate_agent_docs.py"
    DEPENDS "${ERRA_AGENT_EMBEDDED_HEADER}"
    COMMENT "Validating the AI agent's knowledge documents"
    VERBATIM)

# The AI layer's offline regression: tools/ai_provider_test.cpp, run through
# tools/ai_provider_test.ps1. It compiles one translation unit with cl.exe from
# the .ps1 itself - no build tree, no port, no key - so it can run while another
# line owns the build directory, and it is the only place the provider dialects
# and the shipped documents are checked without a network.
#
# Deliberately NOT in ALL and NOT an add_dependencies of ErraSynth: unlike the
# validator above it is expensive (a compile plus 400-odd assertions), and being
# independent of the build tree is the whole point. Run it by hand:
#
#     cmake --build <build-dir> --target ErraSynthAgentTests
#
# or straight from PowerShell if there is no build tree configured yet.
#
# It lives in tools/ rather than the per-line _ws/ scratch so that it travels
# with Source/ai/** across branches and survives a worktree rebuild. The
# .ps1 hard-codes the MSVC toolchain it uses (see its $msvc line); update it
# there when the compiler moves. docs/AI_AGENT_KNOWLEDGE.md section 13 has the
# reasoning.
# Windows-only: the harness is a PowerShell script that drives cl.exe directly
# (tools/ai_provider_test.ps1).  Nothing depends on this target and it is not in
# ALL, so on macOS the honest move is to define nothing rather than leave a
# target that cannot run.
if(WIN32)
    add_custom_target(ErraSynthAgentTests
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass
                -File "${ERRA_AGENT_TOOLS_DIR}/ai_provider_test.ps1"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        DEPENDS "${ERRA_AGENT_TOOLS_DIR}/ai_provider_test.cpp"
                "${ERRA_AGENT_TOOLS_DIR}/ai_provider_test.ps1"
                ${ERRA_AGENT_DOCS}
                "${CMAKE_CURRENT_SOURCE_DIR}/Source/ai/AgentKnowledge.h"
                "${CMAKE_CURRENT_SOURCE_DIR}/Source/ai/AiProviderProtocol.h"
        COMMENT "Running the AI provider layer's offline round-trip test"
        VERBATIM)
endif()

# add every subdir of common/synthesis to the include path (vital uses flat includes)
file(GLOB VITAL_COMMON_DIRS LIST_DIRECTORIES true "${VITAL_SRC}/src/common/*")
file(GLOB VITAL_SYNTH_DIRS LIST_DIRECTORIES true "${VITAL_SRC}/src/synthesis/*")

# ---- shared include paths ----
# Every vital source file uses flat includes ("utils.h", "poly_values.h"), so the
# include paths cannot be attached to one target only: the ErraSynthData layer
# compiles vital sources too and needs the exact same set.  Build the list once
# and apply it to both targets below.  Keep in sync with ERRA_SYNTH_LAYER_DEFS.
set(ERRA_SYNTH_LAYER_INCLUDES
    Source
    Source/vital_compat
    "${VITAL_SRC}/src"
    "${VITAL_SRC}/src/common"
    "${VITAL_SRC}/src/synthesis"
    # value_bridge.h lives here: the AudioProcessorParameter subclass Vital uses to
    # publish one engine control to the host. Header-only, we reuse it as-is.
    "${VITAL_SRC}/src/plugin"
    # vital's interface uses flat includes ("lfo_editor.cpp", "fonts.cpp"), so every
    # interface subdir has to be a search path. Verified no basename collides with
    # anything in common/ or synthesis/.
    "${VITAL_SRC}/src/interface/editor_components"
    "${VITAL_SRC}/src/interface/editor_sections"
    "${VITAL_SRC}/src/interface/look_and_feel"
    "${VITAL_SRC}/src/interface/wavetable"
    "${VITAL_SRC}/src/interface/wavetable/editors"
    "${VITAL_SRC}/src/interface/wavetable/overlays"
    "${VITAL_SRC}/third_party")

# Where the generated AgentKnowledge_embedded.h lands. On the include path of
# every target that compiles a source reaching Source/ai/AgentKnowledge.h, which
# today means only the main target. The header itself copes with the file being
# absent - __has_include in AgentKnowledge.h - so this path existing before the
# generation has run is not a problem.
list(APPEND ERRA_SYNTH_LAYER_INCLUDES "${ERRA_AGENT_GENERATED_DIR}")

foreach(d ${VITAL_COMMON_DIRS} ${VITAL_SYNTH_DIRS})
    if(IS_DIRECTORY "${d}")
        list(APPEND ERRA_SYNTH_LAYER_INCLUDES "${d}")
    endif()
endforeach()

# ---- which of the two sound_engine.h a bare include lands on ----------------
# Two directories hold a file called sound_engine.h and the two classes are not
# the same size: the synth copy owns one extra pointer (output_total_).
#
#   src/synthesis/synth_engine/sound_engine.h     the engine the synth product links
#   src/synthesis/effects_engine/sound_engine.h   the engine the FX product links
#
# The GLOB above hands them to us in alphabetical order, so effects_engine comes
# first and *every* bare `#include "sound_engine.h"` resolved to the effects one -
# including the twelve inside common/ and Source/, which is exactly the opposite
# of what the synth product links.  Measured consequence: synth_base.obj asked
# operator new for 0x1C0 (448) bytes while the object it constructs needs 456.
# An 8-byte overflow per VoiceHandler-owning SoundEngine, invisible so far only
# because malloc rounds up to 16.
#
# The fix is not to reorder the GLOB (that would break the FX product the same
# way) but to let each target name the engine it links.  These two directories go
# at the *front* of that target's include list; the layer list above stays as the
# fallback for everything that does not care which copy it sees.
set(ERRA_SYNTH_ENGINE_HEADER   "${VITAL_SRC}/src/synthesis/synth_engine")
set(ERRA_FX_ENGINE_HEADER      "${VITAL_SRC}/src/synthesis/effects_engine")

# ---- shared compile definitions ----
# Same reasoning as the includes: the data layer's objects must be compiled with
# the identical ABI-affecting macros as the main target, or the linker sees
# mismatched inline/virtual definitions.
#   __SSE2__=1  vital's poly_values.h checks it in #elif (MSVC doesn't define it)
#   NO_AUTH=1   authentication.h is `#if NDEBUG && !NO_AUTH`; this selects the
#               no-op stub so the interface compiles without firebase
#
# __SSE2__ is MSVC-only on purpose: Apple clang defines it itself for x86_64, and
# on arm64 defining it would send vital down an SSE path that CPU does not have.
# The variable is empty elsewhere and contributes nothing to the list below.
if(MSVC)
    set(ERRA_SYNTH_SSE2 __SSE2__=1)
else()
    set(ERRA_SYNTH_SSE2)
endif()
set(ERRA_SYNTH_LAYER_DEFS ${ERRA_SYNTH_SSE2} NO_AUTH=1)

# ---- shared compile options ----
# /utf-8 is not a style choice here, it is a correctness fix, and it fixes a whole
# class of them at once.
#
# Several sources in this project carry non-ASCII characters -- em dashes and
# Chinese in comments, and Chinese in the diagnostic strings in Source/usermod/.
# They are all UTF-8 without a BOM, so MSVC decodes them with the system code page
# (936 here) instead of UTF-8.  That mis-decoding does not stay inside comments,
# because a three-byte UTF-8 character covers 1.5 DBCS pairs: the pair alignment
# drifts, and when it drifts so that a character's last byte lands next to a
# newline, MSVC consumes the two as one DBCS character and EATS THE NEWLINE.  The
# following line is then swallowed into the comment above it.
#
# That is exactly what happened to Source/usermod/user_module_host.h, whose comment
# at line 39 ends in a full-width ')' U+FF08 ... EF BC 89 + 0A: the 'struct
# UserParamInfo {' on the next line became part of the comment, the struct never
# opened, and the cascade came out as
#   error C2270: "fromNormalized": 非成员函数上不允许修饰符
#   error C2059: 语法错误: "return"
# i.e. a missing brace, reported as a dozen errors in the wrong places.
#
# /utf-8 = /source-charset:utf-8 /execution-charset:utf-8, so the source is decoded
# correctly AND narrow literals are still emitted as UTF-8 bytes -- which is what
# the Chinese strings need, since they reach the UI through juce::String, and JUCE
# reads char* as UTF-8.  A UTF-8 BOM would fix the decoding but convert those
# literals to code page 936, i.e. mojibake in the UI.  Do not "simplify" this to a
# BOM.
#
# Verified before enabling: all 3079 .c/.cpp/.h files this target compiles (vital,
# Source/, JUCE, the vendored wasmtime headers) decode as valid UTF-8, so nothing
# is relying on the code page.  Checked 2026-10-01; re-check if third-party sources
# are added.
if(MSVC)
    set(ERRA_SYNTH_LAYER_OPTIONS /utf-8)
else()
    set(ERRA_SYNTH_LAYER_OPTIONS)
endif()

# ---- errasynth_data / errasynth_dsp: real static libraries (rounds 2 and 3) ----
# Round 1 made the file ownership explicit but kept a single compiled target.
# Round 2 promoted the bottom layer to a real library.  Round 3 finishes the DSP
# layer.  The point of all of it: a layer's "no upward dependency" claim should be
# enforced by the linker, not asserted in a comment.  If a layer reaches back up,
# the link fails and the build tells us.
#
# The layer stack, bottom to top (an arrow means "links against"):
#
#     ErraSynthData      framework/ + lookups/ + utilities/
#         ^      ^      ^
#         |      |      |
#     Filters  Producers  Modulators     three independent DSP leaves
#         ^
#         |
#     ErraSynthDsp       effects/  (the only DSP dir that depends on filters/)
#         ^
#         |
#     ErraSynth          main target: common/ + modules/ + effects_engine/
#                        + synth_engine/ + Source/
#
# Why four archives instead of one big DSP archive: measured, not guessed.  At the
# header level only ONE cross-family edge exists in the whole DSP layer:
#
#     effects/*.h  ->  filters/{linkwitz_riley, one_pole, phaser}_filter.h   (x4)
#
# producers/, modulators/ and filters/ have zero cross-family includes between
# them.  Splitting along that measured seam gives three archives that can be
# compiled (and edited) in parallel, plus one for effects on top.
#
# framework + lookups + utilities deliberately share ONE archive: framework's
# synth_module.cpp includes smooth_value.h and value_switch.h (both in
# utilities/), while utilities/*.cpp include framework's utils.h - a genuine
# two-way cycle at the .cpp level (the header layer is clean).  Two separate
# libraries would have to link against each other, which static libraries
# tolerate but do not guarantee.  Keeping the cycle inside one archive is honest
# and stable.
#
# The archives are named ErraSynth<Layer> (not errasynth_<layer>) so they sort
# next to ErraSynth_SharedCode in the build tree.
#
# Every engine library needs the same four things, so they are applied in one
# place rather than repeated per target (they drifted once already - see the
# landmine note about include paths and BinaryData.h):
#   - the flat include paths of every vital directory
#   - the ABI-affecting macros (__SSE2__, NO_AUTH)
#   - JUCE's include paths + module-availability macros, because vital sources
#     include <juce_core/juce_core.h> etc. through Source/vital_compat/JuceHeader.h
#   - the generated BinaryData.h include directory
#
# ★ Note how those last two are obtained.  Linking a juce:: module into an engine
#   archive would "work", but juce_add_module() attaches each module's .cpp to the
#   module target, so every consumer recompiles all of JUCE.  With six archives
#   that was 6 x 18 = 108 duplicate JUCE translation units - measured, not
#   theoretical.  Instead only the *interface* parts are borrowed:
#     - JUCE_INCLUDES / JUCE_DEFS  come from the juce_core target's INTERFACE
#       properties, which carry the normalised module list
#     - BINARYDATA_INCLUDES is the generated header directory
#   The actual JUCE objects are compiled once, in the main target, which is the
#   only one that links juce:: for real.
# juce_core is an INTERFACE-carrying target; borrow its published include dirs
# and definitions only.  Note the 3-argument get_target_property signature.
get_target_property(JUCE_CORE_INCLUDES juce_core INTERFACE_INCLUDE_DIRECTORIES)
get_target_property(JUCE_CORE_DEFS juce_core INTERFACE_COMPILE_DEFINITIONS)
if(NOT JUCE_CORE_INCLUDES)
    set(JUCE_CORE_INCLUDES "")
endif()
if(NOT JUCE_CORE_DEFS)
    set(JUCE_CORE_DEFS "")
endif()
# juce_core is an INTERFACE target, so its include list is the module root; each
# module subdirectory has to be added explicitly because JUCE includes its own
# headers as <juce_core/juce_core.h>, resolved relative to the modules/ root.
set(JUCE_MODULE_DIRS)
set(ERRA_MODULE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../JUCE/modules")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(ERRA_MODULE_ROOT "${ERRA_JUCE_DIR}/modules")
endif()
foreach(m IN ITEMS
        juce_audio_basics juce_audio_devices juce_audio_formats
        juce_audio_processors juce_audio_utils juce_core juce_data_structures
        juce_dsp juce_events juce_graphics juce_gui_basics juce_gui_extra
        juce_opengl
        # the AI log's tool cards animate their own height; juce_animation is
        # only linked into the main target, so the engine archives are untouched
        # by it (see the note on erra_add_engine_library's module defines).
        juce_animation)
    if(TARGET ${m})
        list(APPEND JUCE_MODULE_DIRS "${ERRA_MODULE_ROOT}/${m}")
    endif()
endforeach()
list(APPEND JUCE_MODULE_DIRS "${ERRA_MODULE_ROOT}")

function(erra_add_engine_library name link_with)
    # ENGINE_HEADER <dir> picks which sound_engine.h this archive's translation
    # units see when they write a bare `#include "sound_engine.h"`.  Omitted, the
    # synth copy wins - the safe default, because common/ only builds a
    # SoundEngine for the synth product.  See the note where the two directories
    # are defined.
    cmake_parse_arguments(ARG "" "ENGINE_HEADER" "" ${ARGN})
    if(ARG_ENGINE_HEADER)
        set(_engine_header "${ARG_ENGINE_HEADER}")
    else()
        set(_engine_header "${ERRA_SYNTH_ENGINE_HEADER}")
    endif()

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND name STREQUAL "ErraSynthEngine")
        # ELF linkers must not resolve the instrument to the FX SoundEngine.
        list(REMOVE_ITEM ARG_UNPARSED_ARGUMENTS "${VITAL_SRC}/src/synthesis/effects_engine/sound_engine.cpp")
    endif()
    add_library(${name} STATIC ${ARG_UNPARSED_ARGUMENTS})
    target_include_directories(${name} PRIVATE
        ${_engine_header}
        ${ERRA_SYNTH_LAYER_INCLUDES}
        ${JUCE_CORE_INCLUDES}
        ${JUCE_MODULE_DIRS}
        # juce_add_binary_data() puts the generated BinaryData.h in the build
        # tree and publishes the directory on its INTERFACE, so borrow that
        # rather than hard-coding the path.
        "$<TARGET_PROPERTY:ErraSynthBinaryData,INTERFACE_INCLUDE_DIRECTORIES>")
    target_compile_definitions(${name} PRIVATE
        ${ERRA_SYNTH_LAYER_DEFS}
        ${JUCE_CORE_DEFS}
        # Every module the archive's sources can reach has to announce itself, or
        # juce_core's header-ordering guard trips.
        JUCE_MODULE_AVAILABLE_juce_audio_basics=1
        JUCE_MODULE_AVAILABLE_juce_audio_devices=1
        JUCE_MODULE_AVAILABLE_juce_audio_formats=1
        JUCE_MODULE_AVAILABLE_juce_audio_processors=1
        JUCE_MODULE_AVAILABLE_juce_audio_utils=1
        JUCE_MODULE_AVAILABLE_juce_core=1
        JUCE_MODULE_AVAILABLE_juce_data_structures=1
        JUCE_MODULE_AVAILABLE_juce_dsp=1
        JUCE_MODULE_AVAILABLE_juce_events=1
        JUCE_MODULE_AVAILABLE_juce_graphics=1
        JUCE_MODULE_AVAILABLE_juce_gui_basics=1
        JUCE_MODULE_AVAILABLE_juce_gui_extra=1
        JUCE_MODULE_AVAILABLE_juce_opengl=1
        JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
    target_compile_options(${name} PRIVATE ${ERRA_SYNTH_LAYER_OPTIONS})
    if(link_with)
        # Only the sibling engine archives - never a juce:: target (see above).
        target_link_libraries(${name} PRIVATE ${link_with})
    endif()
    # Borrowing BinaryData's include directory (above) tells the compiler where the
    # header will be, but says nothing about *when* it exists.  On a cold build tree
    # ninja is free to schedule ErraSynthData first, and the build dies with
    #   JuceHeader.h: fatal error C1083: cannot open include file: 'BinaryData.h'
    # because every source in these archives goes through JuceHeader.h.
    # Measured on a fresh tree, 2026-09-29.  The ordering edge is free on an
    # incremental build, so declaring it unconditionally is the simple fix.
    add_dependencies(${name} ErraSynthBinaryData)
    set_target_properties(${name} PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        # MSVC needs the same runtime as the main target or the link fails with
        # LNK2038 (RuntimeLibrary mismatch).
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endfunction()

erra_add_engine_library(ErraSynthData ""
    ${ERRA_SYNTH_CORE_SOURCES}        # framework/  - the Processor base + routing
    ${ERRA_SYNTH_DATA_SOURCES}        # lookups/    - wavetable + wave frame
    ${ERRA_SYNTH_UTILITIES_SOURCES})  # utilities/  - smooth_value, portamento, ...

# The three DSP leaves.  All three depend on the data layer and nothing else.
erra_add_engine_library(ErraSynthFilters ErraSynthData
    ${ERRA_SYNTH_FILTERS_SOURCES})     # filters/    17 files - the largest leaf
erra_add_engine_library(ErraSynthProducers ErraSynthData
    ${ERRA_SYNTH_PRODUCERS_SOURCES})   # producers/   2 files - oscillators, samples
erra_add_engine_library(ErraSynthModulators ErraSynthData
    ${ERRA_SYNTH_MODULATORS_SOURCES})  # modulators/  5 files - envelopes, LFOs

# effects/ sits above filters/ (it includes three filter headers), so it gets its
# own archive rather than joining a leaf.
erra_add_engine_library(ErraSynthDsp "ErraSynthFilters;ErraSynthData"
    ${ERRA_SYNTH_EFFECTS_SOURCES})     # effects/     6 files - reverb, delay, ...

# ---- errasynth_engine: the top layer, and the one real cycle ----
# common/ + modules/ + effects_engine/ + synth_engine/ share one archive because
# they form a cycle that cannot be cut:
#
#   modules/        -> common/{synth_constants,line_generator,synth_types}.h  (x18)
#   common/         -> modules/                                                (x4)
#   effects_engine/ -> modules/  (effects_modulation_handler.h)
#   common/         -> effects_engine/                                         (x4)
#
# common/ is not a "data" layer that modules sits on top of; it is the parameter
# and serialisation layer, and it reaches up into both modules/ and the engine
# entry points.  Trying to peel it off would just move the cycle.
#
# This archive is where the two sound_engine.cpp copies from landmine 1 finally
# meet in one place.  lib.exe does not reject duplicate symbols, so both objects
# are stored; which one the final link picks is decided by order, exactly as
# before.  See landmine 2.
erra_add_engine_library(ErraSynthEngine
    "ErraSynthDsp;ErraSynthFilters;ErraSynthProducers;ErraSynthModulators;ErraSynthData"
    ${ERRA_SYNTH_COMMON_SOURCES}          # common/         10 files - params, load/save
    ${ERRA_SYNTH_ENGINE_SOURCES}          # modules/        22 files - the wiring
    ${ERRA_SYNTH_EFFECTS_ENGINE_SOURCES}  # effects_engine/  2 files - one of the
    ${ERRA_SYNTH_SYNTH_ENGINE_SOURCES})   # synth_engine/    1 file  - two SoundEngines

# ---- ErraSynth FX: the P0 audio probe (opt-in, not a product) --------------
# See _notes/docs/FX_PLUGIN_PLAN.md §4.  Two targets are added here and nothing that
# already exists is modified - the synth target's sources, archives and link line
# are exactly what they were, which is what the "the synth must not get worse"
# rule asks for.
#
#   ErraFxEngine  a thin archive holding the *effects* SoundEngine, bundled with
#                 its own compilation of common/.  common/ has to be rebuilt
#                 against this engine: it is the only directory that constructs a
#                 SoundEngine, and `sizeof(SoundEngine)` differs between the two
#                 copies (the synth one owns an extra pointer).  Sharing one
#                 object between the two products would mean one of them asks for
#                 the wrong number of bytes.
#
#   ErraFxProbe   a console program that feeds audio through
#                 SynthBase::processAudioWithInput() and measures what comes out.
#
# The link order is the actual experiment.  ErraSynthEngine still contains the
# synth SoundEngine, and a linker pulls an archive member only to satisfy a
# symbol it does not have yet - so listing ErraFxEngine first makes its members
# the definitions that win, provided nothing needs a symbol only the synth copy
# defines.  Source/fx/FxEngineShim.cpp supplies the two that were exactly that.
# If a third ever appears the FX link fails loudly (LNK2005) instead of quietly
# linking the wrong engine, which is the failure mode we want.
option(ERRA_FX_PROBE "Build the standalone-FX audio probe (P0 evidence, not a product)" OFF)
option(ERRA_FX_PLUGIN "Build the ErraSynth FX product (P1, in progress)" OFF)
# These two switches are ADDITIVE: they only create targets (ErraFxEngine,
# ErraFxProbe, ErraSynthFX) and touch nothing the synth target compiles with.
# Flipping them never recompiles the synth - the expensive rebuilds come from
# changing ERRA_SYNTH_ENGINE_HEADER or the VITAL_SYNTH_DIRS glob order, and the
# real hazard of flipping them in a shared tree is reconfiguring while somebody
# else's ninja is running.  Before you touch either, read
# docs/AGENT_PITFALLS.md §19 (one build tree, two products).
# Both the probe and the product need the effects engine under a distinct archive;
# the archive is defined once so the two cannot drift apart.
if(ERRA_FX_PROBE OR ERRA_FX_PLUGIN)
    erra_add_engine_library(ErraFxEngine
        "ErraSynthEngine"
        ${ERRA_SYNTH_COMMON_SOURCES}
        ${ERRA_SYNTH_EFFECTS_ENGINE_SOURCES}
        Source/fx/FxEngineShim.cpp
        # This archive's common/ must construct *this* engine, so the effects
        # header has to be the one a bare include finds.  The synth archive above
        # gets the opposite default.
        ENGINE_HEADER "${ERRA_FX_ENGINE_HEADER}")
endif()

if(ERRA_FX_PROBE)
    add_executable(ErraFxProbe Source/fx/FxProbe.cpp)
    # common/synth_gui_interface.cpp (inside ErraFxEngine) builds FullInterface,
    # and synth_base.cpp calls SynthGuiInterface, so the probe needs the same five
    # unity translation units the main target compiles at :189.  This is not probe
    # bloat for its own sake: the FX product is a juce_add_plugin target sharing
    # this source tree, so it pays for them too and the probe should be built out
    # of the same objects the product will be.
    target_sources(ErraFxProbe PRIVATE
        "${VITAL_SRC}/src/unity_build/interface_look_and_feel.cpp"
        "${VITAL_SRC}/src/unity_build/interface_editor_components.cpp"
        "${VITAL_SRC}/src/unity_build/interface_editor_sections.cpp"
        "${VITAL_SRC}/src/unity_build/interface_editor_sections2.cpp"
        "${VITAL_SRC}/src/unity_build/interface_wavetable.cpp")
    # Same include paths, ABI macros and /utf-8 as the engine archives, so the
    # probe's translation unit is built the way its neighbours were.  Not
    # juce_add_console_app: that would hand this target a different module
    # configuration than the archives it links against.
    target_include_directories(ErraFxProbe PRIVATE
        ${ERRA_FX_ENGINE_HEADER}
        ${ERRA_SYNTH_LAYER_INCLUDES}
        ${JUCE_CORE_INCLUDES}
        ${JUCE_MODULE_DIRS}
        "$<TARGET_PROPERTY:ErraSynthBinaryData,INTERFACE_INCLUDE_DIRECTORIES>")
    target_compile_definitions(ErraFxProbe PRIVATE
        ${ERRA_SYNTH_LAYER_DEFS}
        ${JUCE_CORE_DEFS}
        JUCE_MODULE_AVAILABLE_juce_audio_basics=1
        JUCE_MODULE_AVAILABLE_juce_audio_devices=1
        JUCE_MODULE_AVAILABLE_juce_audio_formats=1
        JUCE_MODULE_AVAILABLE_juce_audio_processors=1
        JUCE_MODULE_AVAILABLE_juce_audio_utils=1
        JUCE_MODULE_AVAILABLE_juce_core=1
        JUCE_MODULE_AVAILABLE_juce_data_structures=1
        JUCE_MODULE_AVAILABLE_juce_dsp=1
        JUCE_MODULE_AVAILABLE_juce_events=1
        JUCE_MODULE_AVAILABLE_juce_graphics=1
        JUCE_MODULE_AVAILABLE_juce_gui_basics=1
        JUCE_MODULE_AVAILABLE_juce_gui_extra=1
        JUCE_MODULE_AVAILABLE_juce_opengl=1
        JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
        JUCE_STANDALONE_APPLICATION=1
        # vital's interface (the unity TUs below) uses AlertWindow's and
        # FileChooser's modal helpers, which JUCE only declares when this is on.
        # The main target carries it PUBLIC at :826 for the same reason.
        JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0)
    target_compile_options(ErraFxProbe PRIVATE ${ERRA_SYNTH_LAYER_OPTIONS})
    set_target_properties(ErraFxProbe PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    # ErraFxEngine before ErraSynthEngine is the whole experiment - see above.
    target_link_libraries(ErraFxProbe PRIVATE
        ErraFxEngine
        ErraSynthEngine
        ErraSynthDsp ErraSynthFilters ErraSynthProducers ErraSynthModulators ErraSynthData
        juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
        juce::juce_gui_basics juce::juce_gui_extra juce::juce_opengl
        juce::juce_audio_devices
        ErraSynthBinaryData)
    add_dependencies(ErraFxProbe ErraSynthBinaryData)
endif()

# Source/PluginProcessor.cpp, Source/ControlServer*.cpp, Source/ui/Visualisers.h
# and three interface unity TUs all write a bare `#include "sound_engine.h"`, and
# this target links the synth archive - so the synth header has to come first
# here too, or the host wrapper would be compiled against the other class layout.
target_include_directories(ErraSynth PRIVATE
    ${ERRA_SYNTH_ENGINE_HEADER}
    ${ERRA_SYNTH_LAYER_INCLUDES})

# Same /utf-8 as the engine archives -- this target is where Source/*.cpp and
# Source/ui/*.h compile, and those carry non-ASCII comments too.  See the long
# note next to ERRA_SYNTH_LAYER_OPTIONS.
target_compile_options(ErraSynth PRIVATE ${ERRA_SYNTH_LAYER_OPTIONS})

# MSVC x64: vital's poly_values.h checks __SSE2__ in #elif (MSVC doesn't define it).
# MSVC-only for the same reason as ERRA_SYNTH_LAYER_DEFS above - Apple clang
# defines it for x86_64 itself, and arm64 must not have it at all.
if(MSVC)
    target_compile_definitions(ErraSynth PRIVATE __SSE2__=1)
endif()

# NO_AUTH: authentication.h is wrapped in `#if NDEBUG && !NO_AUTH` and pulls in
# firebase (vital.audio account login) in release builds. Defining this selects the
# no-op stub branch in the #else, which is how we compile the interface without
# firebase. Only the ErraSynth target compiles vital sources, so PRIVATE is enough.
target_compile_definitions(ErraSynth PRIVATE NO_AUTH=1)

# Which editor to instantiate. OFF (the default) uses Source/ui/ErraSynthEditor;
# ON goes back to vital's own FullInterface. Both are kept compiled, so this is a
# one-line rebuild rather than a re-port if the new editor ever needs to be
# taken out of the picture.
option(ERRA_SYNTH_OFFICIAL_UI "Build vital's stock editor instead of the ErraSynth editor" OFF)
if(ERRA_SYNTH_OFFICIAL_UI)
    target_compile_definitions(ErraSynth PRIVATE ERRA_SYNTH_OFFICIAL_UI=1)
endif()

target_compile_definitions(ErraSynth PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=${ERRA_LINUX_CURL}
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    # VST3 has no "pitch bend" event: the wheel, channel pressure, the sustain
    # pedal and every CC can only reach a plugin as a mapped parameter, through
    # IMidiMapping.  This used to be 0 here, on the reasoning that "MIDI CC still
    # arrives through the normal MIDI input path" - that reasoning is wrong for
    # VST3 (it holds for VST2, which is why FL always worked).  With 0, Live's
    # log showed "parameter count is 851" and not one CC: pitch bend and all
    # expression were silently discarded, MPE included.
    #
    # Turning it to 1 unconditionally is the other extreme - JUCE then publishes
    # 16 x 130 = 2080 "MIDI CC ch|cc" parameters nobody can navigate (measured
    # earlier in a host: 2095 parameters, 15 automatable).  So the JUCE fork
    # takes a whitelist (fork patch "VST3 MIDI CC whitelist"): only the
    # original 16 x 9 = 144 IDs, then the shared sink. Keep this list fixed.
    # Adding a number here changes old channel strides and breaks old sessions.
    #
    #   129 kPitchBend       per-note / master pitch wheel (MPE member bend)
    #   128 kAfterTouch      channel pressure - MPE per-note pressure
    #    74 CC74             MPE per-note slide (also GM "brightness")
    #    64 CC64             sustain pedal
    #    65 CC65             portamento on/off
    #     1 CC1              mod wheel
    #     7 CC7              channel volume
    #    11 CC11             expression
    #   123 CC123            all notes off (host panic / stop)
    # PUBLIC, not PRIVATE: juce_audio_plugin_client_VST3.cpp is compiled into
    # the per-format target (ErraSynth_VST3), which only inherits PUBLIC flags.
    JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=1
    JUCE_VST3_EMULATE_MIDI_CC_WHITELIST=129,128,74,64,65,1,7,11,123)

# Only the instrument VST3 wrapper needs the 16 extra All Sound Off IDs.
if(TARGET ErraSynth_VST3)
    target_include_directories(ErraSynth_VST3 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source")
    target_compile_definitions(ErraSynth_VST3 PRIVATE JUCE_VST3_APPEND_CC120=1 ERRA_VST3_PRESET_SYNC=1 ERRA_VST3_ZONE=1)
endif()

target_link_libraries(ErraSynth
    PRIVATE ErraSynthEngine
            ErraSynthData
            ErraSynthFilters ErraSynthProducers ErraSynthModulators ErraSynthDsp
            juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
            juce::juce_gui_basics juce::juce_gui_extra juce::juce_opengl
            juce::juce_audio_devices juce::juce_animation
            ErraSynthBinaryData
    PUBLIC juce::juce_recommended_config_flags)
# NOTE: LTO flags removed for now - speeds up iteration and avoids LTCG link crashes.

# ---- wasmtime: the user module runtime ----
# The wasmtime C API, vendored under third_party/wasmtime/.  *.lib is gitignored
# (see .gitignore), so a fresh clone has to drop the library in by hand — see
# third_party/wasmtime/README.md for where it comes from and which build to take.
#
# Static rather than the DLL: a VST3 bundle would otherwise have to ship
# wasmtime.dll beside the plugin and rely on the host's loader finding it.
#
# The "min" build that ships next to the full one is NOT usable here: it undefines
# WASMTIME_FEATURE_CRANELIFT and WASMTIME_FEATURE_WINCH, so wasmtime_module_new is
# compiled out entirely (module.h gates it on WASMTIME_FEATURE_COMPILER) and no
# module can ever be loaded.  Measured, not assumed.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(ERRA_WASMTIME_DIR "" CACHE PATH "Extracted Wasmtime 49.0.1 Linux x86_64 C API")
    if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "The Linux first build requires x86_64")
    endif()
    if(NOT EXISTS "${ERRA_WASMTIME_DIR}/include/wasmtime.h" OR NOT EXISTS "${ERRA_WASMTIME_DIR}/lib/libwasmtime.a")
        message(FATAL_ERROR "Linux requires the static Wasmtime C API. Run scripts/linux_first.py")
    endif()
    find_package(Threads REQUIRED)
    # The release also contains a .so. Do not let find_library or a stale cache select it.
    set(ERRA_WASMTIME_LIB "${ERRA_WASMTIME_DIR}/lib/libwasmtime.a" Threads::Threads ${CMAKE_DL_LIBS} m)
    set(ERRA_ORT_INCLUDE "")
else()
    set(ERRA_WASMTIME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/wasmtime")
    set(ERRA_ORT_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/onnxruntime/include")
endif()

# The file name differs by platform, and naming it in the error below saves a
# round of guessing: Windows takes wasmtime.lib (the x86_64-windows C API
# archive), macOS takes libwasmtime.a from the matching *-macos-c-api release.
if(WIN32)
    set(ERRA_WASMTIME_FILE "wasmtime.lib")
else()
    set(ERRA_WASMTIME_FILE "libwasmtime.a")
endif()

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_library(ERRA_WASMTIME_LIB NAMES wasmtime
                 PATHS "${ERRA_WASMTIME_DIR}/lib" NO_DEFAULT_PATH)
endif()

if(NOT ERRA_WASMTIME_LIB)
    message(FATAL_ERROR
        "wasmtime static library not found in ${ERRA_WASMTIME_DIR}/lib.\n"
        "Expected ${ERRA_WASMTIME_FILE}. It is gitignored - see\n"
        "third_party/wasmtime/README.md for how to obtain it.")
endif()

target_include_directories(ErraSynth PRIVATE
    "${ERRA_WASMTIME_DIR}/include"
    # The ONNX Runtime C API header only; the DLL is loaded at run time.
    ${ERRA_ORT_INCLUDE}
    # wasm_module_chain.h / UserModulesPage.h include these flat
    Source/usermod)

# The wasmtime headers declare dllimport/export unless these are emptied, which is
# what the C API's own build instructions do for a static link.
target_compile_definitions(ErraSynth PRIVATE WASM_API_EXTERN= WASI_API_EXTERN=)

target_link_libraries(ErraSynth PRIVATE ${ERRA_WASMTIME_LIB})

# Windows system libraries wasmtime's static library needs, plus sapi:
# ISpVoice/ISpStream for O-3's Text to Wavetable (SapiSpeech.cpp).  sapi also
# defines CLSID_SpVoice, CLSID_SpStream and SPDFID_WaveFormatEx, so the bridge
# gets to name them instead of spelling the GUIDs out.
#
# macOS needs none of these: wasmtime's archive there links against nothing
# extra, and sapi has no counterpart - SapiSpeech.cpp compiles to its no-op stub
# (see the `#ifdef _WIN32` at the top of that file), so text-to-wavetable is
# simply unavailable on that platform.
if(WIN32)
    target_link_libraries(ErraSynth PRIVATE
        ws2_32 advapi32 userenv ntdll shell32 ole32 bcrypt
        sapi)
endif()

# A link map, so a fault address captured by the SEH handler in
# WavetableEditorOverlay.cpp can be turned back into a function name. One
# address is the difference between "Vital's render path does not fit here" and
# "one call was missing", and guessing between those costs far more than a map
# file. It stays in the build tree only - sync-build.sh copies binaries by name,
# so this never reaches D:/errasynth or the VST3 bundle.
# On the per-format targets, not on `ErraSynth`: juce_add_plugin builds the
# executable for each format as its own target (ErraSynth_Standalone, _VST3,
# _VST) and `ErraSynth` itself only aggregates them - the option set on it is
# silently dropped, which is why the first attempt produced no map at all.
# /MAP is MSVC's linker, so the whole loop is Windows-only.  macOS gets no map
# file - the same reason WavetableFaultTrap.cpp degrades to a plain call there.
if(MSVC)
    foreach (erra_format_target ErraSynth_Standalone ErraSynth_VST3 ErraSynth_VST)
        if (TARGET ${erra_format_target})
            target_link_options(${erra_format_target} PRIVATE "/MAP")
        endif ()
    endforeach ()
endif()

# The agent's documents are validated and their symbol table generated before
# anything compiles. Only the main target needs the ordering edge: it is the only
# one whose sources reach Source/ai/AgentKnowledge.h, and the path above is simply
# empty until the generated header exists.
add_dependencies(ErraSynth ErraSynthAgentDocs)

# ---- the transcribe engine's model file and its runtime ---------------------
#
# These are files, not compiled-in binary data, and that is deliberate:
# juce_add_binary_data puts its payload in the module's data section, which the
# loader maps into the address space *whole*. Basic Pitch is only 226 KB, so the
# argument is weaker than it was for MATCH's 85 MB CREPE - but the second half
# still holds: as files the page degrades to "engine unavailable" when they are
# missing, instead of the plug-in failing to load for every user who never opens
# the page.
#
# The destination is each format target's own binary directory:
#   Standalone  .../Standalone/models/           + .../Standalone/onnxruntime.dll
#   VST3        .../ErraSynth.vst3/Contents/x86_64-win/models/
#   VST         .../VST/ErraSynth.dll's directory
# which is exactly the search order in Transcribe/TranscribePaths.cpp and
# OrtRuntime.cpp.
#
# The model copy is guarded on existence rather than on a variable so P1 can drop
# resources/models/basic_pitch.onnx in without touching this file. Nothing is
# copied today, because nothing is there yet.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
set(ERRA_TRANSCRIBE_MODELS "${CMAKE_CURRENT_SOURCE_DIR}/resources/models")
set(ERRA_TRANSCRIBE_MODEL  "${ERRA_TRANSCRIBE_MODELS}/basic_pitch.onnx")
set(ERRA_ORT_BINARY        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/onnxruntime/lib/onnxruntime.dll")

foreach (erra_format_target ErraSynth_Standalone ErraSynth_VST3 ErraSynth_VST)
    if (TARGET ${erra_format_target})
        add_custom_command (TARGET ${erra_format_target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory
                    "$<TARGET_FILE_DIR:${erra_format_target}>/models"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${ERRA_ORT_BINARY}"
                    "$<TARGET_FILE_DIR:${erra_format_target}>/"
            COMMENT "onnxruntime next to ${erra_format_target}"
            VERBATIM)
        if (EXISTS "${ERRA_TRANSCRIBE_MODEL}")
            add_custom_command (TARGET ${erra_format_target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${ERRA_TRANSCRIBE_MODEL}"
                        "$<TARGET_FILE_DIR:${erra_format_target}>/models/"
                COMMENT "basic_pitch.onnx next to ${erra_format_target}"
                VERBATIM)
        endif ()
    endif ()
endforeach ()
endif()

# ---- ErraSynth FX: the effect-only product (P1) ------------------------------
# The second product shares Source/ with the synth: same processor, same editor,
# same control server.  What changes is the engine it links (ErraFxEngine, whose
# SoundEngine has no oscillators), the bus layout (an input appears) and the
# ERRA_FX_ONLY branches that switch off everything that only makes sense when the
# plugin is generating sound.
#
# Two build-level facts worth keeping in view:
#
#   * PLUGIN_CODE must be unique among installed plugins or hosts merge the two
#     entries.  "Opfx" - the synth's is "Opsn".
#   * IS_SYNTH FALSE changes the categories a host files it under (VST2
#     kPlugCategEffect, AU kAudioUnitType_Effect) and makes the input bus
#     mandatory rather than optional, which is what the BusesProperties change in
#     PluginProcessor.cpp pairs with.
#
if(ERRA_FX_PLUGIN)
    # Match the instrument's platform formats and local VST2 opt-in.
    # AU is not optional on macOS.  Logic Pro and GarageBand read Audio Units and
    # nothing else, so without it the FX product simply does not exist for them -
    # and because AU_MAIN_TYPE below was already declared, nothing looked wrong:
    # the build succeeded, it just never made the one bundle those two hosts look
    # at.  Same reasoning as ERRA_PLUGIN_FORMATS near the top of this file.
    set(ERRA_FX_FORMATS Standalone VST3)
    if(APPLE)
        list(APPEND ERRA_FX_FORMATS AU)
    endif()
    # Same SDK gate as the synth above: one tree, whether or not the gitignored
    # VST2 headers are present. ERRA_VST2_ENABLED is already false on macOS.
    if(ERRA_VST2_ENABLED)
        list(APPEND ERRA_FX_FORMATS VST)
    endif()

    juce_add_plugin(ErraSynthFX
        PRODUCT_NAME                "ErraSynth FX"
        COMPANY_NAME                "Erraticer"
        BUNDLE_ID                   "com.erraticer.errasynthfx"
        IS_SYNTH                    FALSE
        NEEDS_MIDI_INPUT            TRUE
        NEEDS_MIDI_OUTPUT           FALSE
        IS_MIDI_EFFECT              FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        COPY_PLUGIN_AFTER_BUILD     FALSE
        PLUGIN_MANUFACTURER_CODE    Erra
        PLUGIN_CODE                 Opfx
        FORMATS                     ${ERRA_FX_FORMATS}
        VST2_CATEGORY               kPlugCategEffect
        AU_MAIN_TYPE                kAudioUnitType_Effect
        ICON_BIG                    "${CMAKE_CURRENT_SOURCE_DIR}/resources/branding/ErraSynth.png")

    # Editor preset recalls also need the FX controller cache refreshed.
    if(TARGET ErraSynthFX_VST3)
        target_compile_definitions(ErraSynthFX_VST3 PRIVATE ERRA_VST3_PRESET_SYNC=1)
    endif()

    target_sources(ErraSynthFX PRIVATE
        ${ERRA_APP_SOURCES}
        # common/synth_gui_interface.cpp (inside ErraFxEngine) builds
        # FullInterface, and SynthBase's RTTI needs SynthGuiInterface's vtable,
        # so the effect pays for vital's interface even before it has a window.
        # P2 reuses those same objects for the FX page.
        ${ERRA_VITAL_UI_SOURCES}
        # Serum 2's .SerumPreset container is a zstd frame, and the importer is
        # part of the processor (it is what a preset drop lands in), so the
        # decoder travels with this product too.  Same 10 .c / 21 .h as the synth.
        ${ZSTD_DECOMPRESS_SOURCES})

    # The engine header has to come first: this target links the effects
    # SoundEngine, so a bare `#include "sound_engine.h"` must land on that copy
    # or every TU would be compiled against the synth layout.  Everything else
    # is the same list the synth target uses.
    target_include_directories(ErraSynthFX PRIVATE
        ${ERRA_FX_ENGINE_HEADER}
        ${ERRA_SYNTH_LAYER_INCLUDES}
        ${JUCE_CORE_INCLUDES}
        ${JUCE_MODULE_DIRS}
        "$<TARGET_PROPERTY:ErraSynthBinaryData,INTERFACE_INCLUDE_DIRECTORIES>"
        "${ERRA_WASMTIME_DIR}/include"
        ${ERRA_ORT_INCLUDE}
        # erra_build_stamp.h - written at configure time, read by the SETUP
        # page's diagnostics and by nothing else the compiler needs.
        "${CMAKE_CURRENT_BINARY_DIR}/generated"
        "${CMAKE_CURRENT_SOURCE_DIR}/Source/third_party/zstd"
        Source/usermod)

    target_compile_options(ErraSynthFX PRIVATE ${ERRA_SYNTH_LAYER_OPTIONS})

    target_compile_definitions(ErraSynthFX PRIVATE
        # the one switch every #if in Source/ keys off
        ERRA_FX_ONLY=1
        ${ERRA_SYNTH_LAYER_DEFS}
        ${JUCE_CORE_DEFS}
        ZSTD_DISABLE_ASM=1
        WASM_API_EXTERN= WASI_API_EXTERN=
        JUCE_MODULE_AVAILABLE_juce_animation=1
        JUCE_MODULE_AVAILABLE_juce_audio_basics=1
        JUCE_MODULE_AVAILABLE_juce_audio_devices=1
        JUCE_MODULE_AVAILABLE_juce_audio_formats=1
        JUCE_MODULE_AVAILABLE_juce_audio_processors=1
        JUCE_MODULE_AVAILABLE_juce_audio_utils=1
        JUCE_MODULE_AVAILABLE_juce_core=1
        JUCE_MODULE_AVAILABLE_juce_data_structures=1
        JUCE_MODULE_AVAILABLE_juce_dsp=1
        JUCE_MODULE_AVAILABLE_juce_events=1
        JUCE_MODULE_AVAILABLE_juce_graphics=1
        JUCE_MODULE_AVAILABLE_juce_gui_basics=1
        JUCE_MODULE_AVAILABLE_juce_gui_extra=1
        JUCE_MODULE_AVAILABLE_juce_opengl=1
        JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=1
        JUCE_VST3_EMULATE_MIDI_CC_WHITELIST=129,128,74,64,65,1,7,11,123)

    # ErraFxEngine first: its SoundEngine is the one the linker must pull.  See
    # the note at the archive's definition for why order is load-bearing.
    target_link_libraries(ErraSynthFX
        PRIVATE ErraFxEngine
                ErraSynthData
                ErraSynthFilters ErraSynthProducers ErraSynthModulators ErraSynthDsp
                juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
                juce::juce_gui_basics juce::juce_gui_extra juce::juce_opengl
                juce::juce_audio_devices juce::juce_animation
                ErraSynthBinaryData
                ${ERRA_WASMTIME_LIB}
        PUBLIC juce::juce_recommended_config_flags)

    # Same set the synth target needs (see the note there): wasmtime's Rust std
    # calls GetUserProfileDirectoryW / NtCreateNamedPipeFile / BCryptGenRandom,
    # and SapiSpeech.cpp names CLSID_SpVoice.  A target does not inherit another
    # target's PRIVATE link line, so this is written out rather than shared.
    if(WIN32)
        target_link_libraries(ErraSynthFX PRIVATE
            ws2_32 advapi32 userenv ntdll shell32 ole32 bcrypt
            sapi)
    endif()
endif()

# Some localized MSVC/Ninja combinations miss /showIncludes dependencies.
# ControlServer::Client is also constructed inline by the editor. Recompile
# all app translation units together when this shared layout changes.
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    # Localised MSVC can leave Ninja with zero detected includes. Rebuild
    # consumers of the editor layout together, including its allocating TU.
    file(GLOB ERRA_UI_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Source/ui/*.h")
    set_property(SOURCE Source/ui/ErraSynthEditor.cpp tools/agent_probe.cpp tools/skin_save_probe.cpp
        Source/PluginProcessor.cpp Source/ControlServer_Page.cpp Source/ControlServer_Skin.cpp
        APPEND PROPERTY OBJECT_DEPENDS
            ${ERRA_UI_HEADERS}
            "${CMAKE_CURRENT_SOURCE_DIR}/Source/ErraSynthLookAndFeel.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/Source/BridgeWaveEdit.h")
    # Chain storage is allocated outside the implementation. Rebuild allocation
    # and inline access sites even when MSVC's include scan is unavailable.
    set_property(SOURCE Source/PluginProcessor.cpp Source/ControlServer_Analyze.cpp
        Source/usermod/wasm_module_chain.cpp Source/usermod/user_module_host.cpp
        Source/ui/ErraSynthEditor.cpp tools/agent_probe.cpp tools/audio_benchmark.cpp tools/reliability_test.cpp
        APPEND PROPERTY OBJECT_DEPENDS
            "${VITAL_SRC}/src/synthesis/modules/user_module_rack.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/Source/usermod/user_module_host.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/Source/usermod/wasm_module_chain.h")
    # The Windows probe instantiates the same inline preset selection code.
    set_property(SOURCE tools/agent_probe.cpp Source/ControlServer_Preset.cpp
        Source/ui/ErraSynthEditor.cpp Source/PluginProcessor.cpp tools/serum2_review_probe.cpp
        APPEND PROPERTY OBJECT_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/Source/PluginProcessor.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/Source/Serum2BankOffer.h")
    set_property(SOURCE tools/agent_probe.cpp APPEND PROPERTY OBJECT_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Source/ui/PresetBrowserPage.h")
    set_property(SOURCE Source/PluginProcessor.cpp APPEND PROPERTY OBJECT_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Source/Serum2Samples.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/Source/Serum2Converter.h")
    # A regenerated knowledge table must reach the linked editor on incremental
    # builds too. A target-level dependency alone only orders its generation.
    set_property(SOURCE tools/agent_probe.cpp tools/skin_save_probe.cpp tools/ai_provider_test.cpp
        APPEND PROPERTY OBJECT_DEPENDS "${ERRA_AGENT_EMBEDDED_HEADER}")
    foreach(source IN LISTS ERRA_APP_SOURCES)
        if(source MATCHES "[.]cpp$")
            set_property(SOURCE "${source}" APPEND PROPERTY OBJECT_DEPENDS
                "${CMAKE_CURRENT_SOURCE_DIR}/Source/ControlServer.h"
                "${ERRA_AGENT_EMBEDDED_HEADER}")
        endif()
    endforeach()
endif()

# Match each headless probe to the processor and compile flags it exercises.
function(erra_processor_probe name source)
    set(product ErraSynth)
    if(ARGC GREATER 2)
        set(product "${ARGV2}")
    endif()
    add_executable(${name} EXCLUDE_FROM_ALL ${source})
    target_link_libraries(${name} PRIVATE ${product})
    target_include_directories(${name} PRIVATE
        "$<TARGET_PROPERTY:${product},INCLUDE_DIRECTORIES>")
    target_compile_definitions(${name} PRIVATE
        "$<TARGET_PROPERTY:${product},COMPILE_DEFINITIONS>")
    target_compile_options(${name} PRIVATE ${ERRA_SYNTH_LAYER_OPTIONS})
endfunction()
if(TARGET ErraSynthFX)
    erra_processor_probe(ErraFxStreamTest tools/fx_stream_test.cpp ErraSynthFX)
endif()
erra_processor_probe(ErraReliabilityTest tools/reliability_test.cpp)
erra_processor_probe(ErraOfflineProbe tools/offline_probe.cpp)
erra_processor_probe(ErraBankReviewProbe tools/serum2_review_probe.cpp)
erra_processor_probe(ErraAudioBenchmark tools/audio_benchmark.cpp)
erra_processor_probe(ErraFrameProbe tools/frame_probe.cpp)
erra_processor_probe(ErraSamplePreviewProbe tools/sample_preview_probe.cpp)
erra_processor_probe(ErraLiveDemoTest tools/live_demo_test.cpp)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    erra_processor_probe(ErraUpdateCheckProbe tools/update_check_probe.cpp)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/linux_smoke/index.cpp")
        erra_processor_probe(ErraLinuxIndex scripts/linux_smoke/index.cpp)
    endif()
endif()
# Compile a reference oscillator directly into the comparison probe. The linker
# then leaves the normal oscillator object in the static producer archive.
if(WIN32 AND ERRA_HAS_FRAME_REUSE_SOURCE)
    erra_processor_probe(ErraFrameReference tools/frame_probe.cpp)
    target_sources(ErraFrameReference PRIVATE "${ERRA_OSCILLATOR_SOURCE}")
    target_compile_definitions(ErraFrameReference PRIVATE ERRA_DISABLE_PLAIN_FRAME_REUSE=1)
    add_dependencies(ErraReliabilityTest ErraFrameReference ErraFrameProbe)
elseif(WIN32)
    message(WARNING "Vital source lacks plain-frame reuse. Use scripts/setup-vital.sh with a fresh VITAL_DST to enable it.")
endif()
erra_processor_probe(ErraAgentProbe tools/agent_probe.cpp)
erra_processor_probe(ErraZoneOffsetsProbe tools/zone_offsets_probe.cpp)
if(WIN32)
    erra_processor_probe(ErraPresetIndex tools/preset_index.cpp)
    # A module-relative path also works when the DAW executable lives elsewhere.
    foreach(target ErraSynth_Standalone ErraSynth_VST ErraSynth_VST3 ErraSynthFX_Standalone ErraSynthFX_VST ErraSynthFX_VST3)
        if(TARGET ${target})
            add_dependencies(${target} ErraPresetIndex)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "$<TARGET_FILE:ErraPresetIndex>" "$<TARGET_FILE_DIR:${target}>/ErraPresetIndex.exe"
                VERBATIM)
        endif()
    endforeach()
    erra_processor_probe(ErraDraft tools/draft_worker.cpp)
    foreach(helper IN ITEMS ErraPresetIndex ErraDraft)
        configure_file(cmake/ErraHelper.rc.in "${CMAKE_CURRENT_BINARY_DIR}/${helper}.rc" @ONLY)
        target_sources(${helper} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/${helper}.rc")
    endforeach()
endif()
if(MSVC)
    # This probe instantiates the AI page and its undo planner alongside the browser tests.
    target_compile_options(ErraAgentProbe PRIVATE /bigobj)
endif()
if(WIN32)
    erra_processor_probe(ErraSkinSaveProbe tools/skin_save_probe.cpp)
    erra_processor_probe(ErraUpdateCheckProbe tools/update_check_probe.cpp)
endif()

# JUCE 8.0.6 tracks the icon but not the version metadata read by rcfile.
if(WIN32)
    foreach(plugin IN ITEMS ErraSynth ErraSynthFX)
        if(TARGET ${plugin}_rc_lib)
            get_target_property(code_dir ${plugin} JUCE_GENERATED_SOURCES_DIRECTORY)
            add_custom_command(OUTPUT "${code_dir}/${plugin}_resources.rc"
                APPEND DEPENDS "${code_dir}/Info.txt")
        endif()
    endforeach()
endif()
