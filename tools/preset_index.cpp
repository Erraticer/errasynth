#include "PresetIndex.h"
int wmain (int argc, wchar_t** argv)
{
    const bool reread = argc == 3 && juce::String (argv[2]) == "--refresh";
    if (argc != 2 && ! reread) return 1;
    return erraindex::worker (juce::String (argv[1]), reread);
}
