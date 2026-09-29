#pragma once

// ErraSynth's AI-provider layer, protocol half.
//
// The AI page speaks one dialect internally - OpenAI's chat-completions shape -
// because that is what it was written against and what every local server
// (llama.cpp, Ollama, LM Studio) and most relay services already implement. The
// job of this file is to keep that internal shape and translate it on the way
// out and on the way back for the providers that do not speak it.
//
// It is deliberately free of JUCE. Everything here is JSON in, JSON out, or
// string assembly, so all three dialects can be exercised without a plugin
// instance, a socket or an API key - which is the only way to test them
// honestly. The transport that actually posts these plans lives in AIProvider.h,
// and the offline round-trip test is _ws/_ai_provider_test.cpp.

#include "json/json.h"

#include <cctype>
#include <string>
#include <utility>
#include <vector>

namespace osai
{

using Json = nlohmann::json;

// ---- which provider is this address? ------------------------------------

// Chosen from the address rather than from a field beside it.
//
// There is exactly one correct answer for a given URL and the URL is already on
// screen, so a provider dropdown would be a second place to be wrong about the
// same fact. This is the same reasoning the sound-generation side already uses
// to pick its protocol (AiPage::protocol()), so the page keeps one rule for
// "which service am I talking to", not two.
//
// Anything unrecognised is treated as OpenAI-compatible, which keeps the field
// usable for any service that speaks it - that is the whole point of taking
// OpenAI's shape as the internal one.
enum class Dialect
{
    OpenAiCompat,
    Anthropic,
    Gemini
};

inline std::string toLowerCopy (std::string s)
{
    for (auto& c : s)
        c = (char) std::tolower ((unsigned char) c);
    return s;
}

inline bool contains (const std::string& hay, const char* needle)
{
    return hay.find (needle) != std::string::npos;
}

// Spelled out rather than done with a length constant: the first version of
// this file used one and got "/v1beta" wrong by two characters, which silently
// produced /v1beta/v1beta/... and a 404 that looked like the user's typo.
inline bool endsWith (const std::string& s, const std::string& suffix)
{
    return s.size() >= suffix.size()
           && s.compare (s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

inline Dialect dialectForUrl (const std::string& baseUrl)
{
    const std::string u = toLowerCopy (baseUrl);

    if (contains (u, "anthropic") || contains (u, "claude"))
        return Dialect::Anthropic;

    if (contains (u, "generativelanguage.googleapis.com")
        || contains (u, "googleapis") || contains (u, "gemini"))
        return Dialect::Gemini;

    return Dialect::OpenAiCompat;
}

inline const char* dialectName (Dialect d)
{
    switch (d)
    {
        case Dialect::Anthropic: return "anthropic";
        case Dialect::Gemini:    return "gemini";
        default:                 return "openai-compatible";
    }
}

// ---- the plan: one request, fully resolved ------------------------------
//
// A plan is everything the transport needs and nothing it has to decide: the
// URL to hit, the headers to send (auth included) and the body. Building it is
// pure, so the test can assert the wiring of all three dialects - paths, auth
// headers, tool schemas - without a network. `error`, when set, is a message
// worth showing the user as-is ("set a model name for Gemini"), and the
// transport turns it into a thrown exception rather than posting a bad request.
struct HttpPlan
{
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    std::string error;
};

inline std::string rstripSlashes (std::string s)
{
    while (! s.empty() && s.back() == '/')
        s.pop_back();
    return s;
}

// ---- OpenAI-compatible --------------------------------------------------

// Kept byte-for-byte the same rule the AI page used before this layer existed,
// because the default endpoint is a local server and a silent change to its
// path would be a regression that looks like the user's fault.
inline std::string openAiUrl (const std::string& baseUrl)
{
    std::string e = rstripSlashes (baseUrl);
    if (e.empty())
        return e;

    if (! endsWith (e, "/chat/completions"))
    {
        if (endsWith (e, "/v1"))
            e += "/chat/completions";
        else
            e += "/v1/chat/completions";
    }
    return e;
}

// ---- Anthropic Messages API --------------------------------------------

// Anthropic differs from OpenAI's shape in four ways that matter here:
//   1. the system prompt is a top-level string, not a message with role system;
//   2. tool schemas are {name, description, input_schema} with no "function"
//      wrapper and no "type":"function" tag;
//   3. an assistant turn's tool calls are content blocks of type tool_use whose
//      `input` is a JSON *object* (OpenAI sends `arguments` as a JSON *string*),
//      and a tool's answer is a tool_result block that must travel in a *user*
//      message, carrying the id of the call it answers;
//   4. max_tokens is required.
//
// The role rewrite is why the messages are rebuilt rather than passed through:
// an OpenAI transcript and an Anthropic one are not the same list with the names
// changed, they group tool results differently.
inline Json anthropicMessages (const Json& messages, std::string& systemOut)
{
    Json out = Json::array();

    auto appendToLast = [&out] (Json block)
    {
        out.back()["content"].push_back (std::move (block));
    };

    for (const auto& m : messages)
    {
        const std::string role = m.value ("role", std::string());
        const bool hasContent = m.count ("content") != 0 && m["content"].is_string();
        const std::string text = hasContent ? m["content"].get<std::string>() : std::string();

        if (role == "system")
        {
            if (! text.empty())
            {
                if (! systemOut.empty())
                    systemOut += "\n\n";
                systemOut += text;
            }
            continue;
        }

        if (role == "tool")
        {
            Json block = { { "type", "tool_result" },
                           { "tool_use_id", m.value ("tool_call_id", std::string()) },
                           { "content", text } };

            // Consecutive tool answers merge into one user turn. Anthropic
            // expects the replies to a turn's calls to arrive together, and a
            // transcript from the tool loop has one "tool" message per call.
            if (! out.empty() && out.back().value ("role", std::string()) == "user"
                && out.back().count ("content") != 0 && out.back()["content"].is_array()
                && ! out.back()["content"].empty()
                && out.back()["content"][0].value ("type", std::string()) == "tool_result")
                appendToLast (std::move (block));
            else
                out.push_back (Json { { "role", "user" }, { "content", Json::array ({ std::move (block) }) } });
            continue;
        }

        const bool isAssistant = (role == "assistant");
        const bool hasTools = isAssistant && m.count ("tool_calls") != 0
                              && m["tool_calls"].is_array() && ! m["tool_calls"].empty();

        if (! hasTools)
        {
            out.push_back (Json { { "role", isAssistant ? "assistant" : "user" },
                                  { "content", text } });
            continue;
        }

        Json blocks = Json::array();
        if (! text.empty())
            blocks.push_back (Json { { "type", "text" }, { "text", text } });

        for (const auto& call : m["tool_calls"])
        {
            const Json& fn = call.count ("function") != 0 ? call["function"] : Json::object();
            Json input = Json::object();
            if (fn.count ("arguments") != 0 && fn["arguments"].is_string())
            {
                try { input = Json::parse (fn["arguments"].get<std::string>()); }
                catch (const std::exception&) { input = Json::object(); }
            }
            blocks.push_back (Json { { "type", "tool_use" },
                                     { "id", call.value ("id", std::string()) },
                                     { "name", fn.value ("name", std::string()) },
                                     { "input", input } });
        }

        out.push_back (Json { { "role", "assistant" }, { "content", std::move (blocks) } });
    }

    return out;
}

inline Json anthropicTools (const Json& canonicalTools)
{
    Json out = Json::array();
    for (const auto& t : canonicalTools)
    {
        const Json& fn = t.count ("function") != 0 ? t["function"] : t;
        Json entry = { { "name", fn.value ("name", std::string()) },
                       { "description", fn.value ("description", std::string()) } };
        if (fn.count ("parameters") != 0 && fn["parameters"].is_object())
            entry["input_schema"] = fn["parameters"];
        out.push_back (std::move (entry));
    }
    return out;
}

inline Json anthropicToolChoice (const Json& canonical)
{
    if (canonical.is_string())
    {
        const std::string s = canonical.get<std::string>();
        if (s == "auto")     return Json { { "type", "auto" } };
        if (s == "required") return Json { { "type", "any" } };
        if (s == "none")     return Json { { "type", "none" } };
    }
    if (canonical.is_object())
        return canonical;               // already in Anthropic's shape
    return Json();
}

inline Json buildAnthropicBody (const Json& canonical)
{
    std::string system;
    Json messages = anthropicMessages (canonical.count ("messages") != 0
                                           ? canonical["messages"] : Json::array(), system);

    Json body = { { "model", canonical.value ("model", std::string()) },
                  { "max_tokens", 4096 },
                  { "messages", std::move (messages) } };

    if (! system.empty())
        body["system"] = system;

    if (canonical.count ("tools") != 0 && canonical["tools"].is_array() && ! canonical["tools"].empty())
    {
        body["tools"] = anthropicTools (canonical["tools"]);
        if (canonical.count ("tool_choice") != 0)
        {
            Json tc = anthropicToolChoice (canonical["tool_choice"]);
            if (! tc.is_null())
                body["tool_choice"] = std::move (tc);
        }
    }

    if (canonical.count ("temperature") != 0)
        body["temperature"] = canonical["temperature"];

    return body;
}

// Anthropic answers with a content-block array. Only two block types are ever
// produced by a chat turn - text and tool_use - and both have to be folded back
// into the one assistant message the page already knows how to store, with
// `arguments` re-serialised to the JSON string OpenAI uses.
inline Json parseAnthropicReply (const Json& raw)
{
    std::string text;
    Json toolCalls = Json::array();

    if (raw.count ("content") != 0 && raw["content"].is_array())
    {
        for (const auto& block : raw["content"])
        {
            const std::string type = block.value ("type", std::string());
            if (type == "text")
            {
                if (! text.empty()) text += "\n";
                text += block.value ("text", std::string());
            }
            else if (type == "tool_use")
            {
                Json input = block.count ("input") != 0 ? block["input"] : Json::object();
                toolCalls.push_back (Json {
                    { "id", block.value ("id", std::string()) },
                    { "type", "function" },
                    { "function", { { "name", block.value ("name", std::string()) },
                                    { "arguments", input.dump() } } } });
            }
        }
    }

    Json message = { { "role", "assistant" }, { "content", text } };
    if (! toolCalls.empty())
        message["tool_calls"] = std::move (toolCalls);

    std::string finish = "stop";
    if (raw.value ("stop_reason", std::string()) == "tool_use")
        finish = "tool_calls";

    return Json { { "choices", Json::array ({ Json { { "message", std::move (message) },
                                                      { "finish_reason", finish } } }) } };
}

// ---- Gemini generateContent --------------------------------------------

// Gemini needs everything renamed, and two of the renames carry a trap:
//   * roles are user/model, not user/assistant;
//   * a function call has no id at all - a result is matched to its call by
//     *name*. So the transcript cannot be translated message by message: the
//     id -> name mapping has to be collected from the assistant turns as they
//     go past, or every tool answer would come back as an unknown function.
//   * a functionResponse's `response` must be an object, while OpenAI's tool
//     content is a JSON *string*.
//   * tool parameter schemas are OpenAPI-shaped: types are upper-case, and
//     keywords Gemini does not know (additionalProperties, $schema) are
//     rejected rather than ignored.
inline std::string upperType (const std::string& t)
{
    std::string u = t;
    for (auto& c : u) c = (char) std::toupper ((unsigned char) c);
    return u;
}

inline Json geminiSchema (const Json& schema)
{
    if (! schema.is_object())
        return schema;

    Json out = Json::object();
    for (auto it = schema.begin(); it != schema.end(); ++it)
    {
        const std::string key = it.key();
        if (key == "additionalProperties" || key == "$schema" || key == "default"
            || key == "title")
            continue;                                  // not in Gemini's Schema

        if (key == "type" && it.value().is_string())
            out["type"] = upperType (it.value().get<std::string>());
        else if (key == "properties" && it.value().is_object())
        {
            Json props = Json::object();
            for (auto p = it.value().begin(); p != it.value().end(); ++p)
                props[p.key()] = geminiSchema (p.value());
            out["properties"] = std::move (props);
        }
        else if (key == "items")
            out["items"] = geminiSchema (it.value());
        else
            out[key] = it.value();
    }
    return out;
}

inline Json geminiContents (const Json& messages)
{
    Json out = Json::array();
    std::vector<std::pair<std::string, std::string>> idToName;   // tool_call_id -> function name

    auto appendParts = [&out] (Json parts)
    {
        for (auto& p : parts)
            out.back()["parts"].push_back (std::move (p));
    };

    auto lastRoleIs = [&out] (const char* role)
    {
        return ! out.empty() && out.back().value ("role", std::string()) == role;
    };

    for (const auto& m : messages)
    {
        const std::string role = m.value ("role", std::string());
        const bool hasContent = m.count ("content") != 0 && m["content"].is_string();
        const std::string text = hasContent ? m["content"].get<std::string>() : std::string();

        if (role == "system")
            continue;                                  // handled as systemInstruction

        if (role == "tool")
        {
            const std::string id = m.value ("tool_call_id", std::string());
            std::string name;
            for (const auto& pair : idToName)
                if (pair.first == id) { name = pair.second; break; }

            Json payload = Json::object();
            if (! text.empty())
            {
                try
                {
                    Json parsed = Json::parse (text);
                    payload = parsed.is_object() ? parsed : Json { { "result", parsed } };
                }
                catch (const std::exception&) { payload = Json { { "result", text } }; }
            }

            Json part = Json { { "functionResponse",
                                 { { "name", name }, { "response", std::move (payload) } } } };

            // Answers to one turn's calls belong in a single user turn, same as
            // on the Anthropic side and for the same reason.
            if (lastRoleIs ("user"))
                appendParts (Json::array ({ std::move (part) }));
            else
                out.push_back (Json { { "role", "user" }, { "parts", Json::array ({ std::move (part) }) } });
            continue;
        }

        const bool isModel = (role == "assistant");
        const bool hasTools = isModel && m.count ("tool_calls") != 0
                              && m["tool_calls"].is_array() && ! m["tool_calls"].empty();

        Json parts = Json::array();
        if (! text.empty())
            parts.push_back (Json { { "text", text } });

        if (hasTools)
        {
            for (const auto& call : m["tool_calls"])
            {
                const Json& fn = call.count ("function") != 0 ? call["function"] : Json::object();
                Json args = Json::object();
                if (fn.count ("arguments") != 0 && fn["arguments"].is_string())
                {
                    try { args = Json::parse (fn["arguments"].get<std::string>()); }
                    catch (const std::exception&) { args = Json::object(); }
                }
                const std::string name = fn.value ("name", std::string());
                idToName.push_back ({ call.value ("id", std::string()), name });
                parts.push_back (Json { { "functionCall", { { "name", name }, { "args", std::move (args) } } } });
            }
        }

        if (parts.empty())
            continue;

        out.push_back (Json { { "role", isModel ? "model" : "user" }, { "parts", std::move (parts) } });
    }

    return out;
}

inline Json geminiTools (const Json& canonicalTools)
{
    Json decls = Json::array();
    for (const auto& t : canonicalTools)
    {
        const Json& fn = t.count ("function") != 0 ? t["function"] : t;
        Json entry = { { "name", fn.value ("name", std::string()) },
                       { "description", fn.value ("description", std::string()) } };
        if (fn.count ("parameters") != 0 && fn["parameters"].is_object())
            entry["parameters"] = geminiSchema (fn["parameters"]);
        decls.push_back (std::move (entry));
    }
    return Json::array ({ Json { { "functionDeclarations", std::move (decls) } } });
}

inline Json buildGeminiBody (const Json& canonical)
{
    Json body = Json::object();

    std::string system;
    for (const auto& m : canonical.count ("messages") != 0 ? canonical["messages"] : Json::array())
        if (m.value ("role", std::string()) == "system" && m.count ("content") != 0 && m["content"].is_string())
        {
            if (! system.empty()) system += "\n\n";
            system += m["content"].get<std::string>();
        }

    if (! system.empty())
        body["systemInstruction"] = Json { { "parts", Json::array ({ Json { { "text", system } } }) } };

    body["contents"] = geminiContents (canonical.count ("messages") != 0
                                           ? canonical["messages"] : Json::array());

    if (canonical.count ("tools") != 0 && canonical["tools"].is_array() && ! canonical["tools"].empty())
    {
        body["tools"] = geminiTools (canonical["tools"]);

        const std::string mode = canonical.count ("tool_choice") != 0 && canonical["tool_choice"].is_string()
                                     ? canonical["tool_choice"].get<std::string>() : std::string();
        if (mode == "auto" || mode == "required" || mode == "none")
            body["toolConfig"] = Json { { "functionCallingConfig",
                                          { { "mode", mode == "required" ? "ANY"
                                                    : mode == "none" ? "NONE" : "AUTO" } } } };
    }

    Json gen = Json::object();
    if (canonical.count ("temperature") != 0)
        gen["temperature"] = canonical["temperature"];
    if (! gen.empty())
        body["generationConfig"] = std::move (gen);

    return body;
}

// Gemini's functionCall carries no id, so one is minted here. It only has to be
// unique within the transcript and stable across the round trip - the tool loop
// echoes it back verbatim, and the next request matches by name anyway.
inline Json parseGeminiReply (const Json& raw)
{
    std::string text;
    Json toolCalls = Json::array();
    int minted = 0;

    if (raw.count ("candidates") != 0 && raw["candidates"].is_array() && ! raw["candidates"].empty())
    {
        const Json& cand = raw["candidates"][0];
        if (cand.count ("content") != 0 && cand["content"].count ("parts") != 0
            && cand["content"]["parts"].is_array())
        {
            for (const auto& part : cand["content"]["parts"])
            {
                if (part.count ("text") != 0 && part["text"].is_string())
                {
                    if (! text.empty()) text += "\n";
                    text += part["text"].get<std::string>();
                }
                else if (part.count ("functionCall") != 0)
                {
                    const Json& fc = part["functionCall"];
                    Json args = fc.count ("args") != 0 ? fc["args"] : Json::object();
                    toolCalls.push_back (Json {
                        { "id", "call_" + std::to_string (++minted) },
                        { "type", "function" },
                        { "function", { { "name", fc.value ("name", std::string()) },
                                        { "arguments", args.dump() } } } });
                }
            }
        }
    }

    Json message = { { "role", "assistant" }, { "content", text } };
    if (! toolCalls.empty())
        message["tool_calls"] = std::move (toolCalls);

    return Json { { "choices", Json::array ({ Json { { "message", std::move (message) },
                                                      { "finish_reason", "stop" } } }) } };
}

// ---- assembling a plan ---------------------------------------------------

inline std::string geminiUrl (const std::string& baseUrl, const std::string& model)
{
    std::string e = rstripSlashes (baseUrl);
    if (e.empty())
        return e;

    if (contains (e, ":generateContent"))
        return e;                                  // the user pasted the whole path

    if (endsWith (e, "/v1beta"))
        return e + "/models/" + model + ":generateContent";
    if (endsWith (e, "/models"))
        return e + "/" + model + ":generateContent";

    return e + "/v1beta/models/" + model + ":generateContent";
}

// One function to build any provider's request. `baseUrl` is what the user
// typed, `apiKey` may be empty for a local endpoint.
inline HttpPlan planFor (const std::string& baseUrl,
                         const std::string& model,
                         const std::string& apiKey,
                         const Json& canonical)
{
    HttpPlan plan;
    plan.headers.push_back ({ "Content-Type", "application/json" });
    plan.headers.push_back ({ "Accept", "application/json" });

    // The model is resolved once and written into the request here, so the name
    // in the body and the name in Gemini's URL cannot disagree. To the user they
    // are one field, and a mismatch would surface as a 404 that reads like a
    // typo in a name they typed correctly.
    const std::string resolved = ! model.empty() ? model
                                                 : canonical.value ("model", std::string());

    Json req = canonical;
    if (! resolved.empty())
        req["model"] = resolved;

    switch (dialectForUrl (baseUrl))
    {
        case Dialect::Anthropic:
        {
            if (resolved.empty())
            {
                plan.error = "set a model name (e.g. claude-sonnet-4-5) for Anthropic";
                return plan;
            }
            plan.url = rstripSlashes (baseUrl);
            if (! endsWith (plan.url, "/v1/messages"))
                plan.url += "/v1/messages";

            // The key goes in a header, never in the URL: a URL is the half of a
            // request that ends up in logs and screenshots.
            if (! apiKey.empty())
                plan.headers.push_back ({ "x-api-key", apiKey });
            plan.headers.push_back ({ "anthropic-version", "2023-06-01" });
            plan.body = buildAnthropicBody (req).dump();
            break;
        }

        case Dialect::Gemini:
        {
            if (resolved.empty())
            {
                plan.error = "set a model name (e.g. gemini-2.0-flash) for Gemini";
                return plan;
            }
            plan.url = geminiUrl (baseUrl, resolved);
            if (! apiKey.empty())
                plan.headers.push_back ({ "x-goog-api-key", apiKey });
            plan.body = buildGeminiBody (req).dump();
            break;
        }

        case Dialect::OpenAiCompat:
        default:
        {
            plan.url = openAiUrl (baseUrl);
            if (! apiKey.empty())
                plan.headers.push_back ({ "Authorization", "Bearer " + apiKey });
            plan.body = req.dump();
            break;
        }
    }

    return plan;
}

// The inverse: turn whatever came back into the one shape the page stores.
inline Json parseReplyFor (Dialect d, const Json& raw)
{
    switch (d)
    {
        case Dialect::Anthropic: return parseAnthropicReply (raw);
        case Dialect::Gemini:    return parseGeminiReply (raw);
        default:                 return raw;
    }
}

// ---- starting points -----------------------------------------------------

// A named address the user can click instead of typing one.
//
// This exists because the page's only required field was a URL, and a URL is
// the one part of an AI setup that cannot be guessed: the field shipped with
// 127.0.0.1:8080 in it and nothing said what had to be listening there. Four
// one-click starts turn "go read a README" into "click the one you have".
//
// What a preset deliberately does NOT carry is a key. Two of these are paid
// services, and a key baked into a preset would be either someone else's
// (which is theft) or a placeholder that fails with a worse error than an empty
// field does. So the key is always the user's own, typed once.
struct ConnectionPreset
{
    const char* id;            // stable, so a test can name what it expects
    const char* label;         // what the button says
    const char* baseUrl;       // the field's new value
    const char* model;         // the field's new value
    bool needsKey;             // whether an empty key is certainly a mistake
    const char* note;          // one line of what the service is
};

inline const std::vector<ConnectionPreset>& connectionPresets()
{
    static const std::vector<ConnectionPreset> presets {
        { "local", "local", "http://127.0.0.1:8080", "local", false,
          "a server on this machine: llama.cpp, Ollama or LM Studio" },
        { "openai", "openai", "https://api.openai.com", "gpt-4o-mini", true,
          "OpenAI, or anything else that speaks the same shape" },
        { "anthropic", "anthropic", "https://api.anthropic.com", "claude-sonnet-4-5", true,
          "Anthropic's Claude models" },
        { "gemini", "gemini", "https://generativelanguage.googleapis.com", "gemini-2.0-flash", true,
          "Google's Gemini models" },
    };
    return presets;
}

inline const ConnectionPreset* findPreset (const std::string& id)
{
    for (const auto& p : connectionPresets())
        if (id == p.id)
            return &p;
    return nullptr;
}

// What the page should say before the user has ever connected anything.
//
// Returned as data rather than written into the paint code so the wording can
// be asserted offline: this is the first thing a new user reads, and it is the
// only place that explains the page talks to a model they have to supply.
struct FirstRunHint
{
    bool shown = false;        // false once something is configured: never nag
    std::string title;
    std::string body;
};

inline FirstRunHint firstRunHintFor (const std::string& endpoint, const std::string& model,
                                     const std::string& apiKey)
{
    (void) model;
    (void) apiKey;

    FirstRunHint h;

    // A configured endpoint is the user having answered this question already.
    // The endpoint is the last of the three fields anyone fills in, so it is the
    // honest signal for "this page has been set up" - a model name can arrive
    // from a preset without the user having connected anything.
    if (! endpoint.empty())
        return h;

    h.shown = true;
    h.title = "No model is connected yet";
    h.body = "This page drives the synth through an AI model that you supply - the plugin\n"
             "does not ship one. Pick a button above, or start a local server and click local:\n"
             "\n"
             "    llama-server -hf ggml-org/gemma-3-4b-it-GGUF --port 8080\n"
             "\n"
             "Whatever you point it at is the only thing that sees your sound.";
    return h;
}

// Whether an empty key is certainly a mistake for this address.
//
// Asked of the presets rather than of the hostname, so the two answers cannot
// drift: the list above is the only place that knows which of these addresses
// is a paid service. Used to refuse a request before spending it - the address
// already said the key was missing.
// Matches on the address the preset itself offers, so the two cannot drift.
//
// Deliberately a substring test on the lower-cased URL: a user who pasted
// ".../v1/chat/completions" onto the end has still pointed at the same paid
// service, and refusing them for a trailing path would be wrong.
inline bool keyIsRequiredFor (const std::string& baseUrl)
{
    const std::string u = toLowerCopy (baseUrl);
    for (const auto& p : connectionPresets())
    {
        if (! p.needsKey || p.baseUrl == nullptr)
            continue;
        if (u.find (toLowerCopy (p.baseUrl)) != std::string::npos)
            return true;
    }
    return false;
}

// The smallest possible request, for the page's connection test. No tools, one
// turn, and a token cap so a "test" cannot turn into a bill: the question being
// asked is "does this address answer at all", not "is the model good".
inline Json testRequestBody (const std::string& model)
{
    Json body;
    body["model"] = model.empty() ? std::string ("local") : model;
    body["messages"] = Json::array ({ Json { { "role", "user" }, { "content", "hi" } } });
    body["max_tokens"] = 8;
    return body;
}

}  // namespace osai
