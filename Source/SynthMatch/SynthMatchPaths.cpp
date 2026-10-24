#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS

#include "SynthMatchPaths.h"

#include <windows.h>
#include <cstdlib>
#include <vector>

namespace ossm
{
namespace
{

std::string toUtf8 (const wchar_t* w)
{
    if (w == nullptr || *w == 0)
        return {};

    const int n = WideCharToMultiByte (CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1)
        return {};

    std::string out ((size_t) n - 1, '\0');
    WideCharToMultiByte (CP_UTF8, 0, w, -1, out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring fromUtf8 (const std::string& s)
{
    if (s.empty())
        return {};

    const int n = MultiByteToWideChar (CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1)
        return {};

    std::wstring out ((size_t) n - 1, L'\0');
    MultiByteToWideChar (CP_UTF8, 0, s.c_str(), -1, out.data(), n);
    return out;
}

bool fileExists (const std::string& path)
{
    if (path.empty())
        return false;

    const DWORD attrs = GetFileAttributesW (fromUtf8 (path).c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::string parentOf (const std::string& path)
{
    const size_t slash = path.find_last_of ("\\/");
    return slash == std::string::npos ? std::string() : path.substr (0, slash);
}

std::string join (const std::string& a, const char* b)
{
    if (a.empty())
        return {};

    std::string out = a;
    if (out.back() != '\\' && out.back() != '/')
        out.push_back ('\\');
    out += b;
    return out;
}

const char* kCrepeModel  = "crepe_model.onnx";
const char* kWtsTailModel = "wtsv2_tail.onnx";

} // namespace

std::string moduleDirectory()
{
    HMODULE module = nullptr;

    //  FROM_ADDRESS on a function in this translation unit gives our own module
    //  without needing a DllMain or a passed-in HINSTANCE.
    if (! GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                                | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR> (&moduleDirectory),
                              &module))
        return {};

    wchar_t buffer[MAX_PATH * 4] = {};
    const DWORD written = GetModuleFileNameW (module, buffer,
                                              (DWORD) (sizeof (buffer) / sizeof (buffer[0])));
    if (written == 0)
        return {};

    return parentOf (toUtf8 (buffer));
}

std::string modelsDirectory()
{
    std::vector<std::string> candidates;

    //  1. explicit override - the probe binaries and the capture harness use it
    {
        char buf[MAX_PATH * 4] = {};
        const DWORD n = GetEnvironmentVariableA ("ERRA_SYNTH_MATCH_DIR", buf,
                                                 (DWORD) sizeof (buf));
        if (n > 0 && n < sizeof (buf))
            candidates.push_back (std::string (buf, n));
    }

    const std::string here = moduleDirectory();

    //  2. beside the binary (standalone install, and the dev build dir)
    candidates.push_back (join (here, "models"));

    //  3. VST3: <bundle>/Contents/x86_64-win -> <bundle>/Contents/Resources.
    //     `here` is the x86_64-win directory, so its parent *is* Contents - one
    //     level, not two. The first version walked up twice and looked for
    //     <bundle>/Resources/models, which is not where a VST3 keeps its data.
    {
        const std::string contents = parentOf (here);
        if (! contents.empty())
            candidates.push_back (join (join (contents, "Resources"), "models"));
    }

    //  4. dev tree: walk up looking for resources/models/, so a binary that runs
    //     from build/Release/... still finds the repo copy
    {
        std::string dir = here;
        for (int up = 0; up < 6 && ! dir.empty(); ++up)
        {
            candidates.push_back (join (join (dir, "resources"), "models"));
            dir = parentOf (dir);
        }
    }

    for (const std::string& dir : candidates)
    {
        if (fileExists (join (dir, kCrepeModel))
            && fileExists (join (dir, kWtsTailModel)))
            return dir;
    }

    return {};
}

std::string modelFile (const char* fileName)
{
    const std::string dir = modelsDirectory();
    if (dir.empty())
        return {};

    const std::string path = join (dir, fileName);
    return fileExists (path) ? path : std::string();
}

} // namespace ossm
