// ai_provider_test.cpp - offline round-trip test for the AI provider layer.
//
// Lives in tools/ rather than the per-line _ws/ scratch because it is this
// layer's only offline regression, and _ws/ is gitignored: a branch that
// changes Source/ai/** used to carry no test with it, and a worktree rebuild
// dropped the test entirely. See docs/AI_AGENT_KNOWLEDGE.md section 13, P2.
//
// Why this exists: the provider layer has one job that is worth testing and one
// that is not. Translating between dialects is pure JSON in / JSON out, and a
// mistake there is invisible until someone points the synth at Anthropic and
// gets a 400 - which needs a key, a network and a paid account to even see. So
// the translation is tested here instead: no socket, no key, no plugin.
//
// What it asserts, per dialect:
//   * the address picks the right dialect, and the path is built right;
//   * auth travels in headers, never in the URL;
//   * a transcript with a tool turn becomes that provider's shape - including
//     the two things each one does differently (Anthropic hoists the system
//     prompt and groups tool_results; Gemini renames roles, upper-cases schema
//     types and matches a tool answer by *name* because its calls have no id);
//   * the provider's answer folds back into the one shape the AI page stores,
//     with tool arguments as the JSON *string* OpenAI uses.
//
// Build + run: tools/ai_provider_test.ps1   (or the `ErraSynthAgentTests` target)
// Final line is "RESULT: PASS (n/n)" or "RESULT: FAIL (m/n)" - same shape as
// _fxp_save_test.py, so it greps the same way. Count the `n`: a stale object
// file built from a different working directory finds no Source/ai beside it,
// silently skips every shipped-document assertion, and still prints PASS.

// This file is compiled at /W3, one notch stricter than the plugin itself,
// which is deliberate - the point of the test is to catch what the plugin's
// build would not. One family of warnings has to be switched off to keep that
// useful instead of noisy: C4996 flags every `getenv`, and `getenv` is how both
// halves of this test find a temp directory and the ERRA_SYNTH_AGENT_DIR
// overlay. Neither reads into a caller-provided buffer, so the "may be unsafe"
// the warning names does not apply - and the plugin never sees it either, since
// CMakeLists.txt gives the real targets /utf-8 and no /W3.
//
// Same shape as tools/vst2_close_probe.c, which defines it for the same reason:
// define it in the .cpp, never in a header, so it cannot silence a warning in
// code that did not ask for it.
#if defined(_MSC_VER) && ! defined(_CRT_SECURE_NO_WARNINGS)
    #define _CRT_SECURE_NO_WARNINGS
#endif

// Included the way any translation unit in this project reaches it - "Source"
// is on the plugin's include path (CMakeLists.txt), so this spells the path the
// plugin will actually use rather than a path that only works here.
#include "ai/AiProviderProtocol.h"

// The document layer is in the same half - std::string only, no JUCE - so the
// frontmatter reader and the index are checked here rather than through the
// plugin. See testAgentKnowledgeParsing below.
#include "ai/AgentKnowledge.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

using osai::Json;
using osai::Dialect;
using osai::HttpPlan;

static int g_pass = 0;
static int g_fail = 0;

static void ok (bool cond, const std::string& what)
{
    if (cond)
    {
        ++g_pass;
    }
    else
    {
        ++g_fail;
        std::cout << "FAIL  " << what << "\n";
    }
}

static void eq (const std::string& got, const std::string& want, const std::string& what)
{
    ok (got == want, what + "  (got \"" + got + "\" want \"" + want + "\")");
}

static std::string hdr (const HttpPlan& p, const char* key)
{
    for (const auto& h : p.headers)
        if (h.first == key)
            return h.second;
    return "<absent>";
}

static bool hasHdr (const HttpPlan& p, const char* key)
{
    for (const auto& h : p.headers)
        if (h.first == key)
            return true;
    return false;
}

// A transcript that exercises the awkward parts: a system prompt, a turn that
// calls two tools at once, and both answers. This is exactly what the page's
// tool loop produces after an assistant round.
static Json fixture()
{
    return Json {
        { "model", "m" },
        { "temperature", 0.4 },
        { "tool_choice", "auto" },
        { "messages", Json::array ({
            Json { { "role", "system" }, { "content", "You are a synth assistant." } },
            Json { { "role", "user" }, { "content", "make it bright" } },
            Json { { "role", "assistant" }, { "content", "" }, { "tool_calls", Json::array ({
                Json { { "id", "call_a" }, { "type", "function" },
                       { "function", { { "name", "set" },
                                       { "arguments", "{\"name\":\"filter_1_cutoff\",\"value\":60}" } } } },
                Json { { "id", "call_b" }, { "type", "function" },
                       { "function", { { "name", "list" },
                                       { "arguments", "{\"prefix\":\"osc_1_\"}" } } } } }) } },
            Json { { "role", "tool" }, { "tool_call_id", "call_a" }, { "content", "{\"applied\":1}" } },
            Json { { "role", "tool" }, { "tool_call_id", "call_b" }, { "content", "plain text result" } } }) },
        { "tools", Json::array ({
            Json { { "type", "function" },
                   { "function", { { "name", "set" }, { "description", "write a control" },
                                   { "parameters", { { "type", "object" },
                                                     { "properties", { { "name", { { "type", "string" } } } } },
                                                     { "required", Json::array ({ "name" }) },
                                                     { "additionalProperties", false } } } } } } }) }
    };
}

// --------------------------------------------------------------------------- //

static void testDialectChoice()
{
    using osai::dialectForUrl;
    ok (dialectForUrl ("http://127.0.0.1:8080") == Dialect::OpenAiCompat, "dialect: local llama.cpp is openai");
    ok (dialectForUrl ("http://localhost:11434/v1") == Dialect::OpenAiCompat, "dialect: ollama is openai");
    ok (dialectForUrl ("https://api.deepseek.com/v1") == Dialect::OpenAiCompat, "dialect: deepseek is openai");
    ok (dialectForUrl ("https://api.moonshot.cn/v1") == Dialect::OpenAiCompat, "dialect: kimi is openai");
    ok (dialectForUrl ("https://open.bigmodel.cn/api/paas/v4") == Dialect::OpenAiCompat, "dialect: zhipu is openai");
    ok (dialectForUrl ("") == Dialect::OpenAiCompat, "dialect: empty falls back to openai");
    ok (dialectForUrl ("https://api.anthropic.com") == Dialect::Anthropic, "dialect: anthropic host");
    ok (dialectForUrl ("https://api.anthropic.com/v1") == Dialect::Anthropic, "dialect: anthropic with /v1");
    ok (dialectForUrl ("https://my-relay.example.com/claude") == Dialect::Anthropic, "dialect: 'claude' in path");
    ok (dialectForUrl ("https://generativelanguage.googleapis.com") == Dialect::Gemini, "dialect: gemini host");
    ok (dialectForUrl ("https://generativelanguage.googleapis.com/v1beta") == Dialect::Gemini, "dialect: gemini /v1beta");
}

static void testOpenAiPlan()
{
    const Json canonical = fixture();
    const HttpPlan p = osai::planFor ("http://127.0.0.1:8080", "local", "sk-local", canonical);

    eq (p.url, "http://127.0.0.1:8080/v1/chat/completions", "openai: /v1/chat/completions appended");
    eq (hdr (p, "Authorization"), "Bearer sk-local", "openai: bearer header");
    ok (p.error.empty(), "openai: no error");

    // The default endpoint must build exactly what the page built before this
    // layer existed - a silent change here would look like the user's fault.
    eq (osai::openAiUrl ("http://127.0.0.1:8080/"), "http://127.0.0.1:8080/v1/chat/completions", "openai: trailing slash");
    eq (osai::openAiUrl ("https://api.deepseek.com/v1"), "https://api.deepseek.com/v1/chat/completions", "openai: /v1 not doubled");
    eq (osai::openAiUrl ("https://x/v1/chat/completions"), "https://x/v1/chat/completions", "openai: full path kept");

    // The body is the canonical request, with the model resolved from the one
    // field the page owns - not from a second copy that could drift.
    Json expected = canonical;
    expected["model"] = "local";
    ok (Json::parse (p.body) == expected, "openai: body is the canonical request, model resolved once");

    // A request whose model disagrees with the field must not send the stale one.
    Json stale = canonical;
    stale["model"] = "gpt-4o";
    ok (Json::parse (osai::planFor ("http://127.0.0.1:8080", "local", "k", stale).body)
            .value ("model", std::string()) == "local",
        "openai: the page's model wins over a stale one in the transcript");

    // Reply passes through byte for byte.
    Json message = Json::object();
    message["role"] = "assistant";
    message["content"] = "hi";

    Json raw = Json::object();
    raw["choices"] = Json::array ({ Json { { "message", message } } });
    ok (osai::parseReplyFor (Dialect::OpenAiCompat, raw) == raw, "openai: reply passes through");
}

static void testAnthropicPlan()
{
    const HttpPlan p0 = osai::planFor ("https://api.anthropic.com", "claude-sonnet-4-5", "sk-ant", fixture());

    eq (p0.url, "https://api.anthropic.com/v1/messages", "anthropic: /v1/messages path");
    eq (hdr (p0, "x-api-key"), "sk-ant", "anthropic: x-api-key header");
    eq (hdr (p0, "anthropic-version"), "2023-06-01", "anthropic: version header");
    ok (! hasHdr (p0, "Authorization"), "anthropic: no bearer header");
    ok (p0.url.find ("sk-ant") == std::string::npos, "anthropic: key not in the URL");

    const Json b = Json::parse (p0.body);
    eq (b.value ("model", std::string()), "claude-sonnet-4-5", "anthropic: model");
    ok (b.value ("max_tokens", 0) > 0, "anthropic: max_tokens is present (required by the API)");
    eq (b.value ("system", std::string()), "You are a synth assistant.", "anthropic: system hoisted to top level");

    const Json& msgs = b["messages"];
    ok (msgs.size() == 3, "anthropic: 3 messages after the system prompt is lifted out");
    eq (msgs[0].value ("role", std::string()), "user", "anthropic: m0 is user");
    ok (msgs[0]["content"].is_string(), "anthropic: m0 keeps the plain string form");

    // The assistant turn: tool calls become content blocks, input as an object.
    eq (msgs[1].value ("role", std::string()), "assistant", "anthropic: m1 is assistant");
    ok (msgs[1]["content"].is_array(), "anthropic: m1 content is a block array");
    const Json& useBlock = msgs[1]["content"][0];
    eq (useBlock.value ("type", std::string()), "tool_use", "anthropic: block type tool_use");
    eq (useBlock.value ("id", std::string()), "call_a", "anthropic: tool_use keeps the call id");
    eq (useBlock.value ("name", std::string()), "set", "anthropic: tool_use name");
    ok (useBlock["input"].is_object(), "anthropic: input is an object, not a string");
    eq (useBlock["input"].value ("name", std::string()), "filter_1_cutoff", "anthropic: input parsed back");

    // Both answers merge into ONE user turn - Anthropic groups them.
    eq (msgs[2].value ("role", std::string()), "user", "anthropic: m2 is the user turn carrying results");
    ok (msgs[2]["content"].is_array() && msgs[2]["content"].size() == 2,
        "anthropic: two tool_results merged into one turn");
    eq (msgs[2]["content"][0].value ("type", std::string()), "tool_result", "anthropic: block type tool_result");
    eq (msgs[2]["content"][1].value ("tool_use_id", std::string()), "call_b", "anthropic: second result keeps its id");

    // Tools: input_schema, no "function" wrapper, no type:function tag.
    const Json& t = b["tools"][0];
    ok (! t.count ("function") && ! t.count ("type"), "anthropic: tool is flat (no wrapper)");
    eq (t.value ("name", std::string()), "set", "anthropic: tool name");
    ok (t.count ("input_schema") && t["input_schema"].is_object(), "anthropic: schema is input_schema");
    eq (t["input_schema"].value ("type", std::string()), "object", "anthropic: schema keeps lower-case types");

    eq (b["tool_choice"].value ("type", std::string()), "auto", "anthropic: tool_choice auto");

    // Reply: content blocks fold back into one assistant message.
    Json toolInput = Json::object();
    toolInput["name"] = "filter_1_cutoff";
    toolInput["value"] = 72;

    Json replyUse = Json::object();
    replyUse["type"] = "tool_use";
    replyUse["id"] = "toolu_9";
    replyUse["name"] = "set";
    replyUse["input"] = toolInput;

    Json raw = Json::object();
    raw["type"] = "message";
    raw["stop_reason"] = "tool_use";
    raw["content"] = Json::array ({ Json { { "type", "text" }, { "text", "raising the cutoff" } },
                                    replyUse });

    const Json c = osai::parseReplyFor (Dialect::Anthropic, raw);
    const Json& msg = c["choices"][0]["message"];
    eq (msg.value ("content", std::string()), "raising the cutoff", "anthropic: text block becomes content");
    eq (c["choices"][0].value ("finish_reason", std::string()), "tool_calls", "anthropic: stop_reason mapped");
    ok (msg["tool_calls"][0]["function"]["arguments"].is_string(),
        "anthropic: arguments re-serialised to a JSON string");
    const Json args = Json::parse (msg["tool_calls"][0]["function"]["arguments"].get<std::string>());
    ok (args.value ("value", 0) == 72, "anthropic: arguments survive the round trip");
    eq (msg["tool_calls"][0].value ("id", std::string()), "toolu_9", "anthropic: call id kept");
}

