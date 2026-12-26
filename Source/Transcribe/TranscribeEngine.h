//  The engine: one audio file in, notes on the piano roll out.
//
//  What this deliberately does NOT do, and why (all decided in
//  _notes/docs/HANDOFF_TRANSCRIBE.md §1):
//
//    * no MIDI file export — the roll is the product, and an exported .mid
//      would lose the pitch-bend contour we are not writing anyway
//    * no monophonic mode — a second pass over the same posterior is a P2
//      question, not a P1 one
//    * no work on the audio thread — this allocates, decodes and runs ONNX;
//      it belongs to a service thread and it writes the roll on the message
//      thread
//
//  Placement is at the source's own tempo: a note 0.5 s into the file lands
//  0.5 s into the pattern, and whatever crosses two bars is dropped and
//  counted.  Stretching the clip to fill two bars was the alternative and it
//  was rejected — a one-bar phrase stretched over four bars is a wrong answer
//  that looks like a right one.
#pragma once

#include "NoteDecoder.h"
#include "NotePattern.h"

#include <string>
#include <vector>

namespace ostr
{

struct EngineParams
{
    double bpm = 120.0;             // the transport tempo the ticks are relative to
    double startSeconds = 0.0;      // where the segment being transcribed begins
    double maxSourceSeconds = 0.0;  // 0 = the current roll capacity in seconds
    bool   mergeHarmonics = true;   // see mergeHarmonicFamilies() in the .cpp
    DecodeParams decode;
};

struct EngineResult
{
    bool ok = false;
    std::string error;

    int    noteCount     = 0;       // notes actually placed on the roll
    int    droppedOver   = 0;       // notes that fell past the roll limit
    int    droppedFull   = 0;       // notes the roll had no room for (kMaxNotes)
    int    frames        = 0;       // posterior frames the model produced
    double startSeconds  = 0.0;     // where reading actually began (clamped)
    double sourceSeconds = 0.0;     // audio actually fed to the model
    bool   truncated     = false;   // the file was longer than maxSourceSeconds
    double elapsedMs     = 0.0;

    std::vector<errasynth::Note> placed;    // tick coordinates, for the report
};

/**
    Reads `path`, transcribes it, and writes the result into `pattern`.

    The pattern is NOT cleared: this appends, so a second call on a busy roll
    fills the remaining room and reports the overflow.  Clearing is the caller's
    decision, which is why `pattern` is taken by reference rather than returned.
*/
EngineResult transcribeInto (const std::string& path,
                             errasynth::NotePattern& pattern,
                             const EngineParams& params);

} // namespace ostr
