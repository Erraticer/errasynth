#pragma once

// ErraSynth's AI agent knowledge, the layer under AiPage.
//
// The AI page used to carry the agent's entire education inside one string in
// systemPrompt(): who it is, what the control families are called, and which
// units not to guess. That is a ceiling, not a design - a sentence cannot be
// versioned, cannot be shipped separately, and cannot be written by anybody who
// is not editing C++.
//
// So the knowledge is documents now, in two parts:
//
//   prompts/system.md     the persona. Always in front of the model.
//   skills/**/*.md        reference / howto / recipe / explanation documents.
//                         Only the index (id + when) is always in front of the
//                         model; the text arrives when the model asks for it by
//                         name through load_skill.
//
// That split is the whole trick. What the model carries on every call grows
// with the *number* of documents - one line each - and not with their length,
// so the library can keep growing without the prompt budget moving. The names
// of that pair are in docs/AI_AGENT_KNOWLEDGE.md, which is also where the
// naming rules and the drift check are written down.
//
// The same documents can also be written by the user, which is the second half
// of the design and the reason this file has a merge in it. There are three
// sources, and they stack:
//
//   the compiled-in table   comes from agent_manifest.json, ships in the binary
//   ERRA_SYNTH_AGENT_DIR    replaces the table outright, for authoring
//   Documents/ErraSynth/Agent/skills   the user's own, merged on top by id
//
// The first two answer "where does the knowledge come from"; the third answers
// "who else may write it". A user document with a new id is added to the index;
// one whose id matches a compiled-in document replaces it. It cannot replace
// the persona - see mergeById.
//
// That the user's half lives in Documents and not in AppData is deliberate and
// is the same call Presets and Skins make: it is the user's material, it should
// be visible, editable, deletable and backed up without being told where to
// look. See the layer table in docs/AI_AGENT_KNOWLEDGE.md.
//
// Deliberately free of JUCE, like AiProviderProtocol.h beside it: everything
// here is string work over std::string, so the frontmatter parser and the index
// can be asserted without a plugin, a socket or a build tree. The offline test
// is _ws/_ai_provider_test.cpp.
//
// The documents reach the binary through juce_add_binary_data and a table
// generated from Source/ai/agent_manifest.json by tools/gen_agent_embedded.py
// (see CMakeLists.txt). When the table is not on the include path - which is
// the case in that offline test - this header still compiles and simply has no
// documents, so the parser below can be tested on its own.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace agent
{

// One compiled-in document: the facts the generated table can supply. Kept
// apart from Doc because the table is produced from a manifest and an id is all
// it can honestly know until the bytes are parsed.
struct RawDoc
{
    const char* id;
    const char* text;
    std::size_t size;
};

// A parsed document. The header fields are the author's, the body is the text
// the model gets back from load_skill.
struct Doc
{
    std::string id;      // from `name:`, and required to equal the file name
    std::string type;    // reference / howto / recipe / explanation / prompt
    std::string when;    // one line: when this document should be loaded
    std::string tools;   // a hint only; never validated
    std::string body;    // everything after the header
    std::vector<std::string> scope;   // parameter prefixes this document owns
    int version = 1;

    // Which layer this copy came from. The user's version of a document wins
    // over the compiled-in one, and once the two have been merged by id the
    // only way to tell which of them survived is to record it here. The tests
    // assert on it; a UI that wants to mark the user's own documents will too.
    bool fromUser = false;

    bool isPersona() const { return type == "prompt"; }
};

namespace detail
{

inline std::string trim (const std::string& s)
{
    std::size_t begin = 0;
    std::size_t end = s.size();
    while (begin < end && std::isspace ((unsigned char) s[begin]) != 0)
        ++begin;
    while (end > begin && std::isspace ((unsigned char) s[end - 1]) != 0)
        --end;
    return s.substr (begin, end - begin);
}

struct Frontmatter
{
    bool present = false;
    std::vector<std::pair<std::string, std::string>> fields;
    std::string body;
};

// The same reader as tools/validate_agent_docs.py:split_frontmatter, and it has
// to stay the same reader. A hand-rolled YAML-lite rather than a YAML
// dependency, because the two sides only ever need `key: value` lines and the
// validator already has to check exactly this shape.
inline Frontmatter splitFrontmatter (const std::string& text)
{
    Frontmatter out;

    // Split on '\n' and drop a trailing '\r'. .gitattributes forces LF in the
    // repository, but a file dropped in by another tool can still arrive with
    // CRLF, and then the closing `---` would not compare equal to anything and
    // the whole document would silently lose its header.
    std::vector<std::string> lines;
    std::string line;
    for (char c : text)
    {
        if (c == '\n')
        {
            if (! line.empty() && line.back() == '\r')
                line.pop_back();
            lines.push_back (line);
            line.clear();
        }
        else
        {
            line.push_back (c);
        }
    }
    if (! line.empty() && line.back() == '\r')
        line.pop_back();
    lines.push_back (line);

    if (lines.empty() || trim (lines[0]) != "---")
    {
        // No header at all. Keep the text anyway: a document that has lost its
        // header should still load and be readable, rather than turning into a
        // name in the index that hands back nothing. The validator rejects a
        // headerless file before it can ship, so this is the runtime being
        // forgiving rather than a shape anything is expected to be in.
        out.body = text;
        return out;
    }

    std::size_t close = 0;
    for (std::size_t i = 1; i < lines.size(); ++i)
        if (trim (lines[i]) == "---")
        {
            close = i;
            break;
        }
    if (close == 0)
    {
        // An opening `---` that is never closed is not a header - treating it as
        // one would swallow the body.
        out.body = text;
        return out;
    }

    out.present = true;

    for (std::size_t i = 1; i < close; ++i)
    {
        const std::string entry = trim (lines[i]);
        if (entry.empty() || entry[0] == '#')
            continue;
        const std::size_t colon = entry.find (':');
        if (colon == std::string::npos)
            continue;
        out.fields.emplace_back (trim (entry.substr (0, colon)),
                                 trim (entry.substr (colon + 1)));
    }

    // Join the rest, letting the leading blank lines fall away. That is what
    // the validator's lstrip("\n") does, and the two have to agree or the
    // character count it enforces is not the one that ships.
    for (std::size_t i = close + 1; i < lines.size(); ++i)
    {
        if (! out.body.empty())
            out.body += '\n';
        out.body += lines[i];
    }

    return out;
}

inline std::vector<std::string> splitScope (const std::string& value)
{
    std::string text = trim (value);

    // `[]` and `[a, b]` are accepted so that a document with no scope can say
    // so out loud instead of leaving the line out and looking like an oversight.
    if (text.size() >= 2 && text.front() == '[' && text.back() == ']')
        text = text.substr (1, text.size() - 2);

    std::vector<std::string> out;
    std::string piece;
    for (std::size_t i = 0; i <= text.size(); ++i)
    {
        if (i == text.size() || text[i] == ',')
        {
            const std::string t = trim (piece);
            if (! t.empty())
                out.push_back (t.back() == '*' ? t.substr (0, t.size() - 1) : t);
            piece.clear();
        }
        else
        {
            piece.push_back (text[i]);
        }
    }
    return out;
}

}   // namespace detail

// Parse one document. `fallbackId` is used when the header omits `name`, which
// the validator rejects but the runtime should still survive: an id-less
// document is better than a crash, and it will simply never be loadable.
inline Doc parseDoc (const std::string& text, const std::string& fallbackId)
{
    Doc doc;
    const detail::Frontmatter front = detail::splitFrontmatter (text);

    for (const auto& field : front.fields)
    {
        if (field.first == "name")
            doc.id = field.second;
        else if (field.first == "type")
            doc.type = field.second;
        else if (field.first == "when")
            doc.when = field.second;
        else if (field.first == "tools")
            doc.tools = field.second;
        else if (field.first == "scope")
            doc.scope = detail::splitScope (field.second);
        else if (field.first == "version")
            doc.version = std::atoi (field.second.c_str());
    }

    if (doc.id.empty())
        doc.id = fallbackId;

    doc.body = front.body;
    return doc;
}

inline std::vector<Doc> parseDocs (const RawDoc* raw, std::size_t count)
{
    std::vector<Doc> out;
    for (std::size_t i = 0; i < count; ++i)
    {
        const std::string text (raw[i].text, raw[i].size);
        out.push_back (parseDoc (text, raw[i].id != nullptr ? raw[i].id : ""));
    }
    return out;
}

// ---- reading the parsed set ---------------------------------------------

inline const Doc* findDoc (const std::vector<Doc>& docs, const std::string& id)
{
    for (const Doc& doc : docs)
        if (doc.id == id)
            return &doc;
    return nullptr;
}

inline const Doc* personaOf (const std::vector<Doc>& docs)
{
    for (const Doc& doc : docs)
        if (doc.isPersona())
            return &doc;
    return nullptr;
}

// What the model is told it can load. Name and `when`, never the body: this is
// the line that keeps the fixed prompt cost proportional to the number of
// documents rather than to their length.
inline std::string formatIndex (const std::vector<Doc>& docs)
{
    std::string out = "Documents you can load with load_skill. Load the matching "
                      "one before you start setting parameters; the index is all "
                      "you have until you do.\n";

    for (const Doc& doc : docs)
    {
        if (doc.isPersona())
            continue;
        out += "- " + doc.id + ": " + (doc.when.empty() ? "(no description)" : doc.when);
        out += '\n';
    }

    return out;
}

// The names, for an error the model can act on: `unknown skill: x, available:
// a, b, c` is the same shape as the control server's `unknown control`, which
// is what lets the model correct itself instead of guessing again.
inline std::string nameList (const std::vector<Doc>& docs)
{
    std::string out;
    for (const Doc& doc : docs)
    {
        if (doc.isPersona())
            continue;
        if (! out.empty())
            out += ", ";
        out += doc.id;
    }
    return out;
}

// Two document sets becoming one, and the whole of the layering is in here.
//
// A document in `layer` whose id already exists in `base` replaces it; one
// whose id is new is appended, so nothing the developer wrote is lost by the
// user having written something. That is the difference between this and the
// ERRA_SYNTH_AGENT_DIR hook further down, which hands back its directory
// instead of the compiled-in set - "add my own" against "I am editing the
// knowledge itself".
//
// Order matters for exactly one thing: the index the model reads lists
// documents in this order, so the user's additions land at the end and a
// replaced document keeps its place among its neighbours.
inline std::vector<Doc> mergeById (std::vector<Doc> base, const std::vector<Doc>& layer)
{
    for (const Doc& doc : layer)
    {
        const auto it = std::find_if (base.begin(), base.end(),
                                      [&doc] (const Doc& existing) { return existing.id == doc.id; });

        // A user document does not get to take over the persona, however it
        // names itself.
        //
        // The id is the file name in the user layer, so a file called
        // `system.md` written as anything *except* `type: prompt` would replace
        // the assistant's entire set of instructions with itself - reading the
        // persona's id out of the index without ever declaring it as one, which
        // is exactly the hole the `type: prompt` rule closes from the other
        // side. Skipping the document means the worst a file in a content
        // folder can do to the persona is nothing at all.
        if (it != base.end() && it->isPersona() && doc.fromUser)
            continue;

        if (it == base.end())
            base.push_back (doc);
        else
            *it = doc;
    }
    return base;
}

// ---- where the documents come from --------------------------------------
//
// Two sources, and one environment variable between them. In a shipped build
// the table generated from the manifest is the only source. When
// ERRA_SYNTH_AGENT_DIR points at a directory of documents, that directory wins
// and is re-read whenever it changes - which is what makes writing the
// knowledge bearable: edit a file, save, ask again, no rebuild.
//
// The cost of that check is a directory walk per request, so it only happens
// while the variable is set. A shipped plugin never pays it.

namespace detail
{

inline bool overlayRequested()
{
    const char* dir = std::getenv ("ERRA_SYNTH_AGENT_DIR");
    return dir != nullptr && *dir != '\0';
}

inline std::string overlayDir()
{
    const char* dir = std::getenv ("ERRA_SYNTH_AGENT_DIR");
    return dir != nullptr ? std::string (dir) : std::string();
}

struct DirStamp
{
    std::size_t files = 0;
    std::size_t names = 0;
    std::filesystem::file_time_type newest {};

    bool operator== (const DirStamp& other) const
    {
        return files == other.files && names == other.names && newest == other.newest;
    }
};

// Walk a directory, collecting *.md and a cheap fingerprint of the whole tree
// in one pass. Rebuilding the document set is the point of the hook, so the
// walk is not extra work - only the comparison is.
//
// `names` is not decoration. A rename changes neither the count nor any
// timestamp, so a stamp built from those two alone reports "unchanged" for a
// directory whose *ids* have all moved - and in the user layer the file name is
// the id, which makes a rename the single most likely edit there is. XOR of a
// per-file hash keeps the sum independent of the order the walk happens to
// return, so a directory that did not change cannot look changed either.
inline void collect (const std::filesystem::path& root, DirStamp& stamp,
                     std::vector<std::pair<std::string, std::filesystem::path>>& found)
{
    std::error_code code;
    if (! std::filesystem::is_directory (root, code))
        return;

    for (std::filesystem::recursive_directory_iterator it (root, code), end; it != end;
         it.increment (code))
    {
        if (code)
            break;
        if (! it->is_regular_file (code))
            continue;
        if (it->path().extension() != ".md")
            continue;

        ++stamp.files;
        const auto written = std::filesystem::last_write_time (it->path(), code);
        if (! code && written > stamp.newest)
            stamp.newest = written;

        const std::string id = it->path().stem().string();

        std::size_t hash = 1469598103934665603ULL;   // FNV-1a, over the name alone
        for (char c : id)
        {
            hash ^= (unsigned char) c;
            hash *= 1099511628211ULL;
        }
        stamp.names ^= hash;

        found.emplace_back (id, it->path());
    }
}

// One file's bytes, or false and `text` untouched. Shared by the overlay walk,
// the user layer and the notes reader below. Binary mode, because the
// character count the validator enforces is the file's length and not the
// platform's idea of how many bytes a line takes.
//
// On Windows the handle is opened with the wide path. std::filesystem::path
// keeps the text as UTF-16 there, and going back through .string() would
// convert it to the native code page - which turns any document under a user
// name, or a Documents folder, that is not ASCII into a path that opens
// nothing. The failure is silent and total: no documents, no error.
inline bool readWholeFile (const std::filesystem::path& file, std::string& text)
{
    std::error_code code;
    const auto size = std::filesystem::file_size (file, code);
    if (code)
        return false;

    text.assign ((std::size_t) size, '\0');

    std::FILE* handle = nullptr;
#if defined(_MSC_VER)
    if (_wfopen_s (&handle, file.c_str(), L"rb") != 0)
        handle = nullptr;
#else
    handle = std::fopen (file.string().c_str(), "rb");
#endif
    if (handle == nullptr)
        return false;

    const std::size_t read = std::fread (&text[0], 1, text.size(), handle);
    std::fclose (handle);
    text.resize (read);
    return true;
}

inline DirStamp stampOf (const std::string& dir)
{
    DirStamp stamp;
    std::vector<std::pair<std::string, std::filesystem::path>> found;
    const std::filesystem::path root (dir);
    collect (root / "prompts", stamp, found);
    collect (root / "skills", stamp, found);
    return stamp;
}

inline std::vector<Doc> fromOverlay (const std::string& dir)
{
    std::vector<std::pair<std::string, std::filesystem::path>> found;
    DirStamp stamp;
    const std::filesystem::path root (dir);
    collect (root / "prompts", stamp, found);
    collect (root / "skills", stamp, found);

    std::vector<Doc> out;
    for (const auto& item : found)
    {
        std::string text;
        if (! readWholeFile (item.second, text))
            continue;       // vanished between the walk and the read
        out.push_back (parseDoc (text, item.first));
    }
    return out;
}

// ---- the user's layer ----------------------------------------------------
//
// Two rules, and both exist for the same reason: tools/validate_agent_docs.py
// stands between the compiled-in documents and the model, and there is nothing
// at all between a file the user dropped into Documents five seconds ago and
// the model. So the runtime has to be the one that cannot be surprised.
//
//   1. **The file name is the id.** `name:` is read by parseDoc and then
//      overwritten here. If the header won, a file called `notes.md` could
//      declare itself `oscillators` and quietly replace a reference document,
//      and two files claiming one name would be decided by whichever order the
//      directory walk returned - which is not a rule anybody can reason about.
//      Taking the stem means the index the model is shown always names a file
//      the user can see in the folder.
//
//   2. **`type: prompt` is skipped.** The persona is the developer's voice and
//      it ships in the binary. A document in a content folder is allowed to add
//      to what the assistant knows, not to decide who it is.
//
// Reading the file name also settles the naming question L1 answers with a
// validator: a document the user copied out of the plugin's own set already has
// `name:` equal to its stem, so it needs no change on the way in.
inline std::vector<Doc> userLayerFrom (const std::string& dir)
{
    std::vector<std::pair<std::string, std::filesystem::path>> found;
    DirStamp stamp;

    // u8path, not path: the string arrives from juce::String::toStdString(),
    // which is UTF-8, while std::filesystem::path(std::string) reads its input
    // as the native code page. On a machine whose user name or Documents folder
    // is not ASCII the second one produces a different directory, and the layer
    // silently reads nothing.
    collect (std::filesystem::u8path (dir), stamp, found);

    std::vector<Doc> out;
    for (const auto& item : found)
    {
        if (item.first.empty())
            continue;

        std::string text;
        if (! readWholeFile (item.second, text))
            continue;

        Doc doc = parseDoc (text, item.first);
        if (doc.isPersona())
            continue;

        doc.id = item.first;
        doc.fromUser = true;
        out.push_back (std::move (doc));
    }
    return out;
}

inline DirStamp userStampOf (const std::string& dir)
{
    DirStamp stamp;
    std::vector<std::pair<std::string, std::filesystem::path>> found;
    collect (std::filesystem::u8path (dir), stamp, found);
    return stamp;
}

// Where the user's layer is. A function-local static in an inline function, so
// there is one slot for the process rather than one per translation unit.
inline std::string& userDirSlot()
{
    static std::string dir;
    return dir;
}

}   // namespace detail

// The user layer's directory: Documents/ErraSynth/Agent/skills in a real
// install, empty in anything that has not set it - which includes the offline
// test, and is what makes "no user layer" the behaviour a build without a
// Documents folder gets rather than a case to guard.
//
// The application sets this, because the path is a JUCE question and this
// header is deliberately JUCE-free. Called once from the plugin's constructor,
// before any request can exist; docs() reads it from the chat worker thread and
// does not synchronise, on the grounds that a second writer would be a bug and
// not a state to tolerate.
inline void setUserDocsDir (const std::string& dir) { detail::userDirSlot() = dir; }
inline std::string userDocsDir() { return detail::userDirSlot(); }

// The compiled-in table's one entry point. Declared here, defined at the bottom
// of this file - either by the generated table or, when there is none to
// generate from, by the empty fallback beside it. Both are included at global
// scope, which is not a stylistic choice; see the note at the bottom.
inline const RawDoc* embeddedDocs (std::size_t& count);

namespace detail
{

// The two halves of the document set, each re-read on its own evidence.
//
// Two functions rather than one because they watch different things. The base
// moves when the compiled-in table has not been read yet, or when the
// environment points at a directory whose *contents* changed; the user layer
// moves when a file under Documents appears, is renamed, is edited or is
// deleted. A single combined condition would have to be the union of both, and
// would then rebuild the compiled-in set every time the user saved a file.
//
// Both report "the file was re-read", and that is the whole contract: the
// caller only needs to know whether what it is holding is still current.

inline bool reloadBase (std::vector<Doc>& out)
{
    static bool loaded = false;
    static bool wasOverlay = false;
    static DirStamp stamp;

    // `wasOverlay` is not bookkeeping. Without it, turning the environment
    // variable on while it pointed at an empty directory would compare two
    // default stamps, call the set unchanged, and leave the compiled-in
    // documents in place - the overlay silently doing nothing, which is the
    // one failure mode a hook like this must not have.
    const bool overlay = overlayRequested();

    if (! overlay)
    {
        if (loaded && ! wasOverlay)
            return false;

        std::size_t count = 0;
        const RawDoc* raw = embeddedDocs (count);
        out = parseDocs (raw, count);
        loaded = true;
        wasOverlay = false;
        return true;
    }

    const std::string dir = overlayDir();
    const DirStamp now = stampOf (dir);

    if (loaded && wasOverlay && now == stamp)
        return false;

    out = fromOverlay (dir);
    stamp = now;
    loaded = true;
    wasOverlay = true;
    return true;
}

inline bool reloadUser (std::vector<Doc>& out)
{
    static bool loaded = false;
    static std::string source;
    static DirStamp stamp;

    const std::string current = userDirSlot();

    // No directory configured - the offline test, and any build that never
    // called setUserDocsDir. Clearing rather than skipping means a slot that is
    // emptied at runtime takes its documents with it instead of leaving the
    // last read set behind.
    if (current.empty())
    {
        if (loaded && source.empty())
            return false;

        out.clear();
        source.clear();
        stamp = DirStamp();
        loaded = true;
        return true;
    }

    const DirStamp fingerprint = userStampOf (current);

    if (loaded && current == source && fingerprint == stamp)
        return false;

    out = userLayerFrom (current);
    source = current;
    stamp = fingerprint;
    loaded = true;
    return true;
}

}   // namespace detail

// The document set: the compiled-in documents, or the environment overlay that
// replaces them, with the user's own layer merged on top by id.
//
// Called from the chat worker thread while a request is being built, and
// several times within one request (the persona, the index, a load_skill body).
// Each call therefore fingerprints both directories - a readdir and a stat per
// document, over the tens of files a knowledge set holds, which is nothing
// beside the HTTP request the same call is there to serve.
//
// Never called from the audio thread.
inline const std::vector<Doc>& docs()
{
    static std::vector<Doc> base;
    static std::vector<Doc> user;
    static std::vector<Doc> cache;
    static bool built = false;

    const bool baseMoved = detail::reloadBase (base);
    const bool userMoved = detail::reloadUser (user);

    if (! built || baseMoved || userMoved)
    {
        cache = mergeById (base, user);
        built = true;
    }

    return cache;
}

// The persona, which goes in front of every request.
inline std::string corePersona()
{
    if (const Doc* doc = personaOf (docs()))
        if (! doc->body.empty())
            return doc->body;

    // Nothing compiled in and no overlay - which ERRA_SYNTH_AGENT_DIR can
    // really produce, by pointing at a directory with no system.md in it. A
    // short, honest fallback beats an empty system message: the tools are still
    // described to the model by their own schemas, so it can still work, it
    // just has no manners. One line of identity and one rule, deliberately not
    // a second copy of the persona - two copies of the same text drift, and the
    // one nobody reads is the one that rots.
    return "You are the sound designer inside ErraSynth, a subtractive "
           "synthesizer: you work it through the tools you have been given. Read "
           "before you write, and keep prose short.";
}

// The index of loadable documents.
inline std::string skillIndex()
{
    const std::vector<Doc>& all = docs();
    if (nameList (all).empty())
        return std::string();
    return formatIndex (all);
}

// One document's text, or empty when there is no such document. The caller is
// expected to have said which names it does know.
inline std::string skillText (const std::string& id)
{
    if (const Doc* doc = findDoc (docs(), id))
        return doc->body;
    return std::string();
}

inline std::string availableNames()
{
    return nameList (docs());
}

// ---- the reply language --------------------------------------------------
//
// The directive that closes the system message when the user is writing in
// Chinese, and an empty string otherwise.
//
// It is a function rather than a sentence written at the call site for one
// reason: this is the rule whose failure is silent. Nothing errors when the
// model answers in the wrong language - an answer arrives, it is simply in the
// language the user did not type - so the only place it can be caught cheaply
// is the offline check, and a check needs the text as a value.
//
// The carve-out is part of the rule rather than decoration. A model told only
// "answer in Chinese" translates the words that have to stay put: the
// parameter names it is about to write, and the sound words - sub bass, growl,
// wavetable - that a producer reads in English whichever language the sentence
// around them is in.
//
// Empty for every other language, deliberately. The persona carries the
// general "follow the user" rule, and a line claiming to know which language a
// message was written in would be wrong the first time someone wrote in
// Japanese.
inline std::string replyLanguageNote (bool userWroteChinese)
{
    if (! userWroteChinese)
        return std::string();

    return "\n\nAnswer in Chinese. The words that name a sound, a control or an "
           "enum stay English - \"sub bass\", \"growl\", \"wavetable\", \"cutoff\" "
           "- because translating those makes the answer harder to read, not "
           "easier.";
}

// ---- the user's own notes -----------------------------------------------
//
// The third source, and the only one the user owns. The persona and the skills
// are compiled in and ship with the version; the notes are a markdown file on
// the user's disk that the agent appends to and the user can open in any
// editor. Every other thing the agent knows is a build artifact. This is the
// one part of its education a user can read, correct or throw away.
//
// They are resident - in front of the model on every call - like the persona
// and unlike the skills. A skill arrives when the model asks for it, which only
// helps a model that already knows to ask; a note has to be there before it
// decides anything, or the correction it carries is gone the moment the
// conversation is trimmed. So notes cost prompt budget every call, which is
// affordable only because a note is a sentence rather than a manual - the rule
// write_note's own description states.
//
// The path arrives as a std::string rather than being worked out here: this
// header has no JUCE, and where the user's Documents folder is is a JUCE
// question. Keeping it a parameter is also what lets the clipping and the
// injection shape be asserted offline, in _ws/_ai_provider_test.cpp.

struct NoteLimits
{
    std::size_t maxLines = 200;
    std::size_t maxBytes = 25u * 1024u;
};

// What read_note asks for: high enough that a file a person wrote is never cut,
// low enough that the tool cannot become a way to pour an arbitrary file into
// the conversation.
inline NoteLimits wholeNotes()
{
    return NoteLimits { 1000000u, 64u * 1024u };
}

struct Notes
{
    std::string body;        // the part that goes in front of the model
    std::size_t bytes = 0;   // the whole file, for the page to describe
    std::size_t lines = 0;
    bool present = false;
    bool truncated = false;
};

// The first `maxLines` lines or the first `maxBytes` bytes, whichever comes
// first, always cut on a line boundary. Half a sentence of a preference is
// worse than none: the model would act on the half it can see.
//
// A first line longer than the whole byte budget is kept anyway. A note file
// with one enormous line is a user who pasted something, and handing over
// nothing would leave the agent with no notes and no idea that any exist.
inline std::string clipNotes (const std::string& text, NoteLimits limits, bool& truncated)
{
    truncated = false;

    std::size_t lines = 0;
    std::size_t at = 0;
    while (at < text.size())
    {
        const std::size_t eol = text.find ('\n', at);
        const std::size_t end = eol == std::string::npos ? text.size() : eol + 1;

        if (lines > 0 && (lines >= limits.maxLines || end > limits.maxBytes))
        {
            truncated = true;
            return text.substr (0, at);
        }

        ++lines;
        at = end;
    }

    return text;
}

inline Notes loadNotes (const std::string& path, NoteLimits limits = NoteLimits())
{
    Notes notes;
    if (path.empty())
        return notes;

    std::string text;
    if (! detail::readWholeFile (std::filesystem::path (path), text))
        return notes;

    notes.present = true;
    notes.bytes = text.size();
    for (char c : text)
        if (c == '\n')
            ++notes.lines;
    if (! text.empty() && text.back() != '\n')
        ++notes.lines;

    notes.body = clipNotes (text, limits, notes.truncated);
    return notes;
}

// The wrapping the model sees. It says where the notes came from and who they
// belong to, because the file is the user's and can be edited behind the
// agent's back: a note the user rewrote has to beat one the agent remembers
// writing, and the only way that happens is if the model is told to let it.
inline std::string formatNotes (const Notes& notes)
{
    if (detail::trim (notes.body).empty())
        return std::string();

    std::string out =
        "What you have learned about how this user works, from notes you wrote in "
        "earlier sessions. They are reference rather than orders: if a note "
        "contradicts what the user is asking for now, their request wins and you "
        "should fix the note. Append with write_note when you learn something "
        "durable about them - a word they use for a sound, a preference they had "
        "to repeat, a folder they keep their material in. One sentence per note, "
        "and never parameter values: presets are the truth for those, so a copy "
        "here only goes stale.\n";

    if (notes.truncated)
        out += "\n(Your notes are longer than what you were given here. read_note "
               "returns the whole file.)\n";

    out += "\n";
    out += notes.body;
    return out;
}

// write_note's landing: appended, never rewritten. The file is shared with the
// user, who may have written in it by hand, so a tool that could replace the
// whole thing would be one bad turn away from deleting their work.
inline bool appendNote (const std::string& path, const std::string& text, std::string& error)
{
    error.clear();

    if (path.empty())
    {
        error = "no notes file is configured";
        return false;
    }

    const std::filesystem::path file (path);
    std::error_code code;
    const std::filesystem::path parent = file.parent_path();
    if (! parent.empty())
        std::filesystem::create_directories (parent, code);

    std::FILE* handle = nullptr;
#if defined(_MSC_VER)
    if (fopen_s (&handle, file.string().c_str(), "ab") != 0)
        handle = nullptr;
#else
    handle = std::fopen (file.string().c_str(), "ab");
#endif
    if (handle == nullptr)
    {
        error = "the notes file could not be opened for writing";
        return false;
    }

    // A blank line between entries, so two appends do not run together into one
    // paragraph the model then reads as a single thought.
    std::string block = "\n";
    block += text;
    if (block.back() != '\n')
        block += '\n';

    const std::size_t written = std::fwrite (block.data(), 1, block.size(), handle);
    std::fclose (handle);

    if (written != block.size())
    {
        error = "the notes file could not be written in full";
        return false;
    }
    return true;
}

}   // namespace agent

