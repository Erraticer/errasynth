// The transcription command family: audio file in, notes on the piano roll.
//
// One command, `transcribe`, and it is the P1 deliverable described in
// _notes/docs/HANDOFF_TRANSCRIBE.md. It exists as its own family because it is the
// only command that both reads a file from disk and writes the roll, and
// because the time it takes is unbounded by control-port standards: 30 s of
// audio costs ~0.2 s of CPU here, but a 3-minute file is a different story, so
// callers get a timeout rather than a hung socket.
//
// Threading, which is the whole design:
//
//   1. the socket thread reads and transcribes into a *local* NotePattern, so
//      the ONNX call never touches the editor's document;
//   2. only the finished notes cross to the message thread, through
//      onMessageThread, exactly like every other pattern mutation.
//
// A second reason for the local pattern: place() rejects duplicates, and a
// failed placement must be counted rather than silently skipped. Doing it on a
// scratch pattern means the roll is mutated once, atomically, at the end.

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"
#include "NotePattern.h"
#include "Transcribe/TranscribeEngine.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace errasynth_control;

namespace
{

std::string noteName (int pitch)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    if (pitch < 0 || pitch > 127)
        return "?";

    return std::string (names[pitch % 12]) + std::to_string (pitch / 12 - 1);
}

} // namespace

juce::String ControlServer::handleTranscribe (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());
    if (cmd != "transcribe")
        return {};

    try
    {
        const std::string path = request.value ("path", std::string());

        if (path.empty())
            return fail ("path is required");

        ostr::EngineParams params;

        if (request.count ("bpm") && request["bpm"].is_number())
            params.bpm = request["bpm"].get<double>();

        if (request.count ("maxSeconds") && request["maxSeconds"].is_number())
            params.maxSourceSeconds = request["maxSeconds"].get<double>();

        //  Where the segment starts.  Not used by the page in P1 (it always
        //  sends its selection) but the acceptance probes need it to show that
        //  a selection really moves the read window instead of just changing
        //  its length.
        if (request.count ("startSeconds") && request["startSeconds"].is_number())
            params.startSeconds = request["startSeconds"].get<double>();

        //  Left at 0 by default, which means "exactly the two bars the roll can
        //  hold": decoding 30 s only to drop 169 of the notes is both slower and
        //  a worse answer than not reading them.

        //  Optional decoder overrides. Exposed because the acceptance probes
        //  have to reproduce the official (onset-required) numbers as well as
        //  the extended ones, and that is a flag, not a second command.
        if (request.count ("mergeHarmonics") && request["mergeHarmonics"].is_boolean())
            params.mergeHarmonics = request["mergeHarmonics"].get<bool>();
        if (request.count ("requireOnset") && request["requireOnset"].is_boolean())
            params.decode.requireOnset = request["requireOnset"].get<bool>();

        if (request.count ("frameThreshold") && request["frameThreshold"].is_number())
            params.decode.frameThreshold = (float) request["frameThreshold"].get<double>();

        if (request.count ("onsetThreshold") && request["onsetThreshold"].is_number())
            params.decode.onsetThreshold = (float) request["onsetThreshold"].get<double>();

        //  ---- 1. transcribe into a scratch pattern (socket thread) ----------
        errasynth::NotePattern scratch;
        scratch.clear();

        const ostr::EngineResult result = ostr::transcribeInto (path, scratch, params);

        if (! result.ok)
            return fail (result.error);

        //  ---- 2. move the notes onto the real roll (message thread) ---------
        const bool clearFirst = request.value ("clear", true);
        const int  placedCount = scratch.count;

        std::vector<errasynth::Note> pending (scratch.notes, scratch.notes + placedCount);

        int droppedFull = result.droppedFull;
        int placedLength = 0;

        if (! onMessageThread ([this, &pending, clearFirst, &droppedFull, &placedLength]
            {
                auto& pattern = processor.notePattern();

                if (clearFirst)
                {
                    processor.noteSequencer().requestAllNotesOff();
                    pattern.clear();
                }

                for (const auto& note : pending)
                {
                    if (! pattern.place (note))
                        ++droppedFull;
                }

                //  Same reason as the page: the notes land at the material's own
                //  seconds, so the pattern has to grow with them or the tail is
                //  dropped by normalise() on the next save-and-reopen.
                pattern.growToFitNotes();

                placedLength = pattern.length;

                processor.notePatternChanged();
            }))
        {
            return fail ("pattern write timed out");
        }

        //  ---- 3. report -----------------------------------------------------
        Json b;

        b["notes"]        = placedCount - (droppedFull - result.droppedFull);
        b["droppedOver"]  = result.droppedOver;
        b["droppedFull"]  = droppedFull;
        b["frames"]       = result.frames;
        b["startSeconds"] = result.startSeconds;
        b["sourceSeconds"] = result.sourceSeconds;
        b["truncated"]    = result.truncated;
        b["elapsedMs"]    = result.elapsedMs;
        b["bpm"]          = params.bpm;
        b["cleared"]      = clearFirst;

        //  How long the roll now is, in ticks. The transcription decides it (the
        //  notes land at the material's own seconds, so the pattern grows to
        //  hold them), and a caller that wants to reason about "did the whole
        //  selection land" needs it without a second round trip on `pattern
        //  get` - the same reason `preview` is here.
        b["lengthTicks"]  = placedLength;

        if (! pending.empty())
        {
            int lo = 127;
            int hi = 0;

            for (const auto& note : pending)
            {
                lo = std::min (lo, note.pitch);
                hi = std::max (hi, note.pitch);
            }

            b["range"] = noteName (lo) + "-" + noteName (hi);
        }
        else
        {
            b["range"] = "-";
        }

        //  A handful of notes so a caller can sanity-check the decode without a
        //  second round trip on `pattern get`. Capped: the whole point of the
        //  roll is that it is the product, this is a preview.
        Json notes = Json::array();
        const size_t cap = std::min<size_t> (pending.size(), 32);

        for (size_t i = 0; i < cap; ++i)
        {
            Json n;
            n["start"]    = pending[i].start;
            n["length"]   = pending[i].length;
            n["pitch"]    = pending[i].pitch;
            n["note"]     = noteName (pending[i].pitch);
            n["velocity"] = pending[i].velocity;
            notes.push_back (n);
        }

        b["preview"] = notes;

        return reply (b, envelope);
    }
    catch (const std::exception& e)
    {
        return fail (std::string ("transcribe failed: ") + e.what());
    }
}
