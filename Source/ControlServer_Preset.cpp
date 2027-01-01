// // Loading and saving: import (.errasynth / .fxp / .SerumPreset / .vital), save
// (the live state out as .vital / .errasynth / Serum 1 .fxp), and
// the current preset name.
//
// One of the control server's command families. This used to be a section of a
// single dispatch() that held every command in one 1400-line body; it now lives
// in its own translation unit, and the router in ControlServer.cpp decides when
// it is asked. The helpers it calls (resolveControlName, writeControl, ...) are
// shared through ControlServerInternal.h.

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"
#include "ui/UiSettings.h"           // the editor preferences (settings command)

#include "FxpImporter.h"             // the library command reads foreign presets
#include "FxpVitalConverter.h"       // .wav -> vital wavetable JSON for loads
#include "FxBridge.h"                // the generate command's HTTP worker
#include "ui/AiPage.h"               // withDurationClause: one author for the wording
#include "Serum2Importer.h"          // serum 2's fxp shell

#include <map>                       // the per-style tally in `preset list`
#include "SerumTables.h"

#include "synth_parameters.h"
#include "synth_types.h"
#include "sound_engine.h"
#include "synth_gui_interface.h"

#include <algorithm>
#include <cmath>
#if JUCE_MAC
 #include "MacPresetFiles.h"
#else
 #include <filesystem>
#endif
#include <cstdlib>
#include <cstring>

using namespace errasynth_control;

