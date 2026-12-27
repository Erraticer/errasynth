// Exercise each factory module across live rate/block changes, without a DAW.
// The two test tones are 440 and 550 Hz. Each case processes at least 1/3 s.
#include "user_module_host.h"
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>
int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    for (auto name : {"color_machine", "duck_shape", "glitch_crush", "lofi_tape", "Tidefold", "tide_teeth"})
    {
        const auto base = std::string(argv[1]) + "/" + name + "/" + name;
        errasynth::UserModuleHost host;
        if (!host.loadFromFile(base + ".wasm", base + ".json"))
        {
            std::fprintf(stderr, "%s: %s\n",name,host.lastError().c_str());
            return 3;
        }
        for (auto rate : {44100,48000,96000})
        for (auto frames : {64,256,1024})
        {
            if (!host.prepare(rate, frames, 2))
            {
                std::fprintf(stderr,"%s: %s\n",name,host.lastError().c_str());
                return 4;
            }
            host.snapGain(1.f);
            std::vector<float> l(frames),r(frames),a(frames),b(frames);
            const float* in[]{l.data(),r.data()};
            float* out[]{a.data(),b.data()};
            double energy=0,delta=0;
            for (int t=0;t<rate/3;t+=frames)
            {
                for(int i=0;i<frames;++i)
                {
                    l[i]=float(0.25*std::sin(2764.601535*(i+t)/rate));
                    r[i]=float(0.12*std::sin(3455.751919*(i+t)/rate));
                    a[i]=b[i]=std::numeric_limits<float>::quiet_NaN();
                }
                host.process(in,out,frames);
                for(int i=0;i<frames;++i)
                {
                    if(!std::isfinite(a[i]) || !std::isfinite(b[i])) return 5;
                    energy+=a[i]*a[i]+b[i]*b[i];
                    delta+=std::abs(a[i]-l[i])+std::abs(b[i]-r[i]);
                }
            }
            std::printf("%s %dHz %d frames stereo energy=%.6f abs_delta=%.6f\n",name,rate,frames,energy,delta);
            if (!(energy > 1e-6) || !std::isfinite(energy)) return 6;

        }
    }
    std::puts("PASS 6 factory modules x 3 sample rates x 3 block sizes: finite, non-silent stereo aggregate");
}
