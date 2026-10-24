//  Posteriorgram -> notes.
//
//  Two decoders live behind one function, and the difference between them is
//  the whole reason this feature was rewritten:
//
//    official   a note exists only if the ONSET posterior crosses 0.5 near its
//               head.  Correct for a plucked string, fatal for anything
//               sustained: on 18 sustained 220 Hz files the note posterior sits
//               at 0.64-0.84 while the onset posterior sits at 0.09-0.22, so
//               the model reports "0 notes" on material it hears perfectly.
//    extended   accept a sustained run without an onset; use the onset only to
//               sharpen the start when one is present.
//
//  The extended decoder recovers 18/18 on that set (official: 7/18).  It is the
//  default here, and `requireOnset` keeps the official behaviour reachable
//  because a probe still needs to reproduce the old numbers.
#pragma once

#include "BasicPitch.h"

#include <vector>

namespace ostr
{

struct DecodeParams
{
    float frameThreshold = 0.3f;    // note posterior, same as the reference
    float onsetThreshold = 0.5f;    // onset posterior, same as the reference
    int   minFrames      = 11;      // 0.1277 s at 86.1328 fps
    bool  requireOnset   = false;   // true = official behaviour, drops sustained runs
};

struct NoteEvent
{
    double onset    = 0.0;          // seconds from the start of the file
    double duration = 0.0;          // seconds
    int    pitch    = 60;           // MIDI note number
    float  velocity = 0.8f;         // mean note posterior over the run
    bool   hadOnset = false;        // whether an onset sharpened the start

    double end() const noexcept { return onset + duration; }
};

bool decodeNotes (const Posteriorgram& pg, const DecodeParams& params, std::vector<NoteEvent>& out);

/** The default params, so callers do not repeat the numbers. */
DecodeParams defaultDecodeParams();

} // namespace ostr
