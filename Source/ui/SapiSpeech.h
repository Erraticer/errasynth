#pragma once
// PROBE. A plain-C++ seam over the system speech synthesiser, in its own
// translation unit on purpose - for exactly the reason WavetableFaultTrap.h is
// one: the implementation has to pull in <sapi.h> -> <windows.h>, and every
// Vital interface header in this tree does `using namespace juce` through the
// compat JuceHeader. In one translation unit windows.h's GDI `Rectangle` turns
// each `juce::Rectangle<int>` into a C2872 ambiguity, sixty-odd errors none of
// which are about the thing being compiled. Keeping the Win32 surface behind
// this header is what lets both exist. No JUCE on either side of it.

// Synthesise `utf8Text` with the machine's own speech engine and return the
// result as a 16-bit PCM RIFF/WAVE image.
//
//   true  -> *outData is a malloc'd block of *outSize bytes; free it with
//            erraSapiFree().
//   false -> *outData is null and *outSize is 0. Also false for empty text.
//
// Blocking: a short sentence takes on the order of a second. Call it from a
// background thread, never from the audio or the message thread.
bool erraSapiSynthesizeWav (const char* utf8Text,
                            unsigned char** outData, unsigned int* outSize);

void erraSapiFree (unsigned char* data);

// Why the last erraSapiSynthesizeWav() returned false, as a static string -
// "voice create (0x80040154)", "stream bind (0x80070057)", and so on. A
// diagnostic, not an error channel: last write wins, and it is only meaningful
// right after a failure. Empty when nothing has failed yet.
const char* erraSapiLastError();

// False on a build without SAPI, and false on a machine with no voice
// installed - so the UI can offer the field only where it can actually work
// instead of offering one that always fails.
bool erraSapiAvailable();
