//  Where the transcribe engine's model lives on disk.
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
//  at a directory outside an install.  (The variable keeps its old name on
//  purpose: it is set by harnesses and by the capture skill, and renaming it
//  would break them silently for the sake of tidiness.)
#pragma once

#include <string>

namespace ostr
{

/** The one model this build loads. 226 KB, Apache-2.0, see _notes/docs/TRANSCRIBE_PLAN.md. */
constexpr const char* kBasicPitchModel = "basic_pitch.onnx";

/** Directory holding this module (.dll / .exe). Empty if it cannot be resolved. */
std::string moduleDirectory();

/** A directory that actually contains the model file, or empty. */
std::string modelsDirectory();

/** Absolute path to a bundled model, or empty when it is missing. */
std::string modelFile (const char* fileName);

} // namespace ostr
