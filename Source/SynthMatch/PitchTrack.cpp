#define NOMINMAX
#define WIN32_LEAN_AND_MEAN

#include "PitchTrack.h"
#include "OrtSession.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ossm
{
namespace
{

constexpr int   kSampleRate  = 16000;
constexpr int   kHop         = 160;
constexpr int   kFrameLen    = 1024;
constexpr int   kPad         = 512;
constexpr int   kNbins       = 360;
constexpr int   kOutFrames   = 400;
constexpr int   kContWin     = 12;          // CREPE's transition half-width, in bins
constexpr float kSelfEmission = 0.1f;
constexpr double kCentsOrigin = 1997.3794084376191;

//  Pad, slice into frames, normalise each one.  Mirrors crepe/core.py's
//  `preprocess` plus `torchcrepe.predict`'s batched normalisation.
std::vector<float> makeFrames (const float* x, int n, int& numFrames)
{
    const int padded = n + 2 * kPad;
    numFrames = (padded >= kFrameLen) ? 1 + (padded - kFrameLen) / kHop : 0;

    if (numFrames <= 0)
        return {};

    std::vector<float> frames ((size_t) numFrames * kFrameLen);

    for (int t = 0; t < numFrames; ++t)
    {
        const int base = t * kHop - kPad;
        float* dst = frames.data() + (size_t) t * kFrameLen;

        double sum = 0.0;
        for (int i = 0; i < kFrameLen; ++i)
        {
            const int src = base + i;
            const float s = (src >= 0 && src < n) ? x[(size_t) src] : 0.0f;
            dst[i] = s;
            sum += s;
        }

        const double mean = sum / kFrameLen;

        double var = 0.0;
        for (int i = 0; i < kFrameLen; ++i)
        {
            const double d = dst[i] - mean;
            var += d * d;
        }

        //  Population std (numpy's ddof=0), then 1/std - and 1/0 is +inf, not 0.
        //  Writing 0 here instead makes every silent frame read the same constant
        //  pitch, which let the run test fire inside the silence and pulled the
        //  wavetable to frame 204 instead of frame 9.
        const double sd  = std::sqrt (var / kFrameLen);
        const double inv = sd > 0.0 ? 1.0 / sd : std::numeric_limits<double>::infinity();

        for (int i = 0; i < kFrameLen; ++i)
            dst[i] = (float) ((dst[i] - mean) * inv);
    }

    return frames;
}

//  hmmlearn works in log space on argmax(salience); -1e30 stands in for log(0).
std::vector<int> viterbiPath (const std::vector<float>& salience, int numFrames)
{
    const double logStart = std::log (1.0 / kNbins);
    const double logSelf  = std::log (kSelfEmission + (1.0 - kSelfEmission) / kNbins);
    const double logOther = std::log ((1.0 - kSelfEmission) / kNbins);

    //  The transition is row-normalised, and the row sum depends on how many
    //  bins sit within kContWin of i - so it has to be computed per row.
    std::vector<double> logTrans ((size_t) kNbins * kNbins);
    for (int i = 0; i < kNbins; ++i)
    {
        double rowSum = 0.0;
        for (int j = 0; j < kNbins; ++j)
            rowSum += std::max (kContWin - std::abs (i - j), 0);

        for (int j = 0; j < kNbins; ++j)
        {
            const double w = std::max (kContWin - std::abs (i - j), 0);
            logTrans[(size_t) i * kNbins + j] = w > 0.0 ? std::log (w / rowSum) : -1e30;
        }
    }

    std::vector<int> obs ((size_t) numFrames);
    for (int t = 0; t < numFrames; ++t)
    {
        const float* s = salience.data() + (size_t) t * kNbins;
        int best = 0;
        for (int b = 1; b < kNbins; ++b)
            if (s[b] > s[best])
                best = b;
        obs[(size_t) t] = best;
    }

    auto emissionLog = [&] (int state, int observation) {
        return (state == observation) ? logSelf : logOther;
    };

    std::vector<double> prev ((size_t) kNbins), cur ((size_t) kNbins);
    std::vector<int> back ((size_t) numFrames * kNbins, 0);

    for (int j = 0; j < kNbins; ++j)
        prev[(size_t) j] = logStart + emissionLog (j, obs[0]);

    for (int t = 1; t < numFrames; ++t)
    {
        for (int j = 0; j < kNbins; ++j)
        {
            double best = -1e300;
            int arg = 0;

            for (int i = 0; i < kNbins; ++i)
            {
                const double v = prev[(size_t) i] + logTrans[(size_t) i * kNbins + j];
                if (v > best)
                {
                    best = v;
                    arg = i;
                }
            }

            cur[(size_t) j] = best + emissionLog (j, obs[(size_t) t]);
            back[(size_t) t * kNbins + j] = arg;
        }

        prev.swap (cur);
    }

    int last = 0;
    for (int j = 1; j < kNbins; ++j)
        if (prev[(size_t) j] > prev[(size_t) last])
            last = j;

    std::vector<int> path ((size_t) numFrames);
    path[(size_t) (numFrames - 1)] = last;
    for (int t = numFrames - 1; t > 0; --t)
        path[(size_t) (t - 1)] = back[(size_t) t * kNbins + path[(size_t) t]];

    return path;
}

double localAverageCents (const float* salience, int center)
{
    const int start = std::max (0, center - 4);
    const int end   = std::min (kNbins, center + 5);

    double productSum = 0.0, weightSum = 0.0;
    for (int b = start; b < end; ++b)
    {
        const double cents = (double) b * 7180.0 / (kNbins - 1) + kCentsOrigin;
        productSum += (double) salience[b] * cents;
        weightSum  += (double) salience[b];
    }

    return weightSum > 0.0 ? productSum / weightSum : std::nan ("");
}

//  np.interp over linspace(0,1,N,endpoint=False) on both axes: the source
//  position is k * n / 400, NOT k * (n-1) / 399.
std::vector<float> toOutFrames (const std::vector<double>& f0in)
{
    std::vector<float> out ((size_t) kOutFrames, 0.0f);

    const size_t n = f0in.size();
    if (n == 0)
        return out;

    for (int k = 0; k < kOutFrames; ++k)
    {
        const double u = (double) k / kOutFrames * (double) n;
        const size_t i0 = (size_t) std::min ((double) n - 1.0, std::floor (u));
        const size_t i1 = std::min (n - 1, i0 + 1);
        const double frac = u - (double) i0;

        out[(size_t) k] = (float) (f0in[i0] + (f0in[i1] - f0in[i0]) * frac);
    }

    return out;
}

} // namespace

bool computePitchTrack (const float* samples, int numSamples,
                        PitchTrack& out, std::string& error)
{
    out = PitchTrack{};
    out.sampleCount = numSamples;

    if (samples == nullptr || numSamples <= 0)
    {
        error = "no audio";
        return false;
    }

    OrtSession& session = crepeSession();
    if (! session.isOpen())
    {
        error = session.error().empty() ? "CREPE model unavailable" : session.error();
        return false;
    }

    int numFrames = 0;
    const std::vector<float> frames = makeFrames (samples, numSamples, numFrames);

    if (numFrames <= 0)
    {
        error = "recording too short for the pitch model";
        return false;
    }

    std::vector<float> salience;
    const std::vector<int64_t> shape { numFrames, kFrameLen };

    if (! session.run1 ("input", frames.data(), shape, "output", salience))
    {
        error = session.error().empty() ? "CREPE inference failed" : session.error();
        return false;
    }

    if (salience.size() < (size_t) numFrames * kNbins)
    {
        error = "CREPE returned fewer frames than requested";
        return false;
    }

    const std::vector<int> path = viterbiPath (salience, numFrames);

    std::vector<double> f0 ((size_t) numFrames, 0.0);
    out.f0.resize ((size_t) numFrames, 0.0f);

    for (int t = 0; t < numFrames; ++t)
    {
        const float* row = salience.data() + (size_t) t * kNbins;
        const double cents = localAverageCents (row, path[(size_t) t]);

        //  A fully silent window has zero weights, so `cents` is nan and the
        //  reference curve stores 0.0 - the spelling of "no pitch here".
        f0[(size_t) t] = std::isnan (cents) ? 0.0 : 10.0 * std::pow (2.0, cents / 1200.0);
        out.f0[(size_t) t] = (float) f0[(size_t) t];
    }

    out.pitch400 = toOutFrames (f0);
    return true;
}

} // namespace ossm