// The table generated from Source/ai/agent_manifest.json by
// tools/gen_agent_embedded.py, and wired up in CMakeLists.txt. It lands on the
// include path of the plugin build and is absent from the offline test's, which
// is the only thing that distinguishes the two.
//
// Deliberately past the closing brace above, at global scope. Included up there
// it would be read while `namespace agent` is still open, and MSVC treats a
// same-named namespace written inside itself as `::agent::agent` rather than as
// a reopening of `::agent` - the table compiles, and is invisible to `docs()`.
// The generated header's own `#include "BinaryData.h"` has the same problem one
// level down, and that one does not show up until the link step, where every
// resource symbol has gained a namespace it does not have in the library. Both
// are written up in the generator and in docs/AGENT_DOC_AUTHORING.md.
//
// __has_include is spelled out in full rather than probed into a macro and
// #ifdef'd afterwards: it is a C++17 operator, this target is C++17, and the
// two-step version leaks a macro name into every translation unit that includes
// this header.
#if __has_include("AgentKnowledge_embedded.h")
    #include "AgentKnowledge_embedded.h"
#else
namespace agent
{
// A build without the generated table - the offline protocol test, most of the
// time. The parser above is still fully testable; there is just nothing compiled
// in to parse. The same namespace reopened here is fine, because this one really
// is at global scope.
inline const RawDoc* embeddedDocs (std::size_t& count)
{
    count = 0;
    return nullptr;
}
}   // namespace agent
#endif
