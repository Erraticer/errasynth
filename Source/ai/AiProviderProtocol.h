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

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <map>
#include <set>
#include <stdexcept>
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
    Gemini,

    // OpenAI's second API, on the same host as OpenAiCompat. Deliberately NOT a
    // value dialectForUrl can return: the address is the same for both, so
    // nothing in a URL can decide between them. It is chosen by the user
    // (SETTINGS > AI DEEP THINKING) and arrives as a flag - see
    // effectiveDialect below, which is the only place the two are reconciled.
    OpenAiResponses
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
        case Dialect::Anthropic:       return "anthropic";
        case Dialect::Gemini:          return "gemini";
        case Dialect::OpenAiResponses: return "openai-responses";
        default:                       return "openai-compatible";
    }
}

// The one place an address and the deep-thinking flag are put together.
//
// The flag only ever upgrades an address that is already OpenAI-shaped: an
// Anthropic or Gemini address with the switch on is still an Anthropic or Gemini
// address, because /v1/responses is an OpenAI path and asking someone else's
// server for it produces a 404 that reads like the user typed the wrong URL.
inline Dialect effectiveDialect (const std::string& baseUrl, bool responses)
{
    const Dialect byAddress = dialectForUrl (baseUrl);

    if (responses && byAddress == Dialect::OpenAiCompat)
        return Dialect::OpenAiResponses;

    return byAddress;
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

    // Streaming is the same field name as OpenAI's on this dialect, which is a
    // coincidence worth taking rather than translating: the canonical request
    // already says it, so it only has to survive the rebuild.
    if (canonical.count ("stream") != 0 && canonical["stream"].is_boolean()
        && canonical["stream"].get<bool>())
        body["stream"] = true;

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

// The streaming twin of the above. Gemini selects SSE with a query parameter
// and changes the method in the path, so unlike the other two dialects it cannot
// be asked for with a field in the body - which is why this is a separate
// function and not a flag the caller could forget to translate.
inline std::string geminiStreamUrl (const std::string& baseUrl, const std::string& model)
{
    std::string e = geminiUrl (baseUrl, model);
    if (e.empty())
        return e;

    // Swapped rather than rebuilt, so a user who pasted a whole
    // ":generateContent" path is streamed as well instead of being posted to a
    // non-streaming endpoint that would answer with one plain object.
    const std::string method = ":generateContent";
    const size_t at = e.rfind (method);
    if (at != std::string::npos)
        e.replace (at, method.size(), ":streamGenerateContent");

    if (e.find ("alt=sse") == std::string::npos)
        e += (e.find ('?') == std::string::npos ? "?alt=sse" : "&alt=sse");

    return e;
}

// ---- OpenAI Responses API -------------------------------------------------

// Why this exists at all: on /v1/chat/completions, gpt-6-luna - the one model a
// free OpenAI account can call - cannot think and call a tool in the same turn.
// It answers, in its own words,
//
//   Function tools with reasoning_effort are not supported for gpt-6-luna in
//   /v1/chat/completions. To use function tools, use /v1/responses or set
//   reasoning_effort to 'none'.
//
// and there is no third option. /v1/responses is the other one, and it is not a
// cosmetic difference - it is a different request and a different reply:
//
//   1. `messages` becomes `input`, and the system message hoists out to a
//      top-level `instructions` string;
//   2. a tool schema is flat - {type,name,description,parameters} - with no
//      "function" wrapper;
//   3. a tool call is an *output item* and its answer is an *input item* of type
//      function_call_output keyed by call_id, not a message with role "tool";
//   4. thinking is a `reasoning` item beside the message instead of competing
//      with it for one content field, which is exactly the contention that makes
//      (4) impossible on the older endpoint.
//
// Measured 2026-11-02 against the real service: a two-call tool round with tools
// attached answered with 544 reasoning tokens in the second call and a correct
// number, where the same shape on /chat/completions is a 400.

inline std::string responsesUrl (const std::string& baseUrl)
{
    std::string e = rstripSlashes (baseUrl);
    if (e.empty())
        return e;

    if (endsWith (e, "/responses"))
        return e;

    // A user who pasted the chat path keeps the host they pasted: the two APIs
    // are siblings under /v1 and dropping to the bare host would be wrong for
    // any proxy that serves them under a prefix.
    const std::string chat = "/chat/completions";
    if (endsWith (e, chat))
        e = e.substr (0, e.size() - chat.size());

    if (endsWith (e, "/v1"))
        return e + "/responses";

    return e + "/v1/responses";
}

// Canonical (chat-shaped) request in, Responses request out.
inline Json buildResponsesBody (const Json& req)
{
    Json body = Json::object();

    if (req.count ("model") != 0)
        body["model"] = req["model"];

    std::string instructions;
    Json items = Json::array();

    const Json msgs = req.count ("messages") != 0 && req["messages"].is_array()
                          ? req["messages"] : Json::array();

    for (const auto& m : msgs)
    {
        if (! m.is_object())
            continue;

        const std::string role = m.value ("role", std::string());
        const std::string content = m.value ("content", std::string());

        if (role == "system" || role == "developer")
        {
            // Hoisted rather than dropped. The system prompt is the whole
            // persona and index; a translation that silently lost it would
            // produce a model that had never been told what synth it is
            // looking at, and nothing in the reply would say so.
            if (! content.empty())
            {
                if (! instructions.empty())
                    instructions += "\n\n";
                instructions += content;
            }
            continue;
        }

        if (role == "tool")
        {
            // Keyed by the id of the call it answers. Without it the service
            // has two answers and no questions, and refuses the request.
            items.push_back (Json { { "type", "function_call_output" },
                                    { "call_id", m.value ("tool_call_id", std::string()) },
                                    { "output", content } });
            continue;
        }

        // Empty content is the normal shape of an assistant turn that did
        // nothing but call a tool; an item carrying "" would be a blank message
        // in the conversation.
        if (! content.empty())
            items.push_back (Json { { "role", role.empty() ? "user" : role },
                                    { "content", content } });

        // After the prose: a turn that both said something and called a tool is
        // one message here and two items there, and the call belongs to the
        // sentence that introduced it.
        if (m.count ("tool_calls") != 0 && m["tool_calls"].is_array())
        {
            for (const auto& tc : m["tool_calls"])
            {
                if (! tc.is_object())
                    continue;

                const Json fn = tc.count ("function") != 0 && tc["function"].is_object()
                                    ? tc["function"] : Json::object();

                items.push_back (Json { { "type", "function_call" },
                                        { "call_id", tc.value ("id", std::string()) },
                                        { "name", fn.value ("name", std::string()) },
                                        { "arguments", fn.value ("arguments", std::string ("{}")) } });
            }
        }
    }

    if (! instructions.empty())
        body["instructions"] = instructions;

    body["input"] = std::move (items);

    // Flattened. The nested {type,function:{...}} shape is a chat/completions
    // idea and this endpoint answers 400 for it - which is the sort of failure
    // that looks like a bad key until you read the body.
    if (req.count ("tools") != 0 && req["tools"].is_array() && ! req["tools"].empty())
    {
        Json tools = Json::array();

        for (const auto& t : req["tools"])
        {
            if (! t.is_object())
                continue;

            // Takes either shape, so a caller that already flattened its schema
            // cannot produce a tool with no name.
            const Json fn = t.count ("function") != 0 && t["function"].is_object()
                                ? t["function"] : t;

            Json flat = Json { { "type", "function" },
                               { "name", fn.value ("name", std::string()) } };

            if (fn.count ("description") != 0)
                flat["description"] = fn["description"];
            if (fn.count ("parameters") != 0)
                flat["parameters"] = fn["parameters"];

            tools.push_back (std::move (flat));
        }

        if (! tools.empty())
        {
            body["tools"] = std::move (tools);
            body["tool_choice"] = "auto";
        }
    }

    // Copied, not assumed: the transport decides whether this is a stream, and
    // dropping the field would turn every streamed turn into one whole reply
    // that arrives after five seconds of silence.
    if (req.count ("stream") != 0)
        body["stream"] = req["stream"];

    // Always off, and stated rather than left to the default. The default is on,
    // which keeps the request on the service's side for a while - and this
    // request carries the user's notes file, their patch and their conversation.
    // Nothing is lost by turning it off: the page replays the transcript in full
    // on every turn, so previous_response_id would buy nothing anyway.
    body["store"] = false;

    return body;
}

// Responses reply in, canonical (chat-shaped) reply out.
inline Json parseResponsesReply (const Json& raw)
{
    std::string text;
    Json calls = Json::array();

    if (raw.count ("output") != 0 && raw["output"].is_array())
    {
        for (const auto& item : raw["output"])
        {
            if (! item.is_object())
                continue;

            const std::string type = item.value ("type", std::string());

            if (type == "message")
            {
                if (item.count ("content") == 0 || ! item["content"].is_array())
                    continue;

                for (const auto& part : item["content"])
                    if (part.is_object() && part.value ("type", std::string()) == "output_text")
                        text += part.value ("text", std::string());
            }
            else if (type == "function_call")
            {
                calls.push_back (Json { { "id", item.value ("call_id", std::string()) },
                                        { "type", "function" },
                                        { "function", { { "name", item.value ("name", std::string()) },
                                                        { "arguments", item.value ("arguments", std::string ("{}")) } } } });
            }
            // "reasoning" items are dropped on purpose: the service exposes how
            // many tokens were spent thinking, never what was thought, so there
            // is nothing here to show.
        }
    }

    Json message = { { "role", "assistant" }, { "content", text } };
    if (! calls.empty())
        message["tool_calls"] = std::move (calls);

    // Decided by what came back rather than by the provider's word for it, the
    // same rule StreamState::reply uses - so the tool loop reads one shape.
    std::string finish = "stop";
    if (message.count ("tool_calls") != 0)
        finish = "tool_calls";
    else if (raw.value ("status", std::string()) == "incomplete")
        finish = "length";

    return Json { { "choices", Json::array ({ Json { { "message", std::move (message) },
                                                      { "finish_reason", finish } } }) } };
}

// One function to build any provider's request. `baseUrl` is what the user
// typed, `apiKey` may be empty for a local endpoint.
//
// `stream` is a parameter rather than something the caller leaves in the
// canonical request, because only two of the three dialects take it as a field:
// Gemini selects it through the URL, and a caller that set "stream": true on the
// body and forgot the URL would get one whole reply from a service that never
// got the message. Passing it here makes that mistake unconstructable.
inline HttpPlan planFor (const std::string& baseUrl,
                         const std::string& model,
                         const std::string& apiKey,
                         const Json& canonical,
                         bool stream = false,
                         bool responses = false)
{
    HttpPlan plan;
    plan.headers.push_back ({ "Content-Type", "application/json" });
    plan.headers.push_back ({ "Accept", stream ? "text/event-stream" : "application/json" });

    // The model is resolved once and written into the request here, so the name
    // in the body and the name in Gemini's URL cannot disagree. To the user they
    // are one field, and a mismatch would surface as a 404 that reads like a
    // typo in a name they typed correctly.
    const std::string resolved = ! model.empty() ? model
                                                 : canonical.value ("model", std::string());

    Json req = canonical;
    if (! resolved.empty())
        req["model"] = resolved;

    // Set or cleared here from the one flag, so a request rebuilt from a
    // transcript that happened to record "stream": true cannot silently ask for
    // a stream on a non-streaming call.
    if (stream)
        req["stream"] = true;
    else
        req.erase ("stream");

    switch (effectiveDialect (baseUrl, responses))
    {
        case Dialect::OpenAiResponses:
        {
            plan.url = responsesUrl (baseUrl);
            if (! apiKey.empty())
                plan.headers.push_back ({ "Authorization", "Bearer " + apiKey });
            plan.body = buildResponsesBody (req).dump();
            break;
        }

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
            plan.url = stream ? geminiStreamUrl (baseUrl, resolved)
                              : geminiUrl (baseUrl, resolved);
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
        case Dialect::Anthropic:       return parseAnthropicReply (raw);
        case Dialect::Gemini:          return parseGeminiReply (raw);
        case Dialect::OpenAiResponses: return parseResponsesReply (raw);
        default:                       return raw;
    }
}

// ---- starting points -----------------------------------------------------

// A named address the user can pick instead of typing one.
//
// This exists because the page's only required field was a URL, and a URL is
// the one part of an AI setup that cannot be guessed: the field shipped with
// 127.0.0.1:8080 in it and nothing said what had to be listening there. Named
// addresses turn "go read a README" into "pick the one you have".
//
// The list is deliberately a set of *addresses*, not of providers: what decides
// how a request is built is the address (see dialectForUrl), so a service added
// here is added with no protocol code at all - which is why DeepSeek, Moonshot,
// OpenRouter, a LAN box and a local llama.cpp all need nothing beyond an entry.
//
// What a preset deliberately does NOT carry is a key. Most of these are paid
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
        { "deepseek", "deepseek", "https://api.deepseek.com", "deepseek-chat", true,
          "DeepSeek - OpenAI-compatible, so it needs no separate protocol" },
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

// A short name for an address, for a user who has just saved one.
//
// Saving a connection asks for a name, and the one thing the user has certainly
// already typed is the address - so the name is derived from it rather than
// typed twice. The host is the part that names a service, so that is what
// survives: the scheme, the path and a leading "www."/"api." are what make two
// spellings of one service look like two.
//
// Two cases keep more than the bare host, because there the rest *is* the
// identity:
//   * a port, when the host is localhost or a literal IP - 127.0.0.1:8080 and
//     127.0.0.1:11434 are different servers, while api.openai.com:443 is not a
//     different service from api.openai.com;
//   * anything that reduces to nothing (an address with no host at all), which
//     comes back as it went in rather than as an empty string the caller would
//     have to invent a fallback for.
//
// Pure std::string, no JUCE, so the offline test can pin every case above.
inline std::string connectionLabelForUrl (const std::string& baseUrl)
{
    std::string s = toLowerCopy (baseUrl);

    // Trim: a pasted address very often arrives with a space or a newline on
    // one end, and "\nhttps://api.openai.com" would otherwise name nothing.
    std::size_t b = s.find_first_not_of (" \t\r\n");
    if (b == std::string::npos)
        return std::string();
    s = s.substr (b, s.find_last_not_of (" \t\r\n") - b + 1);

    const std::size_t scheme = s.find ("://");
    if (scheme != std::string::npos)
        s = s.substr (scheme + 3);

    // Everything from the first '/' on is the path, which never names a service.
    const std::size_t slash = s.find ('/');
    if (slash != std::string::npos)
        s = s.substr (0, slash);

    // user@host - the user part is not the name either.
    const std::size_t at = s.find ('@');
    if (at != std::string::npos)
        s = s.substr (at + 1);

    if (s.empty())
        return std::string();

    const std::size_t colon = s.find (':');
    const std::string host = (colon == std::string::npos) ? s : s.substr (0, colon);
    const std::string port = (colon == std::string::npos) ? std::string() : s.substr (colon + 1);

    const bool literal = (host == "localhost")
                         || (host.find_first_not_of ("0123456789.[]") == std::string::npos);

    std::string out = host;
    if (literal && ! port.empty())
        out += ":" + port;

    if (! literal)
    {
        if (out.rfind ("www.", 0) == 0)
            out = out.substr (4);
        if (out.rfind ("api.", 0) == 0)
            out = out.substr (4);
    }

    return out.empty() ? s : out;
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
             "does not ship one. Pick a connection above, or start a local server and pick\n"
             "local:\n"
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

// ---- what a model accepts ------------------------------------------------
//
// A reasoning model is one that thinks before it answers, and the family refuses
// the knobs that shape an answer: temperature, top_p and logprobs are rejected
// outright ("Unsupported value: 'temperature' does not support 0.4 with this
// model"), and the token cap may have to travel as max_completion_tokens. The
// refusal is a 400 on every request, not a warning, so a page that sends
// temperature to one of these never gets an answer at all.
//
// The name is the only handle available before a request has been made: there is
// no capability endpoint to ask, and learning from the 400 costs one wasted turn
// per model. A wrong guess in either direction is cheap - temperature is
// optional everywhere - which is why a name list is acceptable where a guessed
// protocol would not be.
//
// Prefixes, not substrings, and after the last "/" so that a relay spelling
// ("openai/gpt-6-astra", "azure/gpt-5.6-luna") is the same model as the bare
// name. A substring test would also fire on a model that merely mentions one of
// these in its name, and dropping temperature there is not free.
//
// The list is evidence, not guesswork: gpt-5.6/6.x and the o-series are documented
// to reject sampling parameters, and gpt-6 also takes tool calls only on
// /v1/responses. A new family has to be added here by hand - which is the price
// of not spending a round to find out.

// Two facts, kept apart because they have different members.
//
// Writing them as one list looks harmless and is not: the same answer would
// decide the socket timeout too, and a model can refuse sampling knobs without
// ever going quiet. DeepSeek's reasoner is exactly that - it streams its
// thinking (4184 deltas across a 27 second answer, longest silence 0.38s, first
// byte at 0.16s), and it accepts everything we send, temperature included, which
// it silently ignores. It belongs on the no-temperature list for the day it
// stops ignoring it; giving it the silent model's 180 second patience on top
// would make every stall on the fastest path in use take three minutes to report.
//
//   silent       thinks before it emits a byte, so the socket has to wait
//   newTokenCap  refuses max_tokens outright, so the cap travels under its new name
//   noEffortForTools  takes tool calls on /v1/chat/completions only when
//                reasoning_effort is "none", and refuses them otherwise
struct ReasoningFamily
{
    const char* prefix;
    bool silent;
    bool newTokenCap;
    bool noEffortForTools = false;
};

inline const ReasoningFamily* reasoningFamilyOf (const std::string& model)
{
    std::string m = toLowerCopy (model);

    const size_t slash = m.rfind ('/');
    if (slash != std::string::npos)
        m = m.substr (slash + 1);

    static const ReasoningFamily families[] = {
        { "o1",   true,  true  },
        { "o3",   true,  true  },
        { "o4",   true,  true  },
        { "gpt-5", true,  true  },

        // Measured on the real service (2026-11-01), and the reason this row is
        // above "gpt-6" rather than inside it: the first prefix that matches
        // wins, and "gpt-6-luna" starts with "gpt-6". It is the one model a
        // free account can call, it refuses temperature and max_tokens like the
        // rest of the family, and it refuses tool calls unless the request also
        // says reasoning_effort "none" - with any other value, "none" included
        // in the allowed list or not, the answer is the same 400:
        //
        //   Function tools with reasoning_effort are not supported for
        //   gpt-6-luna in /v1/chat/completions. To use function tools, use
        //   /v1/responses or set reasoning_effort to 'none'.
        //
        // The trade is real and is why /v1/responses exists in the plan: on
        // this endpoint thinking and tool calls are either/or. Measured both
        // ways - "none" answers with reasoning_tokens 0 and a proper call;
        // /v1/responses answers with 56 reasoning tokens *and* the same call.
        { "gpt-6-luna", true, true, true },

        { "gpt-6", true,  true  },
        { "astra", true,  true  },

        // Measured on the real service (2026-10-31): max_tokens:8 answers 200,
        // and so does max_completion_tokens:8 - the cap keeps its old name here,
        // which is the smaller change and the one a relay is likelier to take.
        // temperature:0.4 also answers 200, so dropping it costs nothing today
        // and saves a 400 the day it stops being ignored.
        { "deepseek-reasoner", false, false },

        // Measured on the real service (2026-11-02), and the reason it is not
        // in the row above: deepseek-reasoner now resolves to the same backend
        // model as deepseek-flash, but only *this* name thinks. Asked "3
        // oscillators, 8 voices, one detuned at 1.4x", flash spends 139-176
        // reasoning tokens and answers 32.64 three times out of three, while
        // deepseek-chat spends none and answers 28.8, 28.8, 22.08 - the same
        // model, with thinking switched off by the name.
        //
        // Not silent: it streams its thinking as it goes, first reasoning
        // fragment at 1.1s and no gap over 452ms, so the ordinary timeout is
        // right and the three-minute one would only delay a real stall.
        //
        // New cap: max_tokens:16 comes back finish=length with empty content
        // and 15 reasoning tokens already spent, while max_completion_tokens:16
        // comes back finish=stop with "ok". Thinking is charged to the budget
        // under the old spelling and to neither under the new one.
        { "deepseek-flash", false, true },
    };

    for (const auto& f : families)
    {
        const size_t n = std::char_traits<char>::length (f.prefix);
        if (m.size() >= n && m.compare (0, n, f.prefix) == 0)
            return &f;
    }

    return nullptr;
}

// Refuses temperature: the page must not send it at all.

inline bool looksLikeReasoningModel (const std::string& model)
{
    return reasoningFamilyOf (model) != nullptr;
}

// Goes quiet while it thinks: the socket timeout has to cover the thinking and
// not just the answer. Only the families that were measured doing it are here.
inline bool thinksBeforeSpeaking (const std::string& model)
{
    const ReasoningFamily* f = reasoningFamilyOf (model);
    return f != nullptr && f->silent;
}

// Refuses the old spelling of the token cap.
inline bool requiresNewTokenCap (const std::string& model)
{
    const ReasoningFamily* f = reasoningFamilyOf (model);
    return f != nullptr && f->newTokenCap;
}

// Takes tool calls only alongside reasoning_effort "none".
//
// This is not a preference: the model refuses the request outright without it,
// and the refusal is a 400 that arrives before anything is generated - so a
// build that does not send the field cannot use tools on this model at all.
// Only the families that were measured doing it are here; a wrong guess in this
// direction spends an answer to learn nothing.
inline bool toolsNeedNoEffort (const std::string& model)
{
    const ReasoningFamily* f = reasoningFamilyOf (model);
    return f != nullptr && f->noEffortForTools;
}

// The smallest possible request, for the page's connection test. No tools, one
// turn, and a token cap so a "test" cannot turn into a bill: the question being
// asked is "does this address answer at all", not "is the model good".
//
// Which cap is a property of the model rather than of the test: gpt-5.x/6.x
// reject max_tokens with unsupported_parameter, so the same cap under its new
// name is the only version of this request they accept. Every other service
// takes the old spelling, and some take nothing else - so this is a fork, not a
// rename.
inline Json testRequestBody (const std::string& model)
{
    const std::string m = model.empty() ? std::string ("local") : model;

    Json body;
    body["model"] = m;
    body["messages"] = Json::array ({ Json { { "role", "user" }, { "content", "hi" } } });

    if (requiresNewTokenCap (m))
        body["max_completion_tokens"] = 8;
    else
        body["max_tokens"] = 8;

    return body;
}

// ---- when it fails -------------------------------------------------------
//
// Every failure the transport can hit arrives as two things: a status code and
// whatever the service said about it. Showing the raw pair -
//
//     HTTP 401: {"error":{"message":"Incorrect API key provided: sk-...","type":"..."}}
//
// - is what the page used to do, and it is the worst of both halves: the user
// cannot tell which part is the diagnosis and which is plumbing, and the part
// that matters looks like the part that does not. It also names the wrong
// culprit often enough to matter: "Incorrect API key provided" arrives for an
// expired key, a key for another service, and a key pasted with a trailing
// newline, and it reads like an accusation in all three.
//
// So the two halves are separated and put back together in the order a person
// reads: what happened, in the user's terms; then the service's own sentence,
// because it is the most specific thing available; then - only where it is not
// obvious - what to do. All of it is decided here rather than in the page
// because it is a pure function of the response, and a message that cannot be
// asserted offline is a message that drifts.
//
// Deliberately no error *codes* in the user's half beyond the number itself.
// The number is what a support thread asks for, so it stays; the type strings
// ("invalid_request_error", "INVALID_ARGUMENT") do not, because they are the
// service's vocabulary, not the user's.

// The service's own words, dug out of whichever envelope it used. Returns ""
// when the body was not JSON or carried no sentence - which is the signal to
// say only what the status code already says.
//
// All three dialects nest the sentence the same way ("error": {"message": ...}),
// and the fallbacks below cover the ones that do not, which is why relying on
// the coincidence is safe rather than lucky.
inline std::string serverMessage (const std::string& body)
{
    Json j;
    try
    {
        j = Json::parse (body);
    }
    catch (const std::exception&)
    {
        return {};
    }

    if (! j.is_object())
        return {};

    if (j.count ("error") != 0)
    {
        const Json& e = j["error"];
        if (e.is_object() && e.count ("message") != 0 && e["message"].is_string())
            return e["message"].get<std::string>();
        if (e.is_string())
            return e.get<std::string>();
    }

    for (const char* key : { "message", "detail", "error_description" })
        if (j.count (key) != 0 && j[key].is_string())
            return j[key].get<std::string>();

    return {};
}

// "https://api.openai.com/v1/chat/completions" -> "api.openai.com". Kept so the
// advice can name the host the user is actually talking to: "check your key" is
// not actionable when three services are configured and only one is failing.
inline std::string hostOf (const std::string& url)
{
    size_t start = url.find ("://");
    start = (start == std::string::npos) ? 0 : start + 3;
    const size_t end = url.find ('/', start);
    return url.substr (start, end == std::string::npos ? std::string::npos : end - start);
}

// Squeezed onto one line and cut short. A minified JSON error can be a page of
// text, and dropping all of it into the chat buries the first clause, which is
// the only one that says what happened.
inline std::string condense (std::string s, size_t limit = 220)
{
    for (auto& c : s)
        if (c == '\n' || c == '\r' || c == '\t')
            c = ' ';

    std::string out;
    bool lastWasSpace = false;
    for (const char c : s)
    {
        if (c == ' ')
        {
            if (lastWasSpace)
                continue;
            lastWasSpace = true;
        }
        else
        {
            lastWasSpace = false;
        }
        out += c;
    }

    while (! out.empty() && out.back() == ' ')
        out.pop_back();

    if (out.size() > limit)
        out = out.substr (0, limit) + "...";

    return out;
}

// Everything a refusal said, lower-cased, for matching rather than for showing.
//
// The sentence the user reads is serverMessage's; but the half that *identifies*
// the cause is usually not in that sentence. OpenAI puts "unsupported_endpoint"
// in error.code and the offending parameter in error.param, so a classifier
// reading only error.message cannot tell "this model takes no tools here" from
// "our request was malformed" - the two bodies carry the same kind of sentence
// and differ in the code beside it.
//
// Matching on the whole body would do the same job with less code, and would
// also match strings the service echoed back about the request rather than
// about the refusal. This reads the named fields only.
inline std::string refusalHaystack (const std::string& body)
{
    Json j;
    try
    {
        j = Json::parse (body);
    }
    catch (const std::exception&)
    {
        return toLowerCopy (body);      // not JSON: the text is all there is
    }

    if (! j.is_object())
        return toLowerCopy (body);

    std::string out;
    auto add = [&out] (const Json& v)
    {
        if (v.is_string())
        {
            out += v.get<std::string>();
            out += ' ';
        }
    };

    const Json* e = (j.count ("error") != 0 && j["error"].is_object()) ? &j["error"] : &j;

    for (const char* k : { "message", "detail", "error_description", "type", "code", "param" })
        if (e->count (k) != 0)
            add ((*e)[k]);

    // Anthropic and Gemini keep type/code at the top level next to a nested error.
    for (const char* k : { "type", "code", "status" })
        if (j.count (k) != 0 && &j != e)
            add (j[k]);

    return toLowerCopy (out);
}

// A refusal that names the tool calls we sent. This is the one a reasoning model
// answers, and the one worth a next step: the model is fine, the endpoint is
// not. "schema" rules it out, because a broken tool schema is our bug and
// telling the user to change models would send them away from a working one -
// the page has shipped that bug before ("required": {} refused every reply).
inline bool refusalBlamesTools (const std::string& hay)
{
    if (contains (hay, "schema"))
        return false;

    const bool aboutTools = contains (hay, "tool") || contains (hay, "function");
    const bool refused = contains (hay, "not supported") || contains (hay, "unsupported")
                         || contains (hay, "does not support") || contains (hay, "cannot");

    return aboutTools && refused;
}

// A refusal that names the sampling knob, which means the model was not
// recognised as a reasoning model and got temperature anyway.
inline bool refusalBlamesSampling (const std::string& hay)
{
    const bool aboutKnob = contains (hay, "temperature") || contains (hay, "top_p")
                           || contains (hay, "logprobs");

    return aboutKnob && (contains (hay, "does not support") || contains (hay, "unsupported")
                         || contains (hay, "only the default") || contains (hay, "rejected"));
}

// The service naming the endpoint that would have worked - the most useful thing
// any of these bodies says, because it is the cure rather than the symptom.
inline bool refusalNamesResponses (const std::string& hay)
{
    return contains (hay, "/v1/responses") || contains (hay, "responses api")
           || contains (hay, "use responses");
}

// A refusal whose cure is a field rather than another model - the one case in
// this set where "switch model" is the wrong advice.
//
// gpt-6-luna takes tool calls on /v1/chat/completions only when the request
// also says reasoning_effort "none", and it says so in the body. The same body
// also names /v1/responses, which is why this has to be asked *before*
// refusalNamesResponses: there are two cures here and the page already has the
// cheaper one. Reaching this message at all means the field was not sent, so the
// field is what to mention.
inline bool refusalWantsNoEffort (const std::string& hay)
{
    // Matched as a shape, not as a word: tools refused *because of* reasoning
    // effort, with "none" offered as the way out. Requiring the tool words is
    // what keeps this apart from the mirror-image refusal below, where the same
    // field is named and 'none' is one of the values it rejects - there, sending
    // the field is advice the body itself has just refused.
    return (contains (hay, "tool") || contains (hay, "function"))
           && contains (hay, "reasoning_effort")
           && contains (hay, "'none'");
}

// A refusal that names the system message. o1-mini and o1-preview take no system
// role at all, and this page's whole agent is one - so the request cannot be
// reshaped into something they accept, and the honest next step is another model.
//
// This is what "narrow the o1 prefix" was meant to fix, and it does not: taking
// those names off the list only changes which refusal arrives first, from "no
// system role" to "no temperature". Naming the role is the only version that
// tells the user anything they can act on.
inline bool refusalBlamesSystemRole (const std::string& hay)
{
    if (! contains (hay, "system"))
        return false;

    return contains (hay, "does not support") || contains (hay, "not supported")
           || contains (hay, "unsupported") || contains (hay, "not allowed");
}

// What to show for a reply that arrived and said no.
//
// `url` is the address the request actually went to, not the base the user
// typed. The two differ by the path this layer appends, and that path is the
// usual reason a 404 happens - so a message that names the base would be
// pointing at the wrong half of the address.
inline std::string describeFailure (int status, const std::string& body, const std::string& url)
{
    const std::string host = hostOf (url);
    const bool paid = keyIsRequiredFor (url);

    std::string lead;
    std::string advice;

    switch (status)
    {
        case 400:
        case 422:
        {
            lead = status == 400 ? "the request was refused (400)"
                                 : "the service understood the request and refused it (422)";

            // Same code, several causes, and only the body says which: a 400 is
            // also "message too long" and "our schema is malformed". So the
            // classification reads the text and never the number, and the
            // advice is ordered by how much it tells the user to do - the
            // endpoint that would work first, because that is the cure.
            const std::string hay = refusalHaystack (body);

            if (refusalWantsNoEffort (hay))
                advice = "this model takes tool calls only with reasoning_effort none - "
                         "send it, or use a model that allows thinking and tools together";
            else if (refusalNamesResponses (hay))
                advice = "this model takes tool calls only on /v1/responses - "
                         "use gpt-5.6 or deepseek-chat here";
            else if (refusalBlamesTools (hay))
                advice = "this model takes no tool calls on this endpoint - "
                         "use gpt-5.6 or deepseek-chat";
            else if (refusalBlamesSampling (hay))
                advice = "this model refuses temperature, and it is not on the reasoning list "
                         "yet - pick another model for now";
            else if (refusalBlamesSystemRole (hay))
                advice = "this model takes no system message, and the agent is one - "
                         "pick another model";
            else if (contains (hay, "reasoning_effort"))
                advice = "the service contradicts itself here - it suggests a value it also "
                         "rejects, so switch model rather than following it";
            break;
        }

        case 401:
            lead = paid ? "the key was rejected (401)" : "this service wants a key (401)";
            advice = paid ? "check the key for " + host + ", or switch to a local server"
                          : "paste a key for " + host;
            break;

        case 403:
            lead = "the key is not allowed to do that (403)";
            advice = "the model may need billing enabled on " + host;
            break;

        case 404:
            lead = "nothing is served at that address (404)";
            advice = "the request went to " + url;
            break;

        case 413:
            lead = "the conversation is too long for this model (413)";
            advice = "send a shorter message, or start a new chat";
            break;

        case 429:
        {
            // One number, two problems with opposite advice: a rate limit is
            // answered by waiting, an empty balance by paying. Shown as one
            // sentence - "too many requests, or the quota is used up" - the
            // user waits, sees nothing change, and concludes the synth is
            // broken. The body says which one it is; this reads it.
            const std::string quota = refusalHaystack (body);
            const bool noCredits = contains (quota, "credit_balance_exhausted")
                                   || contains (quota, "insufficient_quota")
                                   || contains (quota, "no credits remaining")
                                   || contains (quota, "exceeded your current quota");

            if (noCredits)
            {
                // "This model", not "this account": an account can have no
                // credits and still answer on the one model its plan covers.
                // Measured - one key, one minute, gpt-6-luna answering while
                // everything else 429'd - so a sentence about the account would
                // have read as "the key is dead" and stopped a working setup.
                lead = "the account has no credits for this model (429)";
                advice = "add credits on " + host + " - waiting will not help, "
                         "and another model may still answer";
            }
            else
            {
                lead = "too many requests (429)";
                advice = "wait a moment, or check the plan on " + host;
            }
            break;
        }

        default:
            if (status >= 500)
            {
                lead = "the service failed (" + std::to_string (status) + ")";
                advice = "this is on their side - try again in a moment";
            }
            else
            {
                lead = "the request failed (HTTP " + std::to_string (status) + ")";
            }
            break;
    }

    const std::string said = condense (serverMessage (body));
    if (! said.empty())
        lead += ": " + said;

    if (! advice.empty())
        lead += "\n" + advice;

    return lead;
}

// What to show when nothing answered at all.
//
// Not a status: this is the socket never connecting, which for the page's
// default address means "the local server is not running" far more often than
// anything else - so that is what the second line asks about. Getting this one
// right matters more than the others, because it is the first failure every new
// user hits.
inline std::string describeUnreachable (const std::string& url)
{
    const std::string host = hostOf (url);
    const bool local = host.rfind ("127.0.0.1", 0) == 0 || host.rfind ("localhost", 0) == 0
                       || host.rfind ("[::1]", 0) == 0;

    if (local)
        return "could not reach " + host + "\nis a local server running on that port?";

    // The proxy is named because it is the case that costs an afternoon: a
    // browser reaches the service through a tunnel of its own, the synth
    // follows the system proxy setting and reaches nothing, and "check whether
    // this machine is online" is true and useless in front of that. Naming the
    // one setting that is off, and the reason a working browser is not
    // evidence, is the whole difference between a diagnosis and a shrug.
    return "could not reach " + host
           + "\ncheck the address, and whether this machine is online - and whether it needs "
             "the system proxy switched on: a browser that reaches the service on its own is "
             "not proof this one can";
}

// What to show when something answered 200 and it was not JSON.
//
// Almost always a proxy, a captive portal or a web page rather than an API. The
// advice says so, because "not JSON" on its own reads as the synth having
// mis-parsed a good reply - which sends the user looking in the wrong place.
inline std::string describeNonJson (const std::string& body)
{
    std::string s = "the address answered, but not like an API (not JSON)";

    const std::string head = condense (body, 120);
    if (! head.empty())
        s += "\nit said: " + head;

    s += "\ncheck that the address is the API root, not a web page or a proxy";
    return s;
}

// ---- reading an answer as it arrives -------------------------------------

// A chat completion takes seconds to tens of seconds to produce. Until it
// arrives the page has nothing to show but "waiting", which is indistinguishable
// from a request that has died - and the only way to tell is to wait longer,
// which is exactly what a person is worst at. Streaming removes the ambiguity:
// the answer is readable while it is being written, so "is it still working?"
// stops being a question the user has to hold.
//
// The decoding lives here, beside the outbound translation and for the same
// reason: it is pure, and it is the part that can be wrong in a way nobody sees
// until the day they point the synth at Gemini. `feedStream` takes one line of
// the response body and returns whatever text came with it; everything else it
// keeps in the StreamState.
//
// The three dialects stream differently, and each difference is a trap:
//
//   * OpenAI sends `data: {...}` chunks whose `delta` carries the incremental
//     text. Tool calls arrive in *fragments* keyed by index, and `arguments` is
//     a string that is only valid JSON once every fragment has been joined -
//     which is the thing a naive reader gets wrong and only notices when a tool
//     call arrives long enough to be split.
//   * Anthropic sends named events. Text arrives as `text_delta` and a tool
//     call's arguments as `input_json_delta` fragments; the call's id and name
//     are announced once, in the `content_block_start` that precedes them.
//   * Gemini sends whole `parts` per chunk - text and functionCall alike - so
//     its arguments are complete on arrival and must be *assigned*, not
//     appended, or a second chunk would double them.
//
// All three end differently too: OpenAI sends `data: [DONE]`, Anthropic sends a
// `message_stop` event, and Gemini simply stops.

struct StreamToolCall
{
    int slot = -1;        // the provider's own index for this call
    std::string id;       // may be announced late, on OpenAI
    std::string name;
    std::string args;     // fragments joined in arrival order
};

struct StreamState
{
    std::string text;                    // the prose so far

    // What the model thought before it spoke, when the service is willing to
    // say. Kept apart from `text` on purpose and for two reasons: it is not
    // the answer, so putting it in the reply would send it back to the model
    // as its own previous turn on the next request; and the page shows it in
    // a different voice, which needs it to arrive separately.
    //
    // DeepSeek publishes it (chat: delta.reasoning_content, responses:
    // response.reasoning_text.delta) and so do the OpenAI-compatible servers
    // that copy it. OpenAI's own models do not: /v1/responses reports how many
    // tokens were spent thinking and never the thoughts. So this stays empty
    // on an OpenAI address, which is a fact about the service rather than a
    // gap in the decoder.
    std::string thinking;

    std::vector<StreamToolCall> calls;   // in the order the provider introduced them
    std::string finish;                  // the provider's stop reason, verbatim
    bool sawEvent = false;               // false -> this body was not SSE at all
    bool done = false;                   // [DONE] or message_stop seen

    // The service's own sentence about a failure it reported *inside* the
    // stream. A 200 that carries response.failed is not a reply, and showing an
    // empty answer for it would look like the model had nothing to say. The
    // transport throws this verbatim; the page already knows how to print one.
    std::string failure;

    // Keyed by the provider's index rather than by a vector position, because
    // Anthropic's index counts *content blocks* - so a transcript whose tool
    // call follows a text block would otherwise leave a hole at slot 0 and
    // every later call would land one place too early.
    StreamToolCall& callAt (int slot)
    {
        for (auto& c : calls)
            if (c.slot == slot)
                return c;
        calls.push_back (StreamToolCall { slot, {}, {}, {} });
        return calls.back();
    }

    // The same canonical assistant message the non-streamed path produces, so
    // nothing above this point can tell the two apart.
    Json message() const
    {
        Json m = { { "role", "assistant" }, { "content", text } };

        Json out = Json::array();
        for (const auto& c : calls)
        {
            if (c.name.empty() && c.args.empty())
                continue;      // announced but never filled: not a call

            out.push_back (Json { { "id", c.id.empty() ? ("call_" + std::to_string (out.size() + 1)) : c.id },
                                  { "type", "function" },
                                  { "function", { { "name", c.name },
                                                  { "arguments", c.args.empty() ? "{}" : c.args } } } });
        }

        if (! out.empty())
            m["tool_calls"] = std::move (out);

        return m;
    }

    Json reply() const
    {
        Json m = message();

        // Decided by what is in the message rather than by the provider's own
        // word for it, so an Anthropic "tool_use" and an OpenAI "tool_calls"
        // come out the same - which is what the tool loop above reads.
        std::string f = "stop";
        if (m.count ("tool_calls") != 0)
            f = "tool_calls";
        else if (finish == "length" || finish == "max_tokens")
            f = "length";

        return Json { { "choices", Json::array ({ Json { { "message", std::move (m) },
                                                          { "finish_reason", f } } }) } };
    }
};

inline std::string feedOpenAiStream (StreamState& st, const Json& chunk)
{
    if (chunk.count ("choices") == 0 || ! chunk["choices"].is_array() || chunk["choices"].empty())
        return {};

    const Json& c0 = chunk["choices"][0];

    if (c0.count ("finish_reason") != 0 && c0["finish_reason"].is_string())
        st.finish = c0["finish_reason"].get<std::string>();

    if (c0.count ("delta") == 0 || ! c0["delta"].is_object())
        return {};

    const Json& d = c0["delta"];

    std::string added;
    if (d.count ("content") != 0 && d["content"].is_string())
        added = d["content"].get<std::string>();

    if (d.count ("tool_calls") != 0 && d["tool_calls"].is_array())
    {
        for (const auto& tc : d["tool_calls"])
        {
            if (! tc.is_object())
                continue;

            StreamToolCall& call = st.callAt (tc.value ("index", 0));

            // The id arrives with the first fragment and is not repeated; the
            // name may arrive whole with it or in pieces beside it, so both are
            // appended rather than assigned.
            if (call.id.empty() && tc.count ("id") != 0 && tc["id"].is_string())
                call.id = tc["id"].get<std::string>();

            if (tc.count ("function") == 0 || ! tc["function"].is_object())
                continue;

            const Json& fn = tc["function"];
            if (fn.count ("name") != 0 && fn["name"].is_string())
                call.name += fn["name"].get<std::string>();
            if (fn.count ("arguments") != 0 && fn["arguments"].is_string())
                call.args += fn["arguments"].get<std::string>();
        }
    }

    // The thinking, on the services that stream it as its own delta field.
    // Measured on DeepSeek (2026-11-02): deepseek-flash sends
    // `delta.reasoning_content` in 185 event frames *before* the first
    // `delta.content`, 585 characters for a 178-token thought. "reasoning" is
    // the same field under the name several relays give it; a service that has
    // neither simply never fills this in.
    //
    // Kept out of `added` on purpose: what this function returns is appended to
    // the reply the page shows and stores, and thinking is neither.
    for (const char* key : { "reasoning_content", "reasoning" })
        if (d.count (key) != 0 && d[key].is_string())
            st.thinking += d[key].get<std::string>();

    st.text += added;
    return added;
}

// The fifth difference between the two OpenAI APIs, and the one that decides
// whether this layer can stream at all: the events are named after what
// happened to an *item*, not after a delta on one content field.
//
//   response.output_item.added             a function_call is announced here,
//                                          with its call_id and name, once
//   response.function_call_arguments.delta  the arguments, in fragments
//   response.output_text.delta             the prose
//   response.completed / .incomplete       the end; there is no [DONE]
//
// A reasoning item also arrives as an output_item.added, and that frame carries
// no text - only the item's identity. The words, on a service that publishes
// them, arrive separately: response.reasoning_text.delta on DeepSeek (measured
// 2026-11-02, 37 frames for one thought), response.reasoning_summary_text.delta
// on OpenAI when a summary was asked for. OpenAI's own models send neither
// unless asked, and never the raw thoughts - so on that address this stays
// empty, which is the service's answer rather than the decoder's.
inline std::string feedResponsesStream (StreamState& st, const Json& ev)
{
    const std::string type = ev.value ("type", std::string());

    if (type == "response.output_item.added")
    {
        const Json item = ev.count ("item") != 0 && ev["item"].is_object()
                              ? ev["item"] : Json::object();

        if (item.value ("type", std::string()) == "function_call")
        {
            // Keyed by output_index so a text item before the call cannot shift
            // it, the same reason Anthropic is keyed by content-block index.
            StreamToolCall& call = st.callAt (ev.value ("output_index", 0));
            call.id = item.value ("call_id", std::string());
            call.name = item.value ("name", std::string());
        }

        return {};
    }

    if (type == "response.function_call_arguments.delta")
    {
        // Appended, never assigned: measured at six fragments for a one-key
        // argument object, and a fragment is not JSON on its own.
        st.callAt (ev.value ("output_index", 0)).args += ev.value ("delta", std::string());
        return {};
    }

    if (type == "response.reasoning_text.delta"
        || type == "response.reasoning_summary_text.delta")
    {
        st.thinking += ev.value ("delta", std::string());
        return {};
    }

    if (type == "response.output_text.delta")
    {
        const std::string d = ev.value ("delta", std::string());
        st.text += d;
        return d;
    }

    if (type == "response.completed" || type == "response.incomplete")
    {
        st.done = true;
        if (type == "response.incomplete")
            st.finish = "length";
        return {};
    }

    if (type == "response.failed" || type == "error")
    {
        // Ends the stream as well, or the transport would sit on a socket that
        // has nothing more to say until its timeout.
        st.done = true;

        if (ev.count ("response") != 0 && ev["response"].is_object()
            && ev["response"].count ("error") != 0 && ev["response"]["error"].is_object())
        {
            st.failure = ev["response"]["error"].value ("message", std::string ("the model reported a failure"));
        }
        else if (ev.count ("message") != 0 && ev["message"].is_string())
        {
            st.failure = ev["message"].get<std::string>();
        }

        if (st.failure.empty())
            st.failure = "the model reported a failure";

        return {};
    }

    return {};
}

inline std::string feedAnthropicStream (StreamState& st, const Json& ev)
{
    const std::string type = ev.value ("type", std::string());

    if (type == "message_stop")
    {
        st.done = true;
        return {};
    }

    if (type == "content_block_start")
    {
        const Json& cb = ev.count ("content_block") != 0 ? ev["content_block"] : Json::object();
        if (cb.is_object() && cb.value ("type", std::string()) == "tool_use")
        {
            StreamToolCall& call = st.callAt (ev.value ("index", 0));
            call.id = cb.value ("id", std::string());
            call.name = cb.value ("name", std::string());
        }
        return {};
    }

    if (type == "content_block_delta")
    {
        const Json& d = ev.count ("delta") != 0 ? ev["delta"] : Json::object();
        if (! d.is_object())
            return {};

        const std::string kind = d.value ("type", std::string());

        if (kind == "text_delta")
        {
            const std::string t = d.value ("text", std::string());
            st.text += t;
            return t;
        }

        if (kind == "input_json_delta")
        {
            // Arguments, not prose: joined onto the call this block belongs to
            // and never shown.
            st.callAt (ev.value ("index", 0)).args += d.value ("partial_json", std::string());
        }
        return {};
    }

    if (type == "message_delta")
    {
        const Json& d = ev.count ("delta") != 0 ? ev["delta"] : Json::object();
        if (d.is_object() && d.count ("stop_reason") != 0 && d["stop_reason"].is_string())
            st.finish = d["stop_reason"].get<std::string>();
        return {};
    }

    // message_start, content_block_stop, ping, and anything added later: the
    // types that carry no text. Ignored rather than rejected, so a new event
    // type in the API does not break the stream.
    return {};
}

inline std::string feedGeminiStream (StreamState& st, const Json& chunk)
{
    if (chunk.count ("candidates") == 0 || ! chunk["candidates"].is_array() || chunk["candidates"].empty())
        return {};

    const Json& cand = chunk["candidates"][0];

    if (cand.count ("finishReason") != 0 && cand["finishReason"].is_string())
        st.finish = cand["finishReason"].get<std::string>();

    if (cand.count ("content") == 0 || ! cand["content"].is_object()
        || cand["content"].count ("parts") == 0 || ! cand["content"]["parts"].is_array())
        return {};

    std::string added;
    int slot = 0;

    for (const auto& part : cand["content"]["parts"])
    {
        if (! part.is_object())
            continue;

        if (part.count ("text") != 0 && part["text"].is_string())
        {
            added += part["text"].get<std::string>();
            continue;
        }

        if (part.count ("functionCall") != 0 && part["functionCall"].is_object())
        {
            const Json& fc = part["functionCall"];
            StreamToolCall& call = st.callAt (slot++);
            call.name = fc.value ("name", std::string());
            // Assigned, not appended: the object arrives whole, so appending
            // would double it if the same call were ever resent.
            call.args = (fc.count ("args") != 0 ? fc["args"] : Json::object()).dump();
        }
    }

    st.text += added;
    return added;
}

// One line of the response body in; whatever text it carried out.
//
// `thinkingOut`, when given, receives whatever thinking this line added - the
// same shape as the return value, so the caller can stream the two separately
// without asking the state what changed. Taking the difference around the
// dialect call rather than having every decoder return two strings keeps the
// four of them unchanged, and they are the part most worth not touching.
//
// Lines that are not ours are ignored rather than treated as errors. SSE has
// blank separators between events, `:` comments (proxies send keep-alives as
// ":ping"), and an `event:` name that only repeats the type the JSON payload
// already carries.
//
// A line that is not `data:` at all is the signal for "this body is not SSE",
// which the caller reads back through `sawEvent` - a server that ignores the
// streaming request answers with one plain JSON object, and that has to be
// re-parsed as an ordinary reply rather than come out empty.
inline std::string feedStream (Dialect d, StreamState& st, const std::string& rawLine,
                               std::string* thinkingOut = nullptr)
{
    std::string line = rawLine;
    if (! line.empty() && line.back() == '\r')
        line.pop_back();

    if (line.empty() || line[0] == ':')
        return {};
    if (line.rfind ("event:", 0) == 0)
        return {};
    if (line.rfind ("data:", 0) != 0)
        return {};

    std::string payload = line.substr (5);
    const size_t first = payload.find_first_not_of (' ');
    if (first == std::string::npos)
        return {};
    payload = payload.substr (first);

    if (payload == "[DONE]")
    {
        st.done = true;
        return {};
    }

    Json chunk;
    try
    {
        chunk = Json::parse (payload);
    }
    catch (const std::exception&)
    {
        return {};      // a frame that was cut off mid-write; nothing to read
    }

    // Set only once a chunk has parsed, so it means "this really is a stream" -
    // which is exactly what the caller uses to decide whether the body has to
    // be decoded a second time as a plain reply.
    st.sawEvent = true;

    const size_t thoughtBefore = st.thinking.size();

    std::string got;
    switch (d)
    {
        case Dialect::Anthropic:       got = feedAnthropicStream (st, chunk); break;
        case Dialect::Gemini:          got = feedGeminiStream (st, chunk);    break;
        case Dialect::OpenAiResponses: got = feedResponsesStream (st, chunk); break;
        default:                       got = feedOpenAiStream (st, chunk);    break;
    }

    if (thinkingOut != nullptr && st.thinking.size() > thoughtBefore)
        thinkingOut->assign (st.thinking, thoughtBefore, std::string::npos);

    return got;
}

// ---- putting the engine back the way it was ------------------------------
//
// The AI can change a great deal in one turn: a preset is a dozen controls or
// more, and a usable one usually wires modulation as well. That is the point of
// it - and it is also why undo has to exist before the feature that writes
// presets is worth shipping. A user who cannot get back to where they were will
// not press the button a second time.
//
// The restore is assembled out of the same commands the AI writes with: undo is
// not a private path into the engine, it is `setMany` and `mod connect/set`
// issued on the user's behalf. Two consequences, both wanted:
//
//   * clamping, the audible guards and the parameter table apply to an undo
//     exactly as they apply to the change, because it is the same code;
//   * none of this needs a plugin instance, a socket or the audio thread - a
//     snapshot is JSON in, a restore plan is JSON out.
//
// The engine can already be snapshotted whole, through
// ErraSynthAudioProcessor::getStateInformation, and preset scanning uses exactly
// that to put the live sound back afterwards. That is deliberately not what this
// uses. The blob carries every wavetable's samples, so one snapshot is megabytes
// where this is a few kilobytes, and it is cheap enough here to take one per
// turn and keep a stack of them. It also has to be taken on the message thread,
// and it restores by wholesale replacement rather than by naming what changed -
// so it cannot report what an undo will do before doing it, which is what the
// button's label is for.
//
// The page compares both ends of a turn against the live state so that
// later edits are preserved. See planTurnUndo below.
//
// A snapshot covers every control and the modulation wiring. What it cannot put
// back is state the control table does not address by name: the samples behind a
// loaded wavetable, a generated sample, and the wavetables a preset brings with
// it. toolLeavesTrace() names those tools, so the page can say so rather than
// promise an undo more complete than it is.
//
// Slot identity is checked before touching controls on a named pair.

// Whether a tool can change state a snapshot should be taken around.
//
// Everything else either only reads (`list`, `get`, `mod_list`, `mod_sources`,
// `mod_destinations`, `readout`, `preset`, `preset_list`, `pattern_get`,
// `settings`, `library_*`, `load_skill`, `read_note`) or is transient: the
// `note_*` pair, `note_chord` and `sound_off` make a sound and are over, and
// `pattern_export` and `save` write a file rather than the engine. A snapshot
// around one of those would be a step that undoes nothing, which is worse than
// no step - it would put a button on screen that does nothing visible when
// pressed.
//
// `load_skill` and `write_note` are the two that never reach the control server
// at all: one reads a document compiled into the plugin, the other appends to a
// file on the user's disk. Neither is in the body below, because the body
// enumerates what *does* mutate state - the shorter list, and the one a new
// tool has to be considered against.
//
// `write_note` is the subtle one and the reason this comment is long. It does
// change something, but not the engine: the undo stack is a snapshot of the
// control table, the matrix and the piano roll, so restoring it could not bring
// a deleted line back and must not pretend to. Leaving it out of the body is
// what keeps that guarantee honest - the notes file is the user's, and the way
// to take one back is to open the file and delete it.
//
// The pattern write tools are the other side of that line and *are* in the
// body, which is why `pattern` is part of UndoSnapshot: the piano roll is
// engine state, so a round that rewrote it can and must be taken back whole.
// There is an assertion in tools/ai_provider_test.cpp holding all of this.
inline bool toolMutates (const std::string& name)
{
    return name == "set" || name == "set_many" || name == "apply_parameter_preview" || name == "reset"
        || name == "mod_connect" || name == "mod_disconnect" || name == "mod_set"
        || name == "mod_curve" || name == "lfo_shape"
        || name == "preset_load" || name == "import_preset"
        || name == "pattern_set" || name == "pattern_clear" || name == "pattern_load"
        || name == "library_wavetable_load" || name == "generate_sample"
        || name == "skin_set" || name == "skin_save" || name == "skin_load"
        || name == "skin_style";
}

// Mutating tools whose effect outlives the values they set.
//
// Each of these puts something into the engine that no control names, so
// restoring the state leaves it behind: the samples loaded into a wavetable
// slot, a generated sample, and the wavetables a preset carries with it. A step
// containing one is marked rather than quietly presenting itself as complete.
//
// Curve writes need the separate asset history. Parameter snapshots alone
// cannot restore their points. The chat loop excludes reads and previews.
inline bool toolLeavesTrace (const std::string& name)
{
    return name == "preset_load" || name == "import_preset"
        || name == "library_wavetable_load" || name == "generate_sample"
        || name == "mod_curve" || name == "lfo_shape"
        // A skin picked by name leaves the colour table matching that skin but
        // the loader's *name* untouched by the snapshot, so an undo can put the
        // colours back without putting the menu back. The step says (partial)
        // rather than pretending the window is exactly where it started.
        || name == "skin_load";
}

// A modulation slot's own knobs, named by slot number. 1-based here, because
// that is how every command on the wire names them.
inline bool isModulationParam (const std::string& name)
{
    return name.rfind ("modulation_", 0) == 0;
}

// The slot number inside a modulation parameter's name, or 0 if the name is not
// one of them.
inline int modulationSlotOf (const std::string& name)
{
    if (! isModulationParam (name))
        return 0;

    const std::size_t start = sizeof ("modulation_") - 1;
    const std::size_t end = name.find ('_', start);
    if (end == std::string::npos || end == start)
        return 0;

    int slot = 0;
    for (std::size_t i = start; i < end; ++i)
    {
        if (name[i] < '0' || name[i] > '9')
            return 0;
        slot = slot * 10 + (name[i] - '0');
    }
    return slot;
}

// One moment of engine state: every control's value, every modulation link, and
// the piano roll.
//
// The first two are what a name reaches. The third is not - a note pattern is
// the editor's own document and no control addresses a note - and it is here
// anyway, because it is the user's and because the page can now rewrite it. A
// round that replaced a pattern without this would leave a button that could
// not bring it back, which is exactly the shape of undo this file exists to
// avoid.
struct UndoSnapshot
{
    Json params = Json::object();       // control name -> value
    Json connections = Json::array();   // the wiring, in slot order
    Json curves = Json::array();        // guard slot identity and later remap edits
    std::vector<unsigned> routeGenerations; // compare at click, not after reconnect
    Json pattern;                       // the serialised note pattern, or null

    // Skin colour name -> "#aarrggbb", or empty when the reply was not read.
    //
    // Here for the same reason the pattern is: a colour is not a control, so no
    // `setMany` can put it back. It is a *fourth* kind of state rather than part
    // of `params`, because the restore has to send it to a different command
    // (`skin setMany`) and counting it as a control would make the button claim
    // work the plan does not do.
    //
    // Object rather than array: the names are the keys the restore writes, and
    // comparing two snapshots is then one == on a map instead of a sort.
    Json skin = Json::object();

    // The shape half of the same skin: the seven writable keys of `style`
    // (shape / radius / shadow / depth / lightBias / light / dark, with `font`
    // carried along because the reply includes it).
    //
    // A fifth kind of state, for the reason the colours are a fourth: it is not a
    // control, so no `setMany` reaches it, and it goes back through a different
    // action (`skin setStyle`). Kept apart from `skin` rather than merged into it
    // for the same reason - one restore cannot send one command for both.
    //
    // Empty means "not read", exactly as an empty `skin` does: a reply without a
    // `style` object is an older build, and a plan built on it must claim nothing.
    Json skinStyle = Json::object();

    // Session-only. A repeated host point can change ownership without
    // changing the value. Only reviewed preset writes use this guard:
    // ordinary edits may themselves elicit a performEdit echo.
    std::map<std::string, unsigned> hostInputs;
    std::set<std::string> reviewed;
    unsigned inputFor (const std::string& key) const
    {
        const auto it = hostInputs.find (key);
        return it == hostInputs.end() ? 0 : it->second;
    }
    bool hostTookOver (const std::string& key, const UndoSnapshot& previous, const UndoSnapshot& live) const
    {
        return reviewed.count (key) && previous.inputFor (key) != live.inputFor (key);
    }
};

// Build a snapshot from the two replies that between them describe the state:
// `list`'s {count, params:[{name, value, ...}]} and `mod`'s {connections:[...]}.
//
// The per-link knobs arrive two different ways. `mod list` reports amount,
// bipolar, stereo and bypass per connection; `power` is only an ordinary control
// named by slot. Reading all of them here, while both replies describe the same
// instant, is what lets the slot-to-pair mapping be taken once and then thrown
// away - everything downstream addresses a link by name.
inline UndoSnapshot snapshotFromReplies (const Json& listReply, const Json& modReply)
{
    UndoSnapshot s;

    if (listReply.is_object())
    {
        const auto params = listReply.find ("params");
        if (params != listReply.end() && params->is_array())
        {
            for (const auto& entry : *params)
            {
                if (! entry.is_object())
                    continue;               // nothing here to name or to restore
                const auto n = entry.find ("name");
                const auto v = entry.find ("value");
                if (n == entry.end() || ! n->is_string())
                    continue;
                // A control with no value is one the engine does not currently
                // own; there is nothing to put back.
                if (v == entry.end() || ! v->is_number())
                    continue;
                s.params[n->get<std::string>()] = v->get<double>();
            }
        }
    }

    if (modReply.is_object())
    {
        const auto conns = modReply.find ("connections");
        if (conns != modReply.end() && conns->is_array())
        {
            for (const auto& c : *conns)
            {
                if (! c.is_object())
                    continue;
                const std::string src = c.value ("source", std::string());
                const std::string dst = c.value ("destination", std::string());
                if (src.empty() || dst.empty())
                    continue;               // an empty slot is not a link

                Json link;
                link["source"] = src;
                link["destination"] = dst;
                link["amount"] = c.value ("amount", 0.0);
                link["bipolar"] = c.value ("bipolar", false);
                link["stereo"] = c.value ("stereo", false);
                link["bypass"] = c.value ("bypass", false);

                // Only the slot number is needed from the reply, and only to
                // find `power`. Absent, the link is still restorable: the other
                // four knobs come from the reply itself.
                const auto idx = c.find ("index");
                if (idx != c.end() && idx->is_number())
                {
                    const std::string slot = std::to_string (idx->get<int>() + 1);
                    const auto p = s.params.find ("modulation_" + slot + "_power");
                    link["power"] = p != s.params.end() ? *p : Json (0.0);
                }
                else
                {
                    link["power"] = 0.0;
                }

                s.connections.push_back (std::move (link));
            }
        }
    }

    return s;
}

// Fold `pattern get`'s reply into a snapshot.
//
// Kept apart from snapshotFromReplies because it is a third round trip rather
// than one of the pair that describes the same instant: the pattern is not read
// while the matrix is, and it does not need to be, since nothing in a restore
// plan depends on the two agreeing.
//
// Stored as the serialised `data` string rather than as the note list, because
// `pattern load` takes exactly that string back. A note list would be
// re-serialised on the way out and would have to round-trip the parser to be
// the same pattern - a thing to prove rather than to assume. A reply with no
// `data` (or no reply at all) leaves the field null, which the restore reads as
// "not known" rather than as "empty".
inline void attachPattern (UndoSnapshot& s, const Json& patternReply)
{
    if (! patternReply.is_object())
        return;

    const auto d = patternReply.find ("data");
    if (d != patternReply.end() && d->is_string())
        s.pattern = d->get<std::string>();
}

// Fold `skin get`'s reply into a snapshot.
//
// The same shape as attachPattern and kept apart for the same reason - it is a
// separate round trip - but with one difference that matters: a skin read is only
// taken when the turn actually touched a colour (see toolsThatColour in this
// file), because every other turn would pay for a reply it cannot use.
//
// A reply with no `values` leaves the field empty, which the restore reads as
// "not known" rather than as "no colours", exactly as a null pattern is read.
inline void attachSkin (UndoSnapshot& s, const Json& skinReply)
{
    if (! skinReply.is_object())
        return;

    const auto v = skinReply.find ("values");
    if (v != skinReply.end() && v->is_object())
        for (auto it = v->begin(); it != v->end(); ++it)
            if (it.value().is_string())
                s.skin[it.key()] = it.value();

    // The shape half, from the same reply - `skin get` carries both, so this
    // costs no extra round trip. Read independently of `values`, because a reply
    // that has one and not the other is still worth half a snapshot: the two
    // restores are separate commands and neither depends on the other.
    const auto st = skinReply.find ("style");
    if (st != skinReply.end() && st->is_object())
    {
        s.skinStyle = Json::object();
        for (auto it = st->begin(); it != st->end(); ++it)
            s.skinStyle[it.key()] = it.value();
    }
}

// Whether a restore has to send anything for the skin at all: same names, same
// colours. Compared on the two maps rather than on the numbers behind them, so a
// slot that was set to the colour it already had does not become a change.
//
// Used for both halves of a skin - `before.skin` / `now.skin` for the colours and
// `before.skinStyle` / `now.skinStyle` for the shape - because the rule is the
// same one and writing it twice is how the second copy would forget the "not
// read" case.
inline bool skinDiffers (const Json& before, const Json& after)
{
    if (! before.is_object() || before.empty())
        return false;                   // nothing was read, so nothing to claim
    if (! after.is_object())
        return true;                    // the colours went away under us
    return before != after;
}

// The wiring as "source<TAB>destination" keys, so two snapshots can be compared
// without caring about anything else their replies happened to carry.
inline std::vector<std::string> connectionKeys (const Json& connections)
{
    std::vector<std::string> out;
    if (! connections.is_array())
        return out;

    for (const auto& c : connections)
    {
        if (! c.is_object())
            continue;
        out.push_back (c.value ("source", std::string()) + "\t"
                       + c.value ("destination", std::string()));
    }
    return out;
}

inline bool connectionsDiffer (const Json& before, const Json& after)
{
    return connectionKeys (before) != connectionKeys (after);
}

// Everything an undo has to send, in the order it has to be sent, plus the
// counts the button's label needs - which are the counts of what it will
// actually write, not of everything the snapshot holds.
struct RestorePlan
{
    std::vector<Json> commands;
    std::size_t controls = 0;
    std::size_t links = 0;
    std::size_t patterns = 0;           // 0 or 1: the notes go back whole or not at all
    std::size_t colours = 0;            // skin slots that differ
    std::size_t styles = 0;             // skin style keys that differ
    bool empty() const noexcept { return commands.empty(); }
};

// What to send to get from `now` back to `before`.
//
// Two rules here are the difference between "usually right" and "right":
//
//   * the matrix is rebuilt as pairs, and the knobs of the slots it lands in are
//     put back by `mod set` rather than by writing `modulation_<n>_...`. A slot
//     number stops meaning anything the moment the matrix is rewired -
//     modulation_3_amount is a different link afterwards - whereas a
//     source/destination pair means the same thing either way. The rebuild fills
//     the matrix from the bottom, so the slots it occupies are 1..n and those
//     are the ones the setMany must leave alone. Above n the matrix is empty, so
//     a snapshot value written there is harmless and is what clears the knobs an
//     earlier connect left behind on a slot that is wired to nothing now.
//
//   * controls are written only where they differ. Writing the whole table back
//     would be a few hundred host notifications to undo a two-knob change, and
//     it would make an undo of a round that changed nothing indistinguishable
//     from one that did.
inline RestorePlan restorePlan (const UndoSnapshot& before, const UndoSnapshot& now)
{
    RestorePlan plan;
    const bool rewire = connectionsDiffer (before.connections, now.connections);

    if (rewire)
    {
        // Clear first, so the slots the old wiring held are free for the new
        // one. Reconnecting over a full matrix would fail on the last few.
        if (now.connections.is_array())
        {
            for (const auto& c : now.connections)
            {
                if (! c.is_object())
                    continue;
                plan.commands.push_back (Json {
                    { "cmd", "mod" }, { "action", "disconnect" },
                    { "source", c.value ("source", std::string()) },
                    { "destination", c.value ("destination", std::string()) } });
            }
        }

        if (before.connections.is_array())
        {
            for (const auto& c : before.connections)
            {
                if (! c.is_object())
                    continue;
                const std::string src = c.value ("source", std::string());
                const std::string dst = c.value ("destination", std::string());
                if (src.empty() || dst.empty())
                    continue;

                plan.commands.push_back (Json {
                    { "cmd", "mod" }, { "action", "connect" },
                    { "source", src }, { "destination", dst } });
                plan.commands.push_back (Json {
                    { "cmd", "mod" }, { "action", "set" },
                    { "source", src }, { "destination", dst },
                    { "amount", c.value ("amount", 0.0) },
                    { "bipolar", c.value ("bipolar", false) },
                    { "stereo", c.value ("stereo", false) },
                    { "bypass", c.value ("bypass", false) },
                    { "power", c.value ("power", 0.0) } });
                ++plan.links;
            }
        }
    }

    // Returning to an empty matrix still disconnects real links.
    if (rewire && plan.links == 0)
        plan.links = plan.commands.size();

    const std::size_t rebuiltSlots = before.connections.is_array()
                                         ? before.connections.size() : 0;

    Json values = Json::object();
    if (before.params.is_object())
    {
        for (auto it = before.params.begin(); it != before.params.end(); ++it)
        {
            const std::string name = it.key();

            // The matrix was rewired, so these knobs were already put back by
            // pair. By number they would land on whichever link occupies that
            // slot now, which is not the link this snapshot meant.
            if (rewire && modulationSlotOf (name) > 0
                && (std::size_t) modulationSlotOf (name) <= rebuiltSlots)
                continue;

            const auto current = now.params.is_object() ? now.params.find (name)
                                                        : now.params.end();
            if (current != now.params.end() && *current == it.value())
                continue;                   // already the value it had

            values[name] = it.value();
            ++plan.controls;
        }
    }

    if (! values.empty())
        plan.commands.push_back (Json { { "cmd", "setMany" }, { "values", values } });

    // The notes are not controls, so nothing above brings them back. The whole
    // pattern goes back when it differs - `pattern load` takes the serialised
    // form `pattern get` handed out, so what returns is the pattern the round
    // started with rather than an approximation of it.
    //
    // Last, after the matrix and the controls: a pattern is a document of its
    // own that depends on neither, and leaving it until they are settled means
    // the one write that replaces everything at once happens to a quiet engine.
    if (before.pattern.is_string() && now.pattern.is_string()
        && before.pattern != now.pattern)
    {
        plan.commands.push_back (Json { { "cmd", "pattern" },
                                        { "action", "load" },
                                        { "data", before.pattern.get<std::string>() } });
        ++plan.patterns;
    }

    // The colours. Not controls either, so nothing above brings them back, and a
    // skin the model got wrong is more conspicuous than a knob it got wrong -
    // it is the whole window. Written only where they differ, for the same
    // reason the controls are: undoing a colour that is already back where it
    // belongs would be work with nothing to show.
    if (skinDiffers (before.skin, now.skin))
    {
        Json values = Json::object();
        for (auto it = before.skin.begin(); it != before.skin.end(); ++it)
        {
            const auto current = now.skin.find (it.key());
            if (now.skin.is_object() && current != now.skin.end() && *current == it.value())
                continue;

            values[it.key()] = it.value();
            ++plan.colours;
        }

        if (! values.empty())
            plan.commands.push_back (Json { { "cmd", "skin" },
                                            { "action", "setMany" },
                                            { "values", values } });
    }

    // The shape half, after the colours and through its own action.
    //
    // Same "only where they differ" rule, and the same reason: a key already back
    // where it belongs is work with nothing to show. `font` is skipped because the
    // port refuses it - it is in the reply so the two sides describe the same
    // struct, not because a restore could put it back.
    if (skinDiffers (before.skinStyle, now.skinStyle))
    {
        Json values = Json::object();
        for (auto it = before.skinStyle.begin(); it != before.skinStyle.end(); ++it)
        {
            if (it.key() == "font")
                continue;

            const auto current = now.skinStyle.find (it.key());
            if (now.skinStyle.is_object() && current != now.skinStyle.end()
                && *current == it.value())
                continue;

            values[it.key()] = it.value();
            ++plan.styles;
        }

        if (! values.empty())
            plan.commands.push_back (Json { { "cmd", "skin" },
                                            { "action", "setStyle" },
                                            { "values", values } });
    }

    return plan;
}

// Make the target from the live state, changing only fields still at the
// turn's end value. Matrix slots belong to their wiring, never to individual
// knobs. Compare their curves as well, even though we cannot write them back.
struct TurnUndo
{
    UndoSnapshot target;
    RestorePlan plan;
    std::string skipped;

    void skip (const std::string& group)
    {
        if (! skipped.empty()) skipped += ", ";
        skipped += group;
    }
};

inline bool sameMatrix (const UndoSnapshot& a, const UndoSnapshot& b)
{
    if (a.connections != b.connections || a.curves != b.curves) return false;
    for (auto it = a.params.begin(); it != a.params.end(); ++it)
        if (isModulationParam (it.key())
            && (! b.params.count (it.key()) || b.params.at (it.key()) != it.value()))
            return false;
    return true;
}

// Manual changes between mutating tools become the next baseline. Keep a
// group intact when a change could have reassigned a slot or a style key.
inline void rebaseTurn (UndoSnapshot& start, const UndoSnapshot& previous, const UndoSnapshot& live)
{
    const bool matrix = ! sameMatrix (previous, live)
                     || previous.routeGenerations != live.routeGenerations;
    if (matrix)
    {
        start.connections = live.connections;
        start.curves = live.curves;
        start.routeGenerations = live.routeGenerations;
    }
    for (auto it = live.params.begin(); it != live.params.end(); ++it)
        if ((matrix && isModulationParam (it.key())) || ! previous.params.count (it.key())
            || previous.params.at (it.key()) != it.value() || start.hostTookOver (it.key(), previous, live))
            start.params[it.key()] = it.value();
    if (previous.pattern != live.pattern) start.pattern = live.pattern;
    if (previous.skin != live.skin || previous.skinStyle != live.skinStyle)
    {
        start.skin = live.skin;
        start.skinStyle = live.skinStyle;
    }
}

// A reviewed edit writes only scalar controls. Project its confirmed writes
// onto the pre-call snapshot, then rebaseTurn can recognise input from the
// player or DAW during the tool call, even when that call was refused.
inline void projectPreviewWrites (UndoSnapshot& start, UndoSnapshot& expected, const Json& receipt)
{
    if (! receipt.is_object() || ! receipt.count ("ok") || receipt.at ("ok") != true
        || ! receipt.count ("checkId") || ! receipt.at ("checkId").is_string()
        || ! receipt.count ("applied") || ! receipt.at ("applied").is_object()) return;
    const auto& values = receipt.at ("applied");
    const auto skip = receipt.find ("unchanged");
    if (skip != receipt.end() && ! skip->is_array()) return;
    for (auto p = values.begin(); p != values.end(); ++p)
    {
        if (! expected.params.count (p.key()) || ! p.value().is_number()) continue;
        if (skip != receipt.end() && std::find (skip->begin(), skip->end(), p.key()) != skip->end()) continue;
        start.reviewed.insert (p.key());
        expected.params[p.key()] = p.value();
    }
}

// Only detach changed pairs. Retained routes can have custom remaps which
// disconnecting and rebuilding the whole bank would silently discard.
// Reconnecting needs a free slot at the original index and a default curve.
inline bool planWiring (const UndoSnapshot& before, const UndoSnapshot& now,
                        UndoSnapshot& target, RestorePlan& wiring)
{
    if (before.curves.size() != before.connections.size()
        || now.curves.size() != now.connections.size())
        return false;

    auto retained = [] (const Json& c, const Json& others)
    {
        for (const auto& other : others)
            if (c.at ("slot") == other.at ("slot")
                && c.at ("source") == other.at ("source")
                && c.at ("destination") == other.at ("destination"))
                return &other;
        return static_cast<const Json*> (nullptr);
    };
    Json curves = Json::array();
    int nextFree = 1;
    for (const auto& c : now.curves)
        if (! retained (c, before.curves))
        {
            wiring.commands.push_back (Json { { "cmd", "mod" }, { "action", "disconnect" },
                { "source", c.at ("source") }, { "destination", c.at ("destination") } });
            ++wiring.links;
        }

    for (std::size_t i = 0; i < before.curves.size(); ++i)
    {
        const auto& c = before.curves.at (i);
        if (const auto* keep = retained (c, now.curves))
            curves.push_back (*keep);
        else
        {
            if (c.at ("slot") != nextFree || ! c.value ("linear", false))
                return false;
            const auto& link = before.connections.at (i);
            Json connect = link;
            connect["cmd"] = "mod";
            connect["action"] = "connect";
            wiring.commands.push_back (connect);
            connect["action"] = "set";
            wiring.commands.push_back (connect);
            ++wiring.links;
            curves.push_back (c);
        }
        if (c.at ("slot") == nextFree) ++nextFree;
    }
    target.curves = std::move (curves);
    target.connections = before.connections;
    return true;
}

inline TurnUndo planTurnUndo (const UndoSnapshot& before, const UndoSnapshot& after,
                              const UndoSnapshot& now)
{
    TurnUndo result;
    auto& target = result.target;
    target = now;
    RestorePlan wiring;
    bool matrix = false;
    if (! sameMatrix (before, after) && ! sameMatrix (before, now))
    {
        matrix = after.routeGenerations == now.routeGenerations
              && sameMatrix (after, now) && planWiring (before, now, target, wiring);
        if (! matrix)
        {
            result.skip ("matrix");
            wiring = {};
        }
    }

    std::size_t conflicts = 0;
    for (auto it = before.params.begin(); it != before.params.end(); ++it)
    {
        const auto& name = it.key();
        if (isModulationParam (name))
        {
            if (matrix) target.params[name] = it.value();
            continue;
        }
        if (! after.params.count (name) || ! now.params.count (name))
            ++conflicts;
        else if (it.value() != after.params.at (name) && it.value() != now.params.at (name))
        {
            if (now.params.at (name) == after.params.at (name) && ! before.hostTookOver (name, after, now))
                target.params[name] = it.value();
            else
                ++conflicts;
        }
    }
    if (conflicts) result.skip (std::to_string (conflicts) + (conflicts == 1 ? " control" : " controls"));

    if (before.pattern != after.pattern && before.pattern != now.pattern)
    {
        if (now.pattern == after.pattern) target.pattern = before.pattern;
        else result.skip ("note pattern");
    }
    auto sameSkin = [] (const UndoSnapshot& a, const UndoSnapshot& b)
    {
        return a.skin == b.skin && a.skinStyle == b.skinStyle;
    };
    if (! sameSkin (before, after) && ! sameSkin (before, now))
    {
        if (sameSkin (after, now))
        {
            target.skin = before.skin;
            target.skinStyle = before.skinStyle;
        }
        else result.skip ("skin");
    }

    // Wiring is handled above. Use the ordinary diff only for values.
    auto values = target;
    values.connections = now.connections;
    result.plan = restorePlan (values, now);
    result.plan.commands.insert (result.plan.commands.begin(), wiring.commands.begin(), wiring.commands.end());
    result.plan.links = wiring.links;
    return result;
}

// Just the counts, as a noun phrase: "12 controls, 1 mod link, a note pattern".
// Empty when there is nothing to undo.
//
// The tooltip describes the saved step. The result describes the verified
// changes. Use the same units for both, even when the two totals differ.
//
// `patterns` is 0 or 1 rather than a number of notes: the pattern goes back
// whole or not at all, so counting notes would describe work the undo does not
// do. It is last and defaulted so the many callers that predate it keep the
// meaning they had.
//
// `colours` counts skin slots. It is a number rather than 0-or-1 because colours
// do go back one at a time, and it comes after the pattern because the window's
// appearance is the least of what an undo changes - the sound is what was asked
// for, and a label that leads with "3 colours" would bury it.
//
// `styles` counts the skin's *shape* keys, after the colours for the same reason,
// and it says "shape" rather than "style" so the label reads as a thing the user
// can see: "1 colour, a shape" is a rounded corner coming back, not a mode.
inline std::string undoCounts (std::size_t controls, std::size_t links,
                               std::size_t patterns = 0, std::size_t colours = 0,
                               std::size_t styles = 0)
{
    if (controls == 0 && links == 0 && patterns == 0 && colours == 0 && styles == 0)
        return {};

    std::string s;
    const auto add = [&s] (const std::string& part)
    {
        if (! s.empty())
            s += ", ";
        s += part;
    };

    if (controls > 0)
        add (std::to_string (controls) + (controls == 1 ? " control" : " controls"));
    if (links > 0)
        add (std::to_string (links) + (links == 1 ? " mod link" : " mod links"));
    if (patterns > 0)
        add (patterns == 1 ? "a note pattern"
                           : std::to_string (patterns) + " note patterns");
    if (colours > 0)
        add (colours == 1 ? "a colour" : std::to_string (colours) + " colours");
    if (styles > 0)
        add (styles == 1 ? "a shape" : std::to_string (styles) + " shape settings");
    return s;
}

// Host points can arrive after this button is drawn. Keep the original
// scope in the tooltip and report actual counts only after verification.
struct UndoButtonText
{
    std::string label, hint;
};

inline UndoButtonText undoButtonText (const std::string& original, bool partial, bool notice)
{
    if (notice)
        return { "No undo for this turn - dismiss", "Dismiss this notice without changing anything." };
    if (original.empty()) return {};
    return { partial ? "Undo AI changes (partial)" : "Undo AI changes",
             "This AI turn included " + original + ". Later edits will be kept." };
}

inline std::string undoResultText (const std::string& restored, const std::string& preserved)
{
    if (restored.empty() && preserved.empty()) return "Already restored. Nothing changed.";
    auto text = restored.empty() ? std::string ("Nothing restored.") : "Restored " + restored + ".";
    // A protected group can include a route that cannot be reconstructed.
    // Avoid claiming to know why every skipped item was left alone.
    if (! preserved.empty()) text += " Left " + preserved + " unchanged.";
    return text;
}

// ---- the knowledge documents --------------------------------------------
//
// `load_skill` is a tool in name only. It never reaches the control server,
// because what it reads is compiled into the plugin rather than living in the
// engine - which is also why toolMutates() below has to be told about it.
//
// The schema and the two replies are here, in the protocol half, for the same
// reason every other request and response shape is: they are JSON, so a test
// can assert them without a plugin, a socket or a key. The page supplies the
// text; this file decides what the model is told about it.

// Built field by field rather than as one nested brace initialiser, because the
// nested form has five levels of braces in the `parameters` branch and a missing
// one there is not a compile error anybody reads easily. The result is the same
// object the page's tool() helper produces - nlohmann keeps its keys in a
// std::map, so the serialised order is identical either way.
inline Json loadSkillTool()
{
    Json property = Json::object();
    property["type"] = "string";
    property["description"] = "document name exactly as the index spells it";

    Json properties = Json::object();
    properties["name"] = property;

    Json parameters = Json::object();
    parameters["type"] = "object";
    parameters["properties"] = properties;
    parameters["required"] = Json::array ({ "name" });

    Json function = Json::object();
    function["name"] = "load_skill";
    function["description"] =
        "Load one document by name and get its full text back. The index in your "
        "instructions says what each one covers. Load the matching one before you "
        "start setting parameters: it carries the concrete recipes, the ranges and "
        "the units for that family, and the mistakes that usually happen there. "
        "Loading one again costs nothing, so load it rather than guessing a "
        "parameter name.";
    function["parameters"] = parameters;

    Json tool = Json::object();
    tool["type"] = "function";
    tool["function"] = function;
    return tool;
}

// What the model gets back. `chars` is there so the page can describe the round
// in one line instead of echoing the whole document into the log.
inline Json skillLoadedReply (const std::string& id, const std::string& text)
{
    return Json { { "skill", id }, { "chars", (int) text.size() }, { "text", text } };
}

// The same shape as the control server's `unknown control: x`, because that is
// the shape the model already knows how to recover from: the names it is allowed
// to use are in the message, so its next call can be right.
inline Json unknownSkillReply (const std::string& asked, const std::string& available)
{
    std::string message = "unknown skill: " + asked;
    message += available.empty() ? "; no documents are available in this build"
                                 : "; available: " + available;
    return Json { { "error", message } };
}

// The one line the log shows for a load. It lives here rather than in the page
// so the offline test can pin the wording.
inline std::string describeSkillLoad (const std::string& id, std::size_t size)
{
    return id + " (" + std::to_string (size) + " chars)";
}

// ---- the user's own notes ------------------------------------------------
//
// Two tools over one markdown file, off the same shelf as load_skill: what they
// read and write is not engine state, so neither ever reaches the control
// server. The schemas live here so they can be asserted without a plugin, and
// because this is where the wording a model reads belongs - a sentence about how
// to use the notes sits beside the other sentences the model is given.
//
// read_note exists even though the notes are already in front of the model:
// what it is handed is clipped at a line count, and this is how it sees the rest
// without the user having to notice the cut and say something.

inline Json readNoteTool()
{
    Json function = Json::object();
    function["name"] = "read_note";
    function["description"] =
        "Read the whole file of notes you keep about this user. An excerpt is "
        "already in your instructions, so call this only when they say it was cut "
        "short, or when the user asks what you have written down. Takes no "
        "arguments.";
    // No `required` key: read_note takes no arguments, and an empty array there
    // says the same thing as leaving it out - at 14 bytes a request. The page's
    // tool() builder drops it for the same reason; this schema is built by hand.
    function["parameters"] = Json { { "type", "object" },
                                    { "properties", Json::object() } };

    Json tool = Json::object();
    tool["type"] = "function";
    tool["function"] = function;
    return tool;
}

inline Json writeNoteTool()
{
    Json property = Json::object();
    property["type"] = "string";
    property["description"] = "one sentence: a preference or a word they use, not a log";

    Json properties = Json::object();
    properties["text"] = property;

    Json parameters = Json::object();
    parameters["type"] = "object";
    parameters["properties"] = properties;
    parameters["required"] = Json::array ({ "text" });

    Json function = Json::object();
    function["name"] = "write_note";
    function["description"] =
        "Append one short note about this user to the file you keep about them. "
        "Write when you learn something durable and about *them*: a word they use "
        "for a sound, a correction they had to make twice, a folder they keep "
        "their material in. Not a log of what you did - that is the "
        "conversation, and it is discarded on purpose. Not parameter values - "
        "presets are the truth for those. One sentence per call; the user can "
        "read and edit the file.";
    function["parameters"] = parameters;

    Json tool = Json::object();
    tool["type"] = "function";
    tool["function"] = function;
    return tool;
}

// What read_note hands back. The same fields as skillLoadedReply so the page can
// describe either with one branch, and `note` is what tells them apart.
inline Json noteReadReply (const std::string& text, bool present)
{
    return Json { { "note", present ? "read" : "empty" },
                  { "chars", (int) text.size() },
                  { "text", text } };
}

inline Json noteWrittenReply (const std::string& added)
{
    return Json { { "note", "written" },
                  { "chars", (int) added.size() },
                  { "text", added } };
}

// The shape of every refusal a write can hit: no file configured, no permission,
// a disk that filled up. Same `error` key as unknownSkillReply, so the model has
// one kind of failure to handle rather than two.
inline Json noteErrorReply (const std::string& message)
{
    return Json { { "error", message } };
}

// The one line the log shows for a note round, in the shape describeSkillLoad
// established and for the same reason: the offline test can pin the wording.
inline std::string describeNoteResult (const std::string& kind, std::size_t size)
{
    if (kind == "written")
        return "note appended (" + std::to_string (size) + " chars)";
    if (kind == "empty")
        return "no notes yet";
    return "notes (" + std::to_string (size) + " chars)";
}

// ---- reading a tool argument the schema calls a number --------------------

// A model is not obliged to respect the schema: it says what to send, not what
// will arrive, and spelling a number "48" is a common slip. Reading either shape
// keeps that slip from costing a round. Anything else is refused rather than
// silently becoming zero - the same call ControlServer_Write.cpp makes when it
// decides a non-numeric `value` is an error and not a 0.
inline bool readNumberArg (const Json& args, const char* key, double& out)
{
    if (args.count (key) == 0)
        return false;

    const Json& v = args[key];

    if (v.is_number())
    {
        out = v.get<double>();
        return true;
    }

    if (v.is_string())
    {
        const std::string s = v.get<std::string>();
        try
        {
            std::size_t used = 0;
            const double parsed = std::stod (s, &used);
            // Trailing junk means a number was not what was meant, so this is a
            // refusal, not a parse with a shrug.
            if (used == s.size())
            {
                out = parsed;
                return true;
            }
        }
        catch (const std::exception&)
        {
        }
    }

    return false;
}

// The required form. It throws the reason in words the model can act on, so the
// page's tool loop hands back "note_on needs a numeric 'note'" instead of C++
// about a type_error - the failure has to be actionable or the round is wasted.
inline double requireNumberArg (const Json& args, const char* key, const char* tool)
{
    double out = 0.0;

    if (readNumberArg (args, key, out))
        return out;

    throw std::runtime_error (std::string (tool) + " needs a numeric '" + key + "'");
}

// The same required form for a string: a path, a name, a prefix. Refused in
// words for requireNumberArg's reason - "save needs a string 'path'" is a
// sentence the model can act on, and a nlohmann type_error is not.
inline std::string requireStringArg (const Json& args, const char* key, const char* tool)
{
    if (args.count (key) != 0 && args[key].is_string())
        return args[key].get<std::string>();

    throw std::runtime_error (std::string (tool) + " needs a string '" + key + "'");
}

// ---- a "note" key does not identify a reply ------------------------------

// Several replies carry a "note" key and it means something different in each.
// read_note and write_note put the *kind* of round in it - "read", "empty",
// "written" - which is what noteReadReply's comment means by "`note` is what
// tells them apart", and describeNoteResult words the line from it. note_on and
// note_off put the *midi note number* that was just played there, because that
// is the honest name for it on the control server's wire. generate and
// mod_disconnect put a *sentence* there for the model to read. Only the tool
// says which one answered, so the tool is what this reads.
//
// The page used to read that key as the kind unconditionally, so describing
// every played note threw a nlohmann type_error - and because the description
// ran after the note had already sounded, the throw replaced a result that had
// happened with {"error": ...}. A note that played was reported as a note that
// failed, and the model, reading its own tool result, told the user so.
//
// Returns the line for the two note families, or an empty string for a tool with
// no note line of its own - the caller has its own wording to fall through to.
inline std::string describeNoteToolReply (const std::string& tool, const Json& result)
{
    if (tool == "read_note" || tool == "write_note")
    {
        if (result.count ("note") == 0 || ! result["note"].is_string())
            return {};

        double chars = 0.0;
        readNumberArg (result, "chars", chars);
        return describeNoteResult (result["note"].get<std::string>(), (std::size_t) chars);
    }

    if (tool == "note_on" || tool == "note_off")
    {
        double note = 0.0;

        if (readNumberArg (result, "note", note))
            return "note " + std::to_string ((int) note);
    }

    return {};
}

// ---- a reply whose shape, not just its size, is the problem ---------------

// `mod destinations` answers with 505 mono plus 344 poly names - about 21 KB of
// JSON, and the page stops a tool result at kMaxToolChars. clipToolResult below
// would shorten an oversized array and keep the reply parseable, but that is the
// wrong answer here: a model handed an arbitrary slice of 849 destinations has
// no way to know it is looking at a fraction, and it would report a set it has
// not seen.
//
// The shape changes instead. The counts stay exact, the names come back as a
// bounded sample per class, and the reply says which prefix would narrow the
// question - because "is osc_1_level somewhere I may wire into" is a
// one-prefix question and `mod_connect` needs the *legal* set, not a long one.
//
// This is deliberately in the protocol header rather than in the page: it is a
// policy about what a model is shown, it is the kind of thing that silently
// regresses, and here it can be asserted without a plugin.
inline Json trimDestinations (const Json& reply, std::size_t shownPerClass = 40)
{
    // An error reply passes through untouched. It is not big, and reshaping it
    // would drop the one field that says what went wrong - a failure reshaped
    // into two zero totals reads as an empty engine.
    if (reply.count ("error") != 0)
        return reply;

    const auto totalOf = [] (const Json& r, const char* totalKey, const char* listKey)
    {
        if (r.count (totalKey) != 0 && r[totalKey].is_number())
            return r[totalKey].get<int>();

        if (r.count (listKey) != 0 && r[listKey].is_array())
            return (int) r[listKey].size();

        return 0;
    };

    const auto sampleOf = [&reply, shownPerClass] (const char* key)
    {
        Json list = Json::array();

        if (reply.count (key) == 0 || ! reply[key].is_array())
            return list;

        for (const auto& name : reply[key])
        {
            if (list.size() >= shownPerClass)
                break;

            list.push_back (name);
        }

        return list;
    };

    Json out;
    out["ok"]          = true;
    out["monoTotal"]   = totalOf (reply, "monoTotal", "mono");
    out["polyTotal"]   = totalOf (reply, "polyTotal", "poly");
    out["mono"]        = sampleOf ("mono");
    out["poly"]        = sampleOf ("poly");
    out["shownPerClass"] = (int) shownPerClass;
    out["hint"] = "mono and poly are truncated samples of the legal destinations. "
                  "Pass `prefix` (e.g. osc_1_, filter_1_, env_2_) to get every match, "
                  "or use `list` for the parameter names themselves: a destination is "
                  "a control name, and both filter and effect controls are legal.";
    return out;
}

// ---- what the model gets when a reply is larger than its budget -----------

// A tool result that will not fit is shortened by structure, not by bytes.
//
// The byte cut this replaces kept the first `budget` characters and appended
// "...(truncated)". nlohmann orders an object's keys alphabetically, so which
// keys survived was decided by their names. A preset listing runs to about
// 16000 characters and sorts `roots` and `total` last - so the two keys that
// say what the caller is *not* being shown were exactly the ones dropped, on
// every call, and what the model received did not parse as JSON at all.
//
// So this cuts the arrays instead: the largest first, in proportion to how far
// over the line the reply is, leaving every scalar key whole. When anything was
// dropped a `truncated` key is added, so a short list is never read as a
// complete one. A paged reply already carries the offset it was read at and the
// total it can reach, which is what lets the model ask for the rest - the same
// arrangement the destination sampler above uses, with its monoTotal beside a
// cut list and a hint saying so.
inline std::string clipToolResult (const Json& result, std::size_t budget)
{
    std::string text = result.dump();

    if (text.size() <= budget)
        return text;

    // Only an object has structure to give up. Anything else - a bare array, a
    // string - keeps the old behaviour rather than inventing a rule for a shape
    // this does not know.
    if (! result.is_object())
        return text.substr (0, budget) + "...(truncated)";

    // Room for the marker added at the end, so the reply still fits with it.
    const std::size_t room = 24;

    Json trimmed = result;
    bool cut = false;

    for (int pass = 0; pass < 32 && text.size() + room > budget; ++pass)
    {
        // The largest array is what makes a reply large.
        std::string key;
        std::size_t size = 0;

        for (auto it = trimmed.begin(); it != trimmed.end(); ++it)
            if (it.value().is_array() && it.value().size() > size)
            {
                size = it.value().size();
                key  = it.key();
            }

        if (key.empty() || size < 2)
            break;                        // nothing left that can be given up

        // Keep the share of the reply that fits, less a tenth for the keys that
        // stay whole - and never all of it, or the loop would not terminate.
        const double ratio = (double) budget / (double) text.size();
        std::size_t keep = (std::size_t) ((double) size * ratio * 0.9);
        if (keep < 1)     keep = 1;
        if (keep >= size) keep = size - 1;

        // Rebuilt rather than erased in place: this header is built against the
        // nlohmann 3.1.2 vital vendors, which has no range erase, and a fresh
        // array is one call that has always existed.
        Json kept = Json::array();
        for (std::size_t i = 0; i < keep; ++i)
            kept.push_back (trimmed[key][i]);

        trimmed[key] = kept;
        cut = true;
        text = trimmed.dump();
    }

    if (text.size() + room > budget)      // nothing droppable, or still too big
        return text.substr (0, budget) + "...(truncated)";

    if (cut)
    {
        trimmed["truncated"] = true;
        text = trimmed.dump();
    }

    return text.size() <= budget ? text : text.substr (0, budget) + "...(truncated)";
}

}  // namespace osai
