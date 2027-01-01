#include "ui/TideTeethDisplay.h"
#include "ui/TidefoldDisplay.h"
#include <cstdio>
#define MUST(expr) do { if (!(expr)) { std::fprintf(stderr,"TideCheck failed line %d\n",__LINE__); return 2; } } while (0)
using namespace errasynth::moduleviz;
#if defined(TIDE_RUNTIME)
#include "ui/TideTelemetry.h"
#include <thread>
using Host = errasynth::UserModuleHost;
static_assert(std::atomic<float>::is_always_lock_free && std::atomic<uint64_t>::is_always_lock_free &&
              std::atomic<uint32_t>::is_always_lock_free && std::atomic<Host::PendingParameter>::is_always_lock_free);
// Bundle-5 uses the full 8192-sample window above 128 kHz for isolated bass.
static int highRate(const juce::File& root, int rate, bool dual)
{
    Host h;
    auto dir=root.getChildFile("tide_teeth");
    auto path=[&](const char* f){return dir.getChildFile(f).getFullPathName().toStdString();};
    MUST(h.loadFromFile(path("tide_teeth.wasm"),path("tide_teeth.json")));
    MUST(h.prepare(rate,512,2));
    TideTelemetry spectrum;
    CombFrame frame;
    spectrum.update(h,frame);
    float a[512]{},b[512]{},l[512]{},r[512]{};
    const float* in[]{a,b}; float* out[]{l,r};
    for (int block=0;block<16;++block)
    {
        for (int i=0;i<512;++i)
        {
            const double t=(512*block+i)*juce::MathConstants<double>::twoPi/rate;
            a[i]=float(.25*std::sin(80*t)+(dual ? .20*std::sin(250*t) : 0.0));
            b[i]=-a[i];
        }
        h.process(in,out,512);
        MUST(!h.processingFailed());
    }
    spectrum.update(h,frame);
    MUST(frame.hasSignal && frame.sampleRateHz==rate);
    float low=-96,upper=-96;
    double lowHz=0;
    for(int i=0;i<CombFrame::count;++i)
    {
        const double hz=35.*std::pow(18000./35.,double(i)/(CombFrame::count-1));
        const float v=frame.inputDb[i];
        MUST(std::isfinite(v) && std::isfinite(frame.outputDb[i]));
        if(hz>=60 && hz<=110 && v>low) { low=v;lowHz=hz; }
        if(hz>=220 && hz<=280) upper=std::max(upper,v);
    }
    std::printf("high rate=%d dual=%d lowHz=%.2f dB=%.3f second=%.3f\n",rate,int(dual),lowHz,low,upper);
    MUST(std::abs(lowHz-80.)<(dual?15.:4.) && std::abs(low+12.0412f)<(dual?2.f:.55f));
    MUST(dual ? (upper>-17 && upper<-12) : upper<-38);
    return 0;
}

static int exercise(const juce::File& root, const juce::String& name, int rate)
{
    auto dir = root.getChildFile(name);
    auto path = [&] (const char* ext) { return dir.getChildFile(name + ext).getFullPathName().toStdString(); };
    Host a, b;
    for (auto* h : {&a, &b})
    {
        MUST(h->loadFromFile(path(".wasm"), path(".json")));
        MUST(h->prepare(rate, 512, 2));
    }
    TideTelemetry spectrum, dynamics;
    CombFrame comb;
    DynamicsFrame bands;
    spectrum.update(a, comb);
    dynamics.update(a, bands);
    MUST(!comb.hasSignal && bands.hasBands);
    float l[512]{}, r[512]{}, x[512]{}, y[512]{}, u[512]{}, v[512]{};
    const float* in[] {l,r}; float* outA[] {x,y}; float* outB[] {u,v};
    float peak = 0;
    for (int k=0; k<48; ++k)
    {
        for (int i=0; i<512; ++i)
        {
            r[i] = .25f * std::sin((k*512+i) * (1000.0 * 6.283185307179586 / rate));
            l[i] = k<16 ? 0.f : -r[i];
        }
        a.process(in,outA,512);
        b.process(in,outB,512);
        MUST(!a.processingFailed() && !b.processingFailed());
        for (int i=0; i<512; ++i)
        {
            MUST(x[i]==u[i] && y[i]==v[i] && std::isfinite(x[i]) && std::isfinite(y[i]));
            peak = std::max(peak, std::abs(y[i]));
        }
        if ((k+1)%8==0)
        {
            spectrum.update(a,comb);
            dynamics.update(a,bands);
            MUST(comb.hasSignal && comb.sampleRateHz==rate && bands.hasBands);
            MUST(*std::max_element(comb.inputDb.begin(),comb.inputDb.end()) > -20.f);
            MUST(*std::max_element(bands.bandInDb.begin(),bands.bandInDb.end()) > -30.f);
        }
    }
    MUST(peak > 1.e-6f);
    a.reset();
    float data[4][512]{}; float* planes[] {data[0],data[1],data[2],data[3]};
    uint64_t cursor=0; double hz=0;
    MUST(a.readModuleAudio(planes,512,cursor,hz)==0 && hz==rate);
    a.process(in,outA,512);
    MUST(a.readModuleAudio(planes,512,cursor,hz)==512);
    for (int i=0;i<512;++i)
        MUST(data[0][i]==l[i] && data[1][i]==r[i] && data[2][i]==x[i] && data[3][i]==y[i]);
    MUST(a.readModuleAudio(planes,512,cursor,hz)==0);
    a.unprepare();
    MUST(a.readModuleAudio(planes,512,cursor,hz)==0 && hz==0);
    std::printf("PASS %s rate=%d peak=%g stereo wrap reset detach identical_audio\n",name.toRawUTF8(),rate,peak);
    return 0;
}
#endif
#if JUCE_WINDOWS
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
    juce::Image image(juce::Image::ARGB,640,240,true);
    juce::Graphics g(image);
    auto r = image.getBounds().toFloat();
    paintTidefold(g,r,DynamicsFrame{},true,juce::Colours::aqua);
    paintTideTeeth(g,r,CombFrame{},false,juce::Colours::aqua);
    std::puts("PASS display functions returned");
#if defined(TIDE_RUNTIME)
    MUST(argc==2);
   #if JUCE_WINDOWS
    auto root=juce::File(juce::String(argv[1]));
   #else
    auto root=juce::File(juce::String::fromUTF8(argv[1]));
   #endif
    std::printf("atomic lock-free, pending size=%zu atomic alignment=%zu\n",
                sizeof(Host::PendingParameter),alignof(std::atomic<Host::PendingParameter>));
    for (int rate : {176400,192000})
        for (bool dual : {false,true}) MUST(highRate(root,rate,dual)==0);
    Host empty;
    MUST(!empty.loadFromFile(root.getChildFile("absent.wasm").getFullPathName().toStdString(),""));
    for (auto name : {"Tidefold","tide_teeth"})
        for (int rate : {44100,48000,96000}) MUST(exercise(root,name,rate)==0);
#else
    std::puts("PASS display only, no module runtime");
#endif
}
