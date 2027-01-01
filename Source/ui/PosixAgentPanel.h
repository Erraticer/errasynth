#pragma once
#include <JuceHeader.h>
#include "ErraSynthTheme.h"
#include "UiSettings.h"
#include "../ControlServer.h"

// The desktop client decides whether to run Python. A plug-in never executes or
// registers scripts found in its resource directory, nor does it search a DAW.
namespace osui::posixagent
{
inline juce::File resources (const juce::File& modules)
{
    if (modules == juce::File() || modules.getFileName() != "Modules") return {};
    auto dir = modules.getParentDirectory();
    // The processor resolves the loaded module, not the host executable.
    // A bundle can report either Contents/MacOS/Modules, Contents/<arch>/Modules
    // or Contents/Resources/Modules. Standalone Linux keeps Modules by the binary.
    if (dir.getParentDirectory().getFileName() == "Contents")
        dir = dir.getSiblingFile ("Resources");
    return dir.getChildFile ("AgentBridge");
}

inline bool complete (const juce::File& folder)
{
    if (! folder.isDirectory() || folder.isSymbolicLink()) return false;
    for (auto* rel : { "tools/errasynth_mcp.py", "tools/errasynth_client.py", "tools/agent_feedback.py",
                       "tools/agent_draft.py", "docs/AGENT_QUICKSTART_ZH.md" })
    {
        const auto sub = folder.getChildFile (rel);
        if (sub.getParentDirectory().isSymbolicLink() || sub.isSymbolicLink()
            || ! sub.existsAsFile() || sub.getSize() == 0) return false;
    }
    return true;
}

inline juce::String python()
{
   #if JUCE_MAC
    for (auto* location : { "/opt/homebrew/bin/python3", "/usr/local/bin/python3", "/usr/bin/python3" })
   #else
    for (auto* location : { "/usr/bin/python3", "/usr/local/bin/python3" })
   #endif
        if (juce::File (location).existsAsFile()) return location;
    return {};
}

inline bool safePath (const juce::String& path)
{
    if (! path.startsWithChar ('/')) return false;
    for (auto p = path.getCharPointer(); ! p.isEmpty();)
    {
        auto c = p.getAndAdvance();
        if (c < 32 || c == 127) return false;
    }
    return true;
}

inline juce::String quote (const juce::String& value)
{
    return "'" + value.replace ("'", "'\\''") + "'";
}

struct Target
{
    int port = 0;
    juce::String id, interpreter, script, xdg;

    bool valid() const
    {
        return port > 0 && port <= 65535 && id.length() == 32
            && id.containsOnly ("0123456789abcdefABCDEF");
    }

    bool runnable() const
    {
        return valid() && safePath (interpreter) && safePath (script) && (xdg.isEmpty() || safePath (xdg));
    }

    juce::String command() const
    {
        if (! runnable()) return {};
        const auto prefix = xdg.isEmpty() ? juce::String() : "XDG_CONFIG_HOME=" + quote (xdg) + " ";
        return prefix + quote (interpreter) + " -I -B -X utf8 " + quote (script)
             + " --session " + juce::String (port) + " " + id;
    }

    juce::String config() const
    {
        if (! runnable()) return {};
        auto env = new juce::DynamicObject();
        env->setProperty ("ERRASYNTH_PROFILE", "sound");
        env->setProperty ("ERRASYNTH_HEARING", "0");
        if (xdg.isNotEmpty()) env->setProperty ("XDG_CONFIG_HOME", xdg);
        auto server = new juce::DynamicObject();
        server->setProperty ("command", interpreter);
        server->setProperty ("args", juce::Array<juce::var> { "-I", "-B", "-X", "utf8", script });
        server->setProperty ("env", juce::var (env));
        auto servers = new juce::DynamicObject();
        servers->setProperty ("errasynth", juce::var (server));
        auto root = new juce::DynamicObject();
        root->setProperty ("mcpServers", juce::var (servers));
        return juce::JSON::toString (juce::var (root));
    }

