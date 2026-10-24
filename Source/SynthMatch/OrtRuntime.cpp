#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS

#include "OrtRuntime.h"
#include "SynthMatchPaths.h"

#include <windows.h>
#include <vector>

#include "onnxruntime_c_api.h"

namespace ossm
{
namespace
{

#if defined(_MSC_VER)
#  define ORT_CALL_CONV __stdcall
#else
#  define ORT_CALL_CONV
#endif

using GetApiBaseFn = const OrtApiBase* (ORT_CALL_CONV*)();

} // namespace

bool OrtRuntime::ensureLoaded()
{
    if (tried_)
        return api_ != nullptr;

    tried_ = true;

    std::vector<std::string> candidates;

    {
        char buf[MAX_PATH * 4] = {};
        const DWORD n = GetEnvironmentVariableA ("ERRA_SYNTH_MATCH_DLL", buf,
                                                 (DWORD) sizeof (buf));
        if (n > 0 && n < sizeof (buf))
            candidates.push_back (std::string (buf, n));
    }

    const std::string here = moduleDirectory();
    if (! here.empty())
    {
        candidates.push_back (here + "\\onnxruntime.dll");

        //  VST3: x86_64-win -> Contents/Resources
        const size_t slash = here.find_last_of ("\\/");
        if (slash != std::string::npos)
        {
            const std::string winDir = here.substr (0, slash);
            const size_t slash2 = winDir.find_last_of ("\\/");
            if (slash2 != std::string::npos)
                candidates.push_back (winDir.substr (0, slash2) + "\\Resources\\onnxruntime.dll");
        }

        const std::string models = modelsDirectory();
        if (! models.empty())
            candidates.push_back (models + "\\onnxruntime.dll");
    }

    for (const std::string& path : candidates)
    {
        HMODULE dll = LoadLibraryA (path.c_str());
        if (dll == nullptr)
            continue;

        auto getApiBase = reinterpret_cast<GetApiBaseFn> (
            reinterpret_cast<void*> (GetProcAddress (dll, "OrtGetApiBase")));

        if (getApiBase == nullptr)
        {
            FreeLibrary (dll);
            error_ = "onnxruntime.dll has no OrtGetApiBase: " + path;
            continue;
        }

        const OrtApi* api = getApiBase()->GetApi (ORT_API_VERSION);
        if (api == nullptr)
        {
            FreeLibrary (dll);
            error_ = "onnxruntime.dll is older than API version "
                     + std::to_string ((int) ORT_API_VERSION) + ": " + path;
            continue;
        }

        module_ = dll;
        api_ = api;
        dllPath_ = path;
        error_.clear();
        return true;
    }

    if (error_.empty())
        error_ = "onnxruntime.dll not found next to the plug-in";

    return false;
}

OrtRuntime& OrtRuntime::shared()
{
    static OrtRuntime runtime;
    runtime.ensureLoaded();
    return runtime;
}

} // namespace ossm
