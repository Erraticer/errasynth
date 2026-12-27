#include "BasicPitch.h"
#include "OrtSession.h"

#include <algorithm>
#include <cmath>

namespace ostr
{
namespace
{

//  Output tensor names.  Do NOT pick by the ":" suffix or by the order Run
//  returns them: both have been observed to disagree with the semantic.  The
//  handoff doc records this being got wrong twice (§3.2).
constexpr const char* kNoteOutput    = "StatefulPartitionedCall:1";
constexpr const char* kOnsetOutput   = "StatefulPartitionedCall:2";
constexpr const char* kContourOutput = "StatefulPartitionedCall:0";

//  The input is named ":2" while the note output is ":1" — read them from the
//  graph, never guess, and never fall back to positional order.
constexpr const char* kInputName = "serving_default_input_2:0";

} // namespace

int windowCountFor (size_t numSamples)
{
    const size_t win = (size_t) BasicPitchFormat::windowSamples;
    const size_t hop = (size_t) BasicPitchFormat::hopSamples();

    if (numSamples <= win)
        return 1;

    // Keep every window on the same time grid, padding only the tail.
    int count = (int) ((numSamples - win) / hop) + 1;

    if ((size_t) (count - 1) * hop + win < numSamples)
        ++count;

    return count;
}

int frameCountFor (size_t numSamples)
{
    return (int) ((numSamples + BasicPitchFormat::frameSamples - 1)
                  / BasicPitchFormat::frameSamples);
}

bool runBasicPitch (const std::vector<float>& audio, Posteriorgram& out, std::string& error)
{
#if defined(ERRA_NO_BASIC_PITCH)
    (void) audio;
    out = {};
    error = "Audio-to-MIDI transcription is unavailable. This macOS build does not include the ONNX runtime or Basic Pitch model.";
    return false;
#else
    OrtSession& session = basicPitchSession();

    if (! session.isOpen())
    {
        error = session.error().empty() ? std::string ("Basic Pitch session unavailable")
                                        : session.error();
        return false;
    }

    const size_t winSamples = (size_t) BasicPitchFormat::windowSamples;
    const size_t hopSamples = (size_t) BasicPitchFormat::hopSamples();
    const int    frames     = BasicPitchFormat::framesPerWindow;
    const int    bins       = BasicPitchFormat::pitches;

    const int windows = windowCountFor (audio.size());
    std::vector<float> padded (audio);
    padded.resize ((size_t) (windows - 1) * hopSamples + winSamples, 0.0f);
    out.frames = frameCountFor (audio.size());
    out.note.assign ((size_t) out.frames * (size_t) bins, 0.0f);
    out.onset.assign ((size_t) out.frames * (size_t) bins, 0.0f);

    std::vector<std::vector<float>> outputs;
    std::vector<std::vector<int64_t>> shapes;

    const char* names[] = { kNoteOutput, kOnsetOutput, kContourOutput };

    for (int w = 0; w < windows; ++w)
    {
        const size_t start = (size_t) w * hopSamples;
        const std::vector<int64_t> shape { 1, (int64_t) winSamples, 1 };

        if (! session.run1N (kInputName, padded.data() + start, shape, names, 3, outputs, &shapes))
        {
            error = session.error().empty() ? std::string ("Basic Pitch Run failed") : session.error();
            return false;
        }

        //  Identify the two 88-wide outputs by name, then double-check that the
        //  declaration matched the tensor: a silent name/shape disagreement
        //  would swap note and onset, which decodes to "0 notes" rather than to
        //  an obviously wrong answer.
        const std::vector<float>* noteSrc  = nullptr;
        const std::vector<float>* onsetSrc = nullptr;

        for (size_t k = 0; k < outputs.size() && k < 3; ++k)
        {
            const bool is88 = outputs[k].size() == (size_t) frames * (size_t) bins;

            if (! is88)
                continue;

            const std::string n = names[k];

            if (n == kNoteOutput)
                noteSrc = &outputs[k];
            else if (n == kOnsetOutput)
                onsetSrc = &outputs[k];
        }

        if (noteSrc == nullptr || onsetSrc == nullptr)
        {
            error = "Basic Pitch output shape/name mismatch";
            return false;
        }

        // Split the overlap at its midpoint. Round absolute sample positions
        // once per seam: the model hop is not an integer number of frames.
        constexpr int step = BasicPitchFormat::frameSamples;
        const auto grid = [step] (size_t sample) { return (int) ((sample + step / 2) / step); };
        const int base = grid (start);
        const int skip = w == 0 ? 0 : BasicPitchFormat::overlapFrames / 2;
        const int keep = w + 1 == windows ? frames
                       : grid (start + hopSamples) - base + BasicPitchFormat::overlapFrames / 2;
        const int limit = std::min (keep, out.frames - base);
        if (limit <= skip)
            continue;

        const size_t bytes = (size_t) (limit - skip) * (size_t) bins;

        std::copy_n (noteSrc->begin() + skip * bins, bytes, out.note.begin() + (size_t) (base + skip) * bins);
        std::copy_n (onsetSrc->begin() + skip * bins, bytes, out.onset.begin() + (size_t) (base + skip) * bins);
    }

    return true;
#endif
}

} // namespace ostr
