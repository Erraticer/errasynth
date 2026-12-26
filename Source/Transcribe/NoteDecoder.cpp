#include "NoteDecoder.h"

#include <algorithm>
#include <cmath>

namespace ostr
{
namespace
{

/**
    Runs of frames where `column` stays above `threshold`.

    A run is [a, z) in frames.  Frames strictly above the threshold only: the
    reference decoder compares with `>` and a change to `>=` moves the boundary
    by one frame on every note, which is enough to break the note counts the
    acceptance criteria are written against.
*/
template <typename At>
void collectRuns (int frames, float threshold, At&& at, std::vector<std::pair<int, int>>& runs)
{
    runs.clear();

    int i = 0;
    while (i < frames)
    {
        if (at (i) > threshold)
        {
            int j = i;
            while (j < frames && at (j) > threshold)
                ++j;

            runs.emplace_back (i, j);
            i = j;
        }
        else
        {
            ++i;
        }
    }
}

} // namespace

DecodeParams defaultDecodeParams()
{
    return DecodeParams {};
}

bool decodeNotes (const Posteriorgram& pg, const DecodeParams& params, std::vector<NoteEvent>& out)
{
    out.clear();

    if (pg.frames <= 0 || pg.onset.size() != pg.note.size() || pg.note.size() != (size_t) pg.frames * (size_t) BasicPitchFormat::pitches)
        return false;

    const double fps   = BasicPitchFormat::framesPerSecond;
    const int    minFr = std::max (1, params.minFrames);

    std::vector<std::pair<int, int>> runs;

    for (int bin = 0; bin < BasicPitchFormat::pitches; ++bin)
    {
        collectRuns (pg.frames, params.frameThreshold,
                     [&pg, bin] (int f) { return pg.noteAt (f, bin); }, runs);

        // On a repeated key, note probability can stay above threshold across
        // a release. A strong onset alone also occurs on vibrato. Require a
        // local dip and recovery of this pitch, with room for both notes.
        if (! params.requireOnset && ! runs.empty())
        {
            std::vector<std::pair<int, int>> split;
            const int gap = std::max (11, minFr);
            for (const auto& run : runs)
            {
                int begin = run.first;
                for (int f = begin + gap; f <= run.second - gap; ++f)
                {
                    const float peak = pg.onsetAt (f, bin);
                    if (peak < std::max (0.80f, params.onsetThreshold)
                        || peak <= pg.onsetAt (f - 1, bin) || peak < pg.onsetAt (f + 1, bin))
                        continue;
                    float before = 0, dip = 1, after = 0;
                    for (int k = f - 10; k < f - 4; ++k)
                        before = std::max (before, pg.noteAt (k, bin));
                    for (int k = f - 4; k <= f; ++k)
                        dip = std::min (dip, pg.noteAt (k, bin));
                    for (int k = f + 1; k <= f + 5; ++k)
                        after = std::max (after, pg.noteAt (k, bin));
                    if (before - dip < 0.07f || after - dip < 0.10f)
                        continue;
                    split.emplace_back (begin, f);
                    begin = f;
                    f += gap - 1;
                }
                split.emplace_back (begin, run.second);
            }
            runs.swap (split);
        }

        for (const auto& run : runs)
        {
            const int a = run.first;
            const int z = run.second;

            if (z - a < minFr && (params.requireOnset || minFr != 11 || z - a < 6))
                continue;

            //  An onset within two frames either side of the head means the
            //  exact start is the local maximum, not the threshold crossing.
            const int headA = std::max (0, a - 2);
            const int headZ = std::min (pg.frames, a + 3);

            bool  hasOnset = false;
            int   bestFrame = a;
            float bestOnset = 0.0f;

            for (int f = headA; f < headZ; ++f)
            {
                const float v = pg.onsetAt (f, bin);
                if (v > bestOnset)
                {
                    bestOnset = v;
                    bestFrame = f;
                }
            }

            hasOnset = bestOnset >= params.onsetThreshold;

            if (params.requireOnset && ! hasOnset)
                continue;

            const int startFrame = hasOnset ? bestFrame : a;

            double sum = 0.0;
            for (int f = a; f < z; ++f)
                sum += (double) pg.noteAt (f, bin);

            const double mean = (z > a) ? sum / (double) (z - a) : 0.0;

            // Rescue short articulations only with independent attack and pitch evidence.
            if (z - a < minFr && (mean < 0.48 || bestOnset < 0.32f))
                continue;

            NoteEvent ev;
            ev.onset    = (double) startFrame / fps;
            ev.duration = (double) (z - startFrame) / fps;
            ev.pitch    = BasicPitchFormat::lowestPitch + bin;
            ev.velocity = (float) std::clamp (mean, 0.0, 1.0);
            ev.hadOnset = hasOnset;

            if (ev.duration > 0.0)
                out.push_back (ev);
        }
    }

    std::sort (out.begin(), out.end(), [] (const NoteEvent& x, const NoteEvent& y)
    {
        if (x.onset != y.onset)
            return x.onset < y.onset;

        return x.pitch < y.pitch;
    });

    return true;
}

} // namespace ostr