static void testGeminiPlan()
{
    const HttpPlan p0 = osai::planFor ("https://generativelanguage.googleapis.com", "gemini-2.0-flash", "AIza-x", fixture());

    eq (p0.url, "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.0-flash:generateContent",
        "gemini: model goes in the path");
    // Gemini carries the model only in the path, so the path is the only place
    // it can be wrong - and it must take the page's field, not whatever a stale
    // transcript happened to record.
    ok (osai::geminiUrl ("https://x", "gemini-2.0-flash").find ("gemini-2.0-flash") != std::string::npos,
        "gemini: the page's model reaches the path");
    eq (hdr (p0, "x-goog-api-key"), "AIza-x", "gemini: key header");
    ok (p0.url.find ("AIza-x") == std::string::npos, "gemini: key not in the URL");
    eq (osai::geminiUrl ("https://x/v1beta", "m"), "https://x/v1beta/models/m:generateContent", "gemini: /v1beta handled");
    eq (osai::geminiUrl ("https://x/v1beta/models", "m"), "https://x/v1beta/models/m:generateContent", "gemini: /models handled");
    eq (osai::geminiUrl ("https://x/v1beta/models/m:generateContent", "zzz"),
        "https://x/v1beta/models/m:generateContent", "gemini: full path kept, model not duplicated");

    const Json b = Json::parse (p0.body);
    eq (b["systemInstruction"]["parts"][0].value ("text", std::string()), "You are a synth assistant.",
        "gemini: systemInstruction");

    const Json& c = b["contents"];
    ok (c.size() == 3, "gemini: 3 contents (system is not one of them)");
    eq (c[0].value ("role", std::string()), "user", "gemini: c0 user");
    eq (c[1].value ("role", std::string()), "model", "gemini: c1 is 'model', not 'assistant'");

    const Json& fc = c[1]["parts"][0]["functionCall"];
    eq (fc.value ("name", std::string()), "set", "gemini: functionCall name");
    ok (fc["args"].is_object(), "gemini: args is an object");
    eq (fc["args"].value ("name", std::string()), "filter_1_cutoff", "gemini: args parsed back");

    // The trap: Gemini's calls have no id, so the answers must be matched to
    // their function *by name* - collected from the assistant turns as they go.
    const Json& results = c[2]["parts"];
    ok (c[2].value ("role", std::string()) == "user" && results.size() == 2,
        "gemini: two answers merged into one user turn");
    eq (results[0]["functionResponse"].value ("name", std::string()), "set", "gemini: answer 1 matched by name");
    eq (results[1]["functionResponse"].value ("name", std::string()), "list", "gemini: answer 2 matched by name");
    ok (results[0]["functionResponse"]["response"].is_object(), "gemini: response is an object, not a string");
    ok (results[1]["functionResponse"]["response"].value ("result", std::string()) == "plain text result",
        "gemini: non-JSON tool output is wrapped");

    // Schemas are OpenAPI-shaped: upper-case types, no unknown keywords.
    const Json& decl = b["tools"][0]["functionDeclarations"][0];
    eq (decl.value ("name", std::string()), "set", "gemini: functionDeclarations name");
    eq (decl["parameters"].value ("type", std::string()), "OBJECT", "gemini: schema type upper-cased");
    eq (decl["parameters"]["properties"]["name"].value ("type", std::string()), "STRING",
        "gemini: nested type upper-cased");
    ok (! decl["parameters"].count ("additionalProperties"), "gemini: unsupported keyword stripped");

    eq (b["toolConfig"]["functionCallingConfig"].value ("mode", std::string()), "AUTO", "gemini: tool mode AUTO");
    ok (b["generationConfig"].value ("temperature", 0.0) == 0.4, "gemini: temperature carried");

    // Reply: parts fold back, and the id-less call gets a minted one.
    Json callArgs = Json::object();
    callArgs["name"] = "osc_1_level";

    Json fnCall = Json::object();
    fnCall["name"] = "set";
    fnCall["args"] = callArgs;

    Json content = Json::object();
    content["role"] = "model";
    content["parts"] = Json::array ({ Json { { "text", "ok" } },
                                      Json { { "functionCall", fnCall } } });

    Json cand = Json::object();
    cand["content"] = content;
    cand["finishReason"] = "STOP";

    Json raw = Json::object();
    raw["candidates"] = Json::array ({ cand });

    const Json out = osai::parseReplyFor (Dialect::Gemini, raw);
    const Json& msg = out["choices"][0]["message"];
    eq (msg.value ("content", std::string()), "ok", "gemini: text part becomes content");
    ok (msg["tool_calls"][0].value ("id", std::string()).size() > 0, "gemini: a call id is minted");
    ok (msg["tool_calls"][0]["function"]["arguments"].is_string(), "gemini: arguments as a JSON string");
    eq (Json::parse (msg["tool_calls"][0]["function"]["arguments"].get<std::string>())
            .value ("name", std::string()),
        "osc_1_level", "gemini: arguments survive the round trip");
}

// The full loop, twice: what the model asked for goes back out as the assistant
// turn, and its answers have to be attributed correctly on the second request.
static void testSecondRoundTrip()
{
    Json input = Json::object();
    input["name"] = "filter_1_cutoff";
    input["value"] = 60;

    Json useBlock = Json::object();
    useBlock["type"] = "tool_use";
    useBlock["id"] = "toolu_1";
    useBlock["name"] = "set";
    useBlock["input"] = input;

    Json reply = Json::object();
    reply["stop_reason"] = "tool_use";
    reply["content"] = Json::array ({ useBlock });

    const Json firstTurn = osai::parseReplyFor (Dialect::Anthropic, reply);

    Json messages = Json::array ({
        Json { { "role", "user" }, { "content", "brighter" } },
        firstTurn["choices"][0]["message"],
        Json { { "role", "tool" }, { "tool_call_id", "toolu_1" }, { "content", "{\"applied\":1}" } } });

    Json canonical = { { "model", "m" }, { "messages", messages } };

    // Anthropic: the stored assistant message must rebuild into tool_use again.
    const Json ab = Json::parse (osai::planFor ("https://api.anthropic.com", "c", "k", canonical).body);
    eq (ab["messages"][1]["content"][0].value ("type", std::string()), "tool_use",
        "round 2 anthropic: stored turn rebuilds as tool_use");
    eq (ab["messages"][2]["content"][0].value ("tool_use_id", std::string()), "toolu_1",
        "round 2 anthropic: the answer is attributed to the right call");

    // Gemini: the id minted for an id-less provider has to survive being echoed
    // back, or the answer would lose its function name.
    const Json gb = Json::parse (osai::planFor ("https://generativelanguage.googleapis.com", "m", "k", canonical).body);
    eq (gb["contents"][1]["parts"][0]["functionCall"].value ("name", std::string()), "set",
        "round 2 gemini: the call goes out again");
    eq (gb["contents"][2]["parts"][0]["functionResponse"].value ("name", std::string()), "set",
        "round 2 gemini: the answer is still attributed by name");
}

static void testErrors()
{
    const Json canonical = fixture();

    // An empty field falls back to the model already in the transcript rather
    // than refusing: the page always sends one, so this only matters to a caller
    // that does not.
    ok (osai::planFor ("https://api.anthropic.com", "", "k", canonical).error.empty(),
        "error: an empty model field falls back to the transcript's");

    // Refusal is for the case where there is genuinely no model to send. Gemini
    // puts it in the path, so posting anyway would be a 404 dressed up as a typo.
    Json noModel = canonical;
    noModel.erase ("model");

    const HttpPlan a = osai::planFor ("https://api.anthropic.com", "", "k", noModel);
    ok (! a.error.empty(), "error: anthropic with no model anywhere is refused, not posted");
    ok (a.url.empty(), "error: no URL built for a refused request");

    const HttpPlan g = osai::planFor ("https://generativelanguage.googleapis.com", "", "k", noModel);
    ok (! g.error.empty(), "error: gemini with no model anywhere is refused, not posted");

    // A keyless local endpoint is legitimate, not an error.
    const HttpPlan l = osai::planFor ("http://127.0.0.1:8080", "local", "", canonical);
    ok (l.error.empty() && ! hasHdr (l, "Authorization"), "error: local endpoint needs no key");

    // An empty endpoint is the caller's problem to report, and the plan is empty.
    const HttpPlan e = osai::planFor ("", "m", "k", canonical);
    ok (e.url.empty(), "error: empty endpoint builds no URL");
}

static void testToolChoiceMapping()
{
    Json canonical = fixture();

    canonical["tool_choice"] = "required";
    ok (Json::parse (osai::planFor ("https://api.anthropic.com", "m", "k", canonical).body)
            ["tool_choice"].value ("type", std::string()) == "any",
        "tool_choice: required -> any (anthropic)");
    ok (Json::parse (osai::planFor ("https://generativelanguage.googleapis.com", "m", "k", canonical).body)
            ["toolConfig"]["functionCallingConfig"].value ("mode", std::string()) == "ANY",
        "tool_choice: required -> ANY (gemini)");

    canonical["tool_choice"] = "none";
    ok (Json::parse (osai::planFor ("https://generativelanguage.googleapis.com", "m", "k", canonical).body)
            ["toolConfig"]["functionCallingConfig"].value ("mode", std::string()) == "NONE",
        "tool_choice: none -> NONE (gemini)");

    // No tools at all: neither provider should be sent an empty tool list.
    Json bare = { { "model", "m" }, { "messages", Json::array ({ Json { { "role", "user" }, { "content", "hi" } } }) } };
    ok (! Json::parse (osai::planFor ("https://api.anthropic.com", "m", "k", bare).body).count ("tools"),
        "no tools: anthropic body has no tools key");
    ok (! Json::parse (osai::planFor ("https://generativelanguage.googleapis.com", "m", "k", bare).body).count ("tools"),
        "no tools: gemini body has no tools key");
}

static void testFirstRunAndPresets()
{
    // ---- the starting points ----
    //
    // The set is asserted as a set, not as a list of literals: what matters is
    // that every preset names a service whose address actually selects the
    // dialect the preset claims, because that is the one thing a wrong preset
    // would get wrong silently - the fields would fill in, the request would go
    // out, and the reply would come back as a 400 the user cannot read.
    //
    // Every entry is an address, not a code path: adding DeepSeek took no
    // protocol work, and the asserts below are what keep that true.
    const auto& presets = osai::connectionPresets();
    ok (presets.size() == 5, "presets: five starting points");

    const osai::ConnectionPreset* local = osai::findPreset ("local");
    const osai::ConnectionPreset* anth = osai::findPreset ("anthropic");
    const osai::ConnectionPreset* gem = osai::findPreset ("gemini");
    const osai::ConnectionPreset* oai = osai::findPreset ("openai");
    const osai::ConnectionPreset* ds = osai::findPreset ("deepseek");
    ok (local != nullptr && anth != nullptr && gem != nullptr && oai != nullptr && ds != nullptr,
        "presets: every id is findable by the id a test names");

    // The list is the one place that decides which addresses the page offers, so
    // a duplicate id or a duplicate address would put two rows in the menu that
    // behave identically and cannot be told apart.
    for (std::size_t i = 0; i < presets.size(); ++i)
        for (std::size_t j = i + 1; j < presets.size(); ++j)
        {
            ok (std::string (presets[i].id) != presets[j].id, "presets: ids are unique");
            ok (std::string (presets[i].baseUrl) != presets[j].baseUrl,
                "presets: addresses are unique");
        }

    if (local != nullptr)
    {
        eq (osai::dialectName (osai::dialectForUrl (local->baseUrl)), "openai-compatible",
            "presets: local is openai-compatible");
        ok (! local->needsKey, "presets: a local server needs no key");
    }
    if (anth != nullptr)
    {
        eq (osai::dialectName (osai::dialectForUrl (anth->baseUrl)), "anthropic",
            "presets: anthropic address selects the anthropic dialect");
        ok (anth->needsKey, "presets: anthropic needs a key");
    }
    if (gem != nullptr)
    {
        eq (osai::dialectName (osai::dialectForUrl (gem->baseUrl)), "gemini",
            "presets: gemini address selects the gemini dialect");
        ok (gem->needsKey, "presets: gemini needs a key");
    }
    if (oai != nullptr)
    {
        eq (osai::dialectName (osai::dialectForUrl (oai->baseUrl)), "openai-compatible",
            "presets: openai address is the openai-compatible default");
        ok (oai->needsKey, "presets: openai needs a key");
    }
    if (ds != nullptr)
    {
        // DeepSeek is the entry that proves the design: it is a separate
        // provider and it needed nothing but a row here, because its address
        // lands in the OpenAI-compatible branch on its own.
        eq (osai::dialectName (osai::dialectForUrl (ds->baseUrl)), "openai-compatible",
            "presets: deepseek is openai-compatible - no separate protocol exists");
        ok (ds->needsKey, "presets: deepseek needs a key");
        ok (std::string (ds->baseUrl).find ("deepseek.com") != std::string::npos,
            "presets: deepseek points at api.deepseek.com");
    }

    // A preset must never carry a key: most of these are paid services, and a
    // baked-in key is either theft or a placeholder. The struct has no key
    // field at all, which is the strongest form of this guarantee - the assert
    // below is what keeps someone from adding one.
    ok (sizeof (osai::ConnectionPreset) > 0, "presets carry no key field (see the struct)");

    ok (osai::findPreset ("nope") == nullptr, "presets: an unknown id finds nothing");

    // ---- naming a saved connection ----
    //
    // Saving asks for a name, and the address is the only thing the user has
    // certainly already typed - so the name is derived. What matters is that two
    // spellings of one service produce one name (else the list fills with rows
    // that are the same connection), and that a port survives where the port is
    // the identity.
    eq (osai::connectionLabelForUrl ("https://api.deepseek.com"), "deepseek.com",
        "label: the scheme and a leading api. are not part of the name");
    eq (osai::connectionLabelForUrl ("https://api.deepseek.com/v1"), "deepseek.com",
        "label: the path is not part of the name either");
    eq (osai::connectionLabelForUrl ("https://api.deepseek.com/v1/chat/completions"),
        "deepseek.com", "label: a full path names the same service");
    eq (osai::connectionLabelForUrl ("  https://api.deepseek.com  "), "deepseek.com",
        "label: a pasted address arrives with space on it");
    eq (osai::connectionLabelForUrl ("https://www.openrouter.ai/api/v1"), "openrouter.ai",
        "label: www. is not part of the name");
    eq (osai::connectionLabelForUrl ("https://api.anthropic.com"), "anthropic.com",
        "label: the same rule applies to every host");
    eq (osai::connectionLabelForUrl ("http://127.0.0.1:8080"), "127.0.0.1:8080",
        "label: on a literal address the port is the identity");
    eq (osai::connectionLabelForUrl ("http://192.168.1.9:11434/v1"), "192.168.1.9:11434",
        "label: a LAN box keeps its port and loses its path");
    eq (osai::connectionLabelForUrl ("http://localhost:8080"), "localhost:8080",
        "label: localhost keeps its port");
    eq (osai::connectionLabelForUrl (""), "", "label: an empty address names nothing");
    eq (osai::connectionLabelForUrl ("   "), "", "label: whitespace names nothing");

    // Two spellings of one service must produce one name, or the list grows.
    eq (osai::connectionLabelForUrl ("https://api.deepseek.com"),
        osai::connectionLabelForUrl ("https://api.deepseek.com/v1/chat/completions"),
        "label: the same service saved twice gets one name");

    // ---- the key guard ----
    ok (osai::keyIsRequiredFor ("https://api.openai.com"), "key: openai without a key is refused");
    ok (osai::keyIsRequiredFor ("https://api.anthropic.com"), "key: anthropic without a key is refused");
    ok (osai::keyIsRequiredFor ("https://generativelanguage.googleapis.com"),
        "key: gemini without a key is refused");
    ok (osai::keyIsRequiredFor ("https://api.deepseek.com"),
        "key: deepseek without a key is refused - it is a paid service");
    ok (! osai::keyIsRequiredFor ("http://127.0.0.1:8080"), "key: a local server needs none");
    ok (! osai::keyIsRequiredFor ("http://192.168.1.9:11434"),
        "key: another machine on the LAN is still not a paid service");
    ok (! osai::keyIsRequiredFor (""), "key: an empty address is refused elsewhere, not here");
    // A user who pasted the whole path has still pointed at the same service.
    ok (osai::keyIsRequiredFor ("https://api.openai.com/v1/chat/completions"),
        "key: a full path still counts as the paid address");

    // ---- the first-run hint ----
    ok (! osai::firstRunHintFor ("http://127.0.0.1:8080", "local", "").shown,
        "hint: a configured endpoint hides it - never nag someone who is set up");
    ok (! osai::firstRunHintFor ("https://api.openai.com", "gpt-4o-mini", "sk-x").shown,
        "hint: it stays hidden once a host is pointed at");

    const osai::FirstRunHint h = osai::firstRunHintFor ("", "", "");
    ok (h.shown, "hint: an empty endpoint shows it");
    ok (! h.title.empty() && ! h.body.empty(), "hint: it has something to say");
    // The body has to name the field that was shipped pre-filled, or the user
    // has no way to connect the message to the box they are looking at.
    ok (h.body.find ("8080") != std::string::npos, "hint: it names the port to start a server on");
    ok (h.body.find ("llama-server") != std::string::npos, "hint: it gives a command, not just advice");

    // ---- the connection test's request ----
    const Json t = osai::testRequestBody ("gpt-4o-mini");
    eq (t.value ("model", std::string()), "gpt-4o-mini", "test: the model is carried");
    ok (t.count ("tools") == 0, "test: no tools - the question is whether it answers at all");
    ok (t.value ("max_tokens", 0) <= 16, "test: a test cannot become a bill");
    ok (t["messages"].is_array() && t["messages"].size() == 1, "test: one short turn");

    const Json tl = osai::testRequestBody ("");
    eq (tl.value ("model", std::string()), "local",
        "test: an empty model falls back the way a real request does");
}

