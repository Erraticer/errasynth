#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../ControlServer.h"
#include "ErraSynthTheme.h"
#include "UiSettings.h"

#include <array>
#include <deque>
#include <stdexcept>

namespace osui
{

// The AI page: a chat that can drive the synth.
//
// The model never touches the engine directly. Every tool call it makes is
// translated into the same flat JSON line an external TCP client would send,
// and handed to ControlServer::dispatchLocal - so the range clamping, the
// audible guards and the 785-name parameter table all apply to the model
// exactly as they apply to the scripts. Writes are automatic (that was the
// user's choice). The chat shows the answer by default; the tool steps
// behind it are one "process" toggle away, so the how is available without
// crowding out the what.

// ---- the chat log ---------------------------------------------------------
//  A chat, not a console dump. Each line is a typed row - what you asked, the
//  answer, the tool steps in between, notes and errors - and the type decides
//  colour and size, which is the whole visual hierarchy. Rows wrap at the
//  width the log has (a TextLayout per row, rebuilt only when the width
//  changes), so a long answer reads as a paragraph instead of one clipped
//  line. Step rows are stored even while hidden: flipping the toggle relayouts
//  rather than losing history.
class AiLog : public juce::Component
{
public:
    enum class Kind { you, ai, step, note, error };

    AiLog()
    {
        viewport_.setViewedComponent (&canvas_, false);
        viewport_.setScrollBarsShown (true, false);
        viewport_.setScrollBarThickness (10);
        addAndMakeVisible (viewport_);
    }

    void clear()
    {
        rows_.clear();
        layout();
    }

    // The page's queue hands these over on the message thread only (the
    // timer drains its own deque), so no locking lives in here.
    void append (Kind kind, const juce::String& text)
    {
        auto row = std::make_unique<Row>();
        row->kind = kind;
        row->text = text;
        canvas_.addAndMakeVisible (*row);
        rows_.push_back (std::move (row));
        layout();
        stickToBottom();
    }

    void setShowSteps (bool on)
    {
        if (showSteps_ == on)
            return;
        showSteps_ = on;
        layout();
        if (on)
            stickToBottom();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff1b1e21));
    }

    void resized() override
    {
        // The viewport is a plain child, not auto-sized: without this it stays
        // at 0x0 for its whole life and every width the rows wrap at collapses
        // to the 80px floor, which is another way of saying nothing shows.
        viewport_.setBounds (getLocalBounds());
        layout();
    }

