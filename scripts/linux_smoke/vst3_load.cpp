// Minimal Linux host using only the headers of the JUCE checkout used for this build.
#include <pluginterfaces/vst/ivstcomponent.h>
#include <pluginterfaces/vst/ivsthostapplication.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace
{
struct Host final : IHostApplication
{
    std::atomic<uint32> refs { 1 };
    uint32 PLUGIN_API addRef() override { return ++refs; }
    uint32 PLUGIN_API release() override { return --refs; }
    tresult PLUGIN_API queryInterface (const TUID iid, void** object) override
    {
        *object = nullptr;
        if (std::memcmp (iid, IHostApplication_iid, 16) && std::memcmp (iid, FUnknown_iid, 16))
            return kNoInterface;
        *object = static_cast<IHostApplication*> (this);
        addRef();
        return kResultOk;
    }
    tresult PLUGIN_API getName (String128 name) override
    {
        constexpr char title[] = "Erra Linux smoke";
        for (unsigned i = 0; i < sizeof (title); ++i)
            name[i] = title[i];
        return kResultOk;
    }
    tresult PLUGIN_API createInstance (TUID, TUID, void** object) override
    {
        *object = nullptr;
        return kNoInterface;
    }
};

int checkFactory (IPluginFactory& factory, Host& host)
{
    // JUCE Linux uses the component prefix followed by manufacturer and plugin codes.
    const unsigned char expected[16] = { 0xab, 0xcd, 0xef, 0x01, 0x91, 0x82, 0xfa, 0xeb,
                                         'E','r','r','a','O','p','s','n' };
    PClassInfo audio {};
    int matches = 0;
    const int count = factory.countClasses();
    for (int i = 0; i < count; ++i)
    {
        PClassInfo info {};
        if (factory.getClassInfo (i, &info) != kResultOk)
            return 15;
        if (std::strncmp (info.category, "Audio Module Class", sizeof info.category) == 0)
        {
            ++matches;
            audio = info;
        }
    }
    if (matches != 1 || std::memcmp (audio.cid, expected, 16)
        || std::strncmp (audio.name, "ErraSynth", sizeof audio.name))
        return 16;
    std::puts ("SMOKE_CLASS_OK");
    void* raw = nullptr;
    if (factory.createInstance (audio.cid, IComponent_iid, &raw) != kResultOk || !raw)
        return 17;
    auto* component = static_cast<IComponent*> (raw);
    int result = 18;
    if (component->initialize (&host) == kResultOk)
    {
        std::puts ("SMOKE_INSTANCE_OK");
        BusInfo output {};
        result = component->getBusCount (kEvent, kInput) > 0
              && component->getBusCount (kAudio, kOutput) > 0
              && component->getBusInfo (kAudio, kOutput, 0, output) == kResultOk
              && output.channelCount >= 2 ? 0 : 19;
        if (component->terminate() != kResultOk)
            result = 20;
    }
    component->release();
    return result;
}
}

int main (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);
    if (argc != 2)
        return 10;
    Host host;
    void* dll = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!dll)
    {
        std::fprintf (stderr, "%s\n", dlerror());
        return 11;
    }
    auto enter = reinterpret_cast<bool (*) (void*)> (dlsym (dll, "ModuleEntry"));
    auto leave = reinterpret_cast<bool (*) ()> (dlsym (dll, "ModuleExit"));
    auto getFactory = reinterpret_cast<IPluginFactory* (PLUGIN_API *) ()> (dlsym (dll, "GetPluginFactory"));
    if (!enter || !leave || !getFactory)
        return 12;
    if (!enter (dll))
        return 13;
    int result = 14;
    if (auto* factory = getFactory())
    {
        result = checkFactory (*factory, host);
        factory->release();
    }
    if (!leave() && !result)
        result = 21;
    if (dlclose (dll) != 0 && !result)
        result = 22;
    if (!result)
        std::puts ("SMOKE_UNLOAD_OK");
    return result;
}
