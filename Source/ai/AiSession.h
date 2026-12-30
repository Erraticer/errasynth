#pragma once

// The AI page's memory, held by the processor rather than by the page.
//
// Why it moved here: the page is a component of the editor, and the editor is
// destroyed every time the plugin window closes. Everything the page owned died
// with it - the conversation the model had built up, the transcript it was shown
// in, and the undo stack for the turns that had changed the sound. Reopening the
// window started from nothing, which reads as the assistant forgetting the
// conversation the moment the user looks away.
//
// Two lifetimes, deliberately different, and the difference is the point:
//
//   * the *conversation* is written to disk and comes back with the project.
//     `%APPDATA%/ErraSynth/ai/sessions/<id>.json`, one file per project, and the
//     project's own state carries only that id (~40 bytes). Not the messages
//     themselves: a conversation is easily a megabyte, the host saves the state
//     on every autosave, and a project handed to somebody else would carry the
//     private half of a working session with it.
//
//     A message may carry one private key, `_thinking`: what the model thought
//     on its way to that answer. It rides with the turn rather than in a table
//     beside it, so trimming, dropping a half-finished round and saving all
//     keep it without knowing it exists - and it is stripped on the way out,
//     because a thought shown to the reader is not a thing the model said. See
//     requestMessages.
//
//   * the *undo stack* stays in memory and dies with the plugin instance. An undo
//     step is a snapshot of the engine at one instant, and after a restart the
//     engine is whatever the project file says. Restoring yesterday's snapshot
//     would fight the project rather than undo anything. Surviving the window
//     closing is the whole requirement; surviving a restart is a different, and
//     wrong, feature.
//
// Both are shared between the page (message thread) and the tool loop (worker
// thread), so both are locked. The locks are separate: an undo push must not wait
// behind a conversation read that a socket is holding open.

#include <juce_core/juce_core.h>

