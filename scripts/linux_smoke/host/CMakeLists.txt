cmake_minimum_required(VERSION 3.22)
project(ErraLinuxHost VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
add_subdirectory("${JUCE_PATH}" JUCE)
juce_add_console_app(ErraLinuxHost PRODUCT_NAME ErraLinuxHost)
target_sources(ErraLinuxHost PRIVATE main.cpp)
target_compile_definitions(ErraLinuxHost PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_VST=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(ErraLinuxHost PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)
