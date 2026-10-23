#pragma once
// The on-disk container for a saved wavetable.
//
// Why this exists
// ---------------
// A wavetable is saved through the engine's own serialiser
// (`WavetableCreator::stateToJson`), whose output IS vital's file format: a bare
// JSON object with `groups` / `components` / `name` / `version`.  Until this
// header, that object was written straight to `<name>.vitaltable`, which put
// three things on the user's disk that are not ours to own:
//
//   1. the extension named another product;
//   2. `version` carried the sentinel "99999.9.9" that ProjectInfo::versionString
//      has to hold so presets are never rejected as "newer than this build";
//   3. there was nowhere to record anything *about* the table - which file it was
//      built from, at what f0, with how many frames.
//
// So a saved table is now an envelope: our own identity, our own metadata, and
// the engine's object verbatim inside `wavetable`.  Nothing about the engine
// changes - `jsonToState` still receives exactly what `stateToJson` produced.
//
// What still has to stay vital-shaped
// -----------------------------------
// The inner object.  Its `groups`/`components` are vital's component model
// (Wave Source, Phase Modifier, Wave Warp ...), and the engine constructs those
// by name.  Wrapping is the most that can be done without replacing the engine's
// serialiser; replacing it buys nothing today.
//
// The vendored nlohmann is older than 3.6, so `contains()` is not available;
// `count()` is the equivalent here (it returns 0 for a non-object, which is the
// answer we want for a malformed document).
//
// Reading stays permissive on purpose: files written before this change
// (`.vitaltable`), and tables downloaded from the Vital or Serum libraries, are
// bare JSON with a `groups` array and are accepted as-is.  Only writing moved.

#include <juce_core/juce_core.h>
#include <utility>                     // std::move
#include "json/json.h"
#include "erra_build_stamp.h"          // ERRA_VERSION: the generator version

namespace errawt
{
    inline constexpr const char* kExtension = ".errawt";
    inline constexpr const char* kFormatId  = "errasynth.wavetable";
    inline constexpr int         kFormatVersion = 1;

    // What the inner object's `version` says.
    //
    // It cannot simply be dropped: vital's `updateJson` defaults to "0.0.0" when
    // the field is missing, which runs *every* migration branch - and the oldest
    // one reads `type` as an integer, so a modern table (where `type` is a name
    // like "Wave Source") throws.  It also cannot stay "99999.9.9", which is what
    // this header is trying to get off the disk.
    //
    // 1.0.0 is above every migration threshold in updateJson (the highest is
    // 0.7.7), so all of them are skipped - the same effect the sentinel had, with
    // a number that means "format revision" to a reader instead of a hack.
    inline constexpr const char* kEngineFormatVersion = "1.0.0";


    inline juce::String extensionWithDot()
    {
        return juce::String (kExtension);
    }

    // True for a file whose contents are a JSON document this code can read:
    // our envelope, or a bare vital table (which includes every `.vitaltable`).
    inline bool isJsonTableExtension (const juce::File& file)
    {
        return file.hasFileExtension (kExtension) || file.hasFileExtension (".vitaltable");
    }

    // The pattern for findChildFiles / FileChooser: everything loadTable accepts.
    inline const char* pickerPattern()
    {
        return "*.errawt;*.vitaltable;*.wav";
    }


