#pragma once
// Compatibility shim: lets Vital's sources compile inside ErraSynth's JUCE setup.
// Vital's code expects a Projucer-style JuceHeader.h with `using namespace juce;`.
//
// Module order mirrors what Projucer would emit - JUCE headers are order sensitive.

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <juce_data_structures/juce_data_structures.h>
#include <juce_graphics/juce_graphics.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_opengl/juce_opengl.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

// Vital's GUI reads its fonts/icons/skin/tunings straight out of BinaryData::*.
// A Projucer-generated JuceHeader.h pulls this in for you; ours has to be explicit.
// The generated header lives in the ErraSynthBinaryData target's JuceLibraryCode,
// which is on the include path (see juce_add_binary_data in CMakeLists.txt).
#include "BinaryData.h"

using namespace juce;

// Vital was written against JUCE 6/7, where the OpenGL entry points were global.
// JUCE 8 moved all of them (and the GL_* enum constants) into namespace juce::gl,
// loaded at runtime by juce::gl::loadFunctions(). Without this, every unqualified
// glEnable/glBlendFunc/GL_BLEND in the interface fails to compile.
using namespace juce::gl;

namespace ProjectInfo
{
    const char* const  projectName    = "ErraSynth";
    const char* const  companyName    = "Erraticer";
    // must be >= any preset's synth_version, or vital's loadFromFile rejects
    // them with "newer version" (official headless uses the same trick)
    const char* const  versionString  = "99999.9.9";
    const int          versionNumber  = 0x400;
}
