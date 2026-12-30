// The piano roll's control-port command family: read, replace, clear, load and
// export the note pattern.
//
// One of the control server's command families. The router in ControlServer.cpp
// decides when it is asked; the helpers it calls (reply / fail, stringArrayJson)
// are shared through ControlServerInternal.h. This one is shaped like
// ControlServer_Note.cpp except for one thing, and that thing is the whole
// reason it is not a two-line file:
//
//   The pattern is the *message* thread's document. The editor edits it and
//   reads it on the message thread, and so it must be written from the message
//   thread - a write from this socket thread would race the editor's 30 Hz poll
//   over the same notes. Every mutation below is therefore marshalled through
//   MessageManager::callAsync and waited on, which is exactly what
//   ControlServer_Preset.cpp does for a preset load and for the same reason.
//
// Reads go straight through, as they do for every other family: the editor only
// ever reads the pattern on its own timer, so a concurrent read is not a race.

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"
#include "NotePattern.h"
#include "NoteSequencer.h"

#include <string>

using namespace errasynth_control;

namespace
{
    // A pattern as a client sees it. One author for the shape, so `get`, `set`,
    // `clear` and `load` cannot answer with four slightly different objects.
    //
    // Positions and lengths are in *ticks*, 96 to the quarter note, and the
    // reply says so twice (`ppq` and `units`) so a client never has to guess
    // which it got. `lengthSteps` is the same number in sixteenths, for a human
    // or a model that thinks in the grid rather than in the resolution.
    //
    // `data` is the serialised form itself - the same string the host's state
    // blob carries - and it is here on purpose: it is what makes the pattern
    // round-trippable from outside the plugin, so `pattern load data=<that>`
    // puts back exactly what `pattern get` handed out. A test that wants to
    // prove the serialiser and the parser agree needs nothing else.
    Json patternView (const errasynth::NotePattern& p)
    {
        Json b;
        b["ppq"]         = errasynth::NotePattern::kPpq;
        b["lengthTicks"] = p.clampedLength();
        b["lengthSteps"] = p.lengthSteps();
        b["swing"]       = p.clampedSwing();
        b["count"]       = p.count;
        b["units"]       = "ticks";
        //  Per-request accounting, filled in by `set` below; 0 for the other
        //  actions so every reply has the same shape.
        b["droppedOver"] = 0;
        b["droppedFull"] = 0;

        Json notes = Json::array();
        for (int i = 0; i < p.count; ++i)
        {
            const auto& n = p.notes[i];
            notes.push_back (Json { { "start",    n.start    },
                                    { "pitch",    n.pitch    },
                                    { "velocity", n.velocity },
                                    { "length",   n.length   } });
        }
        if (p.wheel.count) b["cc1Count"] = p.wheel.count;
        b["notes"] = notes;
        b["data"]  = p.toString();
        return b;
    }

    // Build a pattern from the request without touching the processor - it is a
    // pure value until the marshalled assign below, which is what lets all the
    // clamping happen here rather than inside a message-thread lambda.
    //
    // A note may be an object ({"start":24,"pitch":60,...}) or an array
    // ([start, pitch, velocity, length]), because both are natural to write and
    // refusing one of them would be a rule about JSON rather than about music.
    // Anything unreadable is skipped, not guessed at.
    //
    // The unit is the request's to choose, and it says so with `units`:
    //
    //   "ticks"  what the data speaks, 96 to the quarter note. What `get`
    //            returns, so its output can be fed straight back in.
    //   "steps"  the default, because it is what every client written before the
    //            tick model sends and what a person means by "step 4". A step is
    //            a sixteenth, 24 ticks.
    //
    // Inside an object the *names* also carry a unit, so the two can be mixed:
    // `step` and `steps` are always steps whatever `units` says, and `start` and
    // `length` follow `units`. `start` wins over `step`, `length` over `steps`,
    // so feeding a reply of `get` back in is exact rather than approximate.
    // What `set` had to discard. A request that asks for more than the pattern
    // can hold used to lose notes without saying so: the caller saw a smaller
    // `count` and had to work out why. These two counts name the reason.
    struct FillReport
    {
        int droppedOver = 0;   // start at or past the final pattern length
        int droppedFull = 0;   // no room left (kMaxNotes)
    };

