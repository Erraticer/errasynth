#pragma once
#include <JuceHeader.h>
#include "ErraSynthTheme.h"
#include "UiSettings.h"
#include "AgentCheck.h"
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

inline bool complete (const juce::File& folder, juce::String* revision = nullptr)
{
    if (! folder.isDirectory() || folder.isSymbolicLink()) return false;
    for (auto* rel : { "tools/errasynth_mcp.py", "tools/errasynth_client.py", "tools/agent_feedback.py",
                       "tools/agent_draft.py", "docs/AGENT_QUICKSTART_ZH.md" })
    {
        const auto sub = folder.getChildFile (rel);
        if (sub.getParentDirectory().isSymbolicLink() || sub.isSymbolicLink()
            || ! sub.existsAsFile() || sub.getSize() == 0) return false;
        if (revision != nullptr)
            *revision << sub.getSize() << "/" << sub.getLastModificationTime().toMilliseconds() << " ";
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
        if (c < 32 || (c >= 127 && c <= 159) || (c >= 0x2028 && c <= 0x202e)
            || (c >= 0x2066 && c <= 0x2069)) return false;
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
    juce::String revision {};

    bool listening() const { return port > 0 && port <= 65535; }

    bool same (const Target& other) const
    {
        return port == other.port && id == other.id && interpreter == other.interpreter
            && script == other.script && xdg == other.xdg && revision == other.revision;
    }

    bool valid() const
    {
        return listening() && id.length() == 32
            && id.containsOnly ("0123456789abcdefABCDEF");
    }

    bool runnable() const
    {
        return valid() && safePath (interpreter) && safePath (script) && (xdg.isEmpty() || safePath (xdg));
    }

    agentcheck::Stage stage() const
    {
        using agentcheck::Stage;
        if (! listening()) return Stage::offline;
        if (! valid()) return Stage::noIdentity;
        if (runnable()) return Stage::posixReady;
       #if ERRA_FX_ONLY
        return Stage::posixMcp;
       #else
        if (script.isEmpty()) return Stage::posixBridge;
        if (! safePath (interpreter)) return Stage::posixPython;
        // An unsuitable script path or XDG root precludes even a local command.
        return Stage::posixMcp;
       #endif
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
        auto t = [zh] (const char* en, const char* cn) { return agentcheck::text (zh, en, cn); };
        const auto address = "port:" + juce::String (port);
        const auto mcp = "get_status(instance=\"" + address + "\")";
        juce::String text = t ("Only on the same computer and user account as this plug-in. Check this instance read-only.\n",
                               "仅限这台电脑上与插件相同的账户。请先只读核对此实例。\n");
        if (runnable())
            text << "\n" << command() << " get_status\n\n"
                 << t ("On error or timeout, stop. Only if you cannot run local commands and already have local ErraSynth MCP, use ",
                       "若命令报错或超时请停止。仅在无法执行本机命令且已接入本机 ErraSynth MCP 时才调用 ");
        else
            text << t ("Use an existing local ErraSynth MCP connection only. If unavailable, stop. Call ",
                       "仅使用已接入的本机 ErraSynth MCP。尚未接入时请停止。调用 ");
        text << mcp << ".\n" << t ("Require an exact match for all four fields.", "以下四项必须全部一致。")
             << "\ntarget = " << address << "\ninstanceId = " << id
            #if ERRA_FX_ONLY
             << "\npluginKind = effect"
            #else
             << "\npluginKind = instrument"
            #endif
             << "\nversion = " << ERRA_VERSION << "\n\n";
        if (runnable())
            text << t ("For requested CLI edits, reuse the exact command through the ID. ",
                       "若我明确要求用命令修改，请沿用原命令到实例 ID 为止的完整前缀。");
        return text + t ("Only for requested MCP edits, find exactly one matching target and instanceId in list_instances. "
                         "Use that row's editTarget unchanged as instance. Stop on a missing, changed or ambiguous target. "
                         "Ask for a fresh COPY PROMPT. Never switch instances or install software. "
                         "Report only the result, without paths, identifiers or raw output. Do not edit unless requested.\n\nMy request: ",
                         "只有当我明确要求用 MCP 修改时，才在 list_instances 中找出 target 和 instanceId 均匹配的唯一一项，"
                         "将其 editTarget 原样作为 instance。信息缺失、目标已变或有歧义时停止并请我重新点 COPY PROMPT。"
                         "不要换实例或安装软件。只报告结果，不要附路径、标识或原始输出。未经明确要求不要修改。\n\n我的需求：");
    }
};

// Read files only on explicit actions, when re-opening the page, and while a
// private preview is visible. Never run Python to infer its version or verify
// the connection. A test runtime can supply a closed, in-memory boundary.
struct Desktop
{
    using Server = ControlServer;
    static bool chinese() { return UiSettings::get().factLanguage().equalsIgnoreCase ("zh"); }
    static bool visible (const juce::Component& c) { return c.isShowing(); }

    static Target read (Server* server, const juce::File& folder)
    {
        Target t;
        if (! server) return t;
        t.port = server->getPort();
        t.id = server->instanceId();
        t.interpreter = python();
        if (complete (folder, &t.revision))
        {
            t.script = folder.getChildFile ("tools/errasynth_mcp.py").getFullPathName();
           #if JUCE_LINUX
            t.xdg = juce::SystemStats::getEnvironmentVariable ("XDG_CONFIG_HOME", {});
           #endif
        }
        return t;
    }

    static bool requestCopy (const juce::String& data)
    {
        // JUCE reports no result on these platforms. Never read back the
        // clipboard. Leave the exact text available for manual copying.
        if (data.isEmpty() || ! juce::MessageManager::getInstance()->isThisTheMessageThread()) return false;
        juce::SystemClipboard::copyTextToClipboard (data);
        return true;
    }
};

template <class Runtime>
class PanelView final : public juce::Component, private juce::Timer
{
    using Stage = agentcheck::Stage;
    using Server = typename Runtime::Server;

    // Recheck before a manual copy too, including a menu opened on an old ID.
    struct Preview final : juce::TextEditor
    {
        std::function<bool()> current;
        bool keyPressed (const juce::KeyPress& key) override
        {
            return ! current() || juce::TextEditor::keyPressed (key);
        }
        void performPopupMenuAction (int id) override
        {
            if (current()) juce::TextEditor::performPopupMenuAction (id);
        }
    };

public:
    PanelView (Server* server, const juce::File& modules)
        : server_ (server), folder_ (resources (modules)), target_ (Runtime::read (server_, folder_)),
          zh_ (Runtime::chinese()), stage_ (target_.stage())
    {
        setOpaque (true);
        for (auto* label : { &title_, &state_, &files_, &external_, &hint_, &result_ })
        {
            addAndMakeVisible (*label);
            label->setFont (osui::labelFont (label == &title_ ? 17.f : 13.f));
            label->setColour (juce::Label::textColourId, osui::kBodyText);
        }
        title_.setColour (juce::Label::textColourId, osui::kHeadingText);
        for (auto* l : { &state_, &files_, &external_ })
        {
            l->setJustificationType (juce::Justification::centred);
            l->setColour (juce::Label::backgroundColourId, osui::kFieldBg);
        }
        state_.setComponentID ("agentListener");
        files_.setComponentID ("agentLocalCheck");
        external_.setComponentID ("agentExternal");
        hint_.setComponentID ("agentNextStep");
        result_.setComponentID ("agentResult");
        report_.setComponentID ("agentSupportSummary");
        for (auto* b : { &copy_, &config_, &report_, &back_ })
        {
            addAndMakeVisible (*b);
            b->setWantsKeyboardFocus (true);
            b->setColour (juce::TextButton::buttonColourId, osui::kFieldBg);
            b->setColour (juce::TextButton::textColourOffId, osui::kHeadingText);
        }
        report_.setButtonText (tr ("COPY SUPPORT SUMMARY", "复制排查摘要"));
        back_.setButtonText (tr ("BACK", "返回"));
        copy_.setColour (juce::TextButton::buttonColourId, osui::kAccentVoice.base);
        copy_.setColour (juce::TextButton::textColourOffId, osui::kPageBg);
        addAndMakeVisible (text_);
        text_.setReadOnly (true);
        text_.setMultiLine (true, true);
        text_.setFont (osui::labelFont (14.f));
        text_.setBorder ({ 8, 10, 8, 10 });
        text_.setColour (juce::TextEditor::backgroundColourId, osui::kFieldBg);
        text_.setColour (juce::TextEditor::textColourId, osui::kBodyText);
        text_.setColour (juce::TextEditor::outlineColourId, osui::kBorder);
        text_.current = [this] { return ! private_ || (Runtime::visible (*this) && currentPage()); };
        back_.onClick = [this] { setVisible (false); };
        copy_.onClick = [this] { copyPrivate (false); };
        config_.onClick = [this] { copyPrivate (true); };
        report_.onClick = [this] { copySummary(); };
        showGuide();
    }

    bool bridgeLocationChanged() const
    {
        return stage_ == Stage::changed || zh_ != Runtime::chinese()
            || ! target_.same (Runtime::read (server_, folder_));
    }

    void visibilityChanged() override
    {
        if (isVisible())
        {
            if (currentPage()) showGuide();
        }
        else
        {
            showText ({});
            result_.setText ({}, juce::dontSendNotification);
        }
    }

    void paint (juce::Graphics& g) override { g.fillAll (osui::kPageBg); }

    void resized() override
    {
        const bool small = getWidth() < 540 || getHeight() < 440;
        auto body = getLocalBounds().reduced (small ? 8 : getWidth() < 760 ? 14 : 22);
        const int w = body.getWidth();
        const bool stack = w < 550;
        auto row = body.removeFromTop (small ? 26 : 32);
        back_.setBounds (row.removeFromRight (small ? 68 : 100));
        title_.setBounds (row);
        body.removeFromTop (small ? 4 : 10);
        if (stack)
        {
            for (auto* l : { &state_, &files_, &external_ })
                l->setBounds (body.removeFromTop (20).reduced (0, 1));
        }
        else
        {
            row = body.removeFromTop (small ? 26 : 32);
            state_.setBounds (row.removeFromLeft (w / 4).reduced (2, 0));
            external_.setBounds (row.removeFromRight (w * 3 / 10).reduced (2, 0));
            files_.setBounds (row.reduced (2, 0));
        }
        hint_.setBounds (body.removeFromTop (w < 400 ? 45 : w < 730 ? 36 : 32));
        const auto height = small ? 29 : 34;
        row = body.removeFromTop (height);
        if (stack)
            report_.setBounds (body.removeFromTop (height + 3).withTrimmedTop (3).reduced (2, 0));
        else
            report_.setBounds (row.removeFromRight (w * 38 / 100).reduced (2, 0));
        copy_.setBounds (row.removeFromLeft (row.getWidth() * 45 / 100).reduced (2, 0));
        config_.setBounds (row.reduced (2, 0));
        result_.setBounds (body.removeFromTop (w < 400 ? 45 : w < 730 ? 36 : 34));
        text_.setBounds (body);
    }

private:
    juce::String tr (const char* en, const char* cn) const { return agentcheck::text (zh_, en, cn); }

    void refresh()
    {
        const bool stale = stage_ == Stage::changed;
        copy_.setEnabled (! stale && target_.valid());
        config_.setEnabled (! stale && target_.runnable());
       #if ERRA_FX_ONLY
        const auto product = "ErraSynth FX";
       #else
        const auto product = "ErraSynth";
       #endif
        title_.setText (tr ("EXTERNAL AGENT", "外部助手") + "   /   " + product, juce::dontSendNotification);
        state_.setText (stale ? tr ("Target changed", "目标已变化") : target_.listening()
            ? tr ("Local listener on", "本机已监听") : tr ("Not listening", "本机未监听"), juce::dontSendNotification);
        auto files = target_.interpreter.isEmpty() ? tr ("Python missing", "未找到 Python 路径")
                                                  : tr ("Python path", "找到 Python 路径");
        files += target_.script.isEmpty() ? tr ("  /  Bridge missing", "  /  缺少 Bridge 文件")
                                          : tr ("  /  Bridge files", "  /  找到 Bridge 文件");
        files_.setText (stale ? tr ("Reopen this page", "请重新打开本页") : files, juce::dontSendNotification);
        external_.setText (tr ("Assistant unconfirmed", "外部助手待确认"), juce::dontSendNotification);
        hint_.setText (agentcheck::next (stage_, zh_), juce::dontSendNotification);
    }

    void showText (const juce::String& data, bool isPrivate = false)
    {
        private_ = isPrivate;
        if (isPrivate) startTimer (1000); else stopTimer();
        text_.setText (data, false);
        text_.setCaretPosition (0);
    }

    void showGuide()
    {
        stage_ = target_.stage();
        refresh();
        result_.setText (tr ("Keep prompts and MCP settings private. Share only the support summary.",
                             "提示和 MCP 配置仅限私下使用。求助时只分享排查摘要。"), juce::dontSendNotification);
        const auto intro = target_.runnable()
            ? tr ("COPY PROMPT    /    Use a local assistant on the same account. The path and files do not verify Python 3.10+ or a connection.",
                  "COPY PROMPT    /    仅交给本机同一账户的助手。找到文件不代表 Python 3.10 以上版本可用或已经连接。")
            : target_.valid()
            ? tr ("COPY PROMPT    /    Only for an existing local ErraSynth MCP connection on this account. If unavailable, stop.",
                  "COPY PROMPT    /    仅适用于本机同一账户已有的 ErraSynth MCP 连接。没有该连接时请停止。")
            : agentcheck::status (stage_, zh_);
        auto guide = intro;
        if (target_.runnable())
            guide += tr ("\n\nCOPY MCP CONFIG    /    Optional. If your assistant cannot run local commands, review and merge these settings in a local MCP client. Reconnect and use a fresh prompt.",
                         "\n\nCOPY MCP CONFIG    /    可选。仅在助手无法执行本机命令时，核对配置后合并到本机 MCP 客户端。重新连接，再复制新提示。");
        guide += tr ("\n\nAsk for a read-only check first. If the instance changes or a check fails, stop. Keep the intended window open and get a fresh prompt here.",
                     "\n\n先只读核对。实例已变更或检查失败时请停止。保留目标窗口，从这里重新获取提示。");
        showText (guide);
    }

    bool currentPage()
    {
        if (! bridgeLocationChanged()) return true;
        stage_ = Stage::changed;
        refresh();
        showText (agentcheck::next (stage_, zh_));
        result_.setText (tr ("Discard the old prompt. Do not switch instances.",
                             "弃用旧提示，不要切换实例。"), juce::dontSendNotification);
        return false;
    }

    void timerCallback() override
    {
        if (! Runtime::visible (*this)) { showText ({}); return; }
        currentPage();
    }

    void copyPrivate (bool config)
    {
        if (! Runtime::visible (*this) || ! currentPage()) return;
        const auto value = config ? target_.config() : target_.prompt (zh_);
        if (value.isEmpty()) return;
        showText (value, true);
        stage_ = target_.stage();
        refresh();
        result_.setText (config
            ? tr ("Private settings. Check the paste, merge locally, reconnect and get a new prompt.",
                  "私密配置。请核对粘贴内容，在本机合并配置并重连，再获取新提示。")
            : tr ("Private prompt. Check the paste or copy below. Ask for a read-only check first.",
                  "私密提示。请核对粘贴内容，必要时手动复制下文。先让助手只读核对。"), juce::dontSendNotification);
        if (! Runtime::requestCopy (value))
        {
            stage_ = Stage::posixCopyFailed;
            refresh();
            result_.setText (agentcheck::status (stage_, zh_), juce::dontSendNotification);
        }
    }

    void copySummary()
    {
        if (! Runtime::visible (*this)) return;
        currentPage();
        const auto data = agentcheck::summary (stage_, zh_);
        showText (data);
        result_.setText (tr ("Check the paste privately first. Share only these five lines. Copy below if needed.",
                             "先私下核对粘贴内容，只分享以下五行。必要时手动复制。"), juce::dontSendNotification);
        if (! Runtime::requestCopy (data))
            result_.setText (tr ("Copy failed. Select and copy only the five lines below.",
                                 "复制失败。请仅选中并复制以下五行。"), juce::dontSendNotification);
    }

    Server* server_;
    const juce::File folder_;
    const Target target_;
    const bool zh_;
    Stage stage_;
    bool private_ = false;
    juce::Label title_, state_, files_, external_, hint_, result_;
    Preview text_;
    juce::TextButton copy_ { "COPY PROMPT" }, config_ { "COPY MCP CONFIG" }, report_, back_;
};

using Panel = PanelView<Desktop>;
} // namespace osui::posixagent