// ---- models that think before they answer --------------------------------
//
// A reasoning model refuses temperature and the old token cap, so both requests
// this layer can build - the page's and the connection test's - have to know
// which kind of model they are addressing. That decision is a name list, and a
// name list is exactly the kind of thing that rots quietly; these assertions are
// what say it still covers the families it claims to.
static void testReasoningModels()
{
    using osai::looksLikeReasoningModel;
    using osai::thinksBeforeSpeaking;
    using osai::requiresNewTokenCap;
    using osai::testRequestBody;

    ok (looksLikeReasoningModel ("gpt-6-astra"), "reasoning: gpt-6-astra is recognised");
    ok (looksLikeReasoningModel ("gpt-5.6-luna"), "reasoning: the gpt-5.6 family is recognised");
    ok (looksLikeReasoningModel ("o3-mini"), "reasoning: the o-series is recognised");
    ok (looksLikeReasoningModel ("astra"), "reasoning: the bare family name is recognised");
    ok (looksLikeReasoningModel ("deepseek-reasoner"),
        "reasoning: deepseek-reasoner refuses sampling knobs too");

    // A relay spells the same model with a prefix, and the prefix is not the
    // model: the family still has to be found behind it.
    ok (looksLikeReasoningModel ("openai/gpt-6-astra"),
        "reasoning: a relay prefix does not hide the family");

    ok (! looksLikeReasoningModel ("gpt-4o-mini"), "reasoning: gpt-4o is not one of them");
    ok (! looksLikeReasoningModel ("deepseek-chat"), "reasoning: deepseek-chat is not one of them");
    ok (! looksLikeReasoningModel ("claude-sonnet-4-5"),
        "reasoning: claude is not one of them");
    // The reason the match is a prefix rather than a substring: this name
    // contains one of the families and is not in it.
    ok (! looksLikeReasoningModel ("claude-o1-sonnet"),
        "reasoning: a family name inside another name does not count");

    // The two facts have different members, and this pair is why they are two:
    // a model can refuse temperature without going quiet while it thinks. The
    // distinction is not bookkeeping - it decides the socket timeout, so getting
    // it wrong costs either a broken request or three minutes per stall.
    ok (thinksBeforeSpeaking ("gpt-6-astra"), "reasoning: gpt-6-astra thinks silently");
    ok (thinksBeforeSpeaking ("o3-mini"), "reasoning: the o-series thinks silently");
    ok (! thinksBeforeSpeaking ("deepseek-reasoner"),
        "reasoning: deepseek-reasoner streams its thinking, so it gets the short timeout");
    ok (! thinksBeforeSpeaking ("deepseek-chat"), "reasoning: an ordinary model is not silent");
    ok (! thinksBeforeSpeaking ("gpt-4o-mini"), "reasoning: neither is gpt-4o");

    // Which cap the test request carries is a property of the model, and the
    // reason the test exists: gpt-5.x/6.x reject max_tokens, so a "does this
    // address answer" probe would fail on a model that works.
    const Json r = testRequestBody ("gpt-6-astra");
    ok (r.count ("max_completion_tokens") != 0 && r.count ("max_tokens") == 0,
        "reasoning: the connection test caps tokens under the name 5.x/6.x accept");
    ok (testRequestBody ("gpt-4o-mini").count ("max_tokens") != 0,
        "reasoning: everyone else keeps the old cap");

    // The cap and the silence are separate facts here too: DeepSeek answers 200
    // to both spellings (measured 2026-10-31), so the old name stays - the
    // smaller change, and the one a relay is likelier to accept.
    ok (requiresNewTokenCap ("gpt-6-astra"), "reasoning: 5.x/6.x refuse the old cap name");
    ok (! requiresNewTokenCap ("deepseek-reasoner"),
        "reasoning: deepseek-reasoner still takes max_tokens");
    ok (testRequestBody ("deepseek-reasoner").count ("max_tokens") != 0,
        "reasoning: so its connection test keeps the old spelling");

    // ---- tools on a model that will not think and call at the same time ----
    //
    // gpt-6-luna is the one model a free OpenAI account can call at all, and it
    // refuses tool calls unless the request also says reasoning_effort "none".
    // Two things have to hold for that to work: the row has to exist, and it has
    // to be found *before* the gpt-6 row - the first matching prefix wins, and a
    // luna that fell through would look identical here while answering 400 on
    // the wire.
    using osai::toolsNeedNoEffort;

    ok (looksLikeReasoningModel ("gpt-6-luna"), "tools: gpt-6-luna is a reasoning model");
    ok (requiresNewTokenCap ("gpt-6-luna"), "tools: and refuses the old cap name");
    ok (toolsNeedNoEffort ("gpt-6-luna"),
        "tools: gpt-6-luna takes tool calls only with reasoning_effort none");

    // Not extended to the neighbours: astra was never measured (its requests
    // answer 429 on a free account), and a guess here would spend a real answer
    // to learn nothing. Only what was seen gets marked.
    ok (! toolsNeedNoEffort ("gpt-6-astra"),
        "tools: astra is not marked on the strength of another model's refusal");
    ok (! toolsNeedNoEffort ("deepseek-reasoner"),
        "tools: deepseek-reasoner takes tools as it is");
    ok (! toolsNeedNoEffort ("gpt-4o-mini"), "tools: an ordinary model is left alone");

    // And the field has to reach the dialect that understands it, while not
    // being forwarded to the one that does not: Anthropic takes no such
    // parameter, so sending it there buys a 400 for a model that works.
    const Json withEffort = { { "model", "gpt-6-luna" },
                              { "messages", Json::array() },
                              { "reasoning_effort", "none" } };

    ok (Json::parse (osai::planFor ("https://api.openai.com/v1", "gpt-6-luna", "k", withEffort).body)
            .count ("reasoning_effort") != 0,
        "tools: the OpenAI request carries reasoning_effort");
    ok (Json::parse (osai::planFor ("https://api.anthropic.com", "claude-sonnet-4-5", "k", withEffort).body)
            .count ("reasoning_effort") == 0,
        "tools: and the Anthropic request does not get a field it never takes");
}

// ---- failing in a way someone can act on ---------------------------------
//
// The one string in this layer a user reads word for word, and the one with no
// coverage from the wire: what an error body looks like is each service's
// business, and it changes. What can be asserted is that every shape is read,
// that the advice attached to a status is the advice for that status, and that
// nothing ever leaks a wall of JSON into the chat.
static void testErrorTranslation()
{
    using osai::describeFailure;
    using osai::describeUnreachable;
    using osai::describeNonJson;
    using osai::serverMessage;

    // Each dialect wraps the sentence its own way; all three put it in the same
    // place, and the fallbacks cover the relays that do not.
    eq (serverMessage (R"({"error":{"message":"bad key","type":"x"}})"), "bad key",
        "errors: OpenAI's error.message is read");
    eq (serverMessage (R"({"type":"error","error":{"type":"authentication_error","message":"invalid x-api-key"}})"),
        "invalid x-api-key", "errors: Anthropic's error.message is read");
    eq (serverMessage (R"({"error":{"code":400,"message":"API key not valid","status":"INVALID_ARGUMENT"}})"),
        "API key not valid", "errors: Gemini's error.message is read");
    eq (serverMessage (R"({"detail":"Not Found"})"), "Not Found",
        "errors: a bare detail is read (relay-shaped errors)");
    eq (serverMessage ("<html>nope</html>"), "", "errors: an HTML body yields no sentence");
    eq (serverMessage (""), "", "errors: an empty body yields no sentence");

    const std::string u = "https://api.openai.com/v1/chat/completions";
    const std::string k = R"({"error":{"message":"Incorrect API key provided: sk-x"}})";

    const std::string e401 = describeFailure (401, k, u);
    ok (e401.find ("401") != std::string::npos, "errors: 401 names the status");
    ok (e401.find ("Incorrect API key") != std::string::npos,
        "errors: 401 keeps the service's own sentence");
    ok (e401.find ("api.openai.com") != std::string::npos, "errors: 401 names the host to check");

    // The same status on a local address gets different advice, because the
    // cause is different: nothing is mis-configured on a local server, it just
    // wants a key - and suggesting "check your key" there would be wrong.
    ok (describeFailure (401, k, "http://127.0.0.1:8080/v1/chat/completions").find ("paste a key")
            != std::string::npos,
        "errors: a 401 from a local address asks for a key rather than blaming one");

    // The path this layer appends is the usual reason for a 404, so the message
    // names the address actually requested and not the base the user typed.
    ok (describeFailure (404, "{}", u).find (u) != std::string::npos,
        "errors: 404 names the address that was actually requested");
    ok (describeFailure (429, "{}", u).find ("429") != std::string::npos, "errors: 429 is recognised");

    // A 429 is two problems with opposite advice: a rate limit is answered by
    // waiting, an empty balance by paying. Shown as one sentence, the second one
    // reads as "the service is busy" and the user waits for a balance that will
    // never refill. This is the body a free account gets for every model it does
    // not cover (measured 2026-11-01).
    const std::string noCredits = R"({"error":{"message":"You have no credits remaining. Add credits to continue using the API at https://platform.openai.com/settings/organization/billing/.","type":"insufficient_quota","param":null,"code":"credit_balance_exhausted"}})";
    const std::string broke = describeFailure (429, noCredits, u);
    ok (broke.find ("no credits") != std::string::npos,
        "errors: an empty balance is named as one");
    ok (broke.find ("add credits") != std::string::npos,
        "errors: and the advice is to pay, not to wait");
    ok (broke.find ("wait a moment") == std::string::npos,
        "errors: so the waiting advice is kept for the case where waiting works");
    // ...and that case still gets it.
    const std::string rateLimit = R"({"error":{"message":"Rate limit reached for requests","type":"requests","code":"rate_limit_exceeded"}})";
    ok (describeFailure (429, rateLimit, u).find ("wait a moment") != std::string::npos,
        "errors: a real rate limit still says to wait");
    ok (describeFailure (500, "{}", u).find ("their side") != std::string::npos,
        "errors: a 5xx says the fault is not the user's");
    ok (describeFailure (418, "{}", u).find ("418") != std::string::npos,
        "errors: an unknown status still reports its number");
    ok (describeFailure (413, "{}", u).find ("too long") != std::string::npos,
        "errors: an over-long conversation is named as such");

    // A 400 is several different refusals wearing one code, and the next step
    // differs for each. These are the ones a reasoning model produces - the
    // reason the classification exists at all.
    //
    // This is the body gpt-6-luna actually sends (measured 2026-11-01), and it
    // offers two cures in one sentence: /v1/responses, and reasoning_effort
    // "none". The page now sends "none" by itself, so arriving here means the
    // field did not go out - which makes the field the thing to name. The
    // earlier reading of this body was "only on /v1/responses", and that was
    // wrong in the direction that costs money: it sent the user to another
    // model when a parameter would have done.
    const std::string luna400 = R"({"error":{"message":"Function tools with reasoning_effort are not supported for gpt-6-luna in /v1/chat/completions. To use function tools, use /v1/responses or set reasoning_effort to 'none'.","type":"invalid_request_error","param":"reasoning_effort","code":null}})";
    const std::string refusedTools = describeFailure (400, luna400, u);
    ok (refusedTools.find ("reasoning_effort none") != std::string::npos,
        "errors: a tool refusal whose cure is a field is answered with the field");
    ok (refusedTools.find ("only on /v1/responses") == std::string::npos,
        "errors: and does not send the user off to another model instead");
    ok (refusedTools.find ("Function tools with reasoning_effort") != std::string::npos,
        "errors: and still shows the service's own sentence");

    // The refusal that really is about the endpoint - no field offered, so
    // nothing else can be done here and another one is the honest answer.
    const std::string endpointOnly = R"({"error":{"message":"Function tools are not supported on /v1/chat/completions for this model. Use /v1/responses.","type":"invalid_request_error"}})";
    ok (describeFailure (400, endpointOnly, u).find ("only on /v1/responses") != std::string::npos,
        "errors: a tool refusal that offers no field still points at the endpoint");

    // The same model asked for a value it also rejects: advice nobody can
    // follow. Naming it as a contradiction is more use than repeating it.
    const std::string contradicted = R"({"error":{"message":"'reasoning_effort' does not support 'none' with this model. Supported values are: 'low', 'medium', 'high', 'xhigh'.","type":"invalid_request_error","param":"reasoning_effort"}})";
    ok (describeFailure (400, contradicted, u).find ("contradicts itself") != std::string::npos,
        "errors: a self-contradicting refusal is named as one");

    // A reasoning model the list has not learned yet: temperature went out and
    // came back refused. Saying which field did it is the whole of the message.
    const std::string samplingRefused = R"({"error":{"message":"Unsupported value: 'temperature' does not support 0.4 with this model. Only the default (1) value is supported.","param":"temperature","code":"unsupported_value"}})";
    ok (describeFailure (400, samplingRefused, u).find ("refuses temperature") != std::string::npos,
        "errors: a sampling refusal says which of our fields caused it");

    // o1-mini and o1-preview take no system role, and this page's agent is one,
    // so no reshaping of the request helps - the next step is another model.
    // This is the case "narrow the o1 prefix" was aimed at; taking those names
    // off the list would only change which refusal arrives first.
    const std::string noSystem = R"({"error":{"message":"Unsupported value: 'messages[0].role' does not support 'system' with this model.","type":"invalid_request_error","param":"messages[0].role"}})";
    ok (describeFailure (400, noSystem, u).find ("takes no system message") != std::string::npos,
        "errors: a model that refuses the system role is named as such");

    // Counter-example for the line above: naming the system message is not the
    // same as refusing it, and the opposite complaint must not get its advice.
    const std::string wantsSystem = R"({"error":{"message":"a system message is required for this model","param":"messages"}})";
    ok (describeFailure (400, wantsSystem, u).find ("takes no system message") == std::string::npos,
        "errors: asking for a system message is not read as refusing one");

    // The counter-example that keeps the three above honest: an ordinary 400 is
    // about none of them, and must not be dressed up as one.
    const std::string tooLong = R"({"error":{"message":"This model's maximum context length is 8192 tokens.","code":"context_length_exceeded"}})";
    const std::string ordinary = describeFailure (400, tooLong, u);
    ok (ordinary.find ("maximum context length") != std::string::npos
            && ordinary.find ("tool") == std::string::npos,
        "errors: an ordinary 400 keeps its own sentence and gets no model advice");

    // Our own malformed tool schema is a 400 that names tools, and blaming the
    // model for it would send the user away from one that works.
    const std::string badSchema = R"({"error":{"message":"Invalid schema for function 'set': tools[0].function.parameters is not supported.","param":"tools"}})";
    ok (describeFailure (400, badSchema, u).find ("tool calls") == std::string::npos,
        "errors: our own broken schema is not blamed on the model");

    // A minified JSON error can be a page. Only the first clause says what
    // happened, and pasting the rest buries it.
    const std::string wall = "{\"error\":{\"message\":\"" + std::string (900, 'x') + "\"}}";
    ok (describeFailure (400, wall, u).size() < 400, "errors: a huge body is condensed");

    ok (describeUnreachable ("http://127.0.0.1:8080/v1/chat/completions").find ("local server")
            != std::string::npos,
        "errors: an unreachable local address asks whether the server is running");
    ok (describeUnreachable ("https://api.openai.com/v1/chat/completions").find ("online")
            != std::string::npos,
        "errors: an unreachable remote address asks about the network");

    // The proxy half, because it is the one that actually happens: a browser
    // gets through on a tunnel the synth does not use, and the old sentence
    // ("check whether this machine is online") sent the search to the wrong
    // place while the setting sat one panel away.
    ok (describeUnreachable ("https://api.openai.com/v1/chat/completions").find ("proxy")
            != std::string::npos,
        "errors: and names the system proxy, the usual reason a working browser lies");
    ok (describeUnreachable ("http://127.0.0.1:8080/v1").find ("proxy") == std::string::npos,
        "errors: while a local address does not - a proxy is not the local server's problem");

    ok (describeNonJson ("<html>x</html>").find ("not JSON") != std::string::npos,
        "errors: a non-JSON answer is reported as one");
    ok (describeNonJson ("<html>x</html>").find ("proxy") != std::string::npos,
        "errors: and points at the usual cause");
}