private:
    struct Row : public juce::Component
    {
        Kind kind = Kind::ai;
        juce::String text;
        juce::TextLayout layout;
        float builtAtWidth = -1.0f;

        void build (float width)
        {
            juce::AttributedString s;
            switch (kind)
            {
                case Kind::you:   s.append (juce::String::fromUTF8 ("\xE2\x80\xBA ") + text, // chevron
                                            juce::FontOptions (15.0f, juce::Font::bold));
                                  break;
                case Kind::ai:    s.append (text, juce::FontOptions (15.0f));       break;
                case Kind::step:  s.append (juce::String::fromUTF8 ("\xC2\xB7 ") + text, // middle dot
                                            juce::FontOptions (11.5f));             break;
                case Kind::note:  s.append (text, juce::FontOptions (12.5f));       break;
                case Kind::error: s.append (text, juce::FontOptions (13.5f));       break;
            }
            s.setColour (colourOf (kind));
            s.setLineSpacing (kind == Kind::ai ? 4.0f : 2.0f);
            layout.createLayout (s, width);
            builtAtWidth = width;
        }

        void paint (juce::Graphics& g) override
        {
            layout.draw (g, getLocalBounds().toFloat());
        }
    };

    static juce::Colour colourOf (Kind kind)
    {
        switch (kind)
        {
            case Kind::you:   return kAccentVoice.base;
            case Kind::ai:    return kBodyText;
            case Kind::step:  return kBodyText.withAlpha (0.42f);
            case Kind::note:  return kBodyText.withAlpha (0.55f);
            case Kind::error: return kDanger;
        }
        return kBodyText;
    }

    void layout()
    {
        const int w = juce::jmax (80, viewport_.getMaximumVisibleWidth() - 14);
        int y = 8;
        for (auto& row : rows_)
        {
            if (row->kind == Kind::step && ! showSteps_)
            {
                row->setVisible (false);
                continue;
            }
            row->setVisible (true);
            if (row->builtAtWidth != (float) w)
                row->build ((float) w);
            const int h = (int) std::ceil (row->layout.getHeight()) + 6;
            row->setBounds (10, y, w, h);
            y += h + 4;
        }
        canvas_.setSize (w + 10, y + 6);
    }

    void stickToBottom()
    {
        viewport_.setViewPosition (0, juce::jmax (0, canvas_.getHeight()
                                                    - viewport_.getMaximumVisibleHeight()));
    }

    juce::Viewport viewport_;
    juce::Component canvas_;
    std::vector<std::unique_ptr<Row>> rows_;
    bool showSteps_ = false;
};
//
// The endpoint is an OpenAI-compatible /chat/completions URL. A local
// llama.cpp server and a cloud provider are therefore the same three fields
// - endpoint, model, key - with different values, and the key is only sent
// when the user typed one.
class AiPage : public juce::Component,
               private juce::Thread,
               private juce::Timer
{
public:
    AiPage (ErraSynthAudioProcessor& processorIn, ControlServer& serverIn)
        : juce::Thread ("errasynth-ai"), processor_ (processorIn), server_ (serverIn)
    {
        buildTools();

        addAndMakeVisible (status_);
        status_.setFont (labelFont (11.5f));
        status_.setColour (juce::Label::textColourId, kOffText);
        status_.setText ("idle", juce::dontSendNotification);

        addAndMakeVisible (log_);
        addAndMakeVisible (process_);
        process_.setButtonText ("process");
        process_.setColour (juce::ToggleButton::textColourId, kBodyText.withAlpha (0.8f));
        process_.setColour (juce::ToggleButton::tickColourId, kAccentVoice.base);
        process_.setColour (juce::ToggleButton::tickDisabledColourId, kBodyText.withAlpha (0.3f));
        process_.setToggleState (UiSettings::get().aiShowProcess(), juce::dontSendNotification);
        process_.onClick = [this]
        {
            UiSettings::get().setAiShowProcess (process_.getToggleState());
            log_.setShowSteps (process_.getToggleState());
        };
        log_.setShowSteps (process_.getToggleState());

        addAndMakeVisible (input_);
        input_.setMultiLine (false, false);
        input_.setReturnKeyStartsNewLine (false);
        input_.setFont (labelFont (15.5f));
        input_.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff1b1e21));
        input_.setColour (juce::TextEditor::textColourId, kBodyText);
        input_.setColour (juce::TextEditor::outlineColourId, kBorder);
        input_.setTextToShowWhenEmpty ("ask the synth something...", kOffText);
        input_.onReturnKey = [this] { send(); };

        addAndMakeVisible (send_);
        send_.setButtonText ("SEND");
        send_.onClick = [this] { send(); };

        // The three connection fields. The endpoint may be a base URL (the
        // /v1/chat/completions suffix is added for you) or the full path.
        for (auto* ed : { &endpointEditor_, &modelEditor_, &keyEditor_ })
        {
            addAndMakeVisible (ed);
            ed->setMultiLine (false, false);
            ed->setFont (labelFont (13.0f));
            ed->setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff1b1e21));
            ed->setColour (juce::TextEditor::textColourId, kBodyText);
            ed->setColour (juce::TextEditor::outlineColourId, kBorder);
        }
        endpointEditor_.setTextToShowWhenEmpty ("http://127.0.0.1:8080  (local / OpenAI-compatible)",
                                                kOffText);
        modelEditor_.setTextToShowWhenEmpty ("model name", kOffText);
        keyEditor_.setTextToShowWhenEmpty ("api key (cloud only)", kOffText);
        keyEditor_.setPasswordCharacter (L'*');

        endpointEditor_.setText (UiSettings::get().aiEndpoint(), juce::dontSendNotification);
        modelEditor_.setText (UiSettings::get().aiModel(), juce::dontSendNotification);
        keyEditor_.setText (UiSettings::get().aiKey(), juce::dontSendNotification);
        // Test hook: a saved endpoint would win over the mock's 127.0.0.1:8080,
        // and a test must not depend on (or spend) the user's cloud account.
        if (const char* forced = std::getenv ("ERRA_SYNTH_AI_ENDPOINT"))
            endpointEditor_.setText (juce::String (forced), juce::dontSendNotification);
        endpointEditor_.onTextChange = [this]
        { UiSettings::get().setAiEndpoint (endpointEditor_.getText()); };
        modelEditor_.onTextChange = [this]
        { UiSettings::get().setAiModel (modelEditor_.getText()); };
        keyEditor_.onTextChange = [this] { UiSettings::get().setAiKey (keyEditor_.getText()); };

        push (AiLog::Kind::note,
              "I can read and change any parameter, wire the modulation matrix, "
              "and render a note to hear the result.");

        // ERRA_SYNTH_AI_SEND puts the first message straight into the loop, the
        // same way ERRA_SYNTH_TAB lands on a page: a state a test cannot
        // reliably type its way into is a state it should be able to ask for.
        // Synthetic clicks open the chat and focus the editor fine, but posted
        // WM_CHAR text is at the mercy of the key hook, and a flaky inject is
        // worse than an honest hook.
        if (const char* seeded = std::getenv ("ERRA_SYNTH_AI_SEND"))
        {
            input_.setText (juce::String (seeded), juce::dontSendNotification);
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
            {
                if (safe != nullptr)
                    safe->send();
            });
        }

        startTimerHz (15);
    }

    ~AiPage() override
    {
        stopThread (9000);
        stopTimer();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (kPageBg);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);

        auto settings = r.removeFromTop (24);
        keyEditor_.setBounds (settings.removeFromRight (160));
        modelEditor_.setBounds (settings.removeFromRight (180));
        settings.removeFromRight (6);
        endpointEditor_.setBounds (settings);

        r.removeFromTop (4);
        auto statusRow = r.removeFromBottom (18);
        process_.setBounds (statusRow.removeFromRight (90));
        status_.setBounds (statusRow);
        r.removeFromBottom (3);

        auto inputRow = r.removeFromBottom (32);
        send_.setBounds (inputRow.removeFromRight (64));
        inputRow.removeFromRight (6);
        input_.setBounds (inputRow);

        r.removeFromBottom (4);
        log_.setBounds (r);
    }

