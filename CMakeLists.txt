cmake_minimum_required(VERSION 3.22)

set(CMAKE_CXX_STANDARD 17)
project(ErraSynth VERSION 0.4.0)

if(NOT DEFINED ENV{JUCE_PATH})
    set(ENV{JUCE_PATH} "${CMAKE_CURRENT_SOURCE_DIR}/../JUCE")
endif()

# vital sources live at a short path: Windows MAX_PATH breaks obj file names otherwise.
# D:\vital = copy of ../vital-src (with OpenSynth fork patches applied)
set(VITAL_SRC "D:/vital")

add_subdirectory("$ENV{JUCE_PATH}" JUCE)

# ---- VST2 SDK (for the plain-.dll build) ----
# JUCE stopped bundling the VST2 interface headers in 5.4.0 and Steinberg no longer
# licenses VST2, so they are vendored under third_party/vst2sdk/ instead.  This call
# creates the `juce_vst2_sdk` target, which is the only thing that makes FORMATS
# accept VST below.  MUST come before juce_add_plugin.
# See third_party/vst2sdk/README.md - do NOT publish those headers.
juce_set_vst2_sdk_path("${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst2sdk")

juce_add_plugin(ErraSynth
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
    # VST = plain .dll (exports VSTPluginMain) for hosts that cannot read VST3
    FORMATS                     VST3 VST Standalone
    VST2_CATEGORY               kPlugCategSynth
)

target_sources(ErraSynth PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    # loopback TCP interface so an external program / AI agent can drive every
    # engine control by name (see ControlServer.h for the wire format)
    Source/ControlServer.cpp
    # the ErraSynth editor: every control on it is generated from the engine's
    # parameter table, so no parameter can be left without one
    Source/ui/ErraSynthEditor.cpp)

# ---- Vital's own editor (GPLv3, (c) Matt Tytel) ----
# Reused verbatim instead of hand-rolling a GUI: it already covers all 794 engine
# controls (wavetable editor, 8 LFO shape editors, 64-slot modulation matrix,
# 20 filter types, 3 FX racks, preset browser, drag-to-modulate).
# Vital ships these as unity translation units precisely so all 203 interface
# files compile without a build system; we just add the 5 entry points.
target_sources(ErraSynth PRIVATE
    "${VITAL_SRC}/src/unity_build/interface_look_and_feel.cpp"
    "${VITAL_SRC}/src/unity_build/interface_editor_components.cpp"
    "${VITAL_SRC}/src/unity_build/interface_editor_sections.cpp"
    "${VITAL_SRC}/src/unity_build/interface_editor_sections2.cpp"
    "${VITAL_SRC}/src/unity_build/interface_wavetable.cpp")

# ---- Vital synthesis engine (GPLv3, (c) Matt Tytel) ----
# everything in common/ and synthesis/ is compiled, including
# synth_gui_interface.cpp (which builds FullInterface) and
# border_bounds_constrainer.cpp (used by the editor window).
#
# ---- ErraSynth engine split into four layers (round 1: CMake-only) ----
# Round 1 of the engine refactor only changes *which variable* owns each vital
# source file.  No file moves, no source edits, no include-path changes, and -
# deliberately - still a single compiled target with the same object set and
# order as before, so the compiled result is unchanged.
#
# Why not four real CMake targets yet?  Every layer would inherit the same
# include dirs, and modules/ reaches into all of them via flat includes, so four
# libraries would produce the same objects with more moving parts.  The point of
# round 1 is to make the *ownership* explicit and checkable; round 2 can promote
# each variable to its own target once the seams have held.
#
#   errasynth_core    framework/                     the Processor base + routing
#   errasynth_data    lookups/ + utilities/          containers + generic helpers
#   errasynth_dsp     producers+modulators+filters+effects   the algorithms
#   errasynth_engine  modules/ + effects_engine/ + synth_engine/   the wiring
#
# Dependencies run strictly downward (engine -> dsp -> data -> core).  The glue
# layer (modules/) is deliberately kept whole: it is the only place that knows
# how the pieces are wired together and cannot be split further.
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

# The order below reproduces the object order of the pre-split single GLOB
# (common/, then synthesis/{effects, effects_engine, filters, framework,
# lookups, modulators, modules, producers, synth_engine, utilities}/).  See
# landmine 2 above: it is kept because it is free to keep, not because a
# reorder has been shown to break anything.
target_sources(ErraSynth PRIVATE
    ${ERRA_SYNTH_COMMON_SOURCES}
    ${ERRA_SYNTH_EFFECTS_SOURCES}
    ${ERRA_SYNTH_EFFECTS_ENGINE_SOURCES}
    ${ERRA_SYNTH_FILTERS_SOURCES}
    ${ERRA_SYNTH_CORE_SOURCES}
    ${ERRA_SYNTH_DATA_SOURCES}
    ${ERRA_SYNTH_MODULATORS_SOURCES}
    ${ERRA_SYNTH_ENGINE_SOURCES}
    ${ERRA_SYNTH_PRODUCERS_SOURCES}
    ${ERRA_SYNTH_SYNTH_ENGINE_SOURCES}
    ${ERRA_SYNTH_UTILITIES_SOURCES})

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

# ---- binary resources the interface needs (fonts, icons, tunings, skin) ----
# Vital's GUI loads these through BinaryData::* symbols. The symbol name is derived
# from the filename by *deleting* characters outside [A-Za-z0-9_] after mapping
# space and '.' to '_' - so "Lato-Light.ttf" becomes `LatoLight_ttf`, which is what
# the interface code refers to. Keep the original filenames; do not "fix" the hyphens.
file(GLOB ERRA_SYNTH_RESOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/tunings/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/skins/*")
juce_add_binary_data(ErraSynthBinaryData SOURCES ${ERRA_SYNTH_RESOURCES})

# add every subdir of common/synthesis to the include path (vital uses flat includes)
file(GLOB VITAL_COMMON_DIRS LIST_DIRECTORIES true "${VITAL_SRC}/src/common/*")
file(GLOB VITAL_SYNTH_DIRS LIST_DIRECTORIES true "${VITAL_SRC}/src/synthesis/*")
foreach(d ${VITAL_COMMON_DIRS} ${VITAL_SYNTH_DIRS})
    if(IS_DIRECTORY "${d}")
        target_include_directories(ErraSynth PRIVATE "${d}")
    endif()
endforeach()

target_include_directories(ErraSynth PRIVATE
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

# MSVC x64: vital's poly_values.h checks __SSE2__ in #elif (MSVC doesn't define it)
target_compile_definitions(ErraSynth PRIVATE __SSE2__=1)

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
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    # JUCE defaults this to 1, which publishes 16 x 130 = 2080 bogus
    # "MIDI CC ch|cc" automation parameters on top of our 14.  Measured in a
    # host: 2095 parameters, only 15 of them automatable - that makes the DAW's
    # automation list unusable.  MIDI CC still reaches the engine through the
    # normal MIDI input path, so the parameter emulation buys us nothing.
    # PUBLIC, not PRIVATE: juce_audio_plugin_client_VST3.cpp is compiled into
    # the per-format target (ErraSynth_VST3), which only inherits PUBLIC flags.
    JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=0)

target_link_libraries(ErraSynth
    PRIVATE juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
            juce::juce_gui_basics juce::juce_gui_extra juce::juce_opengl
            juce::juce_audio_devices
            ErraSynthBinaryData
    PUBLIC juce::juce_recommended_config_flags)
# NOTE: LTO flags removed for now - speeds up iteration and avoids LTCG link crashes.