juce::String ControlServer::handlePreset (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    // Both path-based and library imports acknowledge the same commit.
    // Never block the message thread waiting for its own completion.
    auto loadOne = [this, &envelope] (const juce::File& file, auto makeReport) -> juce::String
    {
        // Both paths report on the message thread after the preset has landed.
        // Refresh the same REAPER controller as the editor before acknowledging
        // the import. Temporary imports during library scans must stay silent.
        auto report = [this, makeReport] (bool ok)
        {
            if (ok && processor.wrapperType == juce::AudioProcessor::wrapperType_VST3
                   && juce::PluginHostType().isReaper())
                processor.notifyEditorPresetLoaded();
            auto response = makeReport (ok);
            if (! ok && processor.presetWriteRefusedAt())
            {
                const auto reason = processor.presetWriteReason().toStdString();
                response["error"] = reason;
                response["message"] = reason;
                response["code"] = "AUTOMATION_WRITING";
                for (auto field : { "notes", "dropped", "missing", "ambiguous" })
                    response.erase (field);
            }
            return response;
        };
        if (! juce::MessageManager::existsAndIsCurrentThread() && processor.canQueueSerum2 (file))
        {
            struct Pending
            {
                juce::WaitableEvent done;
                Json result;
                std::shared_ptr<std::atomic<bool>> claim = std::make_shared<std::atomic<bool>> (false);
            };
            auto pending = std::make_shared<Pending>();
            if (! onMessageThread ([this, file, pending, report]
            {
                processor.requestSerum2 (file, [pending, report] (bool ok, bool cancelled)
                {
                    try
                    {
                        if (! cancelled) pending->result = report (ok);
                    }
                    catch (...) {}
                    pending->done.signal();
                }, pending->claim);
            }, 30000)) return fail ("could not queue preset import");

            auto* thread = juce::Thread::getCurrentThread();
            const auto deadline = juce::Time::getMillisecondCounterHiRes() + 30000;
            while (! pending->done.wait (10))
            {
                if ((thread && thread->threadShouldExit()) || juce::Time::getMillisecondCounterHiRes() >= deadline)
                {
                    if (! pending->claim->exchange (true)) return fail ("preset import cancelled or timed out");
                    pending->done.wait(); // message thread already claimed the commit
                    break;
                }
            }
            if (pending->result.is_null()) return fail ("preset import superseded or cancelled");
            return reply (pending->result, envelope);
        }

        Json result;
        if (! onMessageThread ([&] { result = report (processor.importPreset (file)); }, 30000))
            return fail ("preset import failed or timed out");
        return reply (result, envelope);
    };

    // ---- preset ----
    if (cmd == "import")
    {
        const juce::String path (request.value ("path", std::string()));
        if (path.isEmpty())
            return fail ("missing 'path'");

        const juce::File file (path);
        if (! file.existsAsFile())
            return fail ("no such file: " + path);

        // Read the report in the same message-thread turn as publication.
        // Another connection may start an import immediately afterwards.
        auto report = [this, file] (bool okImport)
        {
            Json b;
            b["imported"] = okImport;
            b["file"] = file.getFileName().toStdString();
            b["message"] = processor.lastImportMessage.toStdString();
            b["notes"] = stringArrayJson (processor.lastImportNotes);
            b["dropped"] = stringArrayJson (processor.lastImportDropped);
            b["missing"] = stringArrayJson (processor.lastImportMissing);
            b["ambiguous"] = stringArrayJson (processor.lastImportAmbiguous);
            if (! okImport)
            {
                b["ok"] = false;
                b["error"] = b["message"];
            }
            return b;
        };

        return loadOne (file, report);
    }

    // The export side of "import": write the live state out in whichever
    // format the extension names (.vital / .errasynth / .fxp Serum 1). Same
    // message-thread marshalling, for the same reason - a save reads the
    // engine state the editor also reads.
    if (cmd == "save" || cmd == "saveSnapshot")
    {
        const juce::String path (request.value ("path", std::string()));
        if (path.isEmpty())
            return fail ("missing 'path'");

        // Every other command in this server either reads or writes a control
        // the user can see, hear and undo. This one replaces a file on disk,
        // and the path was chosen by whoever sent the request - so an existing
        // file is refused unless the caller said to replace it. The refusal
        // names the file, which is the whole of what a second attempt needs.
        const bool snapshot = cmd == "saveSnapshot";
        if (request.count ("nameFromFile") && (! snapshot || ! request.at ("nameFromFile").is_boolean()))
            return fail ("nameFromFile is a boolean for saveSnapshot only", "BAD_ARGUMENT");
        if (snapshot && (request.count ("overwrite") || request.count ("note")
                         || request.count ("author") || request.count ("style")
                         || ! juce::File (path).hasFileExtension ("errasynth")))
            return fail ("snapshot requires a fresh .errasynth path and no save options");

        bool overwrite = false;
        if (request.count ("overwrite"))
        {
            const Json& v = request["overwrite"];
            overwrite = v.is_boolean() ? v.get<bool>()
                                       : (v.is_number() && v.get<float>() != 0.0f);
        }

        juce::File file (path);
        juce::String ext = file.getFileExtension().toLowerCase();
        if (ext != ".vital" && ext != ".errasynth" && ext != ".fxp")
            file = file.withFileExtension ("vital");

        //  Checked on the resolved name, not the one that arrived: an extension
        //  the server adds itself is part of the answer, and checking before the
        //  append would refuse "mypatch" for having no extension at all.
        if (auto why = writePathProblem (file); why.isNotEmpty())
            return fail (why, "PATH_REFUSED");

        //  ---- what the file says about itself --------------------------------
        //  The engine has carried author / comments / style since it was Vital
        //  (synth_base.h: setAuthor / setComments / setStyle), and every one of
        //  them is written by both of our own formats. Nothing in the fork ever
        //  set them, so everything saved through here came out mute: the library
        //  on this machine is ten presets whose author, comments and style are
        //  all empty, which is also why a preset the AI made cannot be borrowed
        //  from later - there is nothing in it to read.
        //
        //  A save is the only moment that can fix this, because it is the only
        //  command that writes a preset. `import_preset` reads, `save` writes,
        //  and there is no third door.
        //
        //  These land on the *current patch*, not just the file - that is the
        //  point (a sound carries its own reason), but it means a note written
        //  here shows up in the next save of anything else in this session, the
        //  same way the preset name already did.
        const auto textArg = [&request] (const char* key, juce::String& out) -> int
        {
            if (request.count (key) == 0)
                return 0;                        // not asked for

            if (! request[key].is_string())
                return -1;                       // asked for, wrong type

            out = juce::String::fromUTF8 (request[key].get<std::string>().c_str()).trim();
            return 1;
        };

        juce::String note, style, author;
        const int noteArg   = textArg ("note", note);
        const int styleArg  = textArg ("style", style);
        const int authorArg = textArg ("author", author);

        if (noteArg < 0)   return fail ("'note' must be a string");
        if (styleArg < 0)  return fail ("'style' must be a string");
        if (authorArg < 0) return fail ("'author' must be a string");

        const bool hasNote   = noteArg > 0;
        const bool hasStyle  = styleArg > 0;
        const bool hasAuthor = authorArg > 0;

        if (hasStyle && ! ErraSynthAudioProcessor::isPresetStyle (style))
        {
            //  A style the browser cannot filter by is a preset filed nowhere,
            //  so the refusal names the nine rather than accepting the typo.
            return fail ("not a preset style: " + style.toStdString()
                         + "; use one of: "
                         + ErraSynthAudioProcessor::presetStyleNames()
                               .joinIntoString (", ").toStdString());
        }

        //  .fxp is the one format with no room for any of this. Its free-text
        //  slot is 62 usable bytes (PluginProcessor.cpp, kSerumTextBytes) and it
        //  has no style field at all, so both would be dropped on the way out -
        //  and a note that silently did not survive is worse than a refusal the
        //  caller can act on. Author does exist there (0x49A0).
        if (file.hasFileExtension ("fxp"))
        {
            if (hasNote)
                return fail ("a .fxp has 62 bytes of free text, so a note cannot survive it; "
                             "save as .errasynth to keep the note, or drop it");
            if (hasStyle)
                return fail ("a .fxp has no style field; save as .errasynth to state a style");
        }

        if (file.existsAsFile() && ! overwrite)
            return fail ("'" + file.getFullPathName()
                         + "' already exists; pass overwrite:true to replace it");

        if (snapshot)
        {
            const bool named = request.value ("nameFromFile", false);
            const auto copyName = named ? file.getFileNameWithoutExtension() : juce::String();
            if (named && copyName.trim().isEmpty()) return fail ("empty draft name", "BAD_ARGUMENT");
            juce::String state;
            if (! onMessageThread ([&] {
                    juce::String unused;
                    state = processor.engine().stateToStringForFile ({}, unused, copyName);
                }, 30000)
                || state.isEmpty())
                return fail ("snapshot capture failed or timed out");

            // Publish complete, embedded state without replacing a racing writer.
           #if JUCE_MAC
            const int error = erraMac::preset::snapshot (file.getFullPathName().toStdString(),
                                                          state.toRawUTF8(), state.getNumBytesAsUTF8());
            if (error == EEXIST) return fail ("snapshot already exists. Choose a new name", "ALREADY_EXISTS");
            if (error == EACCES || error == EPERM || error == EROFS)
                return fail ("snapshot folder is read-only or access was denied. Choose a writable folder");
            if (error == ENOSPC) return fail ("not enough disk space to save the snapshot");
            if (error == ENOENT) return fail ("choose an existing folder for the snapshot");
            if (error != 0) return fail ("cannot create a new snapshot safely. Try another folder or volume");
           #else
            juce::TemporaryFile temp (file);
            if (! temp.getFile().replaceWithText (state))
                return fail ("cannot write snapshot temporary file");
            std::error_code ec;
            std::filesystem::create_hard_link (temp.getFile().getFullPathName().toWideCharPointer(),
                                               file.getFullPathName().toWideCharPointer(), ec);
            if (ec) return fail ("snapshot needs a new file on a volume supporting hard links");
           #endif
            ErraSynthAudioProcessor::invalidatePresetLibraryCache();
            Json result{{"saved", true}, {"snapshot", true}, {"file", file.getFullPathName().toStdString()}};
            if (named) result["presetName"] = copyName.toStdString();
            return reply (result, envelope);
        }

        bool okSave = false;
        {
            if (! onMessageThread ([this, &file, &okSave,
                                    hasNote, note, hasStyle, style, hasAuthor, author]
            {
                auto& engine = processor.engine();
                const auto previousNote = engine.getComments();
                const auto previousStyle = engine.getStyle();
                const auto previousAuthor = engine.getAuthor();
                const auto rollback = [&] {
                    if (hasNote) engine.setComments (previousNote);
                    if (hasStyle) engine.setStyle (previousStyle);
                    if (hasAuthor) engine.setAuthor (previousAuthor);
                };
                try
                {
                    if (hasNote) engine.setComments (note);
                    if (hasStyle) engine.setStyle (style);
                    if (hasAuthor) engine.setAuthor (author);
                    okSave = processor.savePreset (file);
                }
                catch (...) { rollback(); throw; }
                if (! okSave) rollback();
            }, 30000))
                return fail ("preset save failed or timed out");
        }

        Json b;
        b["saved"] = okSave;
        b["file"] = file.getFullPathName().toStdString();
        b["message"] = processor.lastImportMessage.toStdString();
        //  Echoed so the caller can see what actually landed rather than what it
        //  hoped to: a save that dropped the note is the failure this whole
        //  parameter exists to prevent.
        if (hasNote)   b["note"]   = note.toStdString();
        if (hasStyle)  b["style"]  = style.toStdString();
        if (hasAuthor) b["author"] = author.toStdString();
        if (! okSave) b["ok"] = false;
        return reply (b, envelope);
    }

    if (cmd == "preset")
    {
        // The AI page's study loop: list the user's preset library, load one
        // as a reference, then read its values with list/get. Same import
        // machinery as cmd "import", just addressed by name in the library.
        if (request.count ("action"))
        {
            const std::string action = request["action"].get<std::string>();

            if (action == "list")
            {
                const juce::File dir = ErraSynthAudioProcessor::erraSynthPresetsDir();
                if (! dir.isDirectory())
                    return fail ("preset dir does not exist: " + dir.getFullPathName());

                // One scanner for the whole program (scanPresetLibrary): the
                // browser and this command have to agree on what the library is,
                // or the AI studies a folder the user cannot see.  That includes
                // the foreign roots - a `list` that stopped at our own folder
                // would hide exactly the presets this command was pointed at.
                const auto entries = ErraSynthAudioProcessor::scanPresetLibrary();
                const juce::String only (request.value ("library", std::string()));

                // A caller may name roots to leave out. The AI page does, for
                // Serum 2, whose importer is unfinished: a patch taken from there
                // does not arrive as itself, and a name in a listing gives the
                // model no way to know that. The filter is generic on purpose - a
                // list of root names, not a rule about Serum 2 - so the server
                // carries none of the reasoning and only agrees to hide what it
                // is told to. Passing nothing leaves every root visible, exactly
                // as before this parameter existed.
                juce::StringArray excluded;
                if (request.count ("exclude") && request["exclude"].is_array())
                    for (const auto& v : request["exclude"])
                        if (v.is_string())
                            excluded.add (juce::String (v.get<std::string>()).trim());

                auto isExcluded = [&excluded] (const juce::String& lib)
                {
                    for (const auto& x : excluded)
                        if (x.equalsIgnoreCase (lib))
                            return true;
                    return false;
                };

                // The roots first, each with its count: they are what tells a
                // caller what libraries are within reach and how much is in each,
                // and they are the only thing in this reply that does not grow.
                // A hidden root is reported by name in `excluded` below rather
                // than going silently absent, so it cannot be mistaken for a
                // library that was never installed.
                Json roots = Json::array();
                Json leftOut = Json::array();
                for (const auto& r : ErraSynthAudioProcessor::presetRoots())
                {
                    if (isExcluded (r.name))
                    {
                        leftOut.push_back (r.name.toStdString());
                        continue;
                    }

                    int n = 0;
                    for (const auto& e : entries)
                        if (e.library == r.name)
                            ++n;

                    roots.push_back (Json { { "name", r.name.toStdString() },
                                            { "dir", r.dir.getFullPathName().toStdString() },
                                            { "count", n } });
                }

                // Then a page of the matching entries.  Paged because the library
                // went from one folder to four roots: a bare call used to answer
                // with the user's own 741 files and would now answer with ~7900,
                // which is roughly half a megabyte of JSON delivered into
                // whatever asked - an AI's context, usually.  `limit` defaults to
                // no limit so a script still gets everything it used to; the
                // counts below say what was left out.
                //  Which role a patch plays: "Bass", "Pad", "Sequence".  Only
                //  .vital states one outright; for everything else the scan
                //  infers it from the folder, and the entry keeps which of the
                //  two happened.  "none" is a filter of its own rather than an
                //  omission, because 62% of this library has no style at all
                //  and a caller has to be able to ask for exactly that.
                const juce::String onlyStyle (request.value ("style", std::string()));

                auto styleMatches = [&onlyStyle] (const ErraSynthAudioProcessor::PresetEntry& e)
                {
                    if (onlyStyle.isEmpty())
                        return true;

                    if (onlyStyle.equalsIgnoreCase ("none")
                        || onlyStyle.equalsIgnoreCase ("unlabelled")
                        || onlyStyle.equalsIgnoreCase ("any"))
                        return e.styleFrom == ErraSynthAudioProcessor::PresetEntry::styleNone;

                    return e.style.equalsIgnoreCase (onlyStyle);
                };

                //  Metadata is opt-in.  `list` is called to find a name to load,
                //  and four strings per entry over 4388 entries is most of a
                //  megabyte in an AI's context for information that only matters
                //  once a shortlist exists.  Callers that want it ask.
                const bool withMeta = request.value ("meta", false);

                //  A name query, because `style` cannot answer most of the
                //  library: 62% of it states no style at all, so a caller after
                //  "that deep bass" had only a root and paging to work with.
                //  Each word matches the name (library, folders, file) or
                //  a native tag, in any order and any case, so
                //  "simple bass" finds "Serum/.../BS - Simple Bass 3" and
                //  "Vital/.../BA - Deep Bass" alike, and "bass simple" finds the
                //  same two.
                //
                //  `q` narrows `matched` only. `total` keeps counting the whole
                //  visible library, so a reply cannot be read as a library that
                //  shrank - the same rule `library` and `style` already follow.
                //  The word separators are not just spaces: a name is written
                //  "BS - Simple Bass 3", "PL_Pads Pluck [BR]", "(heavy)", so
                //  punctuation a caller might type between words has to split
                //  the same way it splits in the name, except inside double quotes.
                //  Full stops are deliberately NOT separators: "v1.2" is one
                //  token in a name, and splitting it would turn "2" into a
                //  query word that matches everything.
                const juce::String query
                    = juce::String (request.value ("q", std::string())).trim();
                const auto words = ErraSynthAudioProcessor::PresetEntry::searchTerms (query, true);

                std::vector<const ErraSynthAudioProcessor::PresetEntry*> candidates;
                for (const auto& e : entries)
                    //  A root is identified by which folder it is, not by how it
                    //  was typed, and the tool description spells these names in
                    //  lower case ("errasynth, serum or vital") while the scan
                    //  spells them the way the folders do ("Serum"). Comparing
                    //  with `==` here meant a model that followed that sentence
                    //  got `matched: 0` and a `roots` block in the same reply
                    //  saying 3623 - so it stopped trusting the filter and began
                    //  guessing at paths, which is where "no such preset" came
                    //  from. `style` beside it has always been case-insensitive;
                    //  this is the same rule, not a new one.
                    if ((only.isEmpty() || e.library.equalsIgnoreCase (only))
                        && ! isExcluded (e.library) && styleMatches (e))
                        candidates.push_back (&e);

                //  With thousands of hits the first page decides whether the
                //  caller keeps reading, so the order is part of the answer: a
                //  word that *starts* the file name is what someone typing it
                //  usually means ("Bass - Acid" before "BA - Deep Bass"), and
                //  everything else keeps the scan's name order.
                auto leafOf = [] (const juce::String& n)
                {
                    return n.fromLastOccurrenceOf ("/", false, false);
                };

                auto nameScore = [&words, &leafOf] (const ErraSynthAudioProcessor::PresetEntry& e)
                {
                    const juce::String leaf = leafOf (e.name);
                    int s = 0;
                    for (const auto& w : words)
                        if (leaf.containsIgnoreCase (w))
                            ++s;
                    if (! words.isEmpty() && leaf.startsWithIgnoreCase (words[0]))
                        s += 2;
                    return s;
                };

                std::vector<const ErraSynthAudioProcessor::PresetEntry*> matched;
                if (words.isEmpty())
                {
                    matched = candidates;
                }
                else
                {
                    for (auto* e : candidates)
                    {
                        bool everywhere = true;
                        for (const auto& w : words)
                            if (! e->name.containsIgnoreCase (w) && ! e->nativeTagContains (w))
                            {
                                everywhere = false;
                                break;
                            }
                        if (everywhere)
                            matched.push_back (e);
                    }

                    std::stable_sort (matched.begin(), matched.end(),
                                      [&nameScore] (auto* a, auto* b)
                                      { return nameScore (*a) > nameScore (*b); });
                }

                // `total` counts what this reply can reach, so an excluded root
                // is outside it the same way it is outside `roots` and `files`:
                // one number for the library as the caller is allowed to see it.
                int all = 0;
                for (const auto& e : entries)
                    if (! isExcluded (e.library))
                        ++all;

                //  The styles that actually exist, with counts, so a caller can
                //  narrow without first pulling the library down.  `from` says
                //  whether the value is stated by the files or guessed from the
                //  paths - a summary that mixed the two would be the one place
                //  this distinction got lost.
                std::map<juce::String, std::pair<int, int>> styleTally;   // name -> {count, fromFile}
                for (const auto& e : entries)
                {
                    if (isExcluded (e.library) || e.styleFrom == ErraSynthAudioProcessor::PresetEntry::styleNone)
                        continue;

                    auto& t = styleTally[e.style];
                    ++t.first;
                    if (e.styleFrom == ErraSynthAudioProcessor::PresetEntry::styleInFile)
                        ++t.second;
                }

                const int count   = (int) matched.size();
                const int offset  = juce::jlimit (0, count, request.value ("offset", 0));
                const int limit   = juce::jmax (0, request.value ("limit", 0));
                const int end     = limit > 0 ? juce::jmin (count, offset + limit) : count;

                Json files = Json::array();
                for (int i = offset; i < end; ++i)
                {
                    const auto& e = *matched[(size_t) i];
                    //  `e.size` is the value the scan already read out of the
                    //  enumeration.  This used to be `e.file.getSize()`, which
                    //  is one more GetFileAttributesEx per entry on every call:
                    //  measured at 2.6 s for the 7916 entries of the visible
                    //  library, i.e. ~0.4 ms per preset, for a number that was
                    //  already in the struct being serialised.
                    Json j { { "name", e.name.toStdString() },
                             { "library", e.library.toStdString() },
                             { "path", e.relPath.toStdString() },
                             { "bytes", (int64) e.size } };

                    if (withMeta)
                    {
                        j["style"] = e.style.toStdString();
                        j["styleFrom"] = e.styleFrom == ErraSynthAudioProcessor::PresetEntry::styleInFile ? "file"
                                       : e.styleFrom == ErraSynthAudioProcessor::PresetEntry::styleFromPath ? "path"
                                       : "none";
                        if (e.author.isNotEmpty())
                            j["author"] = e.author.toStdString();
                        if (e.description.isNotEmpty())
                            j["description"] = e.description.toStdString();
                        if (! e.tags.isEmpty())
                            j["tags"] = e.tags.joinIntoString (",").toStdString();
                    }

                    files.push_back (std::move (j));
                }

                Json b;
                b["dir"] = dir.getFullPathName().toStdString();
                b["roots"] = roots;
                b["total"] = all;              // every preset, in a visible root
                if (! leftOut.empty())
                    b["excluded"] = leftOut;   // roots that exist but are hidden
                if (query.isNotEmpty())
                    b["query"] = query.toStdString();
                b["matched"] = count;          // after `library`, `style` and `q`
                b["offset"] = offset;

                //  Zero hits is the one answer that invites guessing: the caller
                //  cannot tell "the library has no such patch" from "your words
                //  were wrong", so it starts inventing spellings - which is how
                //  four guessed paths in a row happen. Quoting the nearest names
                //  that share at least one word is the same courtesy `preset
                //  load` already pays, and it costs one pass over what this call
                //  already filtered.
                if (! words.isEmpty() && matched.empty() && ! candidates.empty())
                {
                    std::vector<std::pair<int, const ErraSynthAudioProcessor::PresetEntry*>> partial;
                    for (auto* e : candidates)
                    {
                        int shared = 0;
                        for (const auto& w : words)
                            if (e->name.containsIgnoreCase (w))
                                ++shared;
                        if (shared > 0)
                            partial.emplace_back (shared, e);
                    }
                    std::stable_sort (partial.begin(), partial.end(),
                                      [] (const auto& x, const auto& y)
                                      { return x.first > y.first; });

                    Json near = Json::array();
                    for (size_t i = 0; i < partial.size() && i < 5; ++i)
                        near.push_back (partial[i].second->name.toStdString());
                    if (! near.empty())
                        b["near"] = near;
                }

                //  A filtered call still reports the whole tally: narrowing to
                //  "Pad" and then being told only that "Pad" exists would make
                //  the reply useless for choosing the next narrowing.
                Json styles = Json::array();
                for (const auto& [name, t] : styleTally)
                    styles.push_back (Json { { "name", name.toStdString() },
                                             { "count", t.first },
                                             { "from", t.second == t.first ? "file"
                                                     : t.second == 0 ? "path" : "mixed" } });
                b["styles"] = styles;

                int unstyled = 0;
                for (const auto& e : entries)
                    if (! isExcluded (e.library)
                        && e.styleFrom == ErraSynthAudioProcessor::PresetEntry::styleNone)
                        ++unstyled;
                b["unstyled"] = unstyled;      // filterable as style:"none"
                b["files"] = files;            // at most `limit` of them
                return reply (b, envelope);
            }

            if (action == "load")
            {
                const juce::String name (request.value ("name", std::string()));
                if (name.isEmpty())
                    return fail ("missing 'name'");

                // Resolved through the same scan the browser and `list` use, so a
                // name from either one always loads - including a name in a
                // foreign root, which this command could not reach while it
                // looked only inside the synth's own folder.
                //
                // A caller may spell a preset three ways and the extension is
                // optional in all three, because `list` reports the display name
                // without one and the path with one:
                //
                //   "Serum 2/Factory/Bass/BA - Deep"          display name
                //   "Factory/Bass/BA - Deep.SerumPreset"      relative to its root
                //   "BA - Deep.SerumPreset"                   bare file name
                //
                // Comparing the raw strings would make the bare-file-name form
                // fail for every caller that took the name from `path`, which is
                // the obvious thing to do.
                //
                // The pair that was still broken is the one that crosses the two
                // fields: `list` prints `name` without an extension and `path`
                // with one, so a caller that knows it is looking at a file -
                // "Serum/Noises/ICE_PRESETS/ICE_ARP_1.fxp" - appends the
                // extension to the *name* and gets a string that matched no pass:
                // pass 1 wants the path without its root, pass 2 wants a name
                // ending in "/" + leaf. It was reproduced on all three libraries
                // (.fxp, .vital, .SerumPreset), and the rejection was
                // self-contradicting: "no such preset: Vital/Afro/Presets/Banana
                // Wob; did you mean: Vital/Afro/Presets/Banana Wob".
                //
                // So pass 0 compares the extension-stripped spelling. Stripping
                // only whitelisted extensions (never a dot in a folder name) is
                // what makes that safe: a title like "Bass - v1.2" keeps its dot,
                // so its comparison is byte-for-byte what it was.
                const auto entries = ErraSynthAudioProcessor::scanPresetLibrary();
                const juce::String bare
                    = ErraSynthAudioProcessor::stripPresetExtension (name);

                juce::File file;
                juce::String matchedLibrary;

                for (int pass = 0; pass < 3 && file == juce::File(); ++pass)
                {
                    for (const auto& e : entries)
                    {
                        // Display name, then a path relative to its root, then a
                        // bare file name - which is ambiguous in principle (two
                        // packs both ship a "Bass") so it is only a last resort,
                        // and the list is in name order, which makes even that
                        // deterministic.
                        const bool hit = pass == 0 ? e.name.equalsIgnoreCase (bare)
                                       : pass == 1 ? ErraSynthAudioProcessor::stripPresetExtension (e.relPath)
                                                         .equalsIgnoreCase (bare)
                                                   : e.name.endsWithIgnoreCase ("/" + bare);
                        if (hit)
                        {
                            file = e.file;
                            matchedLibrary = e.library;
                            break;
                        }
                    }
                }

                if (file == juce::File() && juce::File::isAbsolutePath (name))
                {
                    const juce::File direct (name);
                    if (direct.existsAsFile())
                        file = direct;
                }

                if (file == juce::File())
                {
                    // Not in any root: a path relative to the synth's own tree
                    // still works, which is what this command did before the
                    // foreign roots existed.
                    const juce::File library = ErraSynthAudioProcessor::erraSynthPresetsDir();
                    file = library.getChildFile (name);
                    if (! file.existsAsFile())
                    {
                        // `list` reports a name without its extension, so accept
                        // that rather than making every caller rebuild it.
                        for (const auto& ext : ErraSynthAudioProcessor::presetExtensions())
                        {
                            const juce::File candidate = library.getChildFile (name + ext);
                            if (candidate.existsAsFile()) { file = candidate; break; }
                        }
                    }
                }

                if (file == juce::File() || ! file.existsAsFile())
                {
                    // The scan is already in hand and holds exactly what `list`
                    // prints, so the rejection can quote the nearest names
                    // instead of leaving the caller to invent a fourth path
                    // spelling. A model that guessed five times at
                    // "Match/pluck16.vital" is the case this exists for.
                    std::vector<juce::String> pool;
                    pool.reserve (entries.size());
                    for (const auto& e : entries)
                        pool.push_back (e.name);
                    return fail (unknownName ("no such preset", bare, pool));
                }

                return loadOne (file, [this, file, matchedLibrary] (bool okImport)
                {
                    Json b;
                    b["loaded"] = okImport;
                    b["preset"] = processor.engine().getPresetName().toStdString();
                    b["file"] = file.getFullPathName().toStdString();
                    if (matchedLibrary.isNotEmpty())
                        b["library"] = matchedLibrary.toStdString();
                    b["message"] = processor.lastImportMessage.toStdString();
                    if (! okImport) b["ok"] = false;
                    return b;
                });
            }

            if (action == "scan")
            {
                // Batch study: fingerprint many presets without leaving the
                // user's current sound wrecked. The whole loop runs on the
                // message thread (same wavetable rule as import), behind one
                // snapshot of the live state taken with the JUCE calls.
                int limit = 10;
                if (request.count ("count") && request["count"].is_number())
                    limit = std::clamp (request["count"].get<int>(), 1, 25);

                const juce::File dir = ErraSynthAudioProcessor::erraSynthPresetsDir();
                if (! dir.isDirectory())
                    return fail ("preset dir does not exist: " + dir.getFullPathName());

                // Same scanner as the browser and `list`, so a batch study and a
                // hand-picked one see the same presets in the same order.
                auto entries = ErraSynthAudioProcessor::scanPresetLibrary();

                // A study of 25 drawn from five thousand should be aimed, so a
                // root can be named rather than only "whatever sorts first".
                const juce::String only (request.value ("library", std::string()));
                if (only.isNotEmpty())
                    entries.erase (std::remove_if (entries.begin(), entries.end(),
                                       [&only] (const ErraSynthAudioProcessor::PresetEntry& e)
                                       { return e.library != only; }),
                                   entries.end());

                if ((int) entries.size() > limit)
                    entries.resize ((size_t) limit);

                // Only parameters that differ from their default teach the
                // model anything, and keeping just those keeps the reply small.
                static const char* kPrint[] = {
                    "osc_1_on", "osc_1_level", "osc_1_transpose", "osc_1_destination",
                    "osc_2_on", "osc_2_level", "osc_2_destination",
                    "osc_3_on", "osc_3_level", "osc_3_destination",
                    "sample_on", "sample_level", "sample_destination",
                    "filter_1_on", "filter_1_model", "filter_1_cutoff", "filter_1_mix",
                    "filter_2_on", "filter_2_cutoff",
                    "distortion_on", "distortion_type", "distortion_drive", "distortion_mix",
                    "chorus_on", "chorus_dry_wet",
                    "phaser_on", "flanger_on",
                    "eq_on", "eq_low_gain", "eq_high_gain",
                    "compressor_on",
                    "delay_on", "delay_feedback", "delay_dry_wet",
                    "reverb_on", "reverb_size", "reverb_decay_time", "reverb_dry_wet",
                    "env_1_attack", "env_1_decay", "env_1_sustain", "env_1_release",
                    "lfo_1_frequency", "macro_control_1", "macro_control_2",
                    "macro_control_3", "macro_control_4",
                };

                Json scanned = Json::array();
                bool writing = false, missingSnapshot = false, restoreAttempted = false;
                size_t stoppedAt = 0;
                {
                    if (! onMessageThread ([&]
                    {
                        if ((writing = processor.rejectPresetDuringWrite())) return;
                        juce::MemoryBlock snapshot;
                        processor.getStateInformation (snapshot);
                        if ((missingSnapshot = snapshot.getSize() == 0)) return;

                        for (; stoppedAt < entries.size(); ++stoppedAt)
                        {
                            const auto& e = entries[stoppedAt];
                            if (! processor.importPreset (e.file))
                            {
                                // A host refusal ends the batch. Capture it before
                                // restoring the snapshot clears the editor notice.
                                if ((writing = processor.presetWriteRefusedAt() != 0)) break;
                                continue;
                            }
                            Json entry;
                            // The same token `list` calls "name", so a preset is
                            // identified the same way everywhere.  A bare file
                            // name would collide across the library's subfolders.
                            entry["file"] = e.name.toStdString();
                            entry["library"] = e.library.toStdString();
                            entry["preset"] = processor.engine().getPresetName().toStdString();
                            Json diff = Json::object();
                            for (const char* n : kPrint)
                            {
                                const std::string resolved =
                                    resolveControlName (processor, juce::String (n));
                                if (resolved.empty())
                                    continue;
                                Json d = describe (processor, resolved);
                                if (! d.count ("value") || ! d.count ("default"))
                                    continue;
                                double v = d["value"].get<double>();
                                double def = d["default"].get<double>();
                                if (std::abs (v - def) > 1.0e-3)
                                    diff[n] = std::round (v * 1000.0) / 1000.0;
                            }
                            entry["diff"] = diff;
                            Client local;
                            Json mods = Json::parse (dispatch (
                                Json { { "cmd", "mod" }, { "action", "list" } }.dump(),
                                local).toStdString());
                            entry["mods"] = (mods.count ("connections") != 0
                                                 && mods["connections"].is_array())
                                                ? (int) mods["connections"].size() : 0;
                            scanned.push_back (entry);
                        }

                        // A refusal before the first import changed nothing. Do
                        // not reset the user's undo history in that case.
                        if (stoppedAt != 0)
                        {
                            restoreAttempted = true;
                            processor.setStateInformation (snapshot.getData(),
                                                           (int) snapshot.getSize());
                        }
                    }, 60000))
                        return fail ("preset scan failed or timed out");
                }

                Json b;
                b["dir"] = dir.getFullPathName().toStdString();
                b["scanned"] = std::move (scanned);
                if (writing || missingSnapshot)
                {
                    b["ok"] = false;
                    b["code"] = writing ? "AUTOMATION_WRITING" : "SNAPSHOT_UNAVAILABLE";
                    b["error"] = writing ? processor.presetWriteReason().toStdString()
                                         : "Cannot capture the current preset. Scan not started.";
                    b["completed"] = b["scanned"].size();
                    b["total"] = entries.size();
                    b["restoreAttempted"] = restoreAttempted;
                    if (stoppedAt < entries.size())
                    {
                        const auto& e = entries[stoppedAt];
                        b["stoppedAt"] = { { "index", stoppedAt }, { "library", e.library.toStdString() },
                                           { "file", e.name.toStdString() } };
                    }
                    return reply (b, envelope);
                }
                b["restored"] = true;
                return reply (b, envelope);
            }

            return fail ("unknown preset action: " + juce::String (action));
        }

        Json b;
        b["preset"] = processor.engine().getPresetName().toStdString();
        return reply (b, envelope);
    }

    return {};
}