    juce::String prompt (bool zh) const
    {
        if (! valid()) return {};
        auto t = [zh] (const char* en, const char* cn) { return juce::String::fromUTF8 (zh ? cn : en); };
        const auto mcp = "get_status(instance=\"port:" + juce::String (port) + "\")";
        juce::String text;
        if (runnable())
            text = t ("Run this read-only check on the computer running ErraSynth, under the same user account.",
                      "请用运行 ErraSynth 的本机账户执行以下只读检查。")
                 + "\n\n" + command() + "\n\n"
                 + t ("Only if you cannot run local commands and have a local ErraSynth MCP connection, use ",
                      "仅当不能运行本机命令且已有本机 ErraSynth MCP 连接时，调用 ");
        else
            text = t ("Use the existing local ErraSynth MCP connection. If unavailable, stop. Call ",
                      "请使用现有的本机 ErraSynth MCP 连接。尚未接入时请停止。调用 ");
        return text + mcp + t (". Verify instanceId equals ", "。核对 instanceId 等于 ") + id + ".\n"
             + t ("Check pluginKind and version. Stop if the ID differs or the target is unreachable. "
                  "Do not switch instances, install anything or edit a project without my request. "
                  "For effects use host audio. Report connection details only unless asked to edit.\n\nMy request: ",
                  "请核对插件类型 pluginKind 和版本。实例 ID 不一致或无响应时停止，不换端口或实例。"
                  "不要安装软件或擅自修改预设及工程。效果器使用宿主输入。没有具体任务时只报告连接状态。\n\n我的需求：");
    }
};

class Panel final : public juce::Component
{
public:
    Panel (ControlServer* server, const juce::File& modules)
        : server_ (server), folder_ (resources (modules)), target_ (resolve())
    {
        setOpaque (true);
        for (auto* label : { &title_, &state_, &hint_, &result_ })
        {
            addAndMakeVisible (*label);
            label->setFont (osui::labelFont (label == &title_ ? 18.f : 13.f));
            label->setColour (juce::Label::textColourId, osui::kBodyText);
        }
        title_.setText ("EXTERNAL AGENT   /   ErraSynth", juce::dontSendNotification);
        for (auto* b : { &copy_, &config_, &back_ })
        {
            addAndMakeVisible (*b);
            b->setColour (juce::TextButton::buttonColourId, osui::kFieldBg);
            b->setColour (juce::TextButton::textColourOffId, osui::kHeadingText);
        }
        copy_.setColour (juce::TextButton::buttonColourId, osui::kAccentVoice.base);
        copy_.setColour (juce::TextButton::textColourOffId, osui::kPageBg);
        addAndMakeVisible (text_);
        text_.setReadOnly (true);
        text_.setMultiLine (true, true);
        text_.setFont (osui::labelFont (14.f));
        text_.setBorder ({ 10, 12, 10, 12 });
        text_.setColour (juce::TextEditor::backgroundColourId, osui::kFieldBg);
        text_.setColour (juce::TextEditor::textColourId, osui::kBodyText);
        text_.setColour (juce::TextEditor::outlineColourId, osui::kBorder);
        back_.onClick = [this] { setVisible (false); };
        copy_.onClick = [this] { copy (false); };
        config_.onClick = [this] { copy (true); };
        copy_.setEnabled (target_.valid());
        config_.setEnabled (target_.runnable());
        auto status = target_.valid() ? "127.0.0.1:" + juce::String (target_.port)
                                      : tr ("Not listening", "未监听");
       #if ERRA_FX_ONLY
        status += "    /    effect";
       #else
        status += "    /    instrument";
       #endif
        status += target_.runnable() ? "    /    Python Bridge" : "    /    MCP";
        state_.setText (status, juce::dontSendNotification);
        state_.setColour (juce::Label::textColourId, osui::kAccentVoice.base);
        auto hint = tr ("Copy the prompt for a local assistant, or review the configuration for an MCP client. Requires Python 3.",
                        "复制提示给本机助手，或核对配置后接入 MCP 客户端。需要可用的 Python 3。");
        if (! target_.valid())
            hint = tr ("Control unavailable. Reopen the plug-in and try again.",
                       "本机控制暂不可用。请保存工程后重新打开插件。");
        else if (! target_.runnable())
            hint = tr ("Use an existing local MCP connection. Check the instrument's AgentBridge folder and Python 3.",
                       "可使用已有的本机 MCP 连接。请检查乐器包中的 AgentBridge 和本机 Python 3。");
        hint_.setText (hint, juce::dontSendNotification);
        text_.setText (target_.prompt (zh_), false);
        text_.setCaretPosition (0);
    }

