#pragma once
#include <JuceHeader.h>
#include "ErraSynthTheme.h"
#include "UiSettings.h"
#include "../ControlServer.h"

namespace osui
{
#if JUCE_MAC
// This build includes the local control endpoint, not a desktop bridge.
class AgentPanel final : public juce::Component
{
public:
    explicit AgentPanel (ControlServer* server)
    {
        setOpaque (true);
        addAndMakeVisible (back_);
        back_.onClick = [this] { setVisible (false); };
        addAndMakeVisible (guide_);
        guide_.setMultiLine (true, true);
        guide_.setReadOnly (true);
        guide_.setFont (osui::labelFont (15.f));
        guide_.setColour (juce::TextEditor::backgroundColourId, osui::kFieldBg);
        guide_.setColour (juce::TextEditor::textColourId, osui::kBodyText);
        const auto port = server ? server->getPort() : 0;
        juce::String text ("EXTERNAL AGENT   /   macOS\n\n");
        if (port > 0)
            text << "Local control   127.0.0.1:" << port << "\n";
        else
            text << "Local control is offline. Check the control port in Settings.\n";
        text << "\nThis test build has no packaged bridge. For the Python tools, open Terminal in "
                "the ErraSynth source folder containing tools/. Run\n\n"
                "python3 -B tools/errasynth.py instances\n\n"
                "Match the port to this window before choosing an instance. Restarting may change it. "
                "A sandboxed host can keep discovery files in its own container. "
                "If the list is empty, try Standalone under the same account.\n\n"
                "For an MCP host, use python3 with the absolute path to tools/errasynth_mcp.py as one argument. "
                "The host starts it over stdio. Offline draft generation is unavailable on macOS. Keep instance files and credentials private.";
        guide_.setText (text, false);
        guide_.setCaretPosition (0);
    }

