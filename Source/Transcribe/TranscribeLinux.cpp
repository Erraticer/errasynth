// Linux has no native ONNX session loader yet. Never modify the caller's roll.
#include "TranscribeEngine.h"

namespace ostr
{
EngineResult transcribeInto (const std::string&, errasynth::NotePattern&, const EngineParams&)
{
    EngineResult result;
    result.error = "Audio transcription is unavailable in this Linux build (no native ONNX runtime).";
    return result;
}
} // namespace ostr
