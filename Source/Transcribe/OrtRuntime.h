//  ONNX Runtime behind a LoadLibrary seam.
//
//  Why not link the import library: the engine ships as a standalone .exe and as
//  a VST3/VST2 .dll, and onnxruntime.dll is 18 MB.  Linking it would make a
//  missing/unversioned DLL turn into "plugin failed to load" in the host, which
//  is indistinguishable from a broken install.  Resolving OrtGetApiBase at run
//  time means the synth still loads and the MATCH page can say "engine
//  unavailable" instead.  Same arrangement as third_party/wasmtime.
//
//  Everything here is plain C++ and <windows.h>; nothing depends on JUCE, so the
//  analysis can run on the thread pool without dragging the editor in.
#pragma once

#include <string>

struct OrtApi;
struct OrtApiBase;

namespace ostr
{

class OrtRuntime
{
public:
    static OrtRuntime& shared();

    /** True once onnxruntime.dll was found and OrtGetApiBase resolved. */
    bool isAvailable() const noexcept { return api_ != nullptr; }
    const OrtApi* api() const noexcept { return api_; }

    /** Why the runtime is not available, for the status line. Empty on success. */
    const std::string& lastError() const noexcept { return error_; }

    /** The DLL that was actually loaded, so a diagnostics bundle can report it. */
    const std::string& dllPath() const noexcept { return dllPath_; }

private:
    OrtRuntime() = default;

    bool ensureLoaded();

    void* module_ = nullptr;
    const OrtApi* api_ = nullptr;
    std::string error_;
    std::string dllPath_;
    bool tried_ = false;
};

} // namespace ostr
