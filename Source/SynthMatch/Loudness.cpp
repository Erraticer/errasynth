#define NOMINMAX
#define WIN32_LEAN_AND_MEAN

#include "Loudness.h"

#include <algorithm>
#include <cmath>

namespace ossm
{
namespace
{

constexpr int    kSampleRate = 16000;
constexpr int    kNfft       = 2048;
constexpr int    kHop        = 160;
constexpr int    kNbins      = kNfft / 2 + 1;
constexpr int    kOutFrames  = 400;
constexpr double kPi         = 3.14159265358979323846;
constexpr double kAmin       = 1e-20;

//  Iterative radix-2 in place.  Only 2048 is ever needed here.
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

//  librosa.A_weighting, with the default min_db = -80 clamp.
const std::vector<double>& aWeighting()
{
    static const std::vector<double> table = []() {
        std::vector<double> out ((size_t) kNbins, 0.0);

        const double consts[4] = { 12194.0 * 12194.0, 20.6 * 20.6,
                                   107.7 * 107.7,    737.9 * 737.9 };

        for (int k = 0; k < kNbins; ++k)
        {
            //  rfftfreq(n_fft, 1/sr)
            const double f  = (double) k * (double) kSampleRate / (double) kNfft;
            const double f2 = f * f;

            const double num = consts[0] * f2 * f2;
            const double den = (f2 + consts[0]) * (f2 + consts[1])
                             * std::sqrt ((f2 + consts[2]) * (f2 + consts[3]));

            //  f == 0 makes num/den 0, and log10(0) would be -inf.
            const double a = (num > 0.0 && den > 0.0)
                                 ? 20.0 * std::log10 (num / den) + 2.0
                                 : -1e300;

            out[(size_t) k] = std::max (-80.0, a);
        }

        return out;
    }();

    return table;
}

//  np.pad(mode='reflect') / torch pad_mode='reflect': the edge sample is not
//  repeated, so pad 1 on [a b c] gives [b a | a b c | c b].
double reflectAt (const float* x, int n, int index)
{
    if (n <= 0)
        return 0.0;

    if (n == 1)
        return (double) x[0];

    while (index < 0 || index >= n)
    {
        if (index < 0)
            index = -index;                 // -1 -> 1, -2 -> 2
        else
            index = 2 * (n - 1) - index;    // n -> n-2
    }

    return (double) x[(size_t) index];
}

} // namespace

bool computeLoudness (const float* samples, int numSamples,
                      LoudnessTrack& out, std::string& error)
{
    out = LoudnessTrack{};

    if (samples == nullptr || numSamples < kNfft)
    {
        error = "recording too short for loudness";
        return false;
    }

    //  centre=True with reflect padding: frames = 1 + n/hop, then drop one.
    const int totalFrames = 1 + numSamples / kHop;
    const int frames = totalFrames - 1;

    if (frames <= 0)
    {
        error = "recording too short for loudness";
        return false;
    }

    const std::vector<double>& weight = aWeighting();

    std::vector<double> re ((size_t) kNfft), im ((size_t) kNfft);
    std::vector<double> power ((size_t) frames, 0.0);

    for (int t = 0; t < frames; ++t)
    {
        const int base = t * kHop - kNfft / 2;

        //  Rectangular window: torch.stft's default.  No multiplication here on
        //  purpose - adding a Hann window is the single easiest way to make this
        //  stage disagree with the reference.
        for (int i = 0; i < kNfft; ++i)
        {
            re[(size_t) i] = reflectAt (samples, numSamples, base + i);
            im[(size_t) i] = 0.0;
        }

        fft (re, im);

        //  Average the A-weighted band powers as power, not as dB.
        double acc = 0.0;
        for (int k = 0; k < kNbins; ++k)
        {
            const double amplitude = std::sqrt (re[(size_t) k] * re[(size_t) k]
                                              + im[(size_t) k] * im[(size_t) k]);
            const double db = 20.0 * std::log10 (std::max (kAmin, amplitude));
            acc += std::pow (10.0, (db + weight[(size_t) k]) / 10.0);
        }

        const double meanPower = acc / (double) kNbins;
        power[(size_t) t] = 10.0 * std::log10 (std::max (kAmin, meanPower));
    }

    //  Syntheon builds the curve for a fixed four-second window; short material
    //  is zero-padded and the tail frames carry the floor value.  Hold the last
    //  frame so the model sees 400 samples as it was trained to.
    out.db.resize ((size_t) kOutFrames, 0.0f);
    out.normalized.resize ((size_t) kOutFrames, 0.0f);

    for (int i = 0; i < kOutFrames; ++i)
    {
        const int src = std::min (i, frames - 1);
        const float db = (float) power[(size_t) src];

        out.db[(size_t) i] = db;
        out.normalized[(size_t) i] = (float) (((double) db - kLoudnessMean) / kLoudnessStd);
    }

    return true;
}

} // namespace ossm
