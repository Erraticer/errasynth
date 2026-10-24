#define NOMINMAX
#define WIN32_LEAN_AND_MEAN

#include "WavetablePick.h"

#include <algorithm>
#include <cmath>

namespace ossm
{
namespace
{

constexpr int kSampleRate    = 16000;
constexpr int kPitchFrames   = 400;
constexpr int kSearchWin     = 1600;      // 2 periods at the 100 Hz grid
constexpr int kMidSize       = 512;       // upsample(preferred_size=512)
constexpr int kOutSize       = 2048;      // what a .vital wavetable holds

//  torch.nn.functional.interpolate(mode='linear', align_corners=False):
//      src = (dst + 0.5) * (in/out) - 0.5, clamped at both ends
std::vector<float> torchLinear (const std::vector<float>& in, int outSize)
{
    std::vector<float> out ((size_t) outSize, 0.0f);

    const int inSize = (int) in.size();
    if (inSize <= 0)
        return out;

    const double scale = (double) inSize / (double) outSize;

    for (int i = 0; i < outSize; ++i)
    {
        double src = ((double) i + 0.5) * scale - 0.5;
        src = std::max (0.0, src);

        const int i0 = (int) std::floor (src);
        const int i1 = std::min (i0 + 1, inSize - 1);
        const int a  = std::min (i0, inSize - 1);
        const double t = src - (double) i0;

        out[(size_t) i] = (float) ((1.0 - t) * (double) in[(size_t) a]
                                 + t * (double) in[(size_t) i1]);
    }

    return out;
}

//  np.interp(np.linspace(0,1,out,endpoint=False), np.linspace(0,1,in,endpoint=False), x)
//
//  Both axes are 0, 1/out, ... and 0, 1/in, ..., so the source position is
//  i * in / out - NOT i * (in-1) / out.  The (in-1) form belongs to
//  endpoint=True and tilts the table by up to one whole source sample at the far
//  end; on a 487-sample period that showed up as a max difference of 1.17.
std::vector<float> numpyInterp (const std::vector<float>& in, int outSize)
{
    std::vector<float> out ((size_t) outSize, 0.0f);

    const int inSize = (int) in.size();
    if (inSize <= 0)
        return out;

    for (int i = 0; i < outSize; ++i)
    {
        const double pos = (double) i * (double) inSize / (double) outSize;
        const int i0 = (int) std::floor (pos);
        const int i1 = std::min (i0 + 1, inSize - 1);
        const int a  = std::min (i0, inSize - 1);
        const double t = pos - (double) i0;

        out[(size_t) i] = (float) ((1.0 - t) * (double) in[(size_t) a]
                                 + t * (double) in[(size_t) i1]);
    }

    return out;
}

} // namespace

bool pickWavetable (const float* samples, int numSamples,
                    const std::vector<float>& pitch400,
                    bool absoluteCut,
                    WavetablePick& out, std::string& error)
{
    out = WavetablePick{};

    if (samples == nullptr || numSamples <= 0)
    {
        error = "no audio";
        return false;
    }

    if (pitch400.size() != (size_t) kPitchFrames)
    {
        error = "pitch curve is not 400 frames";
        return false;
    }

    // ---- the run test, exactly as upstream ---------------------------------
    constexpr int kContinuousThreshold = 10;

    double continuousPitch = -1.0;
    int    continuousIdx   = -1;
    double cur  = (double) pitch400[0];
    int    step = 0;

    for (int idx = 1; idx < kPitchFrames; ++idx)
    {
        if (std::abs ((double) pitch400[(size_t) idx] - cur) < 1e-2)
        {
            ++step;
            if (step > kContinuousThreshold)
            {
                continuousPitch = cur;
                continuousIdx   = idx - step;
                break;
            }
        }
        else
        {
            cur  = (double) pitch400[(size_t) idx];
            step = 0;
        }
    }

    if (continuousPitch == -1.0)
    {
        continuousPitch = (double) pitch400[0];
        continuousIdx   = 0;
    }
    else
    {
        out.stableRunFound = true;
    }

    // ---- P0: refuse a pitch that cannot give a period -----------------------
    //
    //  Upstream computes int(1 / 0 * 16000).  In numpy that is inf -> int() raises
    //  OverflowError; in C++ casting an out-of-range double is undefined and on
    //  MSVC yields INT_MIN, which then indexes the sample array.  A recording
    //  that is silent, or has more than 60 ms of leading silence, lands here.
    if (! (continuousPitch > 0.0) || ! std::isfinite (continuousPitch))
    {
        out.pitchHz = continuousPitch;
        error = "no pitch to cut a wavetable from (silent or unpitched recording)";
        return false;
    }

    const double periodF = 1.0 / continuousPitch * (double) kSampleRate;
    if (! std::isfinite (periodF) || periodF < 2.0 || periodF > (double) kSampleRate)
    {
        out.pitchHz = continuousPitch;
        error = "implausible pitch for a wavetable period";
        return false;
    }

    const int period = (int) periodF;
    int offset = continuousIdx * 160;

    if (offset < 0)
        offset = 0;

    //  Keep the search window inside the recording; upstream would slice past the
    //  end and silently shorten `cur`, which changes argmin's answer.
    if (offset + kSearchWin > numSamples)
        offset = std::max (0, numSamples - kSearchWin);

    if (offset + period > numSamples || period <= 1)
    {
        out.pitchHz = continuousPitch;
        out.periodSamples = period;
        error = "recording too short for the detected period";
        return false;
    }

    // ---- argmin over the window -------------------------------------------
    int   relMin = 0;
    float minVal = samples[offset];

    const int win = std::min (kSearchWin, numSamples - offset);
    for (int i = 1; i < win; ++i)
    {
        if (samples[offset + i] < minVal)
        {
            minVal = samples[offset + i];
            relMin = i;
        }
    }

    //  Upstream's cut point, bug included.
    //
    //  `relMin` indexes the *window* - `argmin(y[offset:offset+1600])` - and
    //  model.py:98 then uses it to index the whole recording, so the table comes
    //  from [relMin, relMin + period) near the top of the file rather than from
    //  where the minimum was found.  Adding `offset` back is the obvious fix and
    //  it was ours for a while; it does keep a table out of the leading silence,
    //  but it shifts every table by the window's own offset, and that is not
    //  what the model did.
    //
    //  Measured on the three reference materials against the native .vital:
    //  upstream's form gives max|d| 3e-8 (correlation 1.00000), the offset form
    //  gives 0.072.  Alignment is the requirement here, so the window index is
    //  used as it is.  See docs/PRESET_ALIGNMENT_PLAN.md W1; leading-silence
    //  handling belongs in front of the analysis, not inside the cut.
    //
    //  `absoluteCut` is the other answer, and it is the product's: once the
    //  lead-in has been trimmed the top of the window is silence, and upstream's
    //  form slices exactly that - measured, a 2.06 s pluck16 with 960 samples of
    //  lead-in produced a 72-sample period of digital silence and installed 2048
    //  zeros as a success.  Both forms are kept rather than one replacing the
    //  other because they answer different questions; see MatchOptions.
    int start = absoluteCut ? offset + relMin : relMin;

    //  The absolute form can reach past the end when the minimum sits in the last
    //  window of a short file.  Slide back rather than hand a truncated vector to
    //  the resampler, which would change the table's shape, not just its phase.
    if (start + period > numSamples)
        start = std::max (0, numSamples - period);

    if (start < 0)
        start = 0;

    std::vector<float> wavelet;
    wavelet.reserve ((size_t) period);
    for (int i = 0; i < period && start + i < numSamples; ++i)
        wavelet.push_back (samples[(size_t) (start + i)]);

    if (wavelet.size() < 2)
    {
        out.pitchHz = continuousPitch;
        out.periodSamples = period;
        out.startSample = start;
        error = "not enough samples for one period";
        return false;
    }

    out.pitchHz       = continuousPitch;
    out.periodSamples = period;
    out.startSample   = start;

    // ---- 512 -> min-max -> 2048 -------------------------------------------
    std::vector<float> up = torchLinear (wavelet, kMidSize);

    float lo = up[0], hi = up[0];
    for (float v : up)
    {
        lo = std::min (lo, v);
        hi = std::max (hi, v);
    }

    if (hi - lo >= 1e-4f)
    {
        for (float& v : up)
        {
            v = (v - lo) / (hi - lo);
            v = v * 2.0f - 1.0f;
        }
    }
    else
    {
        //  Upstream skips normalisation here.  A window with no dynamic range is
        //  silence; say so rather than shipping a flat table as if it were a
        //  result.
        out.silent = true;
    }

    out.table512 = up;
    out.table = numpyInterp (up, kOutSize);
    return true;
}

} // namespace ossm