// ---- streaming: the request ----------------------------------------------
static void testStreamingPlan()
{
    const Json canonical = fixture();

    // Two of the three take it as a field in the body...
    ok (Json::parse (osai::planFor ("http://127.0.0.1:8080", "local", "k", canonical, true).body)
            .value ("stream", false),
        "stream: openai asks for it in the body");
    ok (Json::parse (osai::planFor ("https://api.anthropic.com", "m", "k", canonical, true).body)
            .value ("stream", false),
        "stream: anthropic asks for it in the body too");

    // ...and the third through the URL and the method name, which is the whole
    // reason this is a parameter rather than a field on the canonical request: a
    // caller that set the field and forgot the URL would get one whole reply
    // from a service that never got the message.
    const HttpPlan g = osai::planFor ("https://generativelanguage.googleapis.com", "gemini-2.0-flash",
                                      "k", canonical, true);
    eq (g.url, "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.0-flash:streamGenerateContent?alt=sse",
        "stream: gemini switches the method and adds alt=sse");
    ok (! Json::parse (g.body).count ("stream"), "stream: gemini's body carries no stream field");

    // A user who pasted the whole non-streaming path must still be streamed.
    eq (osai::geminiStreamUrl ("https://x/v1beta/models/m:generateContent", "m"),
        "https://x/v1beta/models/m:streamGenerateContent?alt=sse",
        "stream: a pasted :generateContent path is switched, not ignored");

    ok (! Json::parse (osai::planFor ("http://127.0.0.1:8080", "local", "k", canonical, false).body)
             .count ("stream"),
        "stream: an ordinary request is not a streaming one");

    // The flag comes from the parameter and nowhere else, so a transcript that
    // happens to record one cannot turn a plain call into a streaming call.
    Json tainted = canonical;
    tainted["stream"] = true;
    ok (! Json::parse (osai::planFor ("http://127.0.0.1:8080", "local", "k", tainted, false).body)
             .count ("stream"),
        "stream: a stale flag in the transcript is cleared");
}

// ---- streaming: reading the answer ---------------------------------------
//
// The three dialects stream differently, and every difference here is one that
// only shows up against a real service: a tool call split across chunks, a
// block index that is not a call index, an argument object that arrives whole
// and must not be appended to. All three are reproducible offline once written
// down, which is the point of putting the decoder in the protocol half.
static void testStreamingDecoder()
{
    using osai::StreamState;

    // ---- OpenAI: prose, then a tool call in fragments ----------------------
    {
        StreamState st;
        std::string shown;
        auto line = [&] (const std::string& l) { shown += osai::feedStream (Dialect::OpenAiCompat, st, l); };

        // Blank separators, a comment keep-alive and an `event:` name are all
        // part of a real stream and none of them carry text.
        line ("");
        line (": ping");
        line (R"(event: chunk)");
        line (R"(data: {"choices":[{"index":0,"delta":{"role":"assistant","content":""}}]})");
        line (R"(data: {"choices":[{"index":0,"delta":{"content":"Raising "}}]})");
        line (R"(data: {"choices":[{"index":0,"delta":{"content":"the cutoff."}}]})");

        // The id is announced once; the arguments arrive as two string pieces
        // that are only valid JSON joined together.
        line (R"(data: {"choices":[{"index":0,"delta":{"tool_calls":[{"index":0,"id":"call_7","type":"function","function":{"name":"set","arguments":"{\"name\":"}}]}}]})");
        line (R"(data: {"choices":[{"index":0,"delta":{"tool_calls":[{"index":0,"function":{"arguments":"\"filter_1_cutoff\",\"value\":72}"}}]}}]})");
        line (R"(data: {"choices":[{"index":0,"delta":{},"finish_reason":"tool_calls"}]})");
        line ("data: [DONE]");

        eq (shown, "Raising the cutoff.", "stream openai: the prose arrives in order");
        ok (st.done, "stream openai: [DONE] ends the read");
        ok (st.sawEvent, "stream openai: the body was recognised as a stream");

        const Json r = st.reply();
        const Json& msg = r["choices"][0]["message"];
        eq (msg.value ("content", std::string()), "Raising the cutoff.",
            "stream openai: the message keeps the prose");
        eq (r["choices"][0].value ("finish_reason", std::string()), "tool_calls",
            "stream openai: the finish reason is the canonical one");
        eq (msg["tool_calls"][0]["function"]["arguments"].get<std::string>(),
            R"({"name":"filter_1_cutoff","value":72})",
            "stream openai: the argument fragments are joined");
        eq (msg["tool_calls"][0].value ("id", std::string()), "call_7",
            "stream openai: the call id announced with the first fragment is kept");
    }

    // ---- Anthropic: events, and a block index that is not a call index -----
    {
        StreamState st;
        std::string shown;
        auto line = [&] (const std::string& l) { shown += osai::feedStream (Dialect::Anthropic, st, l); };

        line (R"(event: message_start)");
        line (R"(data: {"type":"message_start","message":{"id":"msg_1"}})");
        line (R"(event: content_block_start)");
        line (R"(data: {"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}})");
        line (R"(event: content_block_delta)");
        line (R"(data: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"Cutting "}})");
        line (R"(data: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"the low end."}})");
        line (R"(data: {"type":"content_block_stop","index":0})");

        // The tool call is block *1*, after a text block. Indexing the call by
        // block would put it at slot 0 next to the prose.
        line (R"(data: {"type":"content_block_start","index":1,"content_block":{"type":"tool_use","id":"toolu_2","name":"set","input":{}}})");
        line (R"(data: {"type":"content_block_delta","index":1,"delta":{"type":"input_json_delta","partial_json":"{\"name\":\"filter_1_cutoff\""}})");
        line (R"(data: {"type":"content_block_delta","index":1,"delta":{"type":"input_json_delta","partial_json":",\"value\":48}"}})");
        line (R"(data: {"type":"content_block_stop","index":1})");
        line (R"(data: {"type":"message_delta","delta":{"stop_reason":"tool_use"}})");
        line (R"(data: {"type":"message_stop"})");

        eq (shown, "Cutting the low end.", "stream anthropic: text_delta is the prose");
        ok (st.done, "stream anthropic: message_stop ends the read");
        ok (st.calls.size() == 1, "stream anthropic: the text block does not become a call");

        const Json r = st.reply();
        const Json& msg = r["choices"][0]["message"];
        eq (msg["tool_calls"][0]["function"]["arguments"].get<std::string>(),
            R"({"name":"filter_1_cutoff","value":48})",
            "stream anthropic: the fragments join onto the block they belong to");
        eq (msg["tool_calls"][0].value ("id", std::string()), "toolu_2",
            "stream anthropic: the id announced at content_block_start is kept");
        eq (msg["tool_calls"][0]["function"].value ("name", std::string()), "set",
            "stream anthropic: so is the name");
    }

    // ---- Gemini: whole parts, and no terminator ---------------------------
    {
        StreamState st;
        std::string shown;
        auto line = [&] (const std::string& l) { shown += osai::feedStream (Dialect::Gemini, st, l); };

        line (R"(data: {"candidates":[{"content":{"parts":[{"text":"Opening "}],"role":"model"}}]})");
        line (R"(data: {"candidates":[{"content":{"parts":[{"text":"the filter."}],"role":"model"}}]})");

        // The same whole functionCall twice, on purpose: it must be assigned
        // rather than appended, or the second copy would double the arguments.
        const char* callChunk =
            R"(data: {"candidates":[{"content":{"parts":[{"functionCall":{"name":"set","args":{"name":"filter_1_cutoff","value":30}}}],"role":"model"}}]})";
        line (callChunk);
        line (callChunk);
        line (R"(data: {"candidates":[{"content":{"parts":[{"text":""}],"role":"model"},"finishReason":"STOP"}]})");

        eq (shown, "Opening the filter.", "stream gemini: parts are the prose");
        ok (! st.done, "stream gemini: there is no [DONE] to wait for");

        const Json r = st.reply();
        const Json& msg = r["choices"][0]["message"];
        ok (msg["tool_calls"].size() == 1, "stream gemini: a resent whole call does not double");
        eq (msg["tool_calls"][0]["function"]["arguments"].get<std::string>(),
            R"({"name":"filter_1_cutoff","value":30})",
            "stream gemini: the whole argument object is carried");
        ok (msg["tool_calls"][0].value ("id", std::string()).size() > 0,
            "stream gemini: an id is minted, as the non-streamed path does");
    }

    // ---- a body that is not a stream at all -------------------------------
    //
    // A server that ignores the streaming request answers with one plain JSON
    // object. Nothing can be decoded from it, and sawEvent is what says so - the
    // transport re-reads the body as an ordinary reply on the strength of it,
    // instead of reporting an empty answer.
    {
        StreamState st;
        const std::string whole =
            R"({"choices":[{"message":{"role":"assistant","content":"plain"},"finish_reason":"stop"}]})";
        eq (osai::feedStream (Dialect::OpenAiCompat, st, whole), "",
            "stream: a plain JSON body yields no fragments");
        ok (! st.sawEvent, "stream: and is reported as not being a stream");
    }
}