    // ---- write ---------------------------------------------------------------
    //
    // `state` is `creator->stateToJson()` untouched apart from `version`.  Named
    // parameters are filled only when the engine left them empty, so a table the
    // user has named keeps its name and does not get ours stamped over it.
    inline nlohmann::json wrapForSave (nlohmann::json state,
                                       const juce::String& fallbackName,
                                       nlohmann::json source = nlohmann::json::object())
    {
        if (! state.is_object())
            state = nlohmann::json::object();

        state["version"] = kEngineFormatVersion;

        const bool nameEmpty = ! state.count ("name")
                               || ! state["name"].is_string()
                               || state["name"].get<std::string>().empty();
        if (nameEmpty)
            state["name"] = fallbackName.toStdString();

        const bool authorEmpty = ! state.count ("author")
                                 || ! state["author"].is_string()
                                 || state["author"].get<std::string>().empty();
        if (authorEmpty)
            state["author"] = "ErraSynth";

        nlohmann::json doc;
        doc["format"]        = kFormatId;
        doc["formatVersion"] = kFormatVersion;
        doc["generator"]     = { { "name", "ErraSynth" }, { "version", ERRA_VERSION } };
        doc["created"]       = juce::Time::getCurrentTime()
                                   .toISO8601 (true).toStdString();
        // Where the table came from, when something knows.  Empty object on a
        // hand-drawn table; the sample->preset path fills it in.
        doc["source"]        = std::move (source);
        doc["wavetable"]     = std::move (state);
        return doc;
    }


    // ---- write to the library ------------------------------------------------
    //
    // Writes `state` into `dir` as `<name>.errawt` and returns the file, or a
    // default File() when nothing was written.
    //
    // Never overwrites. There is no name field and no overwrite prompt on this
    // path, so silently replacing a library entry is a way to lose work that
    // cannot be undone; a collision takes the next free suffix instead and the
    // caller traces which one landed. That rule used to live in the UI only -
    // it is here so the control port and the picture's menu cannot drift apart.
    inline juce::File writeTable (const juce::File& dir,
                                  const juce::String& tableName,
                                  nlohmann::json state,
                                  nlohmann::json source = nlohmann::json::object())
    {
        if (! dir.isDirectory())
            dir.createDirectory();

        juce::String stem = tableName.trim();
        if (stem.isEmpty())
            stem = "Untitled";
        // The name is also what the library shows and the frame bar prints, so
        // it may not be able to name a folder or a sibling.
        stem = juce::File::createLegalFileName (stem);

        juce::File file = dir.getChildFile (stem).withFileExtension (kExtension);
        for (int n = 2; file.existsAsFile() && n < 1000; ++n)
            file = dir.getChildFile (stem + " " + juce::String (n))
                       .withFileExtension (kExtension);

        if (! file.replaceWithText (juce::String (
                wrapForSave (std::move (state), stem, std::move (source)).dump())))
            return {};

        return file;
    }


    // ---- read ----------------------------------------------------------------
    //
    // Accepts the envelope, a bare vital table, and returns the engine object in
    // `out`.  Returns false when the document is neither - the caller then
    // reports "not a valid <extension>" rather than handing rubbish to the
    // engine, which would throw partway through a state load.
    inline bool unwrapOnLoad (const nlohmann::json& doc, nlohmann::json& out)
    {
        if (! doc.is_object())
            return false;

        if (doc.count ("format") && doc["format"].is_string()
            && doc["format"].get<std::string>() == kFormatId)
        {
            auto it = doc.find ("wavetable");
            if (it == doc.end() || ! it->is_object())
                return false;
            out = *it;
        }
        else if (doc.count ("groups"))
        {
            out = doc;                    // bare vital table: .vitaltable, or a
                                          // table from the Vital/Serum libraries
        }
        else
        {
            return false;
        }

        // A file from elsewhere may carry an integer, a missing field, or a
        // pre-0.7.7 string - and the missing case throws inside updateJson.
        // Normalising to the safe value keeps every caller free of that.
        if (! out.count ("version") || ! out["version"].is_string())
            out["version"] = kEngineFormatVersion;

        return out.count ("groups");
    }


    // The human-readable name of a loaded document, for the library listing and
    // the load reply.  Reads the envelope's inner object, so it works for both
    // shapes and does not have to care which one it was given.
    inline juce::String tableNameOf (const nlohmann::json& doc)
    {
        nlohmann::json state;
        if (! unwrapOnLoad (doc, state))
            return {};
        if (! state.count ("name") || ! state["name"].is_string())
            return {};
        return juce::String (state["name"].get<std::string>());
    }
}
