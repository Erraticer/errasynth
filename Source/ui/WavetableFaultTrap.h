#pragma once
// PROBE. A plain-C++ seam around one Windows facility, in its own translation
// unit on purpose.
//
// Why it cannot live next to the code that uses it: <windows.h> declares a GDI
// function called Rectangle, and every Vital interface header does
// `using namespace juce` through the compat JuceHeader. In one translation unit
// those two facts turn each Rectangle<int> in synth_section.h into C2872
// ambiguity - sixty-six errors, none of them about the thing being compiled.
// Keeping the Win32 surface behind this seam is what lets both exist.

struct ErraWtFault
{
    unsigned long long code = 0;      // exception code, e.g. 0xC0000005
    unsigned long long address = 0;   // where it faulted
    char module[64] = {};             // the module that address landed in
    unsigned long long offset = 0;    // ...and how far into it
};

// Runs fn(context) under a structured exception handler.
// Returns false and fills `out` (which may be null) if it faulted.
bool erraWtRunGuarded (void (*fn) (void*), void* context, ErraWtFault* out);
