cmake_minimum_required(VERSION 3.22)

project(Vst3CcProbe VERSION 0.1.0 LANGUAGES C CXX)

# Standalone JUCE console host. Deliberately outside the plugin's CMake project:
# this is a measuring instrument, not part of what ships.
if(NOT DEFINED JUCE_PATH)
    set(JUCE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../../../JUCE")
endif()

add_subdirectory("${JUCE_PATH}" JUCE)

juce_add_console_app(Vst3CcProbe PRODUCT_NAME "vst3ccprobe")

target_sources(Vst3CcProbe PRIVATE main.cpp)

target_compile_definitions(Vst3CcProbe PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_VST=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(Vst3CcProbe PRIVATE
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_gui_basics
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags)