#include "AiProviderProtocol.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace osai
{

// A Windows environment variable, read as text rather than as bytes.
//
// `getenv` converts from UTF-16 to the **process code page** - GBK on a Chinese
// machine - and every caller here then decodes the result as UTF-8, so a Chinese
// sentence arrives as "°Ñ Filter 1 µÄ..." and a path carrying a Chinese user
// name arrives as a folder that will not open. The second one is quieter and
// worse: the visible failure is a mojibake prompt, the invisible one is a
// session directory that silently starts from nothing every launch.
//
// What made it visible was the test hook that seeds a message
// (ERRA_SYNTH_AI_SEND): the page's main input is Chinese, and a test that cannot
// type Chinese cannot test what it exists to test.
//
// Only the variables that carry text or a path go through here. A switch or a
// number is ASCII either way, and reading it the cheap way is fine.
inline juce::String envUtf8 (const char* name)
{
   #if JUCE_WINDOWS
    // _wgetenv, not getenv: the same environment block, read without the trip
    // through the process code page. `getenv` converts to ANSI (GBK here) and
    // hands back a byte string that every caller then decodes as UTF-8, which
    // is the mojibake; the wide reader never makes that trip.
    const juce::String key (name);

    if (const wchar_t* v = _wgetenv (key.toWideCharPointer()))
        return juce::String (v);

    return {};
   #else
    if (const char* v = std::getenv (name))
        return juce::String::fromUTF8 (v);

    return {};
   #endif
}

// Local-only, immutable payloads. Copies of UndoStep share their storage.
struct AssetState
{
    int revision = 0;
    std::string data;
    std::vector<float> pcm;
    std::size_t bytes() const { return data.capacity() + pcm.capacity() * sizeof (float); }
    bool same (const AssetState& s) const { return data == s.data && pcm == s.pcm; }
};
struct AssetEdit
{
    std::string instance, key;
    std::shared_ptr<const AssetState> before, after;
    int expected = 0;
    Json controlsBefore, controlsAfter; // only the controls coupled to sample loading
};
struct TurnAssets
{
    static constexpr std::size_t limit = 8 * 1024 * 1024;
    static constexpr const char* sampleKeys[] = { "sample_on", "sample_level", "sample_destination" };
    bool sampleLoaded = false;
    std::vector<AssetEdit> edits;
    std::string unavailable;
    std::size_t bytes() const
    {
        std::size_t n = 0;
        for (const auto& e : edits) n += e.before->bytes() + e.after->bytes();
        return n;
    }
    void record (const std::string& id, const std::string& key,
                 std::shared_ptr<const AssetState> before, std::shared_ptr<const AssetState> after,
                 Json loaderControls = {})
    {
        // A replacement between two loads starts a new sample group, even
        // when the replacement left all three controls numerically unchanged.
        if (key != "sample" || ! sampleLoaded) loaderControls = {};
        for (auto it = edits.begin(); it != edits.end(); ++it)
            if (it->key == key)
            {
                // Intervening manual edit: undo only back to that newer baseline.
                if (before && it->instance == id && it->expected == before->revision
                    && it->after->same (*before))
                {
                    before = it->before;
                    loaderControls = it->controlsBefore;
                }
                edits.erase (it);
                break;
            }
        if (key == "sample") sampleLoaded = true;
        // Preserve zero-net changes until finishUndoStep can link revisions.
        else if (before && after && before->revision == after->revision && before->same (*after)) return;
        if (! before || ! after || bytes() + before->bytes() + after->bytes() > limit)
        {
            if (unavailable.find (key) == std::string::npos)
                unavailable += (unavailable.empty() ? "" : ", ") + key;
            return;
        }
        edits.push_back ({ id, key, before, after, after->revision, std::move (loaderControls), {} });
    }
};
enum class AssetResult { restored, already, conflict, failed };

// Keep both ends of the turn. A marker with a notice shields earlier
// history when this turn cannot be undone.
struct UndoStep
{
    UndoSnapshot before, after;
    TurnAssets assets;
    std::string notice, instance;
    std::uint32_t generation = 0;
    // After a verified command batch, only unfinished assets may be retried.
    bool retryAssets = false;
    std::size_t controls = 0;
    std::size_t links = 0;
    std::size_t patterns = 0;
    std::size_t colours = 0;
    std::size_t styles = 0;
    bool partial = false;
};

class AiSession
{
public:
    // Born with an id, not waiting for one. A brand-new plugin instance that is
    // saved before any project has been loaded still has to publish *some* id
    // into the state blob, and an empty one means "this project predates the
    // feature" - so the empty string must never be what a live instance writes.
    AiSession()
    {
        startFresh();
        trace ("born fresh: " + id_);
    }

    // Matches what the page used to hold. The cap is a memory bound, not a
    // context-window guess: a tool reply can be 16 kB of JSON and 128 of them is
    // already the largest thing this plugin keeps.
    static constexpr std::size_t kMaxMessages = 128;
    static constexpr std::size_t kKeepMessages = 48;
    static constexpr int kMaxUndoSteps = 20;

    // What all the thoughts in a conversation may add up to.
    //
    // The per-turn cap (AiPage::kMaxStoredThinking) answers "how long may one
    // thought be", which is not the same question as "how big may the file get":
    // 48 messages at 4000 bytes each is 192 kB of thought alone, and this file is
    // rewritten in full on every round trip. A four-turn conversation measured
    // 12 kB, so the ceiling is not near - but the ceiling is what a month of
    // asking the same question a hundred times reaches.
    //
    // A byte budget rather than a count, because one two-minute thought is worth
    // more than ten short ones, and a count would evict it for being old.
    static constexpr std::size_t kThinkingBudgetBytes = 48000;

    // Where a thought is cut when the budget is over: the head of it, because
    // that is where the plan is. Small enough that a dozen of them fit in the
    // budget, long enough to still be worth reopening.
    static constexpr std::size_t kThinkingShrinkTo = 1000;

    // Sessions kept on disk. Twenty working sessions is weeks of real use, and
    // the oldest is what goes when the twenty-first arrives - a chat log is not
    // an archive, and a folder that grows forever is one nobody prunes.
    static constexpr int kKeepSessions = 20;

    // ---- conversation ------------------------------------------------------

    // A copy, taken under the lock. The page wants it twice per request (to
    // build the body, and to answer "which language is this in"), and a live
    // reference into an array that the worker appends to is exactly the shape
    // that crashes once a year and never in a debugger.
    std::vector<Json> messages() const
    {
        const juce::ScopedLock sl (convoLock_);
        return std::vector<Json> (messages_.begin(), messages_.begin() + (long) count_);
    }

    std::size_t messageCount() const
    {
        const juce::ScopedLock sl (convoLock_);
        return count_;
    }

    // The same conversation, with the keys that are for the reader rather than
    // for the provider taken out. This is what a request is built from.
    //
    // `_thinking` is the model's own deliberation on the way to an answer, shown
    // folded inside the answer's bubble. It has to travel with the turn - that
    // is what makes it survive trimming, dropping and saving with no second
    // index to keep in step - and it must never travel *out*: it is not
    // something the model said, so sending it back would tell the model it had
    // said it, and an unknown field on an assistant message is a 400 on the
    // stricter services. One field, one rule, one place.
    //
    // The leading underscore marks a key as private to the store, and any
    // second one belongs on the line below rather than in a second function.
    std::vector<Json> requestMessages() const
    {
        auto out = messages();

        for (auto& m : out)
            if (m.is_object())
                m.erase ("_thinking");

        return out;
    }

    void appendMessage (Json message)
    {
        const juce::ScopedLock sl (convoLock_);

        if (count_ >= messages_.size())
            trimLocked();

        messages_[count_++] = std::move (message);
        fitThinkingLocked();
    }

    // Cut a UTF-8 string to at most `max` bytes without splitting a code point.
    //
    // Half a sequence is not text, and this text is mostly not ASCII - so the
    // cut has to walk back over continuation bytes rather than trust a byte
    // count. Public because the writer of `_thinking` (the page, when it decides
    // how much of a turn to keep) needs the same rule, and two copies of it is
    // one copy that will drift.
    static std::string cutUtf8 (const std::string& s, std::size_t max)
    {
        if (s.size() <= max)
            return s;

        std::size_t cut = max;
        while (cut > 0 && ((unsigned char) s[cut] & 0xC0) == 0x80)
            --cut;

        return s.substr (0, cut);
    }

    void clearConversation()
    {
        const juce::ScopedLock sl (convoLock_);
        count_ = 0;
    }

    // A turn that was cut in half - the user pressed STOP, or the window closed,
    // between the model asking for tools and the tools answering - leaves an
    // assistant message whose `tool_calls` have fewer `tool` replies than it
    // promised. Every provider rejects that shape on the way back ("an assistant
    // message with 'tool_calls' must be followed by tool messages responding to
    // each 'tool_call_id'"), and it comes back as a 400 that reads like a
    // configuration problem: the user is told nothing about the turn he stopped.
    //
    // Two places can be interrupted and only one of them used to be covered.
    // A session *on disk* is repaired by the `load` callers below. A session that
    // is interrupted and then sent to again - same window, same process - never
    // passes through `load` at all, so `send` calls this too, before the next
    // question joins the array. That is the arrangement: one rule, two callers.
    //
    // Whole-array rather than tail-only, because the question that joins the
    // array lands *after* the broken round and makes it interior: the tail is
    // then a perfectly ordinary `user` message, and the half round in front of
    // it is invisible to any check that only walks backwards from the end.
    void dropIncompleteRounds()
    {
        const juce::ScopedLock sl (convoLock_);
        dropIncompleteRoundsLocked();
    }

    // ---- undo --------------------------------------------------------------

    void pushUndo (UndoStep step)
    {
        const juce::ScopedLock sl (undoLock_);
        undo_.push_back (std::move (step));

        std::size_t total = 0;
        for (const auto& s : undo_) total += s.assets.bytes();
        while (total > 3 * TurnAssets::limit)
        {
            total -= undo_.front().assets.bytes();
            undo_.pop_front();
        }
        while ((int) undo_.size() > kMaxUndoSteps)
            undo_.pop_front();
    }

    bool peekUndo (UndoStep& out) const
    {
        const juce::ScopedLock sl (undoLock_);
        if (undo_.empty())
            return false;

        out = undo_.back();
        return true;
    }

    // A verified inverse edit may advance the engine revision. Only advance
    // the preceding step when its recorded end really was our starting point.
    // At turn completion the step has not been pushed, so include the top.
    void restoredAsset (const AssetEdit& edit, int revision, bool pending = false)
    {
        const juce::ScopedLock sl (undoLock_);
        if (undo_.empty()) return;
        for (std::size_t i = undo_.size() - (pending ? 0 : 1); i > 0; --i)
            for (auto& older : undo_[i - 1].assets.edits)
                if (older.key == edit.key)
                {
                    if (older.instance == edit.instance && older.expected == edit.before->revision
                        && older.after->same (*edit.before))
                        older.expected = revision;
                    return;
                }
    }

    void keepPendingAssets (std::size_t completed, int rolledBackRevision = -1)
    {
        const juce::ScopedLock sl (undoLock_);
        if (undo_.empty()) return;
        auto& step = undo_.back();
        auto& edits = step.assets.edits;
        if (completed >= edits.size()) return;
        if (rolledBackRevision >= 0 && edits[completed].key == "sample")
            edits[completed].expected = rolledBackRevision;
        edits.erase (edits.begin(), edits.begin() + completed);
        step.retryAssets = true;
        step.controls = step.links = step.colours = step.styles = step.patterns = 0;
    }

    void popUndo()
    {
        const juce::ScopedLock sl (undoLock_);
        if (! undo_.empty())
            undo_.pop_back();
    }

    std::size_t undoCount() const
    {
        const juce::ScopedLock sl (undoLock_);
        return undo_.size();
    }

    void clearUndo()
    {
        const juce::ScopedLock sl (undoLock_);
        undo_.clear();
    }

    // The page holds this across a whole undo, so a step cannot be pushed
    // underneath the one being read. Recursive, so the helpers above can be
    // called while it is held.
    juce::CriticalSection& undoLock() { return undoLock_; }

    // ---- identity and persistence ------------------------------------------

    const juce::String& id() const { return id_; }

    // Bumped whenever the conversation is *replaced* rather than appended to: a
    // project load, or a new conversation. The page polls it on its timer so that
    // a state load with the window already open rebuilds the transcript instead
    // of leaving the previous project's conversation on screen - and so that
    // "start a new one" has exactly one path through the UI, the same rebuild
    // the load uses.
    std::uint32_t generation() const { return generation_.load (std::memory_order_relaxed); }

    // Take the id the project carries. Empty means the project predates this
    // (or is brand new), so a fresh session is started rather than reusing
    // whatever id the previous project left in the member - that would hand one
    // project's conversation to another.
    //
    // `preferLastWhenUnnamed` is for the standalone, and it exists because the
    // standalone *does* hand over a state blob - its own saved one - so a launch
    // is indistinguishable from an old project load by the blob alone. With the
    // flag set, an empty id means "the state this host just gave me was written by
    // a build that had no session ids", and the last conversation on this machine
    // is the right answer rather than a blank page. A DAW keeps the flag off: a
    // project without an id is a different song and must not inherit one.
    void adoptId (const juce::String& projectId, bool preferLastWhenUnnamed = false)
    {
        const bool unclaimed = ! claimed_;
        trace ("adoptId: project=" + (projectId.isEmpty() ? juce::String ("(none)")
                                                          : projectId)
                + " preferLast=" + juce::String ((int) preferLastWhenUnnamed)
                + " claimed=" + juce::String ((int) claimed_));

        // Claiming *after* the resume, not before: resumeLast refuses a claimed
        // instance on purpose (that guard is what stops a DAW inheriting a song
        // it cannot see), so the order here is the whole correctness of the
        // standalone path.
        clearUndo();

        if (projectId.isEmpty())
        {
            if (preferLastWhenUnnamed && unclaimed && resumeLast())
            {
                claimed_ = true;
                return;             // it set the id, loaded the messages and bumped
            }

            claimed_ = true;
            startFresh();
            bumpGeneration();
            return;
        }

        claimed_ = true;

        {
            const juce::ScopedLock sl (convoLock_);
            count_ = 0;
        }

        id_ = projectId;
        created_ = now();
        load();                     // a missing file leaves an empty session
        dropIncompleteRounds();
        bumpGeneration();
    }

    // A brand-new conversation: new id, empty transcript, empty undo stack, and
    // the file on disk written straight away so the id in the project has
    // something behind it even if the plugin is closed next.
    void startNew()
    {
        clearUndo();
        clearConversation();
        startFresh();
        bumpGeneration();
        save();
    }

    // Pick up where the last run of the standalone left off.
    //
    // A plugin instance in a DAW gets its id from the project (adoptId). The
    // standalone has no project file, so closing it and opening it again would
    // otherwise start from nothing every launch - which is the exact complaint
    // this whole file answers, one level up. So the most recent session id is
    // remembered on disk and resumed *only* by an instance no project has claimed.
    //
    // Called from createEditor rather than the processor's constructor: that
    // constructor is under a "no file IO here" rule, because host scanners
    // instantiate plugins in a sandbox and a throw there kills the scan.
    bool resumeLast()
    {
        if (claimed_)
        {
            trace ("resumeLast: refused, a project already claimed this instance");
            return false;
        }

        const auto f = directory().getChildFile (lastFileName());
        if (! f.existsAsFile())
            return false;

        Json doc;
        try
        {
            doc = Json::parse (f.loadFileAsString().toStdString());
        }
        catch (const std::exception&)
        {
            return false;
        }

        const juce::String id (doc.value ("id", std::string()));
        if (id.isEmpty())
        {
            trace ("resumeLast: last.json has no id");
            return false;
        }

        trace ("resumeLast: resuming " + id);
        id_ = id;
        created_ = now();
        load();                 // missing file leaves the new, empty session
        dropIncompleteRounds();
        bumpGeneration();
        return true;
    }
    juce::File file() const
    {
        return directory().getChildFile (id_ + ".json");
    }

    bool load()
    {
        if (id_.isEmpty())
            return false;

        const auto f = file();
        if (! f.existsAsFile())
            return false;

        Json doc;
        try
        {
            doc = Json::parse (f.loadFileAsString().toStdString());
        }
        catch (const std::exception&)
        {
            return false;
        }

        if (! doc.is_object() || ! doc.count ("messages") || ! doc["messages"].is_array())
            return false;

        created_ = juce::String (doc.value ("created", std::string()));

        const juce::ScopedLock sl (convoLock_);
        count_ = 0;
        for (const auto& m : doc["messages"])
        {
            if (count_ >= messages_.size())
                break;              // a file from a build with a larger cap
            if (! m.is_object())
                continue;
            messages_[count_++] = m;
        }

        trace ("load: " + id_ + " messages=" + juce::String ((int) count_));
        return count_ != 0;
    }

    // Written whole, and never in place: a host that decides to autosave while
    // this is half-written would otherwise read a truncated conversation back.
    // Read outside the lock, because holding it across a file write would park
    // the tool loop behind the disk.
    void save()
    {
        // Settle the array before it is written rather than after it is read
        // back. A turn killed between asking for tools and hearing back would
        // otherwise reach the disk broken and leave the repair to the next load -
        // and a file that is correct on disk is the only version of this that
        // survives a crash between the write and the reopen.
        dropIncompleteRounds();

        const Json doc = toJson();
        const auto f = file();

        f.getParentDirectory().createDirectory();

        const auto temp = f.getSiblingFile (f.getFileNameWithoutExtension() + ".tmp");
        if (! temp.replaceWithText (juce::String (doc.dump()), false, false, "\n"))
            return;

        if (temp.getSize() == 0)
        {
            temp.deleteFile();
            return;
        }

        f.deleteFile();
        if (! temp.moveFileTo (f))
            temp.deleteFile();

        // The pointer the standalone resumes from (see resumeLast). Written after
        // the session itself, so a crash between the two leaves a last-id that
        // points at a file which at least exists.
        f.getSiblingFile (lastFileName())
            .replaceWithText (juce::String (Json { { "id", id_.toStdString() } }.dump()),
                              false, false, "\n");

        trace ("save: " + id_ + " messages=" + juce::String ((int) messageCount()));
        prune();
    }

private:
    // ERRA_AI_SESSION_TRACE=<file> says which of the four ways this instance got
    // its id (born fresh, resumed the last one, adopted a project's, started a new
    // one). Off unless asked for, and it exists because "the conversation came
    // back empty" has exactly four possible causes and they are indistinguishable
    // from the outside - the standalone hands the plugin a state blob of its own,
    // so "no project" and "old project" look the same from in here.
    static void trace (const juce::String& what)
    {
        const juce::String path = envUtf8 ("ERRA_AI_SESSION_TRACE");

        if (path.isNotEmpty())
            juce::File (path)
                .appendText ("[" + juce::Time::getCurrentTime().toString (false, true, true, true)
                                 + "] " + what + "\n");
    }

    static juce::String lastFileName() { return "last.json"; }

    void bumpGeneration() { generation_.fetch_add (1, std::memory_order_relaxed); }

    static juce::String now()
    {
        return juce::Time::getCurrentTime().toISO8601 (true);
    }

    // ERRA_AI_SESSION_DIR points the whole store somewhere else, on the same
    // contract as ERRA_SYNTH_TAB and ERRA_SYNTH_AI_NOTES: it changes where the
    // test writes, never what a shipped plugin would do.
    //
    // It exists because a test could not isolate this any other way.
    // userApplicationDataDirectory comes from SHGetKnownFolderPath, so pointing
    // %APPDATA% at a temp folder changes nothing - the probe tried that first and
    // ended up writing into the user's real conversations (and, because it only
    // cleaned up files it had created itself, appending to an existing one on
    // every run). See AGENT_PITFALLS.md 12.2.
    static juce::File directory()
    {
        const juce::String elsewhere = envUtf8 ("ERRA_AI_SESSION_DIR");

        if (elsewhere.isNotEmpty())
            return juce::File (elsewhere);

        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("ErraSynth")
                   .getChildFile ("ai")
                   .getChildFile ("sessions");
    }

    void startFresh()
    {
        {
            const juce::ScopedLock sl (convoLock_);
            count_ = 0;
        }

        id_ = juce::Uuid().toString();
        created_ = now();
        trace ("startFresh: " + id_);
    }

    Json toJson() const
    {
        Json messages = Json::array();
        {
            const juce::ScopedLock sl (convoLock_);
            for (std::size_t i = 0; i < count_; ++i)
                messages.push_back (messages_[i]);
        }

        // A check belongs to this running processor. Retain the conversation,
        // but strip transient readback IDs from the saved tool exchange only.
        auto stripCheck = [] (Json& text)
        {
            if (! text.is_string()) return;
            const auto& s = text.get_ref<const std::string&>();
            if (s.find ("checkId") == std::string::npos) return;
            auto body = Json::parse (s, nullptr, false);
            if (! body.is_object() || ! body.count ("checkId")) return;
            body["checkId"] = "[expired]";
            text = body.dump();
        };
        for (auto& m : messages)
        {
            if (roleOf (m) == "tool" && m.count ("content")) stripCheck (m["content"]);
            if (roleOf (m) == "assistant" && m.count ("tool_calls") && m["tool_calls"].is_array())
                for (auto& call : m["tool_calls"])
                    if (call.count ("function") && call["function"].count ("arguments"))
                        stripCheck (call["function"]["arguments"]);
        }

        // Version 2 added `_thinking` to assistant messages - the model's
        // deliberation, for the reader only (see requestMessages). Nothing in
        // load() branches on the number: an older file simply has none of that
        // key, and this one strips it on the way out, so both read the same.
        return Json { { "version", 2 },
                      { "id", id_.toStdString() },
                      { "created", created_.toStdString() },
                      { "updated", now().toStdString() },
                      { "messages", messages } };
    }

    // Oldest first, by modification time, and the current session is never a
    // candidate: it was just written, so it sorts last anyway, and deleting the
    // file this instance is writing to would be a self-inflicted data loss.
    // `last.json` is a pointer, not a session - it is skipped by name.
    void prune() const
    {
        auto files = directory().findChildFiles (juce::File::findFiles, false, "*.json");
        files.removeIf ([] (const juce::File& f) { return f.getFileName() == lastFileName(); });

        if ((int) files.size() <= kKeepSessions)
            return;

        std::sort (files.begin(), files.end(),
                   [] (const juce::File& a, const juce::File& b)
                   {
                       return a.getLastModificationTime() > b.getLastModificationTime();
                   });

        for (int i = kKeepSessions; i < files.size(); ++i)
            if (files.getReference (i).getFileNameWithoutExtension() != id_)
                files.getReference (i).deleteFile();
    }

    static std::string roleOf (const Json& m)
    {
        return m.count ("role") != 0 && m["role"].is_string()
                   ? m["role"].get<std::string>() : std::string();
    }

    static std::size_t toolCallCount (const Json& m)
    {
        if (roleOf (m) != "assistant")
            return 0;
        if (m.count ("tool_calls") == 0 || ! m["tool_calls"].is_array())
            return 0;
        return (std::size_t) m["tool_calls"].size();
    }

    static std::size_t thinkingBytes (const Json& m)
    {
        if (! m.is_object() || m.count ("_thinking") == 0 || ! m["_thinking"].is_string())
            return 0;

        return m["_thinking"].get<std::string>().size();
    }

    // Over the thought budget: give it back from the oldest turn first.
    //
    // Two passes rather than one, because the two remedies differ in kind.
    // Shrinking keeps the receipt - the reader still sees that this turn thought,
    // and how much - so it runs over the whole array before anything is removed.
    // Removing is the last resort, and it takes `_thinkingChars` with it: a
    // message that reported a count and had no text under it would open onto
    // nothing, which is worse than a turn that honestly shows no thought.
    //
    // Oldest first is not arbitrary. The turns at the end are the ones on screen;
    // the oldest thought is the least likely to be reopened, and when it is, the
    // head of it is where the plan was anyway.
    void fitThinkingLocked()
    {
        std::size_t total = 0;
        for (std::size_t i = 0; i < count_; ++i)
            total += thinkingBytes (messages_[i]);

        if (total <= kThinkingBudgetBytes)
            return;

        for (std::size_t i = 0; i < count_ && total > kThinkingBudgetBytes; ++i)
        {
            Json& m = messages_[i];
            const std::size_t len = thinkingBytes (m);
            if (len <= kThinkingShrinkTo)
                continue;

            const std::string full = m["_thinking"].get<std::string>();

            // The header reports the turn, not what the store could afford: a
            // thought that was 2500 chars and is now 1000 still reads
            // "thought 2500 chars", and the body under it says it was cut.
            if (m.count ("_thinkingChars") == 0)
                m["_thinkingChars"] = juce::String::fromUTF8 (full.c_str(), (int) full.size()).length();

            std::string head = cutUtf8 (full, kThinkingShrinkTo);
            total -= full.size() - head.size();
            m["_thinking"] = std::move (head);
        }

        for (std::size_t i = 0; i < count_ && total > kThinkingBudgetBytes; ++i)
        {
            Json& m = messages_[i];
            if (! m.is_object() || m.count ("_thinking") == 0)
                continue;

            total -= thinkingBytes (m);
            m.erase ("_thinking");
            m.erase ("_thinkingChars");
        }
    }

    // Over the cap: drop the oldest turn, never a `tool` reply on its own - the
    // window would then start with a reply to a question that is no longer in it,
    // and the same provider rule that `dropIncompleteRounds` enforces in the
    // array rejects that at the head.
    void trimLocked()
    {
        if (count_ <= kKeepMessages)
            return;

        std::size_t drop = count_ - kKeepMessages;
        while (drop < count_ && roleOf (messages_[drop]) == "tool")
            ++drop;

        if (drop >= count_)
            return;

        for (std::size_t i = 0; i + drop < count_; ++i)
            messages_[i] = std::move (messages_[i + drop]);

        count_ -= drop;
    }

    // The one statement of the pairing rule, run over the whole array.
    //
    // An assistant message carrying N `tool_calls` must be followed by exactly
    // that many `tool` replies, and a `tool` reply must be preceded by the
    // message that asked for it. Both halves are enforced here, by compaction
    // rather than by deletion-and-shift: `out` trails `i`, and `i` never revisits
    // a kept message, so the whole pass is one sweep.
    void dropIncompleteRoundsLocked()
    {
        std::size_t i = 0;         // reading cursor
        std::size_t out = 0;       // writing cursor, always <= i

        auto keep = [this, &out] (std::size_t at)
        {
            if (out != at)     // never self-move-assign a Json: the node is the
                messages_[out] = std::move (messages_[at]);   // source of its own move
            ++out;
        };

        while (i < count_)
        {
            if (roleOf (messages_[i]) == "tool")
            {
                // A reply with nothing that asked for it. Only reachable when the
                // message that asked was already dropped above (a round is only
                // dropped while its replies are still in front of it), so it is
                // an orphan by construction and goes.
                ++i;
                continue;
            }

            const std::size_t calls = toolCallCount (messages_[i]);
            if (calls == 0)
            {
                keep (i);
                ++i;
                continue;
            }

            std::size_t replies = 0;
            while (i + 1 + replies < count_ && roleOf (messages_[i + 1 + replies]) == "tool")
                ++replies;

            if (replies < calls)
            {
                // The half-answered round. The assistant message and the replies
                // that did come back both go: keeping the replies alone is the
                // orphan case above, and keeping the assistant message alone
                // promises the model results it never received.
                i += 1 + replies;
                continue;
            }

            keep (i);

            // Only as many replies as were asked for. A surplus is not this
            // round's: the extras are left for the orphan branch above, which is
            // the only place that can be sure they answer nothing.
            const std::size_t took = std::min (replies, calls);
            for (std::size_t k = 0; k < took; ++k)
                keep (i + 1 + k);
            i += 1 + took;
        }

        count_ = out;
    }

    std::array<Json, kMaxMessages> messages_ {};
    std::size_t count_ = 0;
    mutable juce::CriticalSection convoLock_;

    std::deque<UndoStep> undo_;
    mutable juce::CriticalSection undoLock_;

    juce::String id_;
    juce::String created_;

    // Set the first time a project names this instance's session. Until then the
    // instance is free to resume the last one off the disk (resumeLast), which is
    // what makes the standalone behave like an application rather than like
    // something with amnesia.
    bool claimed_ = false;

    // Read by the page's timer, written by a project load and by "new". Relaxed
    // is enough: the only thing it orders is "rebuild what you are showing", and
    // the rebuild takes the conversation lock for the content itself.
    std::atomic<std::uint32_t> generation_ { 0 };
};

} // namespace osai
