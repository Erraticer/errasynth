#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS

#include "OrtSession.h"
#include "OrtRuntime.h"
#include "TranscribePaths.h"

#include <windows.h>

#include <vector>

#include "onnxruntime_c_api.h"

namespace ostr
{
namespace
{

OrtEnv* environment()
{
    static OrtEnv* env = []() -> OrtEnv* {
        const OrtApi* api = OrtRuntime::shared().api();
        if (api == nullptr)
            return nullptr;

        OrtEnv* created = nullptr;
        OrtStatus* status = api->CreateEnv (ORT_LOGGING_LEVEL_ERROR, "errasynth-match", &created);
        if (status != nullptr)
        {
            api->ReleaseStatus (status);
            return nullptr;
        }
        return created;
    }();

    return env;
}

std::wstring widen (const std::string& utf8)
{
    if (utf8.empty())
        return {};

    const int n = MultiByteToWideChar (CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (n <= 1)
        return {};

    std::wstring out ((size_t) n - 1, L'\0');
    MultiByteToWideChar (CP_UTF8, 0, utf8.c_str(), -1, out.data(), n);
    return out;
}

} // namespace

OrtSession::~OrtSession()
{
    close();
}

void OrtSession::close()
{
    if (session_ == nullptr)
        return;

    const OrtApi* api = OrtRuntime::shared().api();
    if (api != nullptr)
        api->ReleaseSession (session_);

    session_ = nullptr;
}

bool OrtSession::open (const std::string& modelPath, std::string& error)
{
    close();

    const OrtApi* api = OrtRuntime::shared().api();
    if (api == nullptr)
    {
        error = OrtRuntime::shared().lastError();
        if (error.empty())
            error = "ONNX Runtime unavailable";
        error_ = error;
        return false;
    }

    OrtEnv* env = environment();
    if (env == nullptr)
    {
        error = "ONNX Runtime environment could not be created";
        error_ = error;
        return false;
    }

    OrtSessionOptions* options = nullptr;
    OrtStatus* status = api->CreateSessionOptions (&options);
    if (status != nullptr)
    {
        error = api->GetErrorMessage (status);
        api->ReleaseStatus (status);
        error_ = error;
        return false;
    }

    //  Deterministic single-threaded inference: the result has to match the
    //  reference numbers exactly, and this runs off the audio thread anyway.
    api->SetIntraOpNumThreads (options, 1);
    api->SetSessionGraphOptimizationLevel (options, ORT_ENABLE_ALL);

    const std::wstring wide = widen (modelPath);
    OrtSessionHandle* created = nullptr;
    status = api->CreateSession (env, wide.c_str(), options, &created);

    api->ReleaseSessionOptions (options);

    if (status != nullptr)
    {
        error = api->GetErrorMessage (status);
        api->ReleaseStatus (status);
        error_ = error;
        return false;
    }

    session_ = created;
    error_.clear();
    return true;
}

bool OrtSession::run1 (const char* inputName,
                       const float* data, const std::vector<int64_t>& shape,
                       const char* outputName,
                       std::vector<float>& out)
{
    std::lock_guard<std::mutex> lock (mutex_);

    if (session_ == nullptr)
        return false;

    const OrtApi* api = OrtRuntime::shared().api();
    if (api == nullptr)
        return false;

    size_t elements = 1;
    for (int64_t d : shape)
        elements *= (size_t) d;

    OrtMemoryInfo* info = nullptr;
    if (api->CreateCpuMemoryInfo (OrtArenaAllocator, OrtMemTypeDefault, &info) != nullptr)
        return false;

    OrtValue* input = nullptr;
    //  const_cast: the C API takes void* but does not write through it.
    OrtStatus* status = api->CreateTensorWithDataAsOrtValue (
        info, const_cast<float*> (data), elements * sizeof (float),
        shape.data(), shape.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &input);

    if (status != nullptr)
    {
        error_ = api->GetErrorMessage (status);
        api->ReleaseStatus (status);
        api->ReleaseMemoryInfo (info);
        return false;
    }

    const char* inNames[]  = { inputName };
    const char* outNames[] = { outputName };

    OrtValue* output = nullptr;
    status = api->Run (session_, nullptr, inNames,
                       (const OrtValue* const*) &input, 1, outNames, 1, &output);

    api->ReleaseValue (input);
    api->ReleaseMemoryInfo (info);

    if (status != nullptr)
    {
        error_ = api->GetErrorMessage (status);
        api->ReleaseStatus (status);
        return false;
    }

    OrtTensorTypeAndShapeInfo* shapeInfo = nullptr;
    api->GetTensorTypeAndShape (output, &shapeInfo);
    size_t count = 1;
    api->GetTensorShapeElementCount (shapeInfo, &count);
    api->ReleaseTensorTypeAndShapeInfo (shapeInfo);

    float* raw = nullptr;
    api->GetTensorMutableData (output, (void**) &raw);

    out.assign (raw, raw + count);

    api->ReleaseValue (output);
    return true;
}

bool OrtSession::run2 (const char* inputA, const float* a, const std::vector<int64_t>& shapeA,
                       const char* inputB, const float* b, const std::vector<int64_t>& shapeB,
                       const char* const* outputNames, int numOutputs,
                       std::vector<std::vector<float>>& out)
{
    std::lock_guard<std::mutex> lock (mutex_);

    if (session_ == nullptr || numOutputs <= 0)
        return false;

    const OrtApi* api = OrtRuntime::shared().api();
    if (api == nullptr)
        return false;

    auto elementsOf = [] (const std::vector<int64_t>& shape) {
        size_t n = 1;
        for (int64_t d : shape)
            n *= (size_t) d;
        return n;
    };

    OrtMemoryInfo* info = nullptr;
    if (api->CreateCpuMemoryInfo (OrtArenaAllocator, OrtMemTypeDefault, &info) != nullptr)
        return false;

    OrtValue* va = nullptr;
    OrtValue* vb = nullptr;

    OrtStatus* status = api->CreateTensorWithDataAsOrtValue (
        info, const_cast<float*> (a), elementsOf (shapeA) * sizeof (float),
        shapeA.data(), shapeA.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &va);

    if (status == nullptr)
    {
        status = api->CreateTensorWithDataAsOrtValue (
            info, const_cast<float*> (b), elementsOf (shapeB) * sizeof (float),
            shapeB.data(), shapeB.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &vb);
    }

    if (status != nullptr)
    {
        error_ = api->GetErrorMessage (status);
        api->ReleaseStatus (status);
        if (va != nullptr) api->ReleaseValue (va);
        api->ReleaseMemoryInfo (info);
        return false;
    }

    const char* inNames[] = { inputA, inputB };
    const OrtValue* inputs[] = { va, vb };

    std::vector<OrtValue*> outputs ((size_t) numOutputs, nullptr);

    status = api->Run (session_, nullptr, inNames, inputs, 2,
                       outputNames, numOutputs, outputs.data());

    api->ReleaseValue (va);
    api->ReleaseValue (vb);
    api->ReleaseMemoryInfo (info);

    if (status != nullptr)
    {
        error_ = api->GetErrorMessage (status);
        api->ReleaseStatus (status);
        return false;
    }

    out.assign ((size_t) numOutputs, {});

    for (int i = 0; i < numOutputs; ++i)
    {
        OrtTensorTypeAndShapeInfo* shapeInfo = nullptr;
        api->GetTensorTypeAndShape (outputs[(size_t) i], &shapeInfo);
        size_t count = 1;
        api->GetTensorShapeElementCount (shapeInfo, &count);
        api->ReleaseTensorTypeAndShapeInfo (shapeInfo);

        float* raw = nullptr;
        api->GetTensorMutableData (outputs[(size_t) i], (void**) &raw);
        out[(size_t) i].assign (raw, raw + count);

        api->ReleaseValue (outputs[(size_t) i]);
    }

    return true;
}

bool OrtSession::run1N (const char* inputName,
                        const float* data, const std::vector<int64_t>& shape,
                        const char* const* outputNames, int numOutputs,
                        std::vector<std::vector<float>>& out,
                        std::vector<std::vector<int64_t>>* shapesOut)
{
    std::lock_guard<std::mutex> lock (mutex_);

    if (session_ == nullptr || numOutputs <= 0)
        return false;

    const OrtApi* api = OrtRuntime::shared().api();
    if (api == nullptr)
        return false;

    size_t elements = 1;
    for (int64_t d : shape)
        elements *= (size_t) d;

    OrtMemoryInfo* info = nullptr;
    if (api->CreateCpuMemoryInfo (OrtArenaAllocator, OrtMemTypeDefault, &info) != nullptr)
        return false;

    OrtValue* input = nullptr;
    OrtStatus* status = api->CreateTensorWithDataAsOrtValue (
        info, const_cast<float*> (data), elements * sizeof (float),
        shape.data(), shape.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &input);

    if (status != nullptr)
    {
        error_ = api->GetErrorMessage (status);
        api->ReleaseStatus (status);
        api->ReleaseMemoryInfo (info);
        return false;
    }

    const char* inNames[] = { inputName };
    std::vector<OrtValue*> outputs ((size_t) numOutputs, nullptr);

    status = api->Run (session_, nullptr, inNames,
                       (const OrtValue* const*) &input, 1,
                       outputNames, numOutputs, outputs.data());

    api->ReleaseValue (input);
    api->ReleaseMemoryInfo (info);

    if (status != nullptr)
    {
        error_ = api->GetErrorMessage (status);
        api->ReleaseStatus (status);
        return false;
    }

    out.assign ((size_t) numOutputs, {});

    if (shapesOut != nullptr)
        shapesOut->assign ((size_t) numOutputs, {});

    for (int i = 0; i < numOutputs; ++i)
    {
        OrtTensorTypeAndShapeInfo* shapeInfo = nullptr;
        api->GetTensorTypeAndShape (outputs[(size_t) i], &shapeInfo);

        size_t count = 1;
        api->GetTensorShapeElementCount (shapeInfo, &count);

        if (shapesOut != nullptr)
        {
            size_t rank = 0;
            api->GetDimensionsCount (shapeInfo, &rank);
            std::vector<int64_t> dims (rank, 0);
            api->GetDimensions (shapeInfo, dims.data(), rank);
            (*shapesOut)[(size_t) i] = std::move (dims);
        }

        api->ReleaseTensorTypeAndShapeInfo (shapeInfo);

        float* raw = nullptr;
        api->GetTensorMutableData (outputs[(size_t) i], (void**) &raw);
        out[(size_t) i].assign (raw, raw + count);

        api->ReleaseValue (outputs[(size_t) i]);
    }

    return true;
}

namespace
{

OrtSession& lazyModel (OrtSession& slot, const char* fileName, bool& tried)
{
    if (tried)
        return slot;

    tried = true;

    const std::string path = modelFile (fileName);
    if (path.empty())
    {
        slot.markUnavailable (std::string ("model file missing: ") + fileName);
        return slot;
    }

    std::string error;
    slot.open (path, error);
    return slot;
}

} // namespace

OrtSession& basicPitchSession()
{
    static OrtSession session;
    static bool tried = false;
    return lazyModel (session, kBasicPitchModel, tried);
}

} // namespace ostr
