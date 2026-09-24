cmake_minimum_required(VERSION 3.22)

set(CMAKE_CXX_STANDARD 17)
project(OpenSynth VERSION 0.4.0)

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

juce_add_plugin(OpenSynth
    PRODUCT_NAME                "OpenSynth"
    COMPANY_NAME                "Erraticer"
    BUNDLE_ID                   "com.erraticer.opensynth"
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

target_sources(OpenSynth PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    # loopback TCP interface so an external program / AI agent can drive every
    # engine control by name (see ControlServer.h for the wire format)
    Source/ControlServer.cpp
    # the OpenSynth editor: every control on it is generated from the engine's
    # parameter table, so no parameter can be left without one
    Source/ui/OpenSynthEditor.cpp)

# ---- Vital's own editor (GPLv3, (c) Matt Tytel) ----
# Reused verbatim instead of hand-rolling a GUI: it already covers all 794 engine
# controls (wavetable editor, 8 LFO shape editors, 64-slot modulation matrix,
# 20 filter types, 3 FX racks, preset browser, drag-to-modulate).
# Vital ships these as unity translation units precisely so all 203 interface
# files compile without a build system; we just add the 5 entry points.
target_sources(OpenSynth PRIVATE
    "${VITAL_SRC}/src/unity_build/interface_look_and_feel.cpp"
    "${VITAL_SRC}/src/unity_build/interface_editor_components.cpp"
    "${VITAL_SRC}/src/unity_build/interface_editor_sections.cpp"
    "${VITAL_SRC}/src/unity_build/interface_editor_sections2.cpp"
    "${VITAL_SRC}/src/unity_build/interface_wavetable.cpp")

# ---- Vital synthesis engine (GPLv3, (c) Matt Tytel) ----
# everything in common/ and synthesis/ is compiled, including
# synth_gui_interface.cpp (which builds FullInterface) and
# border_bounds_constrainer.cpp (used by the editor window).
file(GLOB_RECURSE VITAL_ENGINE_SOURCES CONFIGURE_DEPENDS
    "${VITAL_SRC}/src/common/*.cpp"
    "${VITAL_SRC}/src/synthesis/*.cpp")
target_sources(OpenSynth PRIVATE ${VITAL_ENGINE_SOURCES})

# ---- zstd (decompress-only) ----
# Needed to inflate the zstd frame inside Serum 2's .SerumPreset container.
# Only the decoder is staged (10 .c + 21 .h from zstd 1.5.6, lib/decompress +
# lib/common); BSD/GPLv2 dual-licensed, see ZSTD_LICENSE in that directory.
file(GLOB ZSTD_DECOMPRESS_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/third_party/zstd/*.c")
target_sources(OpenSynth PRIVATE ${ZSTD_DECOMPRESS_SOURCES})
target_include_directories(OpenSynth PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/third_party/zstd")
# no .S units are staged, so force the portable C path
target_compile_definitions(OpenSynth PRIVATE ZSTD_DISABLE_ASM=1)

# ---- binary resources the interface needs (fonts, icons, tunings, skin) ----
# Vital's GUI loads these through BinaryData::* symbols. The symbol name is derived
# from the filename by *deleting* characters outside [A-Za-z0-9_] after mapping
# space and '.' to '_' - so "Lato-Light.ttf" becomes `LatoLight_ttf`, which is what
# the interface code refers to. Keep the original filenames; do not "fix" the hyphens.
file(GLOB OPEN_SYNTH_RESOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/tunings/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/skins/*")
juce_add_binary_data(OpenSynthBinaryData SOURCES ${OPEN_SYNTH_RESOURCES})

# add every subdir of common/synthesis to the include path (vital uses flat includes)
file(GLOB VITAL_COMMON_DIRS LIST_DIRECTORIES true "${VITAL_SRC}/src/common/*")
file(GLOB VITAL_SYNTH_DIRS LIST_DIRECTORIES true "${VITAL_SRC}/src/synthesis/*")
foreach(d ${VITAL_COMMON_DIRS} ${VITAL_SYNTH_DIRS})
    if(IS_DIRECTORY "${d}")
        target_include_directories(OpenSynth PRIVATE "${d}")
    endif()
endforeach()

target_include_directories(OpenSynth PRIVATE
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
target_compile_definitions(OpenSynth PRIVATE __SSE2__=1)

# NO_AUTH: authentication.h is wrapped in `#if NDEBUG && !NO_AUTH` and pulls in
# firebase (vital.audio account login) in release builds. Defining this selects the
# no-op stub branch in the #else, which is how we compile the interface without
# firebase. Only the OpenSynth target compiles vital sources, so PRIVATE is enough.
target_compile_definitions(OpenSynth PRIVATE NO_AUTH=1)

# Which editor to instantiate. OFF (the default) uses Source/ui/OpenSynthEditor;
# ON goes back to vital's own FullInterface. Both are kept compiled, so this is a
# one-line rebuild rather than a re-port if the new editor ever needs to be
# taken out of the picture.
option(OPEN_SYNTH_OFFICIAL_UI "Build vital's stock editor instead of the OpenSynth editor" OFF)
if(OPEN_SYNTH_OFFICIAL_UI)
    target_compile_definitions(OpenSynth PRIVATE OPEN_SYNTH_OFFICIAL_UI=1)
endif()

target_compile_definitions(OpenSynth PUBLIC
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
    # the per-format target (OpenSynth_VST3), which only inherits PUBLIC flags.
    JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=0)

target_link_libraries(OpenSynth
    PRIVATE juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
            juce::juce_gui_basics juce::juce_gui_extra juce::juce_opengl
            juce::juce_audio_devices
            OpenSynthBinaryData
    PUBLIC juce::juce_recommended_config_flags)
# NOTE: LTO flags removed for now - speeds up iteration and avoids LTCG link crashes.
