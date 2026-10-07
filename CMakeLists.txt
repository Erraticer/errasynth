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
    # engine control by name (see ControlServer.h for the wire format). The
    # router is ControlServer.cpp; each command family is its own translation
    # unit, so editing one no longer recompiles the other eight.
    Source/ControlServer.cpp
    Source/ControlServer_Introspect.cpp
    Source/ControlServer_Read.cpp
    Source/ControlServer_Write.cpp
    Source/ControlServer_Mod.cpp
    Source/ControlServer_Preset.cpp
    Source/ControlServer_Analyze.cpp
    Source/ControlServer_Library.cpp
    Source/ControlServer_Generate.cpp
    Source/ControlServer_Note.cpp
    # the ErraSynth editor: every control on it is generated from the engine's
    # parameter table, so no parameter can be left without one
    Source/ui/ErraSynthEditor.cpp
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

    # "Which step of teardown froze the host".  Its own translation unit for
    # exactly the reason two lines up, and this one was learned by breaking the
    # build on 2026-10-07: ErraTrace.h is included from PluginProcessor.cpp and
    # from both editors, all of which reach D:/vital's interface tree, where
    # <windef.h>'s legacy `#define far` / `#define near` turns
    # look_and_feel/paths.h:238 into C2513 and its lineTo() calls into C2059,
    # and <wingdi.h>'s GDI Rectangle() makes juce::Rectangle ambiguous (C2872).
    Source/ErraTrace.cpp

    # ---- user modules: wasm DSP the engine did not ship with ----
    # The vital-side wire is src/synthesis/modules/user_module_rack.* (compiled
    # into ErraSynthEngine); these two are the runtime behind it.  wasmtime is
    # linked statically further down, so no extra DLL travels with the plugin.
    Source/usermod/user_module_host.cpp
    Source/usermod/wasm_module_chain.cpp)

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

# ---- binary resources the interface needs (fonts, icons, presets, tunings, skin) ----
# Vital's GUI loads these through BinaryData::* symbols. The symbol name is derived
# from the filename by *deleting* characters outside [A-Za-z0-9_] after mapping
# space and '.' to '_' - so "Lato-Light.ttf" becomes `LatoLight_ttf`, which is what
# the interface code refers to. Keep the original filenames; do not "fix" the hyphens.
#
# resources/presets/ is the factory preset library.  The plugin writes it into the
# user's own Documents\ErraSynth\Presets on first run (ensureFactoryPreset in
# PluginProcessor.cpp), so a fresh install has something in the preset menu and a
# release has no second file to install.  The extension maps to '_' like every
# other character, so "Default.errasynth" is BinaryData::Default_errasynth.
file(GLOB ERRA_SYNTH_RESOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/presets/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/tunings/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/skins/*")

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

# ---- shared compile definitions ----
# Same reasoning as the includes: the data layer's objects must be compiled with
# the identical ABI-affecting macros as the main target, or the linker sees
# mismatched inline/virtual definitions.
#   __SSE2__=1  vital's poly_values.h checks it in #elif (MSVC doesn't define it)
#   NO_AUTH=1   authentication.h is `#if NDEBUG && !NO_AUTH`; this selects the
#               no-op stub so the interface compiles without firebase
set(ERRA_SYNTH_LAYER_DEFS __SSE2__=1 NO_AUTH=1)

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
        list(APPEND JUCE_MODULE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/../JUCE/modules/$m")
    endif()
endforeach()
list(APPEND JUCE_MODULE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/../JUCE/modules")

function(erra_add_engine_library name link_with)
    add_library(${name} STATIC ${ARGN})
    target_include_directories(${name} PRIVATE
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

target_include_directories(ErraSynth PRIVATE ${ERRA_SYNTH_LAYER_INCLUDES})

# Same /utf-8 as the engine archives -- this target is where Source/*.cpp and
# Source/ui/*.h compile, and those carry non-ASCII comments too.  See the long
# note next to ERRA_SYNTH_LAYER_OPTIONS.
target_compile_options(ErraSynth PRIVATE ${ERRA_SYNTH_LAYER_OPTIONS})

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
set(ERRA_WASMTIME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/wasmtime")
find_library(ERRA_WASMTIME_LIB NAMES wasmtime
             PATHS "${ERRA_WASMTIME_DIR}/lib" NO_DEFAULT_PATH)

if(NOT ERRA_WASMTIME_LIB)
    message(FATAL_ERROR
        "wasmtime.lib not found in ${ERRA_WASMTIME_DIR}/lib.\n"
        "It is gitignored - see third_party/wasmtime/README.md for how to obtain it.")
endif()

target_include_directories(ErraSynth PRIVATE
    "${ERRA_WASMTIME_DIR}/include"
    # wasm_module_chain.h / UserModulesPage.h include these flat
    Source/usermod)

# The wasmtime headers declare dllimport/export unless these are emptied, which is
# what the C API's own build instructions do for a static link.
target_compile_definitions(ErraSynth PRIVATE WASM_API_EXTERN= WASI_API_EXTERN=)

target_link_libraries(ErraSynth PRIVATE
    ${ERRA_WASMTIME_LIB}
    # Windows system libraries wasmtime's static library needs.
    ws2_32 advapi32 userenv ntdll shell32 ole32 bcrypt
    # sapi: ISpVoice/ISpStream for O-3's Text to Wavetable (SapiSpeech.cpp). It
    # is also what defines CLSID_SpVoice, CLSID_SpStream and SPDFID_WaveFormatEx,
    # so the bridge gets to name them instead of spelling the GUIDs out.
    sapi)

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
foreach (erra_format_target ErraSynth_Standalone ErraSynth_VST3 ErraSynth_VST)
    if (TARGET ${erra_format_target})
        target_link_options(${erra_format_target} PRIVATE "/MAP")
    endif ()
endforeach ()

# The agent's documents are validated and their symbol table generated before
# anything compiles. Only the main target needs the ordering edge: it is the only
# one whose sources reach Source/ai/AgentKnowledge.h, and the path above is simply
# empty until the generated header exists.
add_dependencies(ErraSynth ErraSynthAgentDocs)