    void paint (juce::Graphics& g) override { g.fillAll (osui::kPageBg); }
    void resized() override
    {
        auto box = getLocalBounds().reduced (20);
        back_.setBounds (box.removeFromTop (30).removeFromRight (110));
        box.removeFromTop (10);
        guide_.setBounds (box);
    }
private:
    juce::TextButton back_ { "BACK" };
    juce::TextEditor guide_;
};
#else
// A stdio server starts on demand in the MCP host. Only the explicit
// connection test starts a short-lived child from the synth.
class AgentPanel final : public juce::Component, private juce::Timer
{
public:
    explicit AgentPanel (ControlServer* server)
        : port_ (server ? server->getPort() : 0), id_ (server ? server->instanceId() : juce::String()),
          root_ (locate())
    {
        setOpaque (true);
        addAndMakeVisible (title_);
        title_.setText ("EXTERNAL AGENT   /   ErraSynth Bridge", juce::dontSendNotification);
        title_.setFont (osui::labelFont (18.f));
        title_.setColour (juce::Label::textColourId, osui::kHeadingText);
        for (auto* l : { &state_, &hint_, &result_ })
        {
            addAndMakeVisible (*l);
            l->setFont (osui::labelFont (13.f));
            l->setColour (juce::Label::textColourId, osui::kBodyText);
        }
        for (auto* b : { &prompt_, &copy_, &test_, &guide_, &skill_, &back_ })
        {
            addAndMakeVisible (*b);
            b->setColour (juce::TextButton::buttonColourId, osui::kFieldBg);
            b->setColour (juce::TextButton::textColourOffId, osui::kHeadingText);
        }
        prompt_.setColour (juce::TextButton::buttonColourId, osui::kAccentVoice.base);
        prompt_.setColour (juce::TextButton::textColourOffId, osui::kPageBg);
        addAndMakeVisible (hearing_);
        hearing_.setColour (juce::ToggleButton::textColourId, osui::kBodyText);
        addAndMakeVisible (text_);
        text_.setMultiLine (true, true);
        text_.setBorder ({ 10, 12, 10, 12 });
        text_.setReadOnly (true);
        text_.setFont (osui::labelFont (14.f));
        text_.setColour (juce::TextEditor::backgroundColourId, osui::kFieldBg);
        text_.setColour (juce::TextEditor::textColourId, osui::kBodyText);
        text_.setColour (juce::TextEditor::outlineColourId, osui::kBorder);
        const bool installed = root_ != juce::File() && executable().existsAsFile();
        state_.setText ((port_ > 0 ? "Control online   127.0.0.1:" + juce::String (port_)
                                  : juce::String ("Control offline"))
                        + (installed ? "     /     Bridge installed" : "     /     Bridge missing"),
                        juce::dontSendNotification);
        if (installed && port_ > 0) state_.setColour (juce::Label::textColourId, osui::kAccentVoice.base);
        hint_.setText ("Local agent prompt requires no API key or MCP setup.", juce::dontSendNotification);
        prompt_.setEnabled (installed && port_ > 0);
        prompt_.onClick = [this] {
            showPrompt();
            juce::SystemClipboard::copyTextToClipboard (handoff());
            message ("Prompt copied. Copy again after restarting this instance.");
        };
        copy_.setEnabled (installed);
        test_.setEnabled (installed && port_ > 0);
        skill_.setEnabled (installed && skillFile().existsAsFile());
        guide_.setEnabled (installed && guideFile().existsAsFile());
        hearing_.setEnabled (installed);
        back_.onClick = [this] { setVisible (false); };
        copy_.onClick = [this] {
            juce::SystemClipboard::copyTextToClipboard (config());
            showConfig();
            message ("Copied MCP server configuration. Merge the errasynth entry with existing servers.");
        };
        hearing_.onClick = [this] { showConfig(); };
        guide_.onClick = [this] {
            if (showingGuide_) { showConfig(); return; }
            text_.setText (guideFile().loadFileAsString(), false);
            text_.setCaretPosition (0);
            showingGuide_ = true;
            resized();
            repaint();
            guide_.setButtonText ("VIEW CONFIG");
        };
        skill_.onClick = [this] { exportSkill(); };
        test_.onClick = [this] {
            if (! check_.start (juce::StringArray { executable().getFullPathName(), "--check",
                                                   juce::String (port_) }))
            { message ("Could not launch the bridge. Repair the installation."); return; }
            test_.setEnabled (false);
            message ("Testing this instance without modifying the patch...");
            ticks_ = 0;
            startTimer (100);
        };
        if (installed && port_ > 0) showPrompt();
        else if (installed) showConfig();
        else text_.setText ("Install ErraSynth Agent Bridge using the Windows synth installer.\n"
                            "For portable use, keep AgentBridge beside the standalone app.", false);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (osui::kPageBg);
        if (levels_.isEmpty()) return;
        const char* names[] = { "01    VERIFY", "02    MEASURE", "03    AUDITION" };
        const char* details[] = { "Oscillator, keyframes and modulation routes",
                                  "Compare offline notes at fixed pitch and velocity",
                                  "Listen or share live WAV audio with a compatible model" };
        auto row = levels_;
        for (int i = 0; i < 3; ++i)
        {
            auto box = row.removeFromLeft (levels_.getWidth() / 3).reduced (3, 0);
            g.setColour (osui::kFieldBg);
            g.fillRoundedRectangle (box.toFloat(), 5.f);
            box.reduce (14, 10);
            g.setColour (osui::kAccentVoice.base);
            g.setFont (osui::labelFont (14.f));
            g.drawText (names[i], box.removeFromTop (24), juce::Justification::centredLeft);
            g.setColour (osui::kBodyText);
            g.setFont (osui::labelFont (14.f));
            g.drawFittedText (details[i], box, juce::Justification::centredLeft, 3);
        }
    }
    void resized() override
    {
        auto body = getLocalBounds().reduced (24);
        auto top = body.removeFromTop (32);
        back_.setBounds (top.removeFromRight (110));
        title_.setBounds (top);
        body.removeFromTop (10);
        state_.setBounds (body.removeFromTop (24));
        hint_.setBounds (body.removeFromTop (24));
        hearing_.setBounds (body.removeFromTop (28));
        body.removeFromTop (10);
        auto row = body.removeFromTop (32);
        int width = row.getWidth() / 5;
        for (auto* button : { &prompt_, &copy_, &test_, &guide_, &skill_ })
            button->setBounds (row.removeFromLeft (width).reduced (3, 0));
        result_.setBounds (body.removeFromTop (36));
        levels_ = {};
        if (! showingGuide_ && body.getHeight() >= 360)
        {
            levels_ = body.removeFromBottom (98);
            body.removeFromBottom (16);
        }
        text_.setBounds (body);
    }

private:
    static juce::File locate()
    {
        auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        auto dir = exe.getSiblingFile ("AgentBridge");
        if (dir.getChildFile ("ErraSynthBridge.exe").existsAsFile()) return dir;
       #if JUCE_WINDOWS
        for (auto hive : { "HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE" })
        {
            auto path = juce::WindowsRegistry::getValue (
                juce::String (hive) + "\\Software\\ErraSynth\\AgentBridge", {});
            if (juce::File::isAbsolutePath (path)
                && juce::File (path).getChildFile ("ErraSynthBridge.exe").existsAsFile())
                return juce::File (path);
        }
       #endif
        return {};
    }
    juce::File executable() const { return root_.getChildFile ("ErraSynthBridge.exe"); }
    juce::File guideFile() const { return root_.getChildFile ("docs/AGENT_QUICKSTART_ZH.md"); }
    juce::File skillFile() const { return root_.getChildFile ("errasynth/SKILL.md"); }
    juce::String config() const
    {
        auto env = new juce::DynamicObject();
        env->setProperty ("ERRASYNTH_PROFILE", "sound");
        env->setProperty ("ERRASYNTH_HEARING", hearing_.getToggleState() ? "1" : "0");
        auto server = new juce::DynamicObject();
        server->setProperty ("command", executable().getFullPathName());
        server->setProperty ("env", juce::var (env));
        auto servers = new juce::DynamicObject();
        servers->setProperty ("errasynth", juce::var (server));
        auto root = new juce::DynamicObject();
        root->setProperty ("mcpServers", juce::var (servers));
        return juce::JSON::toString (juce::var (root));
    }
    juce::String handoff() const
    {
        const auto exe = executable().getFullPathName().replace ("'", "''");
        const auto target = juce::String (port_) + " " + id_;
        const auto command = "& '" + exe + "' --session " + target;
        if (! UiSettings::get().factLanguage().equalsIgnoreCase ("zh"))
            return "Use ErraSynth Agent Bridge for this instance. Start read-only. Check pluginKind. For effect, inspect effectChain and use host audio. "
                   "Run this local PowerShell command to discover its tools:\n\n" + command
                + "\n\nOr use a connected ErraSynth MCP server with get_status(instance=\"port:" + juce::String (port_)
                + "\") and verify instanceId equals " + id_
                + ". If the instance changed, stop and ask for a fresh prompt. If neither route works, "
                  "ask me to connect using COPY MCP CONFIG. No DAW launch, source checkout or global changes. "
                  "Preserve my work. Only edit as requested. Without a task, just report the connection and capabilities. "
                  "Distinguish measurements from listening. Reply in my language.\n\nMy request: ";
        const auto utf8 = [] (const char* s) { return juce::String::fromUTF8 (s); };
        return utf8 ("请通过 ErraSynth Agent Bridge 连接当前实例。先只读检查 pluginKind。若为 effect，读取 effectChain，使用宿主输入音频。"
                     "无需打开 DAW、查找源码、安装插件或修改全局设置。\n\n"
                     "在本机 PowerShell 运行以下命令，读取当前实例、工具和用法：\n") + command
            + utf8 ("\n\n若已连接 ErraSynth MCP，也可用 get_status(instance=\"port:") + juce::String (port_)
            + utf8 ("\") 核对 instanceId 必须等于 ") + id_
            + utf8 ("。若实例已变更，请停止并让我重新复制提示。"
                    "如无法运行本地命令且未接入 MCP，请告诉我用 COPY MCP CONFIG 接入。"
                    "只执行我明确要求的任务，保留原预设和工程。没有具体任务时仅报告连接状态和可以做什么。"
                    "没有读取音频时请区分测量和听感。\n\n我的需求：");
    }

