//  A single ONNX session, owned by RAII.
//
//  One model, and it lives for the process lifetime: basic_pitch.onnx is 226 KB,
//  so re-reading it per transcription would cost more than the transcription
//  itself.  Loading is lazy and behind OrtRuntime, so a machine without
//  onnxruntime.dll simply never gets a session - the page says "engine
//  unavailable" instead of the plug-in refusing to load.
//
//  Note the deliberate `::OrtSession` spelling: ONNX Runtime's C API names its
//  session type OrtSession too, and inside namespace ostr the unqualified name
//  would resolve to this class.  Same for the handle typedef below.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct OrtSession;
struct OrtValue;

namespace ostr
{

using OrtSessionHandle = ::OrtSession;

class OrtSession
{
public:
    OrtSession() = default;
    ~OrtSession();

    OrtSession (const OrtSession&) = delete;
    OrtSession& operator= (const OrtSession&) = delete;

    /** Opens a model file. Returns false and fills `error` when ORT is absent. */
    bool open (const std::string& modelPath, std::string& error);

    bool isOpen() const noexcept { return session_ != nullptr; }
    const std::string& error() const noexcept { return error_; }

    /** Records why this session has no model, for the MATCH status line. */
    void markUnavailable (const std::string& reason) { error_ = reason; }

    /**
        Runs the graph with one float32 input and one float32 output.

        `shape` is the full tensor shape including the batch axis.  The output is
        flattened into `out` regardless of its rank; callers know what they asked
        for.
    */
    bool run1 (const char* inputName,
               const float* data, const std::vector<int64_t>& shape,
               const char* outputName,
               std::vector<float>& out);

    /**
        Two inputs, several outputs.  Each output name must exist or the whole
        call fails.
    */
    bool run2 (const char* inputA, const float* a, const std::vector<int64_t>& shapeA,
               const char* inputB, const float* b, const std::vector<int64_t>& shapeB,
               const char* const* outputNames, int numOutputs,
               std::vector<std::vector<float>>& out);

private:
    void close();

    OrtSessionHandle* session_ = nullptr;
    std::string error_;
};

/** The single process-wide Basic Pitch session, opened on first use. */
OrtSession& basicPitchSession();

} // namespace ostr