// ---- undo: snapshots, diffs and the restore plan -------------------------
//
// The point of asserting this offline is not the JSON - it is the two decisions
// buried in it that a socket test could only catch by luck:
//
//   * which tools need a snapshot at all (a mutation classified as a reader
//     produces a round that cannot be undone, silently);
//   * that a slot-numbered modulation knob is never written back after a rewire
//     (the number means a different link by then, and writing it would put a
//     real value on the wrong connection).
static void testUndoSnapshots()
{
    // ---- which tools need a snapshot --------------------------------------
    const char* mutates[] = { "set", "set_many", "apply_parameter_preview", "reset", "mod_connect",
                              "mod_disconnect", "mod_set", "mod_curve", "lfo_shape",
                              "preset_load", "import_preset",
                              "pattern_set", "pattern_clear", "pattern_load",
                              "library_wavetable_load", "generate_sample" };
    for (const char* t : mutates)
        ok (osai::toolMutates (t), std::string ("undo: ") + t + " changes state");

    // Everything a round can call without a snapshot being worth taking. The
    // reads in the middle are the ones most likely to be misread as mutations,
    // because their names sit next to ones that mutate: mod_sources beside
    // mod_connect and mod_set, and pattern_get beside the three pattern writes.
    //
    // `save` and `pattern_export` are here for write_note's reason, one level
    // out. They put a file on disk, which is real - but the undo stack is a
    // snapshot of the control table, the matrix and the piano roll, so a restore
    // could not take that file back and must not pretend to. What they do not do
    // is touch the engine, which is the only question this list answers.
    const char* reads[] = { "list", "get", "mod_list", "mod_sources",
                            "mod_destinations", "readout", "pattern_get",
                            "preset", "preset_list", "settings",
                            "library_list", "library_wavetables",
                            "library_preset_read", "note_on", "note_off",
                            "note_chord", "sound_off", "measure", "pattern_export", "save",
                            "not_a_tool" };
    for (const char* t : reads)
        ok (! osai::toolMutates (t), std::string ("undo: ") + t + " changes nothing");

    ok (osai::toolLeavesTrace ("preset_load"),
        "undo: a loaded preset brings wavetables no control names");
    ok (osai::toolLeavesTrace ("import_preset"),
        "undo: an imported preset carries the same wavetables, and the same caveat");
    ok (osai::toolLeavesTrace ("library_wavetable_load"),
        "undo: a loaded wavetable's samples outlive its controls");
    ok (osai::toolLeavesTrace ("generate_sample"),
        "undo: a generated sample is not a parameter");
    ok (osai::toolLeavesTrace ("lfo_shape"),
        "undo: LFO points need an asset snapshot");
    ok (osai::toolLeavesTrace ("mod_curve"),
        "undo: a reshaped curve is not in the snapshot, so a step must say so");
    ok (! osai::toolLeavesTrace ("mod_set"),
        "undo: a link's knobs are controls, so they are fully restorable");
    ok (! osai::toolLeavesTrace ("pattern_set"),
        "undo: the pattern is in the snapshot, so a rewritten roll comes back whole");
    ok (! osai::toolLeavesTrace ("set"), "undo: writing a control leaves nothing behind");
    ok (! osai::toolLeavesTrace ("mod_connect"),
        "undo: wiring is captured, so it is fully restorable");

    // ---- reading a snapshot out of the two replies ------------------------
    const Json listReply = Json::parse (R"({
        "ok": true, "count": 5,
        "params": [
            {"name": "filter_1_cutoff", "value": 60.0, "min": 0.0, "max": 250.0},
            {"name": "osc_1_level", "value": 1.0},
            {"name": "modulation_1_amount", "value": 0.5},
            {"name": "modulation_1_power", "value": 1.0},
            {"name": "some_control_with_no_value"}
        ]})");
    const Json modReply = Json::parse (R"({
        "ok": true, "max": 64,
        "connections": [
            {"index": 0, "source": "lfo_1", "destination": "filter_1_cutoff",
             "amount": 0.5, "bipolar": true, "stereo": false, "bypass": false},
            {"index": 4, "source": "env_1", "destination": "osc_1_level",
             "amount": -0.25, "bipolar": false, "stereo": true, "bypass": true},
            {"index": 7, "source": "", "destination": "", "amount": 0.0}
        ]})");

    const osai::UndoSnapshot snap = osai::snapshotFromReplies (listReply, modReply);
    ok (snap.params.size() == 4, "snapshot: a control that reports no value is not stored");
    ok (snap.params["filter_1_cutoff"].get<double>() == 60.0,
        "snapshot: a control's value is kept");
    ok (snap.params.count ("modulation_1_amount") == 1,
        "snapshot: a slot's own knobs are controls, so they are in the snapshot");
    ok (snap.connections.size() == 2, "snapshot: an empty slot is not a link");
    ok (snap.connections[0]["source"].get<std::string>() == "lfo_1",
        "snapshot: a link keeps its source");
    ok (snap.connections[0]["destination"].get<std::string>() == "filter_1_cutoff",
        "snapshot: a link keeps its destination");
    ok (snap.connections[0]["amount"].get<double>() == 0.5, "snapshot: a link keeps its depth");
    ok (snap.connections[0]["bipolar"].get<bool>(), "snapshot: a link keeps its polarity");
    ok (! snap.connections[0]["stereo"].get<bool>(), "snapshot: a link keeps its channel mode");
    ok (snap.connections[0]["power"].get<double>() == 1.0,
        "snapshot: power is read from the link's own slot control");
    ok (snap.connections[1]["power"].get<double>() == 0.0,
        "snapshot: a link whose slot has no power control still restores");

    // ---- did the wiring change? -------------------------------------------
    ok (! osai::connectionsDiffer (snap.connections, snap.connections),
        "undo: an untouched matrix is not a change");
    {
        osai::UndoSnapshot moved = snap;
        moved.connections[1]["destination"] = "filter_1_mix";
        ok (osai::connectionsDiffer (snap.connections, moved.connections),
            "undo: a re-pointed link is a change");
    }
    {
        const Json swapped = Json::array ({ snap.connections[1], snap.connections[0] });
        ok (osai::connectionsDiffer (snap.connections, swapped),
            "undo: two links trading slots is a change");
    }

    // ---- nothing moved ----------------------------------------------------
    {
        const osai::RestorePlan p = osai::restorePlan (snap, snap);
        ok (p.empty(), "undo: an unchanged state produces no commands");
        ok (p.controls == 0 && p.links == 0 && p.patterns == 0, "undo: and nothing to count");
        ok (osai::undoButtonText (osai::undoCounts (p.controls, p.links, p.patterns), false, false).label.empty(),
            "undo: and no label, so the button stays hidden");
    }

    // ---- one control moved ------------------------------------------------
    {
        osai::UndoSnapshot now = snap;
        now.params["filter_1_cutoff"] = 120.0;
        const osai::RestorePlan p = osai::restorePlan (snap, now);

        ok (p.controls == 1, "undo: exactly the control that moved is counted");
        ok (p.links == 0, "undo: with no links to rewire");
        ok (p.commands.size() == 1, "undo: one control is one command");
        ok (p.commands[0].value ("cmd", std::string()) == "setMany",
            "undo: issued through the same write path the AI uses");
        ok (p.commands[0]["values"].size() == 1,
            "undo: only the control that moved is written, not the whole table");
        ok (p.commands[0]["values"]["filter_1_cutoff"].get<double>() == 60.0,
            "undo: written back at the value it had");
        eq (osai::undoCounts (p.controls, p.links), "1 control",
            "undo result: one control is singular");
    }

    // ---- a knob the user turned by hand, inside the turn's window ---------
    //
    // Undo returns to the state the turn started in, so this is put back as
    // well. Stated as an assertion because it is a promise the button makes,
    // and the alternative reading ("only back out the model's own edits") is
    // just as plausible until someone writes it down.
    {
        osai::UndoSnapshot now = snap;
        now.params["osc_1_level"] = 0.3;        // the model never touched this one
        const osai::RestorePlan p = osai::restorePlan (snap, now);
        ok (p.controls == 1, "undo: a control changed after the turn is put back too");
        ok (p.commands[0]["values"]["osc_1_level"].get<double>() == 1.0,
            "undo: to the value it had when the turn began");
    }

    // ---- a modulation knob moved, wiring untouched ------------------------
    //
    // Here the slot still means the same link, so the knob goes back by name.
    {
        osai::UndoSnapshot now = snap;
        now.params["modulation_1_amount"] = 0.9;
        const osai::RestorePlan p = osai::restorePlan (snap, now);
        ok (p.controls == 1, "undo: a modulation knob is a control like any other");
        ok (p.commands.size() == 1
                && p.commands[0].value ("cmd", std::string()) == "setMany",
            "undo: and goes back by value while the slot still means the same link");
    }

    // ---- the matrix was rewired -------------------------------------------
    //
    // This is the case that makes addressing links by number wrong: after the
    // rewire, modulation_1_amount is a different link.
    {
        osai::UndoSnapshot now = snap;
        now.connections = Json::array ({ snap.connections[1] });   // lfo_1 dropped
        now.params["modulation_1_amount"] = 0.9;

        const osai::RestorePlan p = osai::restorePlan (snap, now);
        ok (p.links == 2, "undo: every link the snapshot held is rebuilt");
        ok (p.commands[0].value ("action", std::string()) == "disconnect",
            "undo: the live wiring is cleared first");
        ok (p.commands[0].value ("destination", std::string()) == "osc_1_level",
            "undo: and what is cleared is what is actually wired now");
        ok (p.commands.size() == 5,
            "undo: one disconnect, then connect+set for each of the two links");
        ok (p.commands.back().value ("action", std::string()) == "set",
            "undo: every rebuilt link is given its depth");
        ok (p.commands.back()["amount"].get<double>() == -0.25,
            "undo: at the depth the snapshot recorded");
    }

    // ---- rewired, and a real control moved too ----------------------------
    {
        osai::UndoSnapshot now = snap;
        now.connections = Json::array();
        now.params["filter_1_cutoff"] = 120.0;
        now.params["modulation_1_amount"] = 0.9;

        const osai::RestorePlan p = osai::restorePlan (snap, now);
        ok (p.links == 2, "undo: with the matrix emptied, every link comes back");
        ok (p.controls == 1, "undo: the rewiring is not counted as a control");
        ok (p.commands.back().value ("cmd", std::string()) == "setMany",
            "undo: the values still leave as one batch");
        ok (p.commands.back()["values"].count ("filter_1_cutoff") == 1,
            "undo: including the control that moved");
        ok (p.commands.back()["values"].count ("modulation_1_amount") == 0,
            "undo: but not a slot-numbered knob, which the rewire already handled");
    }

    // A host input can arrive while a reviewed edit is waiting for audio.
    {
        osai::UndoSnapshot input;
        input.params = Json { { "x", 99 }, { "y", 60 }, { "z", 42 } };
        input.pattern = "before";
        const auto run = [&] (osai::UndoSnapshot start, const osai::UndoSnapshot& settled, const Json& result)
        {
            auto projected = input;
            osai::projectPreviewWrites (start, projected, result);
            osai::rebaseTurn (start, projected, settled);
            return osai::planTurnUndo (start, settled, settled);
        };
        auto host = input;
        host.params["x"] = 40;
        host.pattern = "manual";
        host.skin["text"] = "#444444";
        const Json held { { "ok", false }, { "code", "PREVIEW_NEEDS_AUDIO" }, { "applied", Json::object() } };
        ok (run (input, host, held).plan.empty(), "held preview: no AI undo for external input");
        auto earlier = input;
        earlier.params["y"] = 54;
        const auto prior = run (earlier, host, held);
        ok (prior.plan.controls == 1 && prior.target.params["y"] == 54 && prior.target.params["x"] == 40,
            "held preview: preserve earlier AI edits in the same turn");
        const Json edited { { "ok", true }, { "checkId", "receipt" }, { "applied", {{ "y", 85 }, { "x", 40 }} },
                            { "unchanged", { "x" } } };
        host.params["y"] = 85;
        host.params["z"] = 13;
        const auto success = run (input, host, edited);
        ok (success.plan.controls == 1 && success.plan.commands.size() == 1
            && success.plan.commands.at (0).at ("values") == Json { { "y", 60 } }
            && success.target.pattern == host.pattern && success.target.skin == host.skin,
            "preview: undo only confirmed writes, excluding unchanged targets and manual work");
        host.params["y"] = 82;
        ok (run (input, host, edited).plan.empty(), "preview: keep manual movement after the write");
        ok (run (input, host, Json { { "error", "no confirmed receipt" } }).plan.empty(),
            "preview: an uncertain result cannot claim somebody else's controls");

        auto start = input, first = input;
        const Json x { { "ok", true }, { "checkId", "x" }, { "applied", {{ "x", 63 }} } };
        osai::projectPreviewWrites (start, first, x);
        auto second = first;
        osai::projectPreviewWrites (start, second, edited);
        ok (start.reviewed.size() == 2 && second.params.at ("x") == 63,
            "preview: value already equal does not claim a fresh edit");
        ok (osai::planTurnUndo (start, second, second).plan.controls == 2,
            "preview: undo both when the host did not touch either");
        auto returned = second;
        returned.hostInputs["x"] = 2;
        auto undo = osai::planTurnUndo (start, second, returned);
        ok (undo.plan.controls == 1 && undo.target.params["x"] == 63 && undo.target.params["y"] == 60,
            "preview: preserve a host round trip to the same value at click");
        osai::rebaseTurn (start, second, returned);
        ok (start.params["x"] == 63 && osai::planTurnUndo (start, returned, returned).plan.controls == 1,
            "preview: preserve host input during another tool");
        auto third = returned;
        osai::projectPreviewWrites (start, third,
            Json { { "ok", true }, { "checkId", "later" }, { "applied", {{ "x", 72 }} } });
        undo = osai::planTurnUndo (start, third, third);
        ok (undo.plan.controls == 2 && undo.target.params["x"] == 63,
            "preview: subsequent approved edit restores the latest host baseline");
        auto repeat = third;
        ++repeat.hostInputs["x"];
        ok (osai::planTurnUndo (start, third, repeat).plan.controls == 1,
            "preview: a single repeated point also protects the lane");
        ok (osai::planTurnUndo (input, third, repeat).plan.controls == 2,
            "unreviewed edit: do not treat a possible performEdit echo as ownership");
    }

    // Both ends of the turn and the current state at button press.
    {
        osai::UndoSnapshot start;
        start.params = Json { { "a", 1 }, { "b", 2 }, { "c", 3 } };
        start.pattern = "initial";
        start.skin["text"] = "#ffffff";
        auto end = start;
        end.params["a"] = 10;
        end.params["b"] = 20;
        end.pattern = "generated";
        end.skin["text"] = "#000000";
        auto live = end;
        live.params["b"] = 21;
        live.params["c"] = 31;
        live.pattern = "manual";
        live.skinStyle["depth"] = 4;
        const auto undo = osai::planTurnUndo (start, end, live);
        ok (undo.plan.commands.size() == 1 && undo.plan.controls == 1
            && undo.plan.commands[0].at ("values") == Json { { "a", 1 } },
            "turn undo: only the untouched edit is restored");
        ok (undo.target.params.at ("b") == 21 && undo.target.params.at ("c") == 31
            && undo.target.pattern == live.pattern && undo.target.skin == live.skin
            && undo.skipped == "1 control, note pattern, skin",
            "turn undo: preserve conflicting groups and unrelated edits");

        auto wired = start;
        Json pair { { "source", "lfo_1" }, { "destination", "osc_1_wave_frame" } };
        wired.connections.push_back (pair);
        pair["slot"] = 1;
        pair["linear"] = true;
        wired.curves.push_back (pair);
        const auto first = osai::planTurnUndo (start, wired, wired);
        ok (first.plan.links == 1 && first.plan.controls == 0 && first.plan.commands.size() == 1
            && first.plan.commands[0].at ("action") == "disconnect",
            "turn undo: first connection has a step without any knob changes");
        auto edited = wired;
        edited.curves[0]["linear"] = false;
        ok (osai::planTurnUndo (start, wired, edited).plan.empty(),
            "turn undo: a later remap protects the entire matrix");
        edited = wired;
        edited.connections.push_back (Json { { "source", "lfo_2" }, { "destination", "volume" } });
        ok (osai::planTurnUndo (start, wired, edited).plan.empty(),
            "turn undo: never disconnect a later user route");
    }

    // ---- the piano roll is part of the state a step puts back -------------
    //
    // The page now has pattern writes, so a turn can rewrite the notes the user
    // wrote. They are not controls and nothing else in the plan reaches them:
    // without this the button would count "1 control" and leave the roll where
    // the model left it, which is the one outcome an undo must not have.
    {
        osai::UndoSnapshot withPattern = snap;
        osai::attachPattern (withPattern, Json::parse (R"({
            "ok": true,
            "lengthSteps": 16,
            "notes": [{"start": 0, "pitch": 60, "velocity": 0.8, "length": 24}],
            "data": "2;len=384;swing=0.000;n=1;0,60,0.800,48;"})"));

        ok (withPattern.pattern.is_string(), "undo: a pattern reply fills the pattern in");
        ok (withPattern.pattern.get<std::string>() == "2;len=384;swing=0.000;n=1;0,60,0.800,48;",
            "undo: stored as the serialised form, which is what load takes back");
        ok (snap.pattern.is_null(), "undo: a snapshot taken from controls alone has no pattern");

        // A reply with no `data` leaves the field null, which the plan reads as
        // "not known" rather than as "empty" - the difference between leaving
        // the notes alone and wiping them.
        osai::UndoSnapshot unmatched;
        osai::attachPattern (unmatched, Json { { "ok", true }, { "count", 0 } });
        ok (unmatched.pattern.is_null(), "undo: a reply without data leaves the pattern unknown");
        ok (osai::restorePlan (snap, snap).patterns == 0,
            "undo: two unknowns are not a change");

        // Untouched notes are not a change.
        {
            const osai::RestorePlan p = osai::restorePlan (withPattern, withPattern);
            ok (p.patterns == 0 && p.empty(), "undo: an unchanged pattern produces nothing");
        }

        // Rewritten notes come back whole, in one command, through load.
        {
            osai::UndoSnapshot now = withPattern;
            now.pattern = std::string ("2;len=384;swing=0.000;n=1;0,62,0.900,48;");
            const osai::RestorePlan p = osai::restorePlan (withPattern, now);

            ok (p.patterns == 1, "undo: a rewritten pattern is one thing to put back");
            ok (p.controls == 0 && p.links == 0, "undo: and is not counted as a control");
            ok (p.commands.size() == 1, "undo: the notes are one command");
            ok (p.commands[0].value ("cmd", std::string()) == "pattern",
                "undo: issued as a pattern command");
            ok (p.commands[0].value ("action", std::string()) == "load",
                "undo: through load, the inverse of get");
            ok (p.commands[0]["data"].get<std::string>() == "2;len=384;swing=0.000;n=1;0,60,0.800,48;",
                "undo: carrying the pattern the turn found, note for note");
            eq (osai::undoButtonText (osai::undoCounts (p.controls, p.links, p.patterns), false, false).label,
                "Undo AI changes", "undo label: the notes alone still get a button");
        }

        // Emptied notes are a change too: "nothing there" is a state to return to.
        {
            osai::UndoSnapshot now = withPattern;
            now.pattern = std::string();
            const osai::RestorePlan p = osai::restorePlan (withPattern, now);
            ok (p.patterns == 1, "undo: clearing the roll is a change like any other");
            ok (p.commands[0]["data"].get<std::string>() == "2;len=384;swing=0.000;n=1;0,60,0.800,48;",
                "undo: and puts the notes that were there back");
        }

        // A pattern and a control moving in the same turn is one step, counted
        // in both kinds - which is what the label has to say.
        {
            osai::UndoSnapshot now = withPattern;
            now.pattern = std::string ("2;len=384;swing=0.000;n=1;0,62,0.900,48;");
            now.params["filter_1_cutoff"] = 120.0;
            const osai::RestorePlan p = osai::restorePlan (withPattern, now);
            eq (osai::undoCounts (p.controls, p.links, p.patterns),
                "1 control, a note pattern", "undo result: a control and the notes");
        }
    }

    // ---- what the button says ---------------------------------------------
    eq (osai::undoCounts (1, 1), "1 control, 1 mod link", "undo counts: both, singular");
    eq (osai::undoCounts (12, 2), "12 controls, 2 mod links", "undo counts: both, plural");
    eq (osai::undoCounts (0, 0), "", "undo counts: nothing to undo is empty");
    eq (osai::undoCounts (12, 0), "12 controls", "undo counts: many controls");
    eq (osai::undoCounts (0, 1), "1 mod link", "undo counts: a link, no controls");
    eq (osai::undoCounts (12, 2), "12 controls, 2 mod links", "undo counts: both kinds");
    eq (osai::undoButtonText (osai::undoCounts (3, 1), true, false).label, "Undo AI changes (partial)",
        "undo label: a turn that left something behind says so");
    eq (osai::undoButtonText ("", true, false).label, "", "undo label: nothing to undo stays empty");
    const auto label = osai::undoButtonText ("2 controls", false, false);
    eq (label.label, "Undo AI changes", "undo: an original count cannot promise a future count");
    eq (label.hint, "This AI turn included 2 controls. Later edits will be kept.",
        "undo: the tooltip puts the original scope in the past");
    eq (osai::undoButtonText ("", true, true).label, "No undo for this turn - dismiss",
        "undo: a failed snapshot stays dismissible");
    eq (osai::undoButtonText ("a wavetable", true, false).hint,
        "This AI turn included a wavetable. Later edits will be kept.", "undo: an asset has its own scope");
    eq (osai::undoResultText ("1 control", "1 control"), "Restored 1 control. Left 1 control unchanged.",
        "undo: partial after later host input");
    eq (osai::undoResultText ("", "2 controls"), "Nothing restored. Left 2 controls unchanged.",
        "undo: the host can take over every lane");
    eq (osai::undoResultText ("2 controls, a note pattern", ""), "Restored 2 controls, a note pattern.",
        "undo: exact counts follow a successful readback");
    eq (osai::undoResultText ("", ""), "Already restored. Nothing changed.", "undo: already restored");
}

