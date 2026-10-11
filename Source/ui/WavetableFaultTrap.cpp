// PROBE - see WavetableFaultTrap.h. No JUCE here on purpose; that is the point
// of the file. Delete it with the rest of the probe.
//
// Windows only, and unavoidably so: the facility this wraps is structured
// exception handling (`__try` / `__except`), an MSVC extension with no clang
// equivalent.  On macOS the guard is simply absent - erraWtRunGuarded calls
// straight through and always reports success - which is the honest answer,
// because a fault that would have been caught here is a crash there.  The
// header needs no branch: it names no Windows type.

#include "WavetableFaultTrap.h"

#if defined(_WIN32)

#include <windows.h>

namespace
{
    // Written by the filter, read straight afterwards on the same thread.
    unsigned long long g_code = 0;
    unsigned long long g_address = 0;

    int recordFault (EXCEPTION_POINTERS* info)
    {
        g_code = info->ExceptionRecord->ExceptionCode;
        g_address = reinterpret_cast<unsigned long long> (info->ExceptionRecord->ExceptionAddress);
        return EXCEPTION_EXECUTE_HANDLER;
    }
}

bool erraWtRunGuarded (void (*fn) (void*), void* context, ErraWtFault* out)
{
    g_code = 0;
    g_address = 0;

    __try
    {
        fn (context);
    }
    __except (recordFault (GetExceptionInformation ()))
    {
        if (out != nullptr)
        {
            out->code = g_code;
            out->address = g_address;

            HMODULE module = nullptr;
            if (g_address != 0
                && ::GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                                             | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                         reinterpret_cast<LPCWSTR> (g_address), &module))
            {
                wchar_t path[MAX_PATH] = {};
                ::GetModuleFileNameW (module, path, MAX_PATH);

                const wchar_t* leaf = wcsrchr (path, L'\\');
                ::WideCharToMultiByte (CP_ACP, 0, leaf != nullptr ? leaf + 1 : path, -1,
                                       out->module, sizeof (out->module), nullptr, nullptr);

                out->offset = g_address - reinterpret_cast<unsigned long long> (module);
            }
        }
        return false;
    }

    return true;
}

#else   // macOS / Linux - no SEH, so there is nothing to catch with

bool erraWtRunGuarded (void (*fn) (void*), void* context, ErraWtFault* out)
{
    (void) out;
    if (fn != nullptr)
        fn (context);
    return true;
}

#endif
