//  Where the MATCH engine's bits live on disk.
//
//  Three different layouts have to work without a build-time constant, because
//  the same object file is used by the standalone .exe and by the VST3/VST2
//  plug-ins, which sit at different depths:
//
//    standalone   <install>/ErraSynth.exe          + <install>/models/*
//    VST3         <install>/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3
//                 the models then live two levels up, in Contents/Resources/
//    dev tree     <repo>/build/.../ErraSynth.exe   + <repo>/resources/models/
//
//  Rather than guess, every candidate is tried in order.  ERRA_SYNTH_MATCH_DIR
//  overrides all of them so the probe binaries and the capture harness can point
//  at D:/synth-eval without an install step.
#pragma once

#include <string>

namespace ossm
{

/** Directory holding this module (.dll / .exe). Empty if it cannot be resolved. */
std::string moduleDirectory();

/** A directory that actually contains both model files, or empty. */
std::string modelsDirectory();

/** Absolute path to a bundled model, or empty when it is missing. */
std::string modelFile (const char* fileName);

} // namespace ossm