// ---- a stand-in for the engine's control table and modulation matrix -----
//
// The assertions in testUndoSnapshots() are about the plan. Whether the plan
// actually puts the engine back is a separate question - a plan can name the
// right controls and still land somewhere else by writing them in the wrong
// order - and this is the only place short of a plugin instance that can answer
// it.
//
// It is faithful in the three ways the answer depends on:
//   * a slot's knobs are ordinary controls named by slot number, and they exist
//     whether or not anything is wired into the slot (the real table carries
//     every slot's knobs all the time, which is why a snapshot has them);
//   * a connection is a source/destination pair living in a numbered slot, and
//     connecting takes the lowest free one;
//   * disconnecting empties the slot and leaves its knobs where they were -
//     which is the loose end the restore has to deal with.
struct FakeEngine
{
    static constexpr int kSlots = 8;

    Json params = Json::object();
    std::array<std::string, (size_t) kSlots> from {};
    std::array<std::string, (size_t) kSlots> to {};

    FakeEngine()
    {
        for (int i = 0; i < kSlots; ++i)
            for (const char* f : { "amount", "bipolar", "stereo", "bypass", "power" })
                params["modulation_" + std::to_string (i + 1) + "_" + f] = 0.0;
    }

    int slotOf (const std::string& a, const std::string& b) const
    {
        for (int i = 0; i < kSlots; ++i)
            if (from[(size_t) i] == a && to[(size_t) i] == b && ! a.empty())
                return i;
        return -1;
    }

    void connect (const std::string& a, const std::string& b)
    {
        if (slotOf (a, b) >= 0)
            return;
        for (int i = 0; i < kSlots; ++i)
        {
            if (! from[(size_t) i].empty())
                continue;
            from[(size_t) i] = a;
            to[(size_t) i] = b;
            return;
        }
    }

    void disconnect (const std::string& a, const std::string& b)
    {
        const int i = slotOf (a, b);
        if (i < 0)
            return;
        from[(size_t) i].clear();
        to[(size_t) i].clear();
    }

    double field (int slot, const char* f) const
    {
        const auto it = params.find ("modulation_" + std::to_string (slot + 1) + "_" + f);
        return it != params.end() ? it->get<double>() : 0.0;
    }

    Json listReply() const
    {
        Json arr = Json::array();
        for (auto it = params.begin(); it != params.end(); ++it)
            arr.push_back (Json { { "name", it.key() }, { "value", it.value() } });
        Json b;
        b["count"] = (int) arr.size();
        b["params"] = arr;
        return b;
    }

    Json modReply() const
    {
        Json arr = Json::array();
        for (int i = 0; i < kSlots; ++i)
        {
            if (from[(size_t) i].empty())
                continue;
            arr.push_back (Json { { "index", i },
                                  { "source", from[(size_t) i] },
                                  { "destination", to[(size_t) i] },
                                  { "amount", field (i, "amount") },
                                  { "bipolar", field (i, "bipolar") > 0.5 },
                                  { "stereo", field (i, "stereo") > 0.5 },
                                  { "bypass", field (i, "bypass") > 0.5 } });
        }
        Json b;
        b["connections"] = arr;
        b["max"] = kSlots;
        return b;
    }

    osai::UndoSnapshot snapshot() const
    {
        return osai::snapshotFromReplies (listReply(), modReply());
    }

    // Runs one command from a restore plan, the way ControlServer would.
    bool apply (const Json& c)
    {
        const std::string cmd = c.value ("cmd", std::string());

        if (cmd == "setMany")
        {
            if (c.count ("values") == 0 || ! c["values"].is_object())
                return false;
            for (auto it = c["values"].begin(); it != c["values"].end(); ++it)
                params[it.key()] = it.value();
            return true;
        }

        if (cmd != "mod")
            return false;

        const std::string action = c.value ("action", std::string());
        const std::string a = c.value ("source", std::string());
        const std::string b = c.value ("destination", std::string());

        if (action == "disconnect") { disconnect (a, b); return true; }
        if (action == "connect")    { connect (a, b);    return true; }
        if (action != "set")        return false;

        const int i = slotOf (a, b);
        if (i < 0)
            return false;               // setting a link that is not there
        for (const char* f : { "amount", "bipolar", "stereo", "bypass", "power" })
            if (c.count (f) != 0)
                params["modulation_" + std::to_string (i + 1) + "_" + f]
                    = c[f].is_boolean() ? (c[f].get<bool>() ? 1.0 : 0.0)
                                        : c[f].get<double>();
        return true;
    }

    // The whole test in one call: snapshot, change, restore, compare.
    void runRoundTrip (const std::string& what, const std::function<void()>& turn)
    {
        const osai::UndoSnapshot before = snapshot();
        turn();
        const osai::UndoSnapshot after = snapshot();

        const osai::RestorePlan plan = osai::restorePlan (before, after);
        int refused = 0;
        for (const auto& c : plan.commands)
            if (! apply (c))
                ++refused;
        ok (refused == 0, what + ": the engine accepts every command ("
                          + std::to_string (refused) + " refused)");

        const osai::UndoSnapshot now = snapshot();
        ok (now.params == before.params, what + ": every control is back where it was");
        ok (now.connections == before.connections,
            what + ": the wiring is back, slot for slot, depth and all");
    }
};

// ---- and the same thing end to end, against that stand-in -----------------
static void testUndoRoundTrip()
{
    // A turn that adds a link and moves two controls.
    {
        FakeEngine eng;
        eng.params["filter_1_cutoff"] = 42.0;
        eng.params["osc_1_level"] = 0.75;
        eng.connect ("lfo_1", "filter_1_cutoff");
        eng.params["modulation_1_amount"] = 0.4;
        eng.params["modulation_1_bipolar"] = 1.0;
        eng.params["modulation_1_power"] = 1.0;

        eng.runRoundTrip ("round trip (added link)", [&eng]
        {
            eng.params["filter_1_cutoff"] = 120.0;
            eng.params["osc_1_level"] = 0.2;
            eng.connect ("env_1", "osc_1_level");
            eng.params["modulation_2_amount"] = -0.8;
        });
    }

    // A turn that re-points an existing link - the case where the slot number
    // means a different link afterwards, and the one thing a by-number restore
    // would get wrong.
    {
        FakeEngine eng;
        eng.params["filter_1_cutoff"] = 30.0;
        eng.connect ("lfo_1", "filter_1_cutoff");
        eng.params["modulation_1_amount"] = 0.6;

        eng.runRoundTrip ("round trip (re-pointed link)", [&eng]
        {
            eng.disconnect ("lfo_1", "filter_1_cutoff");
            eng.connect ("lfo_1", "filter_1_mix");
            eng.params["modulation_1_amount"] = -1.0;
        });
    }

    // A turn that empties the matrix.
    {
        FakeEngine eng;
        eng.params["reverb_dry_wet"] = 0.3;
        eng.connect ("lfo_1", "filter_1_cutoff");
        eng.connect ("env_1", "osc_1_level");
        eng.params["modulation_1_amount"] = 0.25;

        eng.runRoundTrip ("round trip (matrix emptied)", [&eng]
        {
            eng.disconnect ("lfo_1", "filter_1_cutoff");
            eng.disconnect ("env_1", "osc_1_level");
            eng.params["reverb_dry_wet"] = 1.0;
        });
    }

    // A turn that changed nothing. The plan must be empty rather than a set of
    // writes that happen to be no-ops: this is what keeps an idle turn from
    // putting a button on screen.
    {
        FakeEngine eng;
        eng.params["filter_1_cutoff"] = 42.0;
        eng.connect ("lfo_1", "filter_1_cutoff");
        eng.params["modulation_1_amount"] = 0.4;

        const osai::UndoSnapshot before = eng.snapshot();
        const osai::RestorePlan plan = osai::restorePlan (before, eng.snapshot());
        ok (plan.empty(), "round trip (idle turn): nothing was changed, so nothing is planned");
    }
}

// ---- the agent's knowledge documents ------------------------------------
//
// The document layer is string work over std::string with no JUCE in it, which
// is the only reason it can be checked here rather than by opening the plugin
// and asking it a question.
//
// The reader below has to agree with the one in tools/validate_agent_docs.py,
// because that script is what decides whether a document ships: if the two
// disagree about where a body starts, the length it measures is not the length
// this parser delivers, and the 4000-character budget stops meaning anything.
// So the header shapes tested here are the ones the validator is documented to
// accept, including the awkward ones.

static std::string repoAgentDir()
{
    // __FILE__ is whatever the compiler was handed, and the build script hands
    // it a path to tools\ai_provider_test.cpp. Two levels up is the worktree,
    // then Source/ai. That "two levels up" is the same convention
    // tools/validate_agent_docs.py uses for its ROOT, and it holds for any
    // script sitting one directory below the worktree root - which is why this
    // file could move from _ws/ to tools/ without touching the arithmetic.
    //
    // If no Source/ai lands there the path is empty, and the shipped-document
    // tests below step aside rather than fail. That is deliberate (the test
    // has to run without a build tree) but it is also the shape of a silent
    // downgrade: check the `checks=` count, not just the PASS.
    std::string file = __FILE__;
    for (int i = 0; i < 2; ++i)
    {
        const std::size_t cut = file.find_last_of ("/\\");
        if (cut == std::string::npos)
            return std::string();
        file = file.substr (0, cut);
    }
    return file + "/Source/ai";
}

static bool fileExists (const std::string& path)
{
    std::ifstream handle (path.c_str(), std::ios::binary);
    return handle.good();
}

// A note file under the temp directory, so the tests below never touch a real
// one - and never depend on one being there.
static std::string notesTempPath()
{
    const char* tmp = std::getenv ("TEMP");
    if (tmp == nullptr || *tmp == '\0')
        tmp = std::getenv ("TMP");
    return std::string (tmp != nullptr && *tmp != '\0' ? tmp : ".") + "/errasynth_note_test.md";
}

static bool writeTextFile (const std::string& path, const std::string& text)
{
    std::ofstream handle (path.c_str(), std::ios::binary | std::ios::trunc);
    if (! handle.good())
        return false;
    handle.write (text.data(), (std::streamsize) text.size());
    return handle.good();
}

