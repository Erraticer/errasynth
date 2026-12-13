//  Basic Pitch, wrapped: raw 22050 Hz mono audio in, note/onset posterior in.
//
//  The network is small (230 KB) but it is not a pitched-instrument model as
//  much as a pitch-tracker: its input is the waveform itself, and the harmonic
//  CQT front end lives inside the ONNX graph.  So there is no feature code in
//  here — just the windowing, one Run per window, and the stitch.
//
//  Windowing numbers are not free choices, they are the reference
//  implementation's (see _notes/docs/HANDOFF_TRANSCRIBE.md §3.1 and tools/probe):
//
//      window      43844 samples   2 s at 22050 minus one 256-sample frame
//      overlap      7680 samples   30 frames, i.e. 348 ms
//      hop         36164 samples
//      frames        172 per window, 86.1328 per second (22050 / 256)
//
//  Stitching, and why it is 142: consecutive windows disagree across their
//  overlap, and the first 30 frames of window N+1 describe audio window N
//  already covered.  Keeping 172-30 frames of every window but the last (which
//  has no successor) is the rule the probes count notes with, and the note
//  count is the acceptance criterion — so this is the one place a "better"
//  crossfade would invalidate every reference number we have.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ostr
{

/** Model contract constants. Public because the decoder needs the frame rate. */
struct BasicPitchFormat
{
    static constexpr int   sampleRate   = 22050;
    static constexpr int   windowSamples = 43844;
    static constexpr int   overlapFrames = 30;
    static constexpr int   frameSamples  = 256;
    static constexpr int   framesPerWindow = 172;
    static constexpr int   pitches      = 88;
    static constexpr int   lowestPitch  = 21;   // A0
    static constexpr double framesPerSecond = (double) sampleRate / (double) frameSamples;

    static constexpr int overlapSamples() noexcept { return overlapFrames * frameSamples; }
    static constexpr int hopSamples()     noexcept { return windowSamples - overlapSamples(); }
};

/**
    Note and onset posteriors, stitched across windows.

    Both arrays are `frames * 88`, frame-major: frame f, pitch bin b is at
    `f * 88 + b`, and pitch bin b is MIDI note `lowestPitch + b`.
*/
struct Posteriorgram
{
    int frames = 0;
    std::vector<float> note;
    std::vector<float> onset;

    float noteAt  (int frame, int bin) const noexcept { return note[(size_t) frame * 88 + (size_t) bin]; }
    float onsetAt (int frame, int bin) const noexcept { return onset[(size_t) frame * 88 + (size_t) bin]; }
};

/** Window count and stitched frame count for a given input length. */
int windowCountFor (size_t numSamples);
int frameCountFor  (size_t numSamples);

/**
    Runs the graph over the whole signal.

    `audio` must be 22050 Hz mono.  Returns false and fills `error` when the
    session is unavailable (no onnxruntime.dll, no model file) or a Run fails.
*/
bool runBasicPitch (const std::vector<float>& audio, Posteriorgram& out, std::string& error);

} // namespace ostr