    FillReport fillFromRequest (const Json& request, errasynth::NotePattern& p)
    {
        using NP = errasynth::NotePattern;
        FillReport report;

        const bool inSteps = (request.value ("units", std::string ("steps")) != "ticks");
        const int  unit    = inSteps ? NP::kTicksPerStep : 1;

        p.clear();
        const bool lengthGiven = request.count ("length") > 0;
        p.length = juce::jlimit (1, NP::kMaxTicks,
                                 (int) request.value ("length", NP::kDefaultSteps * NP::kTicksPerStep / unit) * unit);
        p.swing  = (float) juce::jlimit (0.0, 1.0, (double) request.value ("swing", 0.0));

        if (! request.count ("notes") || ! request["notes"].is_array())
            return report;

        for (const auto& n : request["notes"])
        {
            errasynth::Note note;
            if (n.is_array() && n.size() >= 2)
            {
                note.start    = n[0].get<int>() * unit;
                note.pitch    = n[1].get<int>();
                note.velocity = n.size() >= 3 ? n[2].get<float>() : 0.8f;
                note.length   = (n.size() >= 4 ? n[3].get<int>() : 1) * unit;
            }
            else if (n.is_object())
            {
                note.start  = n.count ("start")
                                  ? n.value ("start", 0) * unit
                                  : n.value ("step",  0) * NP::kTicksPerStep;
                note.pitch    = n.value ("pitch", 60);
                note.velocity = n.value ("velocity", 0.8f);
                note.length   = n.count ("length")
                                  ? n.value ("length", 1) * unit
                                  : n.value ("steps",  1) * NP::kTicksPerStep;
            }
            else
            {
                continue;
            }

            // place() sanitises; normalise() below drops dups. A false here
            // means the pattern is full, not that the note was malformed.
            if (! p.place (note))
                ++report.droppedFull;
        }

        //  No `length` in the request: the notes themselves say how long the
        //  pattern has to be. A fresh default is four bars, and a caller that
        //  writes eight bars of notes without saying `length` used to lose the
        //  last four in normalise() - silently. An empty pattern still keeps
        //  the default length; growToFitNotes() only grows.
        if (! lengthGiven)
            p.growToFitNotes();

        //  Notes at or past the final length are what normalise() will drop.
        //  Count them before it does, so the reply can say how many.
        const int finalLength = p.clampedLength();
        for (int i = 0; i < p.count; ++i)
            if (NP::sanitised (p.notes[i]).start >= finalLength)
                ++report.droppedOver;

        p.normalise();
        return report;
    }
}