private:
    using Json = nlohmann::json;

    static constexpr int kMaxRounds = 12;   // tool rounds per user message
    static constexpr int kMaxToolChars = 16000;
    static constexpr size_t kKeepMessages = 48;

    // ---- tool schema -------------------------------------------------------

    // nlohmann here is the 3.1.2 vital vendors, which predates contains():
    // membership is asked with count() (see the pitfalls file).
    static bool hasKey (const Json& object, const char* key) { return object.count (key) != 0; }

    static Json pStr (const char* desc) { return { {"type", "string"}, {"description", desc} }; }
    static Json pNum (const char* desc) { return { {"type", "number"}, {"description", desc} }; }
    static Json pArr (const char* desc)
    {
        return { {"type", "array"}, {"items", Json { {"type", "string"} }}, {"description", desc} };
    }

    static Json tool (const char* name, const char* desc, Json props, Json required = Json::array())
    {
        return {
            { "type", "function" },
            { "function",
              { { "name", name },
                { "description", desc },
                { "parameters",
                  { { "type", "object" }, { "properties", props }, { "required", required } } } } }
        };
    }

    void buildTools()
    {
        tools_ = Json::array ({
            tool ("list", "List controls matching a prefix, with min/max, units, enum labels "
                          "and the current value. An empty prefix lists everything.",
                  Json { { "prefix", pStr ("e.g. osc_1_, filter, reverb; empty = all") } }),
            tool ("get", "Read one or more current values.",
                  Json { { "names", pArr ("parameter names") } }, Json { "names" }),
            tool ("set", "Write one control. Give value (a number inside the range from "
                         "list) or label (an enum name); the engine clamps either way.",
                  Json { { "name", pStr ("parameter name") },
                         { "value", pNum ("target value") },
                         { "label", pStr ("enum label alternative") } },
                  Json { "name" }),
            tool ("set_many", "Write several controls at once (name -> value).",
                  Json { { "values", { { "type", "object" },
                                       { "description", "map of parameter name to number" } } } },
                  Json { "values" }),
            tool ("reset", "Return controls to their default.",
                  Json { { "name", pStr ("one parameter") }, { "prefix", pStr ("or a prefix") } }),
            tool ("mod_list", "List the modulation matrix: source -> destination, amount, slot.",
                  Json::object()),
            tool ("mod_connect", "Wire a modulation source to a destination.",
                  Json { { "source", pStr ("e.g. env_1, lfo_3, macro_control_2, key_pressure") },
                         { "destination", pStr ("parameter name") },
                         { "amount", pNum ("optional depth, default 0.25") } },
                  Json { "source", "destination" }),
            tool ("mod_disconnect", "Remove a modulation connection.",
                  Json { { "source", pStr ("source name") },
                         { "destination", pStr ("parameter name") } },
                  Json { "source", "destination" }),
            tool ("analyze", "Render a note offline and return level + spectrum. The only "
                             "way to hear what a change did. Always call this after a sound "
                             "change you want to judge.",
                  Json { { "seconds", pNum ("length, default 1.5") },
                         { "note", pNum ("midi note, default 48") },
                         { "velocity", pNum ("0..1, default 0.8") } }),
            tool ("note_on", "Play the built-in keyboard so the user hears it live.",
                  Json { { "note", pNum ("midi note") }, { "velocity", pNum ("0..1") } },
                  Json { "note" }),
            tool ("note_off", "Release a held note.",
                  Json { { "note", pNum ("midi note") } }, Json { "note" }),
            tool ("sound_off", "Silence everything (all notes off).", Json::object()),
            tool ("preset", "Name of the currently loaded preset.", Json::object()),
            tool ("preset_list", "List the preset files in the user's preset folder. "
                                 "Use them as a style library to learn from.",
                  Json::object()),
            tool ("preset_load", "Load a preset file by name from the preset folder. "
                                 "The study loop: load one, list its parameter family, "
                                 "read the values, then build on them or restore by "
                                 "resetting what you change.",
                  Json { { "name", pStr ("file name from preset_list, e.g. 'Heavy Bass.fxp'") } },
                  Json { "name" }),
            tool ("preset_scan", "Fingerprint several presets at once: load each, record "
                                 "the parameters that differ from default, then restore "
                                 "the current state. The way to learn what a whole "
                                 "library of presets has in common.",
                  Json { { "count", pNum ("how many to scan, default 10, max 25") } }),
            tool ("library_list", "List folders and files in one of the user's preset "
                                  "libraries (serum | serum2 | vital | errasynth). "
                                  "Explore here before loading anything.",
                  Json { { "library", pStr ("serum, serum2, vital or errasynth") },
                         { "path", pStr ("optional subfolder, relative to the library root") } },
                  Json { "library" }),
            tool ("library_wavetables", "List wavetable files in a library (.wav for "
                                        "serum, .vitaltable/.wav for vital and "
                                        "errasynth), recursive.",
                  Json { { "library", pStr ("serum, serum2, vital or errasynth") },
                         { "path", pStr ("optional subfolder, e.g. 'Tables/User' or 'Wavetables'") } },
                  Json { "library" }),
            tool ("library_wavetable_load", "Load a wavetable file from a library into "
                                            "wavetable slot 0..2; slot 0/1/2 feed "
                                            "osc 1/2/3 respectively.",
                  Json { { "library", pStr ("serum, serum2, vital or errasynth") },
                         { "path", pStr ("file path from library_wavetables") },
                         { "slot", pNum ("0..2, default 0") } },
                  Json { "library", "path" }),
            tool ("library_preset_read", "Read a preset file from a library WITHOUT loading "
                                         "it: format, wavetable names and every parameter "
                                         "that differs from default. Study material.",
                  Json { { "library", pStr ("serum, serum2, vital or errasynth") },
                         { "path", pStr ("file path relative to the library root") } },
                  Json { "library", "path" }),
        });
    }

    // ---- conversation ------------------------------------------------------

    void send()
    {
        if (isThreadRunning())
        {
            push (AiLog::Kind::note, "still working on the previous request...");
            return;
        }

        const juce::String text = input_.getText().trim();
        if (text.isEmpty())
            return;
        input_.clear();

        // Published for the worker: it reads these and nothing else from the
        // UI, and send() does not return until they are set.
        endpointBase_ = endpointEditor_.getText().trim();
        model_ = modelEditor_.getText().trim();
        key_ = keyEditor_.getText().trim();

        appendConvo (Json { { "role", "user" }, { "content", text.toStdString() } });
        push (AiLog::Kind::you, text);
        setStatus ("thinking...");
        startThread();
    }

    void run() override
    {
        try
        {
            for (int round = 0; round < kMaxRounds && ! threadShouldExit(); ++round)
            {
                Json response = postChat();

                if (! response.count ("choices") || response["choices"].empty())
                    throw std::runtime_error ("no choices in the response");

                const Json& message = response["choices"][0]["message"];

                if (message.count ("tool_calls") != 0 && message["tool_calls"].is_array()
                    && ! message["tool_calls"].empty())
                {
                    Json stored = message;
                    // DeepSeek can send "content": null when the turn is tool
                    // calls only; a null trips later value() reads and some
                    // backends reject it on the way back, so normalise it.
                    if (stored.count ("content") != 0 && stored["content"].is_null())
                        stored["content"] = "";
                    appendConvo (std::move (stored));
                    runToolCalls (message["tool_calls"]);
                    continue;
                }

                const std::string content
                    = message.count ("content") != 0 && message["content"].is_string()
                        ? message["content"].get<std::string>() : std::string();
                appendConvo (Json { { "role", "assistant" }, { "content", content } });
                push (AiLog::Kind::ai, juce::String (content));
                setStatus ("idle");
                return;
            }

            appendConvo (Json { { "role", "assistant" },
                                { "content", "(stopped after the tool round limit)" } });
            push (AiLog::Kind::note,
                  "stopped after " + juce::String (kMaxRounds) + " tool rounds");
            setStatus ("idle");
        }
        catch (const std::exception& e)
        {
            push (AiLog::Kind::error, juce::String (e.what()));
            setStatus ("error");
        }
    }

    void runToolCalls (const Json& calls)
    {
        for (const auto& call : calls)
        {
            if (threadShouldExit())
                return;

            const std::string id = call.value ("id", std::string());
            const Json& fn = call.count ("function") != 0 ? call["function"] : Json::object();
            const std::string name = fn.value ("name", std::string());

            Json args = Json::object();
            try
            {
                if (fn.count ("arguments") != 0)
                    args = Json::parse (fn.value ("arguments", std::string()));
            }
            catch (const std::exception&)
            {
                args = Json::object();
            }

            Json result;
            juce::String brief;
            try
            {
                result = Json::parse (executeTool (name, args).toStdString());
                brief = describeResult (result);
            }
            catch (const std::exception& e)
            {
                result = Json { { "error", e.what() } };
                brief = juce::String ("error: ") + e.what();
            }

            push (AiLog::Kind::step, juce::String (name)
                                       + juce::String::fromUTF8 (" \xE2\x86\x92 ") + brief); // arrow

            std::string content = result.dump();
            if (content.size() > (size_t) kMaxToolChars)
                content = content.substr (0, (size_t) kMaxToolChars) + "...(truncated)";
            appendConvo (Json { { "role", "tool" },
                                { "tool_call_id", id },
                                { "content", content } });
        }
    }

    juce::String describeResult (const Json& result) const
    {
        if (hasKey (result, "error"))
        {
            // The reason is what lets the model correct itself - "unknown
            // control: xyz" means the name was wrong, not the value.
            std::string why = result["error"].is_string()
                ? result["error"].get<std::string>() : result["error"].dump();
            return juce::String ("error: ") + juce::String (why);
        }
        if (hasKey (result, "value"))
            return juce::String (result["value"].get<double>(), 3);
        if (hasKey (result, "applied"))
            return juce::String (result["applied"].get<int>()) + " applied";
        if (hasKey (result, "reset"))
            return juce::String (result["reset"].get<int>()) + " reset";
        if (hasKey (result, "index"))
            return "slot " + juce::String (result["index"].get<int>());
        if (hasKey (result, "loaded"))
            return "slot " + juce::String (result.value ("slot", 0)) + ": "
                 + juce::String (result.value ("name", std::string ("?")));
        if (hasKey (result, "count"))
            return juce::String (result["count"].get<int>()) + " entries";
        if (hasKey (result, "preset"))
            return juce::String (result["preset"].get<std::string>());
        return "ok";
    }

    // ---- tool execution through the control dispatcher ---------------------

    juce::String executeTool (const std::string& name, const Json& args)
    {
        Json req;
        auto opt = [&] (const char* key)
        { return args.count (key) != 0 && ! args[key].is_null(); };

        if (name == "list")
        {
            req = { { "cmd", "list" } };
            if (opt ("prefix"))
                req["prefix"] = args["prefix"].get<std::string>();
        }
        else if (name == "get")
        {
            req = { { "cmd", "get" }, { "names", args["names"] } };
        }
        else if (name == "set")
        {
            req = { { "cmd", "set" }, { "name", args["name"] } };
            if (opt ("label"))
                req["label"] = args["label"].get<std::string>();
            else if (opt ("value"))
                req["value"] = args["value"].get<double>();
            else
                throw std::runtime_error ("set needs a value or a label");
        }
        else if (name == "set_many")
        {
            req = { { "cmd", "setMany" }, { "values", args["values"] } };
        }
        else if (name == "reset")
        {
            req = { { "cmd", "reset" } };
            if (opt ("name"))
                req["name"] = args["name"].get<std::string>();
            if (opt ("prefix"))
                req["prefix"] = args["prefix"].get<std::string>();
        }
        else if (name == "mod_list")
        {
            req = { { "cmd", "mod" }, { "action", "list" } };
        }
        else if (name == "mod_connect")
        {
            req = { { "cmd", "mod" },
                    { "action", "connect" },
                    { "source", args["source"] },
                    { "destination", args["destination"] } };
            if (opt ("amount"))
                req["amount"] = args["amount"].get<double>();
        }
        else if (name == "mod_disconnect")
        {
            req = { { "cmd", "mod" },
                    { "action", "disconnect" },
                    { "source", args["source"] },
                    { "destination", args["destination"] } };
        }
        else if (name == "analyze")
        {
            req = { { "cmd", "analyze" } };
            if (opt ("seconds"))
                req["seconds"] = args["seconds"].get<double>();
            if (opt ("note"))
                req["note"] = args["note"].get<double>();
            if (opt ("velocity"))
                req["velocity"] = args["velocity"].get<double>();
        }
        else if (name == "note_on")
        {
            req = { { "cmd", "note" },
                    { "action", "on" },
                    { "note", args["note"].get<double>() } };
            if (opt ("velocity"))
                req["velocity"] = args["velocity"].get<double>();
        }
        else if (name == "note_off")
        {
            req = { { "cmd", "note" },
                    { "action", "off" },
                    { "note", args["note"].get<double>() } };
        }
        else if (name == "sound_off")
        {
            req = { { "cmd", "note" }, { "action", "allOff" } };
        }
        else if (name == "preset_list")
        {
            req = { { "cmd", "preset" }, { "action", "list" } };
        }
        else if (name == "preset_load")
        {
            req = { { "cmd", "preset" }, { "action", "load" }, { "name", args["name"] } };
        }
        else if (name == "preset_scan")
        {
            req = { { "cmd", "preset" }, { "action", "scan" } };
            if (hasKey (args, "count"))
                req["count"] = args["count"].get<double>();
        }
        else if (name == "library_list")
        {
            req = { { "cmd", "library" }, { "action", "list" }, { "library", args["library"] } };
            if (opt ("path"))
                req["path"] = args["path"].get<std::string>();
        }
        else if (name == "library_wavetables")
        {
            req = { { "cmd", "library" }, { "action", "wavetables" }, { "library", args["library"] } };
            if (opt ("path"))
                req["path"] = args["path"].get<std::string>();
        }
        else if (name == "library_wavetable_load")
        {
            req = { { "cmd", "library" },
                    { "action", "wavetable_load" },
                    { "library", args["library"] },
                    { "path", args["path"] } };
            if (opt ("slot"))
                req["slot"] = args["slot"].get<double>();
        }
        else if (name == "library_preset_read")
        {
            req = { { "cmd", "library" },
                    { "action", "preset_read" },
                    { "library", args["library"] },
                    { "path", args["path"] } };
        }
        else if (name == "preset")
        {
            req = { { "cmd", "preset" } };
        }
        else
        {
            throw std::runtime_error ("unknown tool " + name);
        }

        return server_.dispatchLocal (Json (req).dump());
    }

    // ---- HTTP --------------------------------------------------------------

    Json postChat()
    {
        trimConvo();

        Json messages = Json::array();
        messages.push_back (Json { { "role", "system" }, { "content", systemPrompt().toStdString() } });
        for (size_t i = 0; i < convoIdx_; ++i)
            messages.push_back (convo_[i]);

        const std::string model = model_.isEmpty() ? std::string ("local") : model_.toStdString();
        Json body = { { "model", model },
                      { "messages", messages },
                      { "tools", tools_ },
                      { "tool_choice", "auto" },
                      { "temperature", 0.4 } };

        juce::String headers = "Content-Type: application/json\r\nAccept: application/json\r\n";
        if (key_.isNotEmpty())
            headers += "Authorization: Bearer " + key_ + "\r\n";

        setStatus ("waiting for the model...");
        int status = 0;
        juce::URL url = endpointUrl().withPOSTData (juce::String (body.dump()));

        std::unique_ptr<juce::InputStream> stream (
            url.createInputStream (juce::URL::InputStreamOptions (
                                       juce::URL::ParameterHandling::inPostData)
                                       .withExtraHeaders (headers)
                                       .withConnectionTimeoutMs (10000)
                                       .withStatusCode (&status)));

        if (stream == nullptr)
            throw std::runtime_error ("could not reach " + endpointBase_.toStdString());

        const juce::String text = stream->readEntireStreamAsString();
        if (status >= 400)
        {
            // The body of an error carries the useful half - the server's own
            // message about what was wrong with the request.
            juce::String hint = text.length() > 300 ? text.substring (0, 300) : text;
            throw std::runtime_error ("HTTP " + std::to_string (status) + ": "
                                      + hint.toStdString());
        }

        return Json::parse (text.toStdString());
    }

    juce::URL endpointUrl() const
    {
        juce::String e = endpointBase_;
        while (e.endsWithChar ('/'))
            e = e.dropLastCharacters (1);
        if (! e.endsWith ("/chat/completions"))
        {
            if (e.endsWith ("/v1"))
                e += "/chat/completions";
            else
                e += "/v1/chat/completions";
        }
        return juce::URL (e);
    }

    juce::String systemPrompt() const
    {
        // Keep it small: the tools let the model fetch whatever it needs, so
        // the fixed context only carries what it cannot ask for in one call.
        juce::String mods = "none";
        try
        {
            Json list = Json::parse (
                server_.dispatchLocal (Json { { "cmd", "mod" }, { "action", "list" } }.dump())
                    .toStdString());
            if (list.count ("connections") != 0 && list["connections"].is_array()
                && ! list["connections"].empty())
                mods = juce::String ((int) list["connections"].size()) + " active";
        }
        catch (...)
        {
        }

        juce::String presetName = "untitled";
        try
        {
            Json preset = Json::parse (
                server_.dispatchLocal (Json { { "cmd", "preset" } }.dump()).toStdString());
            presetName = juce::String (preset.value ("preset", std::string ("untitled")));
        }
        catch (...)
        {
        }

        return juce::String (
                   "You are the AI assistant inside ErraSynth, a subtractive synthesizer "
                   "with 3 oscillators, a sample player, 2 filters, filter FX, 9 effects, "
                   "envelopes, LFOs, random generators, macros and a modulation matrix. "
                   "You control it entirely through tools; every set/mod_connect is applied "
                   "immediately and echoed to the user.\n"
                   "Think like a bold sound designer: when asked for a sound, shape "
                   "several related parameters, wire modulation (an envelope or LFO "
                   "into a destination) for movement, and finish by analyzing what "
                   "you built. One timid set is rarely a finished sound. When the "
                   "user asks for a style you can study, preset_scan fingerprints "
                   "many presets at once and restores your state; preset_load one "
                   "and read its values with list, then build on them.\n"
                   "Three on-disk libraries are browsable with the library_* tools: "
                   "serum, serum2 and vital (the user points SETUP at the folders; "
                   "empty means the usual Documents location), plus the synth's "
                   "own Documents/ErraSynth tree (library 'errasynth') where saved "
                   "presets and user wavetables live. Browse with "
                   "library_list / library_wavetables, put a table into an "
                   "oscillator with library_wavetable_load, and study a preset "
                   "without loading it via library_preset_read.\n"
                   "Control families (use as list prefixes): osc_1_ osc_2_ osc_3_ "
                   "sample_ filter_1_ filter_2_ distortion_ chorus_ phaser_ flanger_ "
                   "eq_ compressor_ delay_ reverb_ env_1_ .. env_6_ lfo_1_ .. lfo_8_ "
                   "random_ macro_ voice_ portamento_ polyphony_.\n"
                   "Always read before writing: use list (a prefix narrows it) to see "
                   "ranges, units and enum labels - a numeric value must fit the range, "
                   "enum choices are written as label, not value. Levels are in dB. Use "
                   "analyze to hear a change before describing it. Keep prose short.\n"
                   "Parameter names are snake_case with a slot number: osc_1_level, "
                   "osc_1_transpose, filter_1_cutoff, env_1_attack, lfo_1_rate, "
                   "distortion_drive, distortion_mix, reverb_size. Effect types are "
                   "enums set by label, e.g. set distortion_type by label: bitcrush, "
                   "downsample, tube, hardclip. If a set returns 'unknown "
                   "control', stop guessing: list with a shorter prefix (e.g. "
                   "'distortion', 'osc_1_') to find the real name first.\n"
                   "Current preset: ")
             + presetName + ". Modulation: " + mods + ".";
    }

    // ---- conversation storage ----------------------------------------------

    void appendConvo (Json message)
    {
        if (convoIdx_ >= convo_.size())
            trimConvo();
        convo_[convoIdx_++] = std::move (message);
    }

    void trimConvo()
    {
        // The system prompt is not stored here (it is rebuilt fresh each call
        // so the preset and modulation summary stay current), so trimming only
        // has to protect the recent rounds.
        if (convoIdx_ <= kKeepMessages)
            return;
        size_t drop = convoIdx_ - kKeepMessages;
        // A tool reply belongs to the assistant tool_calls message right before
        // it. If the trim boundary split that pair, the window would start on
        // an orphan tool message and DeepSeek rejects the whole request with
        // "Messages with role 'tool' must be a response to a preceding message
        // with 'tool_calls'", so walk the boundary forward onto a real turn.
        while (drop < convoIdx_
               && convo_[drop].value ("role", std::string()) == "tool")
            ++drop;
        if (drop >= convoIdx_)
            return;
        for (size_t i = 0; i + drop < convoIdx_; ++i)
            convo_[i] = std::move (convo_[i + drop]);
        convoIdx_ -= drop;
    }

    // ---- UI plumbing -------------------------------------------------------

    void timerCallback() override
    {
        std::deque<Line> lines;
        juce::String status;
        {
            const juce::ScopedLock sl (queueLock_);
            lines.swap (queue_);
            status.swapWith (statusLine_);
        }
        for (const auto& line : lines)
            log_.append (line.kind, line.text);
        if (status.isNotEmpty())
            status_.setText (status, juce::dontSendNotification);
    }

    void push (AiLog::Kind kind, const juce::String& text)
    {
        const juce::ScopedLock sl (queueLock_);
        queue_.push_back ({ kind, text });
    }

    void setStatus (const juce::String& s)
    {
        const juce::ScopedLock sl (queueLock_);
        statusLine_ = s;
    }

    ErraSynthAudioProcessor& processor_;
    ControlServer& server_;

    juce::Label status_;
    AiLog log_;
    juce::ToggleButton process_;
    juce::TextEditor input_;
    juce::TextButton send_ { "SEND" };
    juce::TextEditor endpointEditor_, modelEditor_, keyEditor_;

    struct Line { AiLog::Kind kind; juce::String text; };
    juce::CriticalSection queueLock_;
    std::deque<Line> queue_;
    juce::String statusLine_;

    // Per-request copies: send() writes them before starting the worker, and
    // only the worker reads them afterwards.
    juce::String endpointBase_, model_, key_;
    Json tools_ = Json::array();

    // The conversation, without the system prompt (rebuilt fresh each call so
    // the preset and modulation summary stay current).
    std::array<Json, 128> convo_ {};
    size_t convoIdx_ = 0;
};

} // namespace osui
