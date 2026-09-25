#pragma once
#include <juce_core/juce_core.h>

#include <vector>

// What an import could not carry over, grouped by how much it costs.
//
// The converter already records this, in three places on the processor:
//
//   lastImportNotes    one sentence per compromise, e.g.
//                      "approximation: filter 'Wsp' -> Wasp-style dirty
//                       low-pass rendered by Vital's Dirty 12 dB"
//   lastImportDropped  parameter names with no Vital home
//   lastImportMissing  external wavetable / sample references that did not resolve
//
// Until now the only reader was the control port, and the editor wrote a count
// and called all of it "unsupported" - which is wrong for four of the five kinds
// and tells the user nothing about what actually changed.
//
// The vocabulary is not invented here.  A note's first word, up to the colon, is
// the kind, and the kinds come from the converter's own tables: SerumTables.h's
// filter targets carry a `fidelity` field whose values are exactly
// "exact" / "approximation" / "character" / "unsupported", and
// Serum2Converter.h emits a note only when the fidelity is not "exact" (an
// "exact" target's note string is empty).  Measured over that table: 45
// approximation, 14 character, 4 unsupported, 21 exact.
//
// Two more kinds exist only at run time: "conflict" (the engine holds one
// instance per effect, so a preset that asks for two of something loses one) and
// "unknown" (something in the preset the converter does not recognise at all).
//
// The split a user cares about is not five kinds, it is two outcomes: things that
// are GONE and things that are merely DIFFERENT.  A dropped modulation route
// changes the sound silently, which is worth saying out loud; a filter that is a
// different flavour of low-pass usually is not.  So the report sorts on that, and
// the panel folds the "different" groups away until asked.

namespace importreport
{
    enum class Severity
    {
        none,      // nothing to report
        minor,     // the mapping is not exact, but something was mapped
        major      // the mapping lost something
    };

    struct Group
    {
        juce::String title;
        Severity severity = Severity::minor;
        bool openByDefault = false;
        std::vector<juce::String> items;
    };

    struct Report
    {
        // Fixed size and order (kNumGroups), empty groups included, so a caller
        // can index by GroupId instead of searching by title.
        std::vector<Group> groups;
        int total = 0;
        int majorCount = 0;
        Severity worst = Severity::none;

        bool empty() const { return total == 0; }
    };

    // Fixed order, most severe first: the panel opens the leading groups and
    // folds the trailing ones, so the order IS the presentation.
    enum GroupId
    {
        kUnsupported = 0,
        kConflict,
        kUnknown,
        kMissing,
        kDropped,
        kApproximation,
        kCharacter,
        kOther,
        kNumGroups
    };

    // "resource-conflict" is the older spelling of the same thing, and both are
    // in the tree; the difference is not worth surfacing, so they share a group.
    inline int groupFor (const juce::String& kind)
    {
        if (kind == "unsupported")                              return kUnsupported;
        if (kind == "conflict" || kind == "resource-conflict")  return kConflict;
        if (kind == "unknown")                                  return kUnknown;
        if (kind == "approximation")                            return kApproximation;
        if (kind == "character")                                return kCharacter;
        return kOther;
    }

    inline juce::String kindOf (const juce::String& note)
    {
        const int colon = note.indexOfChar (':');
        if (colon <= 0)
            return {};
        return note.substring (0, colon).trim().toLowerCase();
    }

    // The group title already says the kind, so repeating it on every line is
    // noise - and on a narrow panel it is the difference between reading the
    // reason and reading "approximation: oscill...".
    inline juce::String textOf (const juce::String& note)
    {
        const int colon = note.indexOfChar (':');
        if (colon <= 0)
            return note.trim();
        return note.substring (colon + 1).trim();
    }

    inline Report build (const std::vector<juce::String>& notes,
                         const std::vector<juce::String>& dropped,
                         const std::vector<juce::String>& missing)
    {
        Report report;
        report.groups.resize (kNumGroups);

        static const char* const titles[kNumGroups] = {
            "UNSUPPORTED", "CONFLICT", "UNKNOWN", "MISSING SAMPLE",
            "DROPPED SETTING", "APPROXIMATION", "CHARACTER", "OTHER"
        };

        for (int i = 0; i < kNumGroups; ++i)
        {
            report.groups[i].title = titles[i];
            // Up to and including kDropped, something is gone. After that,
            // something is there but different. kOther is unknown, so it goes
            // with the severe half - an unrecognised note is not a small one.
            const bool losesSomething = (i <= kDropped) || (i == kOther);
            report.groups[i].severity = losesSomething ? Severity::major : Severity::minor;
            report.groups[i].openByDefault = losesSomething;
        }

        for (const auto& note : notes)
        {
            if (note.trim().isEmpty())
                continue;
            report.groups[groupFor (kindOf (note))].items.push_back (textOf (note));
        }
        for (const auto& d : dropped)
            if (d.trim().isNotEmpty())
                report.groups[kDropped].items.push_back (d);
        for (const auto& m : missing)
            if (m.trim().isNotEmpty())
                report.groups[kMissing].items.push_back (m);

        for (const auto& g : report.groups)
        {
            if (g.items.empty())
                continue;
            report.total += (int) g.items.size();
            if (g.severity == Severity::major)
            {
                report.majorCount += (int) g.items.size();
                report.worst = Severity::major;
            }
            else if (report.worst == Severity::none)
            {
                report.worst = Severity::minor;
            }
        }

        return report;
    }
}