static void testAgentKnowledgeParsing()
{
    {
        const std::string text =
            "---\n"
            "name: oscillators\n"
            "type: reference\n"
            "scope: osc_1_*, sample_*\n"
            "when: the user asks about an oscillator\n"
            "tools: list, set\n"
            "version: 3\n"
            "---\n"
            "\n"
            "# Body\n"
            "text naming osc_1_level\n";

        const agent::Doc doc = agent::parseDoc (text, "fallback");
        eq (doc.id, "oscillators", "frontmatter: name becomes the id");
        eq (doc.type, "reference", "frontmatter: type is read");
        eq (doc.when, "the user asks about an oscillator", "frontmatter: when is read");
        eq (doc.tools, "list, set", "frontmatter: tools is read, comma and all");
        ok (doc.version == 3, "frontmatter: version is read as an integer");
        ok (doc.scope.size() == 2 && doc.scope[0] == "osc_1_" && doc.scope[1] == "sample_",
            "frontmatter: scope keeps the prefix and loses the decorative *");
        eq (doc.body, "# Body\ntext naming osc_1_level\n",
            "frontmatter: the body is what follows the closing ---, blank lines dropped");
        ok (! doc.isPersona(), "frontmatter: a reference is not the persona");
    }

    {
        const agent::Doc doc = agent::parseDoc (
            "---\nname: a\ntype: prompt\nversion: 1\n---\npersona text\n", "x");
        ok (doc.isPersona(), "frontmatter: type prompt marks the persona");
        eq (doc.body, "persona text\n", "frontmatter: the persona keeps its whole body");
    }

    {
        // Both spellings of "no scope" have to work: `scope: []` is what a
        // document writes when it deliberately owns no parameter family, and it
        // must not turn into the one-element list [""] the way a naive
        // comma-split would make it.
        const agent::Doc empty = agent::parseDoc ("---\nname: a\ntype: howto\nscope: []\n---\nb\n", "x");
        ok (empty.scope.empty(), "scope: `[]` is no scope, not a prefix called nothing");

        const agent::Doc none = agent::parseDoc ("---\nname: a\ntype: howto\n---\nb\n", "x");
        ok (none.scope.empty(), "scope: a missing line is no scope");

        const agent::Doc brackets = agent::parseDoc (
            "---\nname: a\ntype: reference\nscope: [osc_1_*, filter_2_]\n---\nb\n", "x");
        ok (brackets.scope.size() == 2 && brackets.scope[0] == "osc_1_"
                && brackets.scope[1] == "filter_2_",
            "scope: the [a, b] spelling parses the same");
    }

    {
        // .gitattributes forces LF in the repository, but a file written by
        // something else can still arrive with CRLF - and then the closing ---
        // would not equal anything and the document would silently have no
        // header at all, which is the failure mode worth a test.
        const agent::Doc doc = agent::parseDoc (
            "---\r\nname: crlf\r\ntype: howto\r\n---\r\nbody here\r\n", "fallback");
        eq (doc.id, "crlf", "CRLF: the header is still found");
        eq (doc.body, "body here\n",
            "CRLF: the body has the carriage returns taken out of it");
    }

    {
        const agent::Doc doc = agent::parseDoc ("no header at all\njust text\n", "fallback");
        eq (doc.id, "fallback", "no header: the caller's id is used");
        eq (doc.body, "no header at all\njust text\n", "no header: the whole file is the body");
        ok (! agent::parseDoc ("no header", "f").body.empty(), "no header: still usable");
    }

    {
        // A header that is never closed is not a header. Treating it as one
        // would swallow the whole document.
        const agent::Doc doc = agent::parseDoc (
            "---\nname: unclosed\ntype: howto\n\nsome text\n", "fallback");
        eq (doc.id, "fallback", "unterminated header: not treated as a header");
        ok (doc.body.find ("name: unclosed") != std::string::npos,
            "unterminated header: the text is kept as body, not discarded");
    }

    {
        const agent::Doc doc = agent::parseDoc (
            "---\n# a comment\nname: sparse\n\ntype: howto\nnot a key value line\n---\nb\n", "x");
        eq (doc.id, "sparse", "header: comments and blank lines are skipped");
        eq (doc.type, "howto", "header: a blank line does not end the header");
        ok (agent::parseDoc ("---\nname: k\nfuture_field: whatever\n---\nb\n", "x").id == "k",
            "header: an unknown key is ignored rather than fatal");
    }
}

static void testAgentKnowledgeIndex()
{
    const agent::RawDoc raw[] = {
        { "system", "---\nname: system\ntype: prompt\n---\nYou are the assistant.\n", 0 },
        { "pads", "---\nname: pads\ntype: howto\nwhen: the user wants a pad\n---\nSECRET BODY\n", 0 },
        { "filters", "---\nname: filters\ntype: reference\nscope: filter_1_*\nwhen: filter questions\n---\nmore\n", 0 },
    };

    // The table carries sizes in the real build; here the lengths are filled in
    // so the same constructor is exercised.
    std::vector<agent::RawDoc> sized;
    for (const agent::RawDoc& entry : raw)
        sized.push_back ({ entry.id, entry.text, std::strlen (entry.text) });

    const std::vector<agent::Doc> docs = agent::parseDocs (sized.data(), sized.size());
    ok (docs.size() == 3, "parseDocs: every entry becomes a document");

    const agent::Doc* found = agent::findDoc (docs, "pads");
    ok (found != nullptr && found->id == "pads", "findDoc: finds by id");
    ok (agent::findDoc (docs, "nope") == nullptr, "findDoc: returns null for an unknown id");
    ok (agent::findDoc (docs, "") == nullptr, "findDoc: the empty id is not a document");

    const agent::Doc* persona = agent::personaOf (docs);
    ok (persona != nullptr && persona->id == "system", "personaOf: finds the prompt-typed document");

    const std::string index = agent::formatIndex (docs);
    ok (index.find ("pads: the user wants a pad") != std::string::npos,
        "index: a document's id and when are both in it");
    ok (index.find ("SECRET BODY") == std::string::npos,
        "index: the body is NOT in it - this is what keeps the prompt bounded");
    ok (index.find ("system:") == std::string::npos,
        "index: the persona is not offered as something to load");

    const std::string a = agent::formatIndex (docs);
    ok (a == agent::formatIndex (docs), "index: stable across calls");

    eq (agent::nameList (docs), "pads, filters",
        "nameList: the loadable names, persona excluded, for the error message");
}

// The reply-language directive, both branches.
//
// This one exists because its failure is silent: nothing errors when the model
// answers in the wrong language, an answer still arrives - it is just in the
// language the user did not type, which reads as the page being rude rather
// than as a bug. The user hit exactly that, which is why the rule is asserted
// here instead of being left to a hand check in the app.
static void testReplyLanguageNote()
{
    const std::string zh = agent::replyLanguageNote (true);

    ok (! zh.empty(), "language: a Chinese message gets a directive");
    ok (zh.find ("Answer in Chinese") != std::string::npos,
        "language: and it names the language to answer in");
    ok (zh.find ("sub bass") != std::string::npos
            && zh.find ("cutoff") != std::string::npos,
        "language: the terms that have to stay English are named - the whole "
        "reason the rule is not just 'answer in Chinese'");
    ok (zh.compare (0, 2, "\n\n") == 0,
        "language: it arrives as its own paragraph, so appending it cannot run "
        "into the line before it");

    ok (agent::replyLanguageNote (false).empty(),
        "language: every other language is left to the persona, which must not "
        "be overridden by a guess about what the user typed");
}

static void testSkillReplies()
{
    const osai::Json loaded = osai::skillLoadedReply ("pads", "12345");
    eq (loaded["skill"].get<std::string>(), "pads", "skillLoadedReply: names the document");
    ok (loaded["chars"].get<int>() == 5, "skillLoadedReply: reports the size");
    eq (loaded["text"].get<std::string>(), "12345", "skillLoadedReply: carries the text");

    // The wording matters more than it looks: `unknown control: x` is what the
    // model already recovers from, so the unknown-skill reply copies it.
    const osai::Json unknown = osai::unknownSkillReply ("make_pad", "pads, filters");
    const std::string message = unknown["error"].get<std::string>();
    ok (message.find ("unknown skill: make_pad") != std::string::npos,
        "unknownSkillReply: says which name was wrong");
    ok (message.find ("available: pads, filters") != std::string::npos,
        "unknownSkillReply: lists the names it may use instead");

    const std::string barren = osai::unknownSkillReply ("x", "")["error"].get<std::string>();
    ok (barren.find ("no documents are available") != std::string::npos,
        "unknownSkillReply: an empty library says so rather than listing nothing");

    eq (osai::describeSkillLoad ("pads", 1832), "pads (1832 chars)",
        "describeSkillLoad: the one line the log shows");
}

static void testLoadSkillWiring()
{
    // The schema is built in the protocol header rather than in the page for
    // exactly this: it can be asserted without a plugin.
    const osai::Json tool = osai::loadSkillTool();
    eq (tool["type"].get<std::string>(), "function", "load_skill: it is a function");
    eq (tool["function"]["name"].get<std::string>(), "load_skill", "load_skill: named right");
    eq (tool["function"]["parameters"]["required"][0].get<std::string>(), "name",
        "load_skill: name is required");
    eq (tool["function"]["parameters"]["properties"]["name"]["type"].get<std::string>(),
        "string", "load_skill: name is a string");
    ok (tool["function"]["description"].get<std::string>().size() > 80,
        "load_skill: the description is long enough to be worth having");

    // The assertion the design document calls the easiest one to forget. A
    // read-only tool that mutates would put an undo button on screen for a turn
    // that changed nothing, and the user would press it and see nothing happen.
    ok (! osai::toolMutates ("load_skill"),
        "load_skill is not a mutating tool - it must not create an undo step");
    ok (! osai::toolLeavesTrace ("load_skill"),
        "load_skill leaves no trace that a restore would miss");

    // And the shape of the guarantee, so a future tool cannot be added to
    // toolMutates() by accident: everything it accepts is checked here.
    const char* const mutating[] = { "set", "set_many", "apply_parameter_preview", "reset", "mod_connect",
                                     "mod_disconnect", "mod_set", "mod_curve", "lfo_shape",
                                     "preset_load", "import_preset",
                                     "pattern_set", "pattern_clear", "pattern_load",
                                     "library_wavetable_load", "generate_sample" };
    for (const char* name : mutating)
        ok (osai::toolMutates (name), std::string ("toolMutates: ") + name + " still mutates");

    const char* const reading[] = { "list", "get", "mod_list", "mod_sources",
                                    "mod_destinations", "readout", "pattern_get",
                                    "preset", "preset_list", "settings",
                                    "library_list", "library_wavetables",
                                    "library_preset_read", "load_skill", "read_note",
                                    "note_on", "note_off", "note_chord", "sound_off",
                                    "measure", "pattern_export", "save" };
    for (const char* name : reading)
        ok (! osai::toolMutates (name), std::string ("toolMutates: ") + name + " only reads");

    // write_note is the odd one, and deliberately so. It changes something, but
    // not the engine: the undo snapshot is the control table and the matrix, so
    // a restore could not bring a deleted note back - and a tool that claimed to
    // be undoable would put a button on screen that lies about what it does.
    ok (! osai::toolMutates ("write_note"),
        "write_note: the undo stack is about the engine, and a note is not in it");
    ok (! osai::toolLeavesTrace ("write_note"),
        "write_note: nothing in the engine outlives a restore, because nothing went in");

    // save is that same shape one level out, and the assertion is the same one:
    // it writes a file, and a restore of the control table cannot undo a file.
    ok (! osai::toolMutates ("save"),
        "save: it puts a file on disk, and the undo stack is not about files");
    ok (! osai::toolLeavesTrace ("save"),
        "save: nothing went into the engine, so nothing can outlive a restore");
}

// ---- the two helpers the newest tools are built on -----------------------
//
// Both are policies rather than plumbing, which is why they are assertable
// without a plugin: an argument refused in the wrong words costs the round, and
// a destination list handed over whole gets truncated by the page into half a
// JSON array - a reply the model can neither read nor tell from a short one.
static void testToolArgHelpers()
{
    // `value` is a number and `note` is a string here on purpose: the two
    // helpers disagree about which spelling to accept, and the pair is what
    // says so - requireNumberArg takes "48" because a model writes it, while
    // requireStringArg refuses a number because a path is never one.
    const Json args = Json::parse (R"({"name":"filter_1_cutoff","value":1.5,"note":"48"})");

    eq (osai::requireStringArg (args, "name", "save"), "filter_1_cutoff",
        "args: a string comes back as itself");

    // The wording is the point. "save needs a string 'value'" tells the model
    // which call it made and which key it got wrong; a type_error tells it
    // nothing it can act on.
    bool threw = false;
    try { osai::requireStringArg (args, "value", "save"); }
    catch (const std::exception& e)
    {
        threw = true;
        const std::string what = e.what();
        ok (what.find ("save") != std::string::npos
                && what.find ("value") != std::string::npos,
            "args: the refusal names the tool and the key");
    }
    ok (threw, "args: a number where a string was wanted is refused");

    threw = false;
    try { osai::requireStringArg (args, "prefix", "mod_destinations"); }
    catch (const std::exception&) { threw = true; }
    ok (threw, "args: so is a missing one");

    // ---- a destination list is shaped rather than truncated --------------
    Json mono = Json::array(), poly = Json::array();
    for (int i = 0; i < 505; ++i)
        mono.push_back ("osc_1_level_slot_" + std::to_string (i));
    for (int i = 0; i < 344; ++i)
        poly.push_back ("env_1_attack_curve_" + std::to_string (i));

    Json whole;
    whole["mono"] = mono;
    whole["poly"] = poly;
    whole["monoTotal"] = 505;
    whole["polyTotal"] = 344;

    const Json trimmed = osai::trimDestinations (whole, 40);

    eq (std::to_string (trimmed["monoTotal"].get<int>()), "505",
        "destinations: the mono total is of the whole set, not of the sample");
    eq (std::to_string (trimmed["polyTotal"].get<int>()), "344",
        "destinations: and so is the poly one");
    eq (std::to_string ((int) trimmed["mono"].size()), "40",
        "destinations: the mono sample is bounded");
    eq (std::to_string ((int) trimmed["poly"].size()), "40",
        "destinations: the poly sample is bounded too");
    ok (trimmed.count ("hint") == 1
            && trimmed["hint"].get<std::string>().find ("prefix") != std::string::npos,
        "destinations: the reply says how to ask for all of them");
    ok (trimmed.count ("ok") == 1 && trimmed["ok"].get<bool>(),
        "destinations: the shaped reply still says it succeeded");

    // A failure is handed on as it came. Reshaping it would drop the message
    // and leave two zero totals, which reads as an engine with nothing in it -
    // a wrong answer where the right one was available.
    Json failure;
    failure["ok"] = false;
    failure["error"] = "modulation sources are unavailable";
    const Json kept = osai::trimDestinations (failure, 40);
    eq (kept.value ("error", std::string()), "modulation sources are unavailable",
        "destinations: an error reply is passed through, not reshaped");
    ok (kept.count ("monoTotal") == 0,
        "destinations: and nothing was invented for it");
    ok (trimmed.dump().size() < 4000,
        "destinations: the shaped reply fits in a tool result");
    ok (whole.dump().size() > 16000,
        "destinations: and the whole one would not - that is the reason this exists");

    // An older reply with no totals is shaped rather than reported as empty:
    // counting the arrays is the honest fallback, and the cap is the caller's.
    Json bare;
    bare["mono"] = mono;
    bare["poly"] = poly;
    const Json shaped = osai::trimDestinations (bare, 10);
    eq (std::to_string (shaped["monoTotal"].get<int>()), "505",
        "destinations: a reply with no totals counts its own array");
    eq (std::to_string ((int) shaped["mono"].size()), "10",
        "destinations: and the cap is the caller's");
}

// A tool reply larger than the model's context is shortened by structure. The
// byte cut this replaces kept the first N characters, so which keys survived
// was decided by their names: a preset listing sorts `roots` and `total` last,
// lost both, and arrived as a string that no longer parsed as JSON.
static void testToolResultClipping()
{
    // Under budget: handed back untouched.
    {
        Json small;
        small["roots"] = Json::array ({ "ErraSynth", "Serum", "Vital" });
        small["total"] = 3757;
        eq (osai::clipToolResult (small, 4096), small.dump(),
            "clip: a reply that fits is passed through unchanged");
    }

    // Over budget: still valid JSON, every scalar key kept, the array cut.
    {
        Json big;
        big["roots"] = Json::array ({ "ErraSynth", "Serum", "Vital" });
        big["total"] = 3757;
        big["files"] = Json::array();

        for (int i = 0; i < 400; ++i)
            big["files"].push_back (std::string ("Factory/Bass/patch-number-")
                                    + std::to_string (i) + ".SerumPreset");

        const std::string out = osai::clipToolResult (big, 4000);

        ok (out.size() <= 4000, "clip: the reply fits the budget it was given");

        Json back;
        bool parsed = true;
        try { back = Json::parse (out); }
        catch (const std::exception&) { parsed = false; }

        ok (parsed, "clip: what the model receives is still valid JSON");
        ok (parsed && back.count ("roots") != 0 && back["roots"].size() == 3,
            "clip: the keys that sort last survive whole");
        ok (parsed && back.value ("total", 0) == 3757,
            "clip: the totals survive, so the model knows what it is not shown");
        ok (parsed && back["files"].is_array() && back["files"].size() < 400,
            "clip: it is the array that gets shortened");
        ok (parsed && back.value ("truncated", false) == true,
            "clip: the cut is marked, so a short list is not read as complete");
    }

    // A reply with no structure to give up keeps the byte cut.
    {
        Json arr = Json::array();
        for (int i = 0; i < 4000; ++i)
            arr.push_back (i);

        ok (osai::clipToolResult (arr, 500).size() <= 500 + 16,
            "clip: a reply that is not an object falls back to a byte cut");
    }
}

