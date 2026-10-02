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

#include <cctype>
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
    std::filesystem::file_time_type newest {};

    bool operator== (const DirStamp& other) const
    {
        return files == other.files && newest == other.newest;
    }
};

// Walk the overlay directory, collecting *.md and a cheap fingerprint of the
// whole tree in one pass. Rebuilding the document set is the point of the
// hook, so the walk is not extra work - only the comparison is.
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
        found.emplace_back (id, it->path());
    }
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
        std::error_code code;
        const auto size = std::filesystem::file_size (item.second, code);
        if (code)
            continue;

        std::string text ((std::size_t) size, '\0');
        std::FILE* file = nullptr;
#if defined(_MSC_VER)
        if (fopen_s (&file, item.second.string().c_str(), "rb") != 0)
            file = nullptr;
#else
        file = std::fopen (item.second.string().c_str(), "rb");
#endif
        if (file == nullptr)
            continue;
        const std::size_t read = std::fread (&text[0], 1, text.size(), file);
        std::fclose (file);
        text.resize (read);

        out.push_back (parseDoc (text, item.first));
    }
    return out;
}

}   // namespace detail

// The compiled-in table's one entry point. Declared here, defined at the bottom
// of this file - either by the generated table or, when there is none to
// generate from, by the empty fallback beside it. Both are included at global
// scope, which is not a stylistic choice; see the note at the bottom.
inline const RawDoc* embeddedDocs (std::size_t& count);

// The document set, parsed once. Called from the chat worker thread while a
// request is being built, never from the audio thread.
inline const std::vector<Doc>& docs()
{
    static std::vector<Doc> cache;
    static bool loaded = false;
    static detail::DirStamp stamp;

    if (! detail::overlayRequested())
    {
        if (! loaded)
        {
            std::size_t count = 0;
            const RawDoc* raw = embeddedDocs (count);
            cache = parseDocs (raw, count);
            loaded = true;
        }
        return cache;
    }

    const std::string dir = detail::overlayDir();
    const detail::DirStamp now = detail::stampOf (dir);

    if (! loaded || ! (now == stamp))
    {
        cache = detail::fromOverlay (dir);
        stamp = now;
        loaded = true;
    }
    return cache;
}

// The persona, which goes in front of every request.
inline std::string corePersona()
{
    if (const Doc* doc = personaOf (docs()))
        if (! doc->body.empty())
            return doc->body;

    // Nothing compiled in and no overlay. A short, honest fallback beats an
    // empty system message: the tools are still described to the model by their
    // own schemas, so it can still work, it just has no manners.
    return "You are the AI assistant inside ErraSynth, a subtractive synthesizer. "
           "You control it through the tools you have been given. Read before you "
           "write, and keep prose short.";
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