    void showPrompt()
    {
        showingGuide_ = false;
        guide_.setButtonText ("VIEW GUIDE");
        text_.setText (handoff(), false);
        text_.setCaretPosition (0);
        message ("Paste into your agent with a sound request.");
        if (getWidth() > 0) resized();
        repaint();
    }

    void showConfig()
    {
        showingGuide_ = false;
        if (getWidth() > 0) resized();
        repaint();
        guide_.setButtonText ("VIEW GUIDE");
        text_.setText (config(), false);
        message (hearing_.getToggleState() ? "Level 3 adds live WAV capture. Enable only for models that can read audio."
                                           : "Levels 1 + 2   /   Verify changes and measure offline audio. Listening is off.");
    }
    void message (const juce::String& s) { result_.setText (s, juce::dontSendNotification); }
    void timerCallback() override
    {
        const bool running = check_.isRunning();
        if (running && ++ticks_ < 120) return;
        stopTimer();
        if (running) check_.kill();
        test_.setEnabled (true);
        message (running ? "Test timed out." : check_.getExitCode() == 0
                 ? "Bridge reached this instance. Connect your MCP host separately."
                 : "Bridge could not verify this instance. Check the port and installation.");
    }
    void exportSkill()
    {
        chooser_ = std::make_unique<juce::FileChooser> ("Choose parent folder for errasynth/SKILL.md",
            juce::File::getSpecialLocation (juce::File::userDocumentsDirectory));
        chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
            [safe = juce::Component::SafePointer<AgentPanel> (this)] (const juce::FileChooser& fc) {
                if (! safe || ! fc.getResult().isDirectory()) return;
                auto dest = fc.getResult().getChildFile ("errasynth/SKILL.md");
                if (dest.exists()) { safe->message ("SKILL.md exists. Choose another folder."); return; }
                bool ok = dest.getParentDirectory().createDirectory().wasOk() && safe->skillFile().copyFileTo (dest);
                safe->message (ok ? "Exported " + dest.getFullPathName() : juce::String ("Skill export failed."));
            });
    }
    juce::Rectangle<int> levels_;
    int port_, ticks_ = 0;
    bool showingGuide_ = false;
    const juce::String id_;
    juce::File root_;
    juce::Label title_, state_, hint_, result_;
    juce::TextEditor text_;
    juce::TextButton prompt_ { "COPY PROMPT" }, copy_ { "COPY MCP CONFIG" }, test_ { "TEST CONNECTION" }, guide_ { "VIEW GUIDE" },
                     skill_ { "EXPORT SKILL" }, back_ { "BACK" };
    juce::ToggleButton hearing_ { "Audio-capable model   /   enable live WAV capture in copied configuration" };
    juce::ChildProcess check_;
    std::unique_ptr<juce::FileChooser> chooser_;
};
#endif
}
