#pragma once
#include <JuceHeader.h>
#include "ErraSynthTheme.h"
#include "../ControlServer.h"

namespace osui
{
// The MCP host launches Python only after the user has reviewed and added
// the configuration. The synth never executes files found next to a plugin.
class AgentPanel final : public juce::Component
{
public:
    AgentPanel (ControlServer* server, const juce::File& modules)
    {
        setOpaque (true);
        addAndMakeVisible (title_);
        addAndMakeVisible (preview_);
        addAndMakeVisible (copy_);
        addAndMakeVisible (back_);
        title_.setText ("EXTERNAL AGENT   /   Linux MCP", juce::dontSendNotification);
        title_.setColour (juce::Label::textColourId, kHeadingText);
        preview_.setMultiLine (true, true);
        preview_.setReadOnly (true);
        preview_.setColour (juce::TextEditor::backgroundColourId, kFieldBg);
        preview_.setColour (juce::TextEditor::textColourId, kBodyText);
        back_.onClick = [this] { setVisible (false); };
        configure (server, modules);
    }

    void configure (ControlServer* server, const juce::File& modules)
    {
        copy_.setEnabled (false);
        if (server == nullptr || server->getPort() <= 0)
            return explain ("Control is offline. Check the control port and reopen this panel.");
        if (! juce::File ("/usr/bin/python3").existsAsFile())
            return explain ("Python 3 is missing. This build expects /usr/bin/python3 on Ubuntu.");
        if (! modules.isDirectory())
            return explain ("Factory resources missing. Keep the entire application or plugin folder.");
        const auto bridge = modules.getSiblingFile ("AgentBridge");
        for (auto* name : { "tools/errasynth_mcp.py", "tools/errasynth_client.py", "tools/agent_feedback.py",
                            "tools/agent_draft.py", "docs/AGENT_QUICKSTART_ZH.md" })
            if (! bridge.getChildFile (name).existsAsFile())
                return explain ("Bridge files missing. Restore AgentBridge beside Modules and reopen this panel.");

        const auto json = makeConfig (bridge.getChildFile ("tools/errasynth_mcp.py").getFullPathName(),
                                       juce::SystemStats::getEnvironmentVariable ("XDG_CONFIG_HOME", {}));
        explain ("Control port " + juce::String (server->getPort()) + "   /   ID " + server->instanceId()
                 + "\n\nReview the path and merge this server into a trusted MCP client. It can edit sounds."
                   "\nRun list_instances and confirm the port and ID before editing. Live listening is off."
                   "\nMoving this folder requires a new configuration.\n\n" + json);
        copy_.setEnabled (true);
        copy_.onClick = [this, json] {
            juce::SystemClipboard::copyTextToClipboard (json);
            copy_.setButtonText ("COPIED");
        };
    }

    void paint (juce::Graphics& g) override { g.fillAll (kPageBg); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (18);
        title_.setBounds (area.removeFromTop (32));
        auto row = area.removeFromBottom (40).reduced (0, 6);
        back_.setBounds (row.removeFromRight (82));
        copy_.setBounds (row.removeFromLeft (160));
        preview_.setBounds (area);
    }

    static juce::String makeConfig (const juce::String& script, const juce::String& xdg)
    {
        juce::var args (juce::Array<juce::var> {});
        for (auto* option : { "-I", "-B", "-X", "utf8" }) args.append (option);
        args.append (script);
        juce::var env (new juce::DynamicObject());
        env.getDynamicObject()->setProperty ("ERRASYNTH_PROFILE", "sound");
        env.getDynamicObject()->setProperty ("ERRASYNTH_HEARING", "0");
        env.getDynamicObject()->setProperty ("XDG_CONFIG_HOME", xdg.startsWithChar ('/') ? xdg : juce::String());
        juce::var server (new juce::DynamicObject());
        server.getDynamicObject()->setProperty ("command", "/usr/bin/python3");
        server.getDynamicObject()->setProperty ("args", args);
        server.getDynamicObject()->setProperty ("env", env);
        juce::var servers (new juce::DynamicObject());
        servers.getDynamicObject()->setProperty ("errasynth", server);
        juce::var config (new juce::DynamicObject());
        config.getDynamicObject()->setProperty ("mcpServers", servers);
        return juce::JSON::toString (config);
    }

private:
    void explain (const juce::String& text) { preview_.setText (text, false); }
    juce::Label title_;
    juce::TextEditor preview_;
    juce::TextButton copy_ { "COPY MCP CONFIG" }, back_ { "BACK" };
};
}
