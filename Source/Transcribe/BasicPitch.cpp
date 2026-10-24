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

int hopFrames() noexcept
{
    return BasicPitchFormat::framesPerWindow - BasicPitchFormat::overlapFrames;
}

} // namespace

int windowCountFor (size_t numSamples)
{
    const size_t win = (size_t) BasicPitchFormat::windowSamples;
    const size_t hop = (size_t) BasicPitchFormat::hopSamples();

    if (numSamples <= win)
        return 1;

    //  Starts at 0, hop apart, plus a final window flush with the end so the
    //  tail is never dropped.  Mirrors windows() in tools/probe/probe_notes.py.
    int count = (int) ((numSamples - win) / hop) + 1;

    if ((size_t) (count - 1) * hop + win < numSamples)
        ++count;

    return count;
}

int frameCountFor (size_t numSamples)
{
    const int windows = windowCountFor (numSamples);
    if (windows <= 1)
        return BasicPitchFormat::framesPerWindow;

    return (windows - 1) * hopFrames() + BasicPitchFormat::framesPerWindow;
}

bool runBasicPitch (const std::vector<float>& audio, Posteriorgram& out, std::string& error)
{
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

    const std::vector<float> padded = [&]
    {
        if (audio.size() >= winSamples)
            return audio;

        std::vector<float> p = audio;
        p.resize (winSamples, 0.0f);
        return p;
    }();

    const int windows = windowCountFor (padded.size());

    out.frames = frameCountFor (padded.size());
    out.note.assign ((size_t) out.frames * (size_t) bins, 0.0f);
    out.onset.assign ((size_t) out.frames * (size_t) bins, 0.0f);

    std::vector<std::vector<float>> outputs;
    std::vector<std::vector<int64_t>> shapes;

    const char* names[] = { kNoteOutput, kOnsetOutput, kContourOutput };

    for (int w = 0; w < windows; ++w)
    {
        size_t start = (size_t) w * hopSamples;

        if (start + winSamples > padded.size())
            start = padded.size() > winSamples ? padded.size() - winSamples : 0;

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

        //  Keep every frame of the last window, 172-30 of the others.
        const int keep = (w + 1 < windows) ? hopFrames() : frames;
        const int base = w * hopFrames();

        const int limit = std::min (keep, out.frames - base);
        if (limit <= 0)
            continue;

        const size_t bytes = (size_t) limit * (size_t) bins;

        std::copy_n (noteSrc->begin(), bytes, out.note.begin() + (size_t) base * bins);
        std::copy_n (onsetSrc->begin(), bytes, out.onset.begin() + (size_t) base * bins);
    }

    return true;
}

} // namespace ostr