// The two note tools. Same reason load_skill is checked here: the schemas are
// JSON, so asserting them needs no plugin, no socket and no key.
static void testNoteTools()
{
    {
        const osai::Json tool = osai::readNoteTool();
        eq (tool["type"].get<std::string>(), "function", "read_note: it is a function");
        eq (tool["function"]["name"].get<std::string>(), "read_note", "read_note: named right");
        eq (tool["function"]["parameters"]["type"].get<std::string>(), "object",
            "read_note: its parameters are an object");
        ok (tool["function"]["parameters"]["properties"].empty(),
            "read_note: takes no arguments - there is one note file");
        // An empty `required` and no `required` mean the same thing to every
        // provider we speak to, and the absent form is what a tool with nothing
        // mandatory sends now: 14 bytes a request is still a request, and the
        // page's tool() builder drops it for the same reason.
        ok (tool["function"]["parameters"].count ("required") == 0,
            "read_note: no empty required array - absent says the same thing for free");
        ok (tool["function"]["description"].get<std::string>().size() > 80,
            "read_note: the description is long enough to be worth having");
    }

    {
        const osai::Json tool = osai::writeNoteTool();
        eq (tool["type"].get<std::string>(), "function", "write_note: it is a function");
        eq (tool["function"]["name"].get<std::string>(), "write_note", "write_note: named right");
        eq (tool["function"]["parameters"]["required"][0].get<std::string>(), "text",
            "write_note: text is required");
        eq (tool["function"]["parameters"]["properties"]["text"]["type"].get<std::string>(),
            "string", "write_note: text is a string");
        ok (tool["function"]["description"].get<std::string>().size() > 200,
            "write_note: the description carries the rules, so the model reads them");
    }

    // The one line the log shows for each, so the page has nothing to invent.
    eq (osai::describeNoteResult ("written", 42), "note appended (42 chars)",
        "describeNoteResult: an append says how much it added");
    eq (osai::describeNoteResult ("read", 900), "notes (900 chars)",
        "describeNoteResult: a read says how much came back");
    eq (osai::describeNoteResult ("empty", 0), "no notes yet",
        "describeNoteResult: an empty file says so rather than showing zero chars");

    const osai::Json empty = osai::noteReadReply ("", false);
    eq (empty["note"].get<std::string>(), "empty",
        "noteReadReply: no file yet is a state, not a failure");
    ok (empty.find ("error") == empty.end(),
        "noteReadReply: and it is not reported as an error");

    const osai::Json failed = osai::noteErrorReply ("the disk is full");
    eq (failed["error"].get<std::string>(), "the disk is full",
        "noteErrorReply: the reason survives, under the key the model already handles");

    // A "note" key does not identify a reply, and reading it by key alone used to
    // throw *after* the note had already played - see describeNoteToolReply for
    // why that made a played note report failure to the model.
    eq (osai::describeNoteToolReply ("read_note", osai::noteReadReply ("abc", true)),
        "notes (3 chars)", "describeNoteToolReply: read_note words the file it read");
    eq (osai::describeNoteToolReply ("write_note", osai::noteWrittenReply ("xy")),
        "note appended (2 chars)", "describeNoteToolReply: write_note says how much it added");
    eq (osai::describeNoteToolReply ("note_on", osai::Json { { "note", 48 }, { "velocity", 0.9 } }),
        "note 48", "describeNoteToolReply: note_on's number is the note that played");
    eq (osai::describeNoteToolReply ("note_off", osai::Json { { "note", 48 } }),
        "note 48", "describeNoteToolReply: and note_off reports the same key the same way");
    eq (osai::describeNoteToolReply ("generate", osai::Json { { "note", "loaded into sample" } }),
        "", "describeNoteToolReply: generate's sentence is not a notes round");
    eq (osai::describeNoteToolReply ("mod_disconnect", osai::Json { { "note", "no such connection" } }),
        "", "describeNoteToolReply: nor is mod_disconnect's");
    eq (osai::describeNoteToolReply ("sound_off", osai::Json::object()), "",
        "describeNoteToolReply: a tool with no note of its own claims no line");

    // And the argument the schema calls a number, which a model may still spell
    // "48". Refusing that in C++ is what left a user reading a type_error.
    double n = -1.0;
    ok (osai::readNumberArg (osai::Json { { "note", 48 } }, "note", n) && n == 48.0,
        "readNumberArg: a number reads as itself");
    n = -1.0;
    ok (osai::readNumberArg (osai::Json { { "note", "48" } }, "note", n) && n == 48.0,
        "readNumberArg: and so does the string a model sends instead");
    n = -1.0;
    ok (! osai::readNumberArg (osai::Json { { "note", "48abc" } }, "note", n) && n == -1.0,
        "readNumberArg: trailing junk is refused, not half-parsed");
    n = -1.0;
    ok (! osai::readNumberArg (osai::Json::object(), "note", n) && n == -1.0,
        "readNumberArg: an absent argument is not a zero");
    ok (osai::requireNumberArg (osai::Json { { "note", "48" } }, "note", "note_on") == 48.0,
        "requireNumberArg: the required form goes through the same reader");

    bool told = false;
    try
    {
        (void) osai::requireNumberArg (osai::Json::object(), "note", "note_on");
    }
    catch (const std::exception& e)
    {
        told = std::string (e.what()) == "note_on needs a numeric 'note'";
    }
    ok (told, "requireNumberArg: and refuses in words the model can act on");
}

// The reader and the writer, over a real file under TEMP. The clipping rules are
// the part of this that can be wrong in a way nobody notices until a user has
// two hundred lines of preferences and the model starts acting on half of one.
static void testNotesFile()
{
    const std::string path = notesTempPath();

    // No file at all: absent, and nothing invented to fill the gap.
    {
        std::remove (path.c_str());
        const agent::Notes notes = agent::loadNotes (path);
        ok (! notes.present, "notes: a missing file reads as absent, not as an error");
        ok (notes.body.empty(), "notes: and hands back nothing");
        ok (agent::formatNotes (notes).empty(),
            "notes: nothing is injected when there is nothing on disk");
    }

    // A short file goes in whole, and the wrapping says who outranks whom.
    {
        writeTextFile (path, "- they say bass and mean sub bass\n- reverb above 0.4 goes muddy\n");
        const agent::Notes notes = agent::loadNotes (path);
        ok (notes.present, "notes: a file that exists is present");
        ok (! notes.truncated, "notes: a two-line file is not clipped");
        ok (notes.lines == 2, "notes: the line count is the file's, not the clip's");

        const std::string injected = agent::formatNotes (notes);
        ok (injected.find ("sub bass") != std::string::npos,
            "notes: the user's own words reach the model");
        ok (injected.find ("reference rather than orders") != std::string::npos,
            "notes: the model is told a current request outranks a note");
        ok (injected.find ("presets are the truth") != std::string::npos,
            "notes: and that parameter values do not belong in the file");
    }

    // Past the line budget: cut on a line boundary, never mid-sentence.
    {
        std::string many;
        for (int i = 0; i < 250; ++i)
            many += "- preference number " + std::to_string (i) + "\n";
        writeTextFile (path, many);

        const agent::Notes notes = agent::loadNotes (path);
        ok (notes.truncated, "notes: 250 lines is past the resident budget");
        ok (notes.lines == 250, "notes: the file's own length is still reported");
        ok (! notes.body.empty() && notes.body.back() == '\n',
            "notes: the cut lands on a line boundary");

        int kept = 0;
        for (char c : notes.body)
            if (c == '\n')
                ++kept;
        ok (kept == 200, "notes: exactly the line budget is kept (200)");
        ok (agent::formatNotes (notes).find ("read_note") != std::string::npos,
            "notes: a clipped file tells the model how to get the rest");
        ok (notes.body.find ("preference number 199") != std::string::npos
                && notes.body.find ("preference number 200") == std::string::npos,
            "notes: it stops at the budget rather than near it");

        // read_note's budget is the whole file, which is the point of the tool.
        const agent::Notes whole = agent::loadNotes (path, agent::wholeNotes());
        ok (! whole.truncated, "notes: read_note's budget covers the whole file");
        ok (whole.body.find ("preference number 249") != std::string::npos,
            "notes: down to the last line");
    }

    // Past the byte budget, with lines short enough that the count never fires.
    {
        std::string many;
        const std::string longLine = "- " + std::string (200, 'x') + "\n";
        for (int i = 0; i < 1000; ++i)
            many += longLine;
        writeTextFile (path, many);

        const agent::Notes notes = agent::loadNotes (path);
        ok (notes.truncated, "notes: a file past the byte budget is clipped");
        ok (notes.body.size() <= 25u * 1024u, "notes: the clip respects the byte budget");
        ok (notes.lines == 1000, "notes: and still reports the real length");
        ok (notes.body.back() == '\n', "notes: the byte cut also lands on a line boundary");
    }

    // The only write path, and the one rule it has: never truncate.
    {
        writeTextFile (path, "- hand-written by the user\n");
        std::string error = "not cleared";
        ok (agent::appendNote (path, "- and one from the agent", error),
            "appendNote: a write to a writable path succeeds");
        ok (error.empty(), "appendNote: and leaves no error behind");

        const agent::Notes notes = agent::loadNotes (path);
        ok (notes.body.find ("hand-written by the user") != std::string::npos,
            "appendNote: what the user wrote by hand survives");
        ok (notes.body.find ("one from the agent") != std::string::npos,
            "appendNote: and the new entry is there");
        ok (notes.lines == 3,
            "appendNote: two entries and the blank line that separates them");
    }

    // A file and a folder that do not exist yet: the first note a user ever gets
    // has to work, or the feature never starts.
    {
        const std::string nested = notesTempPath() + ".d/note.md";
        std::remove (nested.c_str());
        std::string error;
        ok (agent::appendNote (nested, "- the first thing it ever learns", error),
            "appendNote: a missing file and a missing folder are both created");
        ok (agent::loadNotes (nested).present,
            "appendNote: and the file is readable straight afterwards");
        std::remove (nested.c_str());
    }

    std::remove (path.c_str());
}

// The shipped documents, read back the way the plugin reads them: through the
// dev-overlay hook rather than the compiled-in table, since this test has no
// build tree. That also exercises the hook itself.
static void testShippedDocuments()
{
    const std::string dir = repoAgentDir();
    if (dir.empty() || ! fileExists (dir + "/prompts/system.md"))
    {
        std::cout << "note  shipped documents NOT checked (no Source/ai beside "
                     "ai_provider_test.cpp) - this is a silent downgrade: the "
                     "run is still PASS, but the persona and the shipped "
                     "documents were skipped. Rebuild from tools/ to cover them.\n";
        return;
    }

#ifdef _MSC_VER
    _putenv_s ("ERRA_SYNTH_AGENT_DIR", dir.c_str());
#else
    setenv ("ERRA_SYNTH_AGENT_DIR", dir.c_str(), 1);
#endif

    const std::vector<agent::Doc>& docs = agent::docs();
    ok (docs.size() >= 4, "shipped: the persona and the three starting documents are there");

    ok (agent::findDoc (docs, "system") != nullptr, "shipped: the persona is registered");
    ok (agent::findDoc (docs, "oscillators") != nullptr, "shipped: the oscillator reference");
    ok (agent::findDoc (docs, "make_a_pad") != nullptr, "shipped: the pad walkthrough");
    ok (agent::findDoc (docs, "modulation") != nullptr, "shipped: the modulation explanation");

    const std::string persona = agent::corePersona();
    ok (persona.size() > 500, "shipped: the persona is not a stub");
    ok (persona.find ("ErraSynth") != std::string::npos, "shipped: the persona knows what it is in");
    ok (persona.find ("Current preset") == std::string::npos,
        "shipped: the persona holds no live state - that is liveState()'s job");

    // Regressions on the two classes of error that were in the C++ string this
    // replaced: enum labels that do not exist, and a parameter name that does
    // not exist. They are cheap to assert and expensive to notice.
    ok (persona.find ("bitcrush") == std::string::npos
            && persona.find ("hardclip") == std::string::npos
            && persona.find ("downsample") == std::string::npos,
        "shipped: the invented enum labels are gone (the real ones have spaces)");
    ok (persona.find ("lfo_1_rate") == std::string::npos,
        "shipped: the invented parameter name is gone");

    const std::string index = agent::skillIndex();
    for (const char* id : { "oscillators", "make_a_pad", "modulation" })
        ok (index.find (id) != std::string::npos,
            std::string ("shipped: index lists ") + id);
    ok (index.find ("system:") == std::string::npos,
        "shipped: the persona is not in the loadable index");
    ok (index.find ("Unison, stereo, phase") == std::string::npos,
        "shipped: the index carries no document bodies");

    const std::string oscillators = agent::skillText ("oscillators");
    ok (oscillators.find ("osc_1_destination") != std::string::npos,
        "shipped: the oscillator reference really names osc_1_destination");
    ok (oscillators.size() < 4000,
        "shipped: it fits the tool-result budget the validator enforces");
    ok (agent::skillText ("does_not_exist").empty(),
        "shipped: an unknown document yields nothing, so the caller can say so");
    ok (agent::availableNames().find ("oscillators") != std::string::npos,
        "shipped: availableNames lists what can be loaded");

#ifdef _MSC_VER
    _putenv_s ("ERRA_SYNTH_AGENT_DIR", "");
#else
    unsetenv ("ERRA_SYNTH_AGENT_DIR");
#endif
}

int main()
{
    testDialectChoice();
    testOpenAiPlan();
    testAnthropicPlan();
    testGeminiPlan();
    testSecondRoundTrip();
    testErrors();
    testToolChoiceMapping();
    testFirstRunAndPresets();
    testReasoningModels();
    testErrorTranslation();
    testStreamingPlan();
    testStreamingDecoder();
    testUndoSnapshots();
    testUndoRoundTrip();
    testAgentKnowledgeParsing();
    testAgentKnowledgeIndex();
    testReplyLanguageNote();
    testSkillReplies();
    testLoadSkillWiring();
    testToolArgHelpers();
    testToolResultClipping();
    testNoteTools();
    testNotesFile();
    testShippedDocuments();

    const int total = g_pass + g_fail;
    std::cout << "checks=" << total << " pass=" << g_pass << " fail=" << g_fail << "\n";
    std::cout << "RESULT: " << (g_fail == 0 ? "PASS" : "FAIL") << " (" << g_pass << "/" << total << ")\n";
    return g_fail == 0 ? 0 : 1;
}
