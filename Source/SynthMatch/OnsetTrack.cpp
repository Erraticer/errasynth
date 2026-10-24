#define NOMINMAX
#define WIN32_LEAN_AND_MEAN

#include "OnsetTrack.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace ossm
{
namespace
{

constexpr int    kSampleRate  = 16000;
constexpr int    kNfft        = 2048;
constexpr int    kHop         = 512;
constexpr int    kNMels       = 128;
constexpr int    kNbins       = kNfft / 2 + 1;
constexpr int    kPitchFrames = 400;        // 4 s at 100 frames/s
constexpr double kAmin        = 1e-10;
constexpr double kTopDb       = 80.0;
constexpr double kPi          = 3.14159265358979323846;

// ---- FFT -------------------------------------------------------------------
//  Iterative radix-2, in place. 2048 is the only size this needs.

void fft (std::vector<double>& re, std::vector<double>& im)
{
    const int n = (int) re.size();

    for (int i = 1, j = 0; i < n; ++i)
    {
        int bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1)
            j ^= bit;
        j ^= bit;

        if (i < j)
        {
            std::swap (re[(size_t) i], re[(size_t) j]);
            std::swap (im[(size_t) i], im[(size_t) j]);
        }
    }

    for (int len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * kPi / (double) len;
        const double wr  = std::cos (ang), wi = std::sin (ang);

        for (int i = 0; i < n; i += len)
        {
            double cr = 1.0, ci = 0.0;

            for (int k = 0; k < len / 2; ++k)
            {
                const int a = i + k;
                const int b = i + k + len / 2;

                const double ur = re[(size_t) a];
                const double ui = im[(size_t) a];
                const double vr = re[(size_t) b] * cr - im[(size_t) b] * ci;
                const double vi = re[(size_t) b] * ci + im[(size_t) b] * cr;

                re[(size_t) a] = ur + vr;
                im[(size_t) a] = ui + vi;
                re[(size_t) b] = ur - vr;
                im[(size_t) b] = ui - vi;

                const double ncr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = ncr;
            }
        }
    }
}

// ---- mel scale (Slaney, htk=False) -----------------------------------------

double hzToMel (double f)
{
    const double fSp       = 200.0 / 3.0;
    const double minLogHz  = 1000.0;
    const double minLogMel = minLogHz / fSp;
    const double logStep   = std::log (6.4) / 27.0;

    return f < minLogHz ? f / fSp
                        : minLogMel + std::log (f / minLogHz) / logStep;
}

double melToHz (double m)
{
    const double fSp       = 200.0 / 3.0;
    const double minLogHz  = 1000.0;
    const double minLogMel = minLogHz / fSp;
    const double logStep   = std::log (6.4) / 27.0;

    return m < minLogMel ? fSp * m
                         : minLogHz * std::exp (logStep * (m - minLogMel));
}

//  librosa.filters.mel(norm='slaney').  Built once: it is 128x1025 doubles and
//  does not depend on the input.
const std::vector<std::vector<double>>& melFilterbank()
{
    static const std::vector<std::vector<double>> bank = []() {
        std::vector<std::vector<double>> w ((size_t) kNMels,
                                            std::vector<double> ((size_t) kNbins, 0.0));

        const double fMin = 0.0, fMax = 0.5 * kSampleRate;
        const double melMin = hzToMel (fMin), melMax = hzToMel (fMax);

        std::vector<double> melF ((size_t) (kNMels + 2));
        for (int i = 0; i < kNMels + 2; ++i)
            melF[(size_t) i] = melToHz (melMin + (melMax - melMin)
                                                  * (double) i / (double) (kNMels + 1));

        std::vector<double> fdiff ((size_t) (kNMels + 1));
        for (int i = 0; i < kNMels + 1; ++i)
            fdiff[(size_t) i] = melF[(size_t) (i + 1)] - melF[(size_t) i];

        for (int i = 0; i < kNMels; ++i)
        {
            for (int k = 0; k < kNbins; ++k)
            {
                const double freq  = (double) k * (double) kSampleRate / (double) kNfft;
                const double lower = -(melF[(size_t) i] - freq) / fdiff[(size_t) i];
                const double upper =  (melF[(size_t) (i + 2)] - freq) / fdiff[(size_t) (i + 1)];
                w[(size_t) i][(size_t) k] = std::max (0.0, std::min (lower, upper));
            }
        }

        //  Slaney area normalisation.
        for (int i = 0; i < kNMels; ++i)
        {
            const double enorm = 2.0 / (melF[(size_t) (i + 2)] - melF[(size_t) i]);
            for (int k = 0; k < kNbins; ++k)
                w[(size_t) i][(size_t) k] *= enorm;
        }

        return w;
    }();

    return bank;
}

//  melspectrogram(power=2) -> power_to_db.  Ref is 1.0, so only the amin floor
//  and the global top_db clamp matter.
std::vector<std::vector<float>> melPowerDb (const float* y, int numSamples)
{
    const int cols = 1 + numSamples / kHop;

    //  centre-pad by n_fft/2 with zeros
    std::vector<double> padded ((size_t) (numSamples + kNfft), 0.0);
    for (int i = 0; i < numSamples; ++i)
        padded[(size_t) i + kNfft / 2] = (double) y[i];

    std::vector<double> win ((size_t) kNfft);
    for (int i = 0; i < kNfft; ++i)
        win[(size_t) i] = 0.5 - 0.5 * std::cos (2.0 * kPi * (double) i / (double) kNfft);

    const auto& bank = melFilterbank();

    std::vector<std::vector<float>> S ((size_t) kNMels,
                                       std::vector<float> ((size_t) cols, 0.0f));

    std::vector<double> re ((size_t) kNfft), im ((size_t) kNfft);

    for (int t = 0; t < cols; ++t)
    {
        const size_t off = (size_t) t * (size_t) kHop;

        for (int i = 0; i < kNfft; ++i)
        {
            re[(size_t) i] = padded[off + (size_t) i] * win[(size_t) i];
            im[(size_t) i] = 0.0;
        }

        fft (re, im);

        std::vector<double> pw ((size_t) kNbins);
        for (int k = 0; k < kNbins; ++k)
            pw[(size_t) k] = re[(size_t) k] * re[(size_t) k]
                           + im[(size_t) k] * im[(size_t) k];

        for (int m = 0; m < kNMels; ++m)
        {
            double acc = 0.0;
            const auto& row = bank[(size_t) m];
            for (int k = 0; k < kNbins; ++k)
                acc += row[(size_t) k] * pw[(size_t) k];

            S[(size_t) m][(size_t) t] = (float) acc;
        }
    }

    double globalMax = -1e300;

    for (int m = 0; m < kNMels; ++m)
    {
        for (int t = 0; t < cols; ++t)
        {
            const double db = 10.0 * std::log10 (std::max (kAmin,
                                                          (double) S[(size_t) m][(size_t) t]));
            S[(size_t) m][(size_t) t] = (float) db;
            globalMax = std::max (globalMax, db);
        }
    }

    const double floorDb = globalMax - kTopDb;

    for (int m = 0; m < kNMels; ++m)
        for (int t = 0; t < cols; ++t)
            S[(size_t) m][(size_t) t] = (float) std::max ((double) S[(size_t) m][(size_t) t],
                                                          floorDb);

    return S;
}

//  Positive spectral flux, averaged over the mel axis (librosa's default).
std::vector<float> onsetEnvelope (const std::vector<std::vector<float>>& S, int cols)
{
    const int span = cols - 1;                                  // lag = 1

    std::vector<float> env ((size_t) span, 0.0f);

    for (int t = 0; t < span; ++t)
    {
        double sum = 0.0;
        for (int m = 0; m < kNMels; ++m)
            sum += (double) std::max (0.0f, S[(size_t) m][(size_t) (t + 1)]
                                           - S[(size_t) m][(size_t) t]);

        env[(size_t) t] = (float) (sum / (double) kNMels);
    }

    //  pad_width = lag + n_fft // (2*hop) = 1 + 2 = 3 zeros at the front
    std::vector<float> padded ((size_t) (span + 3), 0.0f);
    for (int i = 0; i < span; ++i)
        padded[(size_t) (i + 3)] = env[(size_t) i];

    //  trim/extend to S's column count
    padded.resize ((size_t) cols, 0.0f);
    return padded;
}

//  onset_detect at sr=16000, hop=512 -> pre_max=0, post_max=1, pre_avg=3,
//  post_avg=4, delta=0.07, wait=0.  Conditions 1 and 3 of peak_pick become
//  unconditional at these window sizes, which is why this is short.
std::vector<int> peakPick (std::vector<float> env)
{
    float lo = env[0], hi = env[0];
    for (float v : env)
    {
        lo = std::min (lo, v);
        hi = std::max (hi, v);
    }

    //  librosa subtracts the min first and *then* divides by the span of the
    //  result.  Dividing by the original max leaves the envelope at
    //  (v-lo)/hi, which only equals the intended (v-lo)/(hi-lo) when lo is 0.
    const float denom = (hi - lo) + 1.17549435e-38f;     // np.finfo(float32).tiny
    for (float& v : env)
        v = (v - lo) / denom;

    const int n = (int) env.size();
    std::vector<int> out;
    int prev = -1000000;

    for (int i = 0; i < n; ++i)
    {
        const int a = std::max (0, i - 3);          // pre_avg
        const int b = std::min (n, i + 4);          // post_avg

        double sum = 0.0;
        for (int k = a; k < b; ++k)
            sum += (double) env[(size_t) k];

        const double mean = sum / (double) (b - a);

        if ((double) env[(size_t) i] >= mean + 0.07 && i - prev > 0)
        {
            out.push_back (i);
            prev = i;
        }
    }

    return out;
}

//  sanitize_onsets + the unconditional leading zero preprocess() prepends.
std::vector<int> sanitizeOnsets (const std::vector<int>& raw)
{
    std::vector<int> keep;

    if (! raw.empty())
    {
        int cur = raw[0];
        keep.push_back (cur);

        //  BUG-COMPATIBLE: `cur` advances on every raw onset, kept or not, so
        //  the 0.05 s test measures against the previous candidate rather than
        //  the previous survivor.  Upstream does exactly this.
        for (size_t i = 1; i < raw.size(); ++i)
        {
            const double d = (double) (raw[i] - cur) * (double) kHop / (double) kSampleRate;
            if (d > 0.05)
                keep.push_back (raw[i]);
            cur = raw[i];
        }
    }

    std::vector<int> withZero;
    withZero.reserve (keep.size() + 1);
    withZero.push_back (0);
    for (int v : keep)
        withZero.push_back (v);

    return withZero;
}

//  monotonize_pitch: one value per inter-onset run, taken from the first entry
//  of the most-populated 10 Hz bucket.  Ties go to the smallest bucket because
//  the buckets are walked in sorted order and only a strict `>` wins.
std::vector<float> monotonize (const std::vector<int>& onsets,
                               const std::vector<float>& pitch)
{
    std::vector<float> res ((size_t) kPitchFrames, 0.0f);

    if (onsets.empty())
        return res;

    auto frameOf = [] (double seconds) { return (int) (seconds * 100.0); };

    struct Segment { int at; float value; };
    std::vector<Segment> map;

    auto aggregate = [] (const std::vector<float>& vals) -> float {
        std::vector<std::pair<double, std::vector<float>>> bins;

        for (float v : vals)
        {
            const double key = std::floor ((double) v / 10.0);
            bool found = false;

            for (auto& b : bins)
                if (b.first == key)
                {
                    b.second.push_back (v);
                    found = true;
                    break;
                }

            if (! found)
                bins.push_back ({ key, { v } });
        }

        if (bins.empty())
            return 0.0f;

        std::sort (bins.begin(), bins.end(),
                   [] (const auto& a, const auto& b) { return a.first < b.first; });

        size_t best = 0;
        for (size_t i = 0; i < bins.size(); ++i)
            if (bins[i].second.size() > bins[best].second.size())
                best = i;

        return bins[best].second.front();
    };

    auto sliceFrom = [&] (int a, int b) {
        std::vector<float> vals;
        const int end = std::min (b, kPitchFrames);
        for (int i = a; i < end; ++i)
            vals.push_back (pitch[(size_t) i]);
        return vals;
    };

    double prevTs = (double) onsets[0] * (double) kHop / (double) kSampleRate;

    for (size_t idx = 1; idx < onsets.size(); ++idx)
    {
        const double ts = (double) onsets[idx] * (double) kHop / (double) kSampleRate;
        const int a = frameOf (prevTs), b = frameOf (ts);

        if (b > a && a >= 0 && a < kPitchFrames)
        {
            const std::vector<float> vals = sliceFrom (a, b);
            if (! vals.empty())
            {
                map.push_back ({ a, aggregate (vals) });
                prevTs = ts;
            }
        }
    }

    //  final segment: from the last onset to times[-1]
    {
        const double ts = (double) (kPitchFrames - 1) / 100.0;
        const int a = frameOf (prevTs), b = frameOf (ts);

        if (b > a && a >= 0 && a < kPitchFrames)
        {
            const std::vector<float> vals = sliceFrom (a, b);
            if (! vals.empty())
                map.push_back ({ a, aggregate (vals) });
        }
    }

    if (map.empty())
        return res;

    float cur = 0.0f;
    size_t ci = 0;

    if (map[0].at == 0)
    {
        res[0] = map[0].value;
        cur = map[0].value;
        ci = 1;
    }

    for (int i = 1; i < kPitchFrames; ++i)
    {
        if (ci < map.size() && i == map[ci].at)
        {
            cur = map[ci].value;
            res[(size_t) i] = cur;
            if (ci < map.size() - 1)
                ++ci;
        }
        else
        {
            res[(size_t) i] = cur;
        }
    }

    return res;
}

} // namespace

bool computeOnsetTrack (const float* samples, int numSamples,
                        const std::vector<float>& pitch400,
                        OnsetTrack& out, std::string& error)
{
    out = OnsetTrack{};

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

    const std::vector<std::vector<float>> mel = melPowerDb (samples, numSamples);
    if (mel.empty() || mel[0].size() < 2)
    {
        error = "recording too short for onset detection";
        return false;
    }

    const int cols = (int) mel[0].size();

    out.envelope = onsetEnvelope (mel, cols);
    out.onsets   = sanitizeOnsets (peakPick (out.envelope));
    out.monotonized = monotonize (out.onsets, pitch400);

    return true;
}

} // namespace ossm
