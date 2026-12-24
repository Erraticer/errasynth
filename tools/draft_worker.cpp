// Windows headless instrument for one Bridge-owned draft. No editor, device
// manager, standalone state or audio callback. The parent owns the profile.
#include "PluginProcessor.h"
#include <windows.h>

int main()
{
    const auto pipe = GetStdHandle (STD_INPUT_HANDLE);
    if (GetFileType (pipe) != FILE_TYPE_PIPE) return 2;
    juce::ScopedJuceInitialiser_GUI gui;
    const auto profile = juce::SystemStats::getEnvironmentVariable ("ERRA_DRAFT_PROFILE", {});
    const auto actual = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
    // Refuse to publish a card in the normal account if the OS ignored redirection.
    if (! juce::File::isAbsolutePath (profile)
        || actual != juce::File (profile).getChildFile ("AppData/Roaming")
        || ! actual.isDirectory()) return 3;

    auto processor = std::make_unique<ErraSynthAudioProcessor>();
    processor->setRateAndBufferSizeDetails (48000, 256);
    processor->prepareToPlay (48000, 256);
    if (! processor->getControlPort()) return 4;

    // EOF also arrives if the Bridge is killed. A stalled parent cannot keep
    // the instrument indefinitely. Activity bytes come only from the Bridge.
    auto last = GetTickCount64();
    auto* messages = juce::MessageManager::getInstance();
    while (GetTickCount64() - last < 360000 && messages->runDispatchLoopUntil (100))
    {
        DWORD available = 0;
        if (! PeekNamedPipe (pipe, nullptr, 0, nullptr, &available, nullptr)) break;
        if (available)
        {
            char data[64];
            DWORD count = 0;
            if (! ReadFile (pipe, data, sizeof data, &count, nullptr) || ! count) break;
            last = GetTickCount64();
        }
    }
    processor->releaseResources();
    return 0;
}