    bool bridgeLocationChanged() const
    {
        auto now = resolve();
        return now.id != target_.id || now.port != target_.port || now.script != target_.script
            || now.interpreter != target_.interpreter || now.xdg != target_.xdg;
    }

    void paint (juce::Graphics& g) override { g.fillAll (osui::kPageBg); }
    void resized() override
    {
        auto area = getLocalBounds().reduced (24);
        auto row = area.removeFromTop (32);
        back_.setBounds (row.removeFromRight (100));
        title_.setBounds (row);
        area.removeFromTop (10);
        state_.setBounds (area.removeFromTop (24));
        hint_.setBounds (area.removeFromTop (46));
        row = area.removeFromTop (34);
        copy_.setBounds (row.removeFromLeft (juce::jmin (190, row.getWidth() / 2)).reduced (3, 0));
        config_.setBounds (row.removeFromLeft (190).reduced (3, 0));
        result_.setBounds (area.removeFromTop (42));
        text_.setBounds (area);
    }

private:
    juce::String tr (const char* en, const char* cn) const { return juce::String::fromUTF8 (zh_ ? cn : en); }
    Target resolve() const
    {
        Target target;
        if (! server_) return target;
        target.port = server_->getPort();
        target.id = server_->instanceId();
        if (complete (folder_))
        {
            target.script = folder_.getChildFile ("tools/errasynth_mcp.py").getFullPathName();
            target.interpreter = python();
           #if JUCE_LINUX
            target.xdg = juce::SystemStats::getEnvironmentVariable ("XDG_CONFIG_HOME", {});
           #endif
        }
        return target;
    }

    void copy (bool asConfig)
    {
        if (bridgeLocationChanged())
        {
            result_.setText (tr ("Instance or files changed. Reopen External Agent.",
                                 "实例或文件已变化，请重新打开 External Agent。"), juce::dontSendNotification);
            return;
        }
        const auto value = asConfig ? target_.config() : target_.prompt (zh_);
        if (value.isEmpty()) return;
        text_.setText (value, false);
        text_.setCaretPosition (0);
        juce::SystemClipboard::copyTextToClipboard (value);
        result_.setText (asConfig
            ? tr ("Merge into your local MCP client. Reconnect and verify the instance with COPY PROMPT.",
                  "把配置合并到本机 MCP 客户端。重连后用 COPY PROMPT 核对目标实例。")
            : tr ("Paste into your local assistant. Ask it to verify the instance before editing.",
                  "请粘贴给本机助手，先确认实例再编辑。"), juce::dontSendNotification);
    }

    ControlServer* server_;
    juce::File folder_;
    const Target target_;
    const bool zh_ = UiSettings::get().factLanguage().equalsIgnoreCase ("zh");
    juce::Label title_, state_, hint_, result_;
    juce::TextEditor text_;
    juce::TextButton copy_ { "COPY PROMPT" }, config_ { "COPY MCP CONFIG" }, back_ { "BACK" };
};
} // namespace osui::posixagent
