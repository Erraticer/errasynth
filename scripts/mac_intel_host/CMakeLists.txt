cmake_minimum_required(VERSION 3.22)
project(ErraIntelVst3Host LANGUAGES C CXX)
set(JUCE_MODULES_ONLY ON)
add_subdirectory("${JUCE_PATH}" JUCE)
add_executable(ErraIntelVst3Host main.cpp)
target_compile_features(ErraIntelVst3Host PRIVATE cxx_std_17)
target_compile_definitions(ErraIntelVst3Host PRIVATE
    JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=0 JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(ErraIntelVst3Host PRIVATE juce::juce_audio_processors)