juce::String ControlServer::handlePattern (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());
    if (cmd != "pattern")
        return {};

    // Everything below reads numbers out of a JSON document a client wrote, so
    // a wrong type is a client mistake rather than a bug here - and the reply
    // should say so instead of taking the socket thread down with it.
    try
    {
        const std::string action = request.value ("action", std::string ("get"));

        // ---- get ------------------------------------------------------------
        if (action == "get")
        {
            Json b;
            {
                // Read on the message thread as well: it costs nothing and makes
                // "the pattern a client sees" the same object the editor paints,
                // never a torn one.
                if (! onMessageThread ([this, &b] {
                    const auto& p = processor.notePattern();
                    b = patternView (p);
                   #if ! ERRA_FX_ONLY
                    // Summaries only. DEMO is not the editable PROJECT pattern.
                    const auto host = processor.uiBpm();
                    const auto bpm = host > 0. ? host : processor.internalBpm();
                    auto& sources = b["performanceSources"];
                    if (p.count > 0)
                        sources["project"] = Json {{"notes", p.count}, {"cc1", p.wheel.count}, {"bpm", bpm},
                            {"seconds", 60. * p.ticksToPpq (p.clampedLength()) / bpm}};
                    if (const auto demo = processor.presetDemo())
                        sources["demo"] = Json {{"notes", demo->pattern.count}, {"cc1", demo->modWheelCount},
                            {"bpm", demo->bpm}, {"seconds", demo->seconds}};
                    if (sources.is_null()) sources = Json::object();
                   #endif
                }))
                    return fail ("pattern read timed out");
            }
            return reply (b, envelope);
        }

        // ---- clear ----------------------------------------------------------
        if (action == "clear")
        {
            Json b;
            if (! onMessageThread ([this, &b]
                {
                    // Silence first: a note already sounding would otherwise ring
                    // out after the pattern had been emptied.
                    processor.noteSequencer().requestAllNotesOff();
                    processor.notePattern().clear();
                    processor.notePatternChanged();
                    b = patternView (processor.notePattern());
                }))
                return fail ("pattern clear timed out");
            return reply (b, envelope);
        }

        // ---- set (replace) --------------------------------------------------
        if (action == "set")
        {
            // The request's own fields win over the live pattern: `set` is a
            // replace, not a merge, so `length` and `swing` omitted mean their
            // defaults rather than "whatever was there".
            errasynth::NotePattern p;
            const FillReport fill = fillFromRequest (request, p);
            // Preserve expression on note edits. Clear and serialized load
            // are the explicit whole-pattern replacement paths.

            Json b;
            bool conflict = false;
            if (! onMessageThread ([this, &p, &b, &conflict]
                {
                    p.wheel = processor.notePattern().wheel;
                    if (! p.wheel.fits (p.clampedLength() * p.wheelScale)) { conflict = true; return; }
                    processor.setNotePattern (p);
                    b = patternView (processor.notePattern());
                }))
                return fail ("pattern set timed out");
            if (conflict) return fail ("Loop would truncate PROJECT CC1. Clear CC1 first or keep the loop length.");
            b["droppedOver"] = fill.droppedOver;
            b["droppedFull"] = fill.droppedFull;
            return reply (b, envelope);
        }

        // ---- load (the serialised form) -------------------------------------
        //  The inverse of the `data` field `get` returns. Kept separate from
        //  `set` because it is the one path that exercises the parser, and a
        //  test that wants to prove a save/load round trip should not have to
        //  reconstruct the string by hand.
        if (action == "load")
        {
            const std::string data = request.value ("data", std::string());
            if (data.empty())
                return fail ("load needs 'data'");

            bool wheelOk = false;
            errasynth::NotePattern p = errasynth::NotePattern::fromString (data, &wheelOk);
            if (! wheelOk) return fail ("Invalid or unsupported PROJECT CC1 data.");

            Json b;
            if (! onMessageThread ([this, &p, &b]
                {
                    processor.setNotePattern (p);
                    b = patternView (processor.notePattern());
                }))
                return fail ("pattern load timed out");
            return reply (b, envelope);
        }

        // ---- export ---------------------------------------------------------
        //  Writes one pass of the pattern as a .mid under MIDI\. The file
        //  the *user* drags out and the file an agent asks for come from the same
        //  writer and the same naming rule (NoteSequencer.h), so they cannot
        //  differ - which is the whole of what "sync to the DAW" means here
        //  (ADR-1: no plugin can write notes into a host's own arrangement).
        if (action == "export")
        {
            juce::File   out;
            juce::String whyNot;

            if (! onMessageThread ([this, &out, &whyNot]
                {
                    auto dir = ErraSynthAudioProcessor::generatedMidiDir();
                    if (! dir.isDirectory() && dir.createDirectory().failed())
                    {
                        whyNot = "could not create " + dir.getFullPathName();
                        return;
                    }
                    const juce::File f = errasynth::patternMidiFile (dir);
                    if (errasynth::writePatternMidi (processor.notePattern(), f, whyNot))
                        out = f;
                }))
                return fail ("pattern export timed out");

            if (! out.existsAsFile())
                return fail ("could not export the pattern: " + whyNot);

            Json b;
            b["file"]  = out.getFullPathName().toStdString();
            b["bytes"] = (int) out.getSize();
            return reply (b, envelope);
        }

        return fail ("unknown pattern action: " + juce::String (action));
    }
    catch (const std::exception& e)
    {
        return fail (juce::String ("bad pattern request: ") + e.what());
    }
}
