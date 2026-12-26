#include "PresetIndex.h"
int wmain (int argc, wchar_t** argv)
{
    if (argc != 2) return 1;
    return erraindex::worker (juce::String (argv[1]));
}
