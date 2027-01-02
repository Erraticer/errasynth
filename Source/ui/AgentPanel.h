#pragma once
#include <JuceHeader.h>
#include "ErraSynthTheme.h"
#include "UiSettings.h"
#include "../ControlServer.h"
#include "AgentCheck.h"

#if JUCE_WINDOWS
// Keep windows.h macros out of the engine translation units that include AiPage.
struct HWND__;
namespace osui::agentclipboard
{
    extern "C" {
        __declspec (dllimport) unsigned long __stdcall GetClipboardSequenceNumber();
        __declspec (dllimport) int __stdcall OpenClipboard (::HWND__*);
        __declspec (dllimport) int __stdcall CloseClipboard();
        __declspec (dllimport) int __stdcall EmptyClipboard();
        __declspec (dllimport) void* __stdcall SetClipboardData (unsigned, void*);
        __declspec (dllimport) void* __stdcall GlobalAlloc (unsigned, size_t);
        __declspec (dllimport) void* __stdcall GlobalLock (void*);
        __declspec (dllimport) int __stdcall GlobalUnlock (void*);
        __declspec (dllimport) void* __stdcall GlobalFree (void*);
    }

    // JUCE's clipboard setter cannot condition the write on an unchanged clipboard.
    // Prepare the entire text first, then compare under the exclusive clipboard lock.
    inline bool copyIfUnchanged (void* owner, unsigned long sequence, const juce::String& text)
    {
        if (owner == nullptr || sequence == 0 || text.isEmpty()) return false;
        const auto bytes = juce::CharPointer_UTF16::getBytesRequiredFor (text.getCharPointer()) + sizeof (wchar_t);
        auto* data = GlobalAlloc (0x0002, bytes); // GMEM_MOVEABLE
        if (! data) return false;
        const juce::ScopeGuard release { [&] { if (data) GlobalFree (data); } };
        auto* dest = static_cast<wchar_t*> (GlobalLock (data));
        if (! dest) return false;
        text.copyToUTF16 (dest, bytes);
        GlobalUnlock (data);
        if (! OpenClipboard (static_cast<::HWND__*> (owner))) return false;
        const juce::ScopeGuard close { [] { CloseClipboard(); } };
        if (sequence != GetClipboardSequenceNumber() || ! EmptyClipboard()
            || ! SetClipboardData (13, data)) return false; // CF_UNICODETEXT
        data = nullptr; // ownership transferred
        return true;
    }
}
#endif

namespace osui
{
inline juce::String agentBridgeBuild (const juce::File& dir)
{
   #if JUCE_WINDOWS
    if (dir != juce::File())
        return dir.getChildFile ("ErraSynthBridge.exe").getVersion();
   #else
    juce::ignoreUnused (dir);
   #endif
    return {};
}

inline bool agentBridgeBuildMatches (const juce::String& build)
{
    return build == juce::String (ERRA_VERSION) + ".0";
}

// Prefer the Bridge shipped with this module. For a VST3 installed without a
// standalone, either registry scope may still point to a different release.
// The EXE file version is the ErraSynth release, not the Bridge protocol version.
template <typename Lookup>
inline juce::File locateAgentBridge (const juce::File& sibling, Lookup lookup)
{
    const auto name = "ErraSynthBridge.exe";
    if (sibling != juce::File() && sibling.getChildFile (name).existsAsFile()) return sibling;
    juce::File fallback;
   #if JUCE_WINDOWS
    for (const auto* scope : { "HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE" })
    {
        const auto path = lookup (scope);
        if (! juce::File::isAbsolutePath (path)) continue;
        const juce::File dir (path);
        const auto file = dir.getChildFile (name);
        if (! file.existsAsFile()) continue;
        if (agentBridgeBuildMatches (agentBridgeBuild (dir))) return dir;
        if (fallback == juce::File()) fallback = dir;
    }
   #else
    juce::ignoreUnused (lookup);
   #endif
    return fallback; // Keep compatible older installations usable, including FX.
}

// A stdio server starts on demand in the MCP host. Only the explicit
// connection test starts a short-lived child from the synth.
struct WindowsAgentRuntime
{
    using Server = ControlServer;
    using Process = juce::ChildProcess;
    static bool chinese() { return UiSettings::get().factLanguage().equalsIgnoreCase ("zh"); }
    static bool visible (const juce::Component& c) { return c.isShowing(); }
    static juce::uint32 now() { return juce::Time::getMillisecondCounter(); }
    static unsigned long sequence() { return agentclipboard::GetClipboardSequenceNumber(); }
    static bool copy (juce::Component& c, unsigned long seq, const juce::String& text)
    {
        return visible (c) && agentclipboard::copyIfUnchanged (c.getWindowHandle(), seq, text);
    }

    static juce::File locate()
    {
        auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        return locateAgentBridge (exe.getSiblingFile ("AgentBridge"), [] (const char* hive)
        {
           #if JUCE_WINDOWS
            return juce::WindowsRegistry::getValue (
                juce::String (hive) + "\\Software\\ErraSynth\\AgentBridge", {});
           #else
            juce::ignoreUnused (hive);
            return juce::String();
           #endif
        });
    }
};

// Inject just the system boundary. The offline UI test exercises these same
// handlers and widgets without a server, user settings or a real clipboard.
template <typename Runtime>
class AgentPanelView final : public juce::Component, private juce::Timer
{
    using Stage = agentcheck::Stage;
public:
    explicit AgentPanelView (typename Runtime::Server* server)
        : port_ (server ? server->getPort() : 0), id_ (server ? server->instanceId() : juce::String()),
          root_ (Runtime::locate()), bridgeBuild_ (agentBridgeBuild (root_)), target_ (server)
    {
        setOpaque (true);
        addAndMakeVisible (title_);
        title_.setFont (osui::labelFont (18.f));
        title_.setColour (juce::Label::textColourId, osui::kHeadingText);
        for (auto* l : { &state_, &local_, &external_, &hint_, &result_ })
        {
            addAndMakeVisible (*l);
            l->setFont (osui::labelFont (13.f));
            l->setColour (juce::Label::textColourId, osui::kBodyText);
        }
        for (auto* b : { &prompt_, &copy_, &test_, &guide_, &skill_, &back_, &report_ })
        {
            addAndMakeVisible (*b);
            b->setColour (juce::TextButton::buttonColourId, osui::kFieldBg);
            b->setColour (juce::TextButton::textColourOffId, osui::kHeadingText);
        }
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        addAndMakeVisible (checkedCopy_);
        checkedCopy_.setButtonText (panelText ("CHECK & COPY", "检查并复制"));
        checkedCopy_.setComponentID ("agentCheckCopy");
        checkedCopy_.setTooltip (panelText ("Verify this local instance and copy its prompt for Codex.",
                                            "核对本机实例并复制提示，供粘贴到 Codex。"));
        auto& primary = checkedCopy_;
       #else
        auto& primary = prompt_;
       #endif
        prompt_.setTooltip (panelText ("Copy the private prompt without a new local check.",
                                        "直接复制私密提示，不重新核验。"));
        primary.setColour (juce::TextButton::buttonColourId, osui::kAccentVoice.base);
        primary.setColour (juce::TextButton::textColourOffId, osui::kPageBg);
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
        if (installed)
        {
            bridgeTime_ = executable().getLastModificationTime();
            bridgeBytes_ = executable().getSize();
        }
        const auto initial = agentcheck::initial (port_ > 0, installed, id_.isNotEmpty());
        const bool canTarget = initial == Stage::ready;
       #if ERRA_FX_ONLY
        const auto product = "ErraSynth FX";
       #else
        const auto product = "ErraSynth";
       #endif
        title_.setText (juce::String ("EXTERNAL AGENT   /   ") + product, juce::dontSendNotification);
        for (auto* l : { &state_, &local_, &external_ })
        {
            l->setJustificationType (juce::Justification::centred);
            l->setColour (juce::Label::backgroundColourId, osui::kFieldBg);
        }
        state_.setComponentID ("agentListener");
        local_.setComponentID ("agentLocalCheck");
        external_.setComponentID ("agentExternal");
        hint_.setComponentID ("agentNextStep");
        result_.setComponentID ("agentResult");
        hearing_.setButtonText (panelText ("MCP   /   Allow live WAV capture for audio models",
                                           "MCP   /   允许音频模型录制实时 WAV"));
        report_.setComponentID ("agentSupportSummary");
        report_.setWantsKeyboardFocus (true);
        report_.onClick = [this] { showSummary(); };
        external_.setText (panelText ("Assistant unconfirmed", "外部助手待确认"), juce::dontSendNotification);
        external_.setTooltip (panelText ("This page cannot see the assistant. Ask it to verify the intended instance.",
                                         "本页无法查看助手的连接状态。请让助手只读核对目标实例。"));
        external_.setDescription (external_.getTooltip());
        setStage (initial);
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        checkedCopy_.setEnabled (canTarget);
        checkedCopy_.onClick = [this] { beginCheck (true); };
       #endif
        prompt_.setEnabled (canTarget);
        prompt_.onClick = [this] {
            cancelCheck();
            if (! validTarget()) return;
            showPrompt();
            const bool ok = copyNow (text_.getText());
            if (agentcheck::checked (stage_)) setStage (ok ? Stage::verified : Stage::clipboard);
            message (ok ? panelText ("Prompt copied without a new check. Keep it private.",
                                     "已复制提示，未重新核验。请勿公开提示。")
                        : panelText ("Copy failed. Select the private prompt below.",
                                     "复制失败。请手动选择下方私密提示。"));
        };
        copy_.setEnabled (installed);
        test_.setEnabled (canTarget);
        skill_.setEnabled (installed && skillFile().existsAsFile());
        guide_.setEnabled (installed && guideFile().existsAsFile());
        hearing_.setEnabled (installed);
        back_.onClick = [this] { cancelCheck(); setVisible (false); };
        copy_.onClick = [this] {
            cancelCheck();
            if (! currentPage()) return;
            showConfig();
            message (copyNow (text_.getText())
                     ? panelText ("MCP config copied. Merge the errasynth entry.", "已复制 MCP 配置，请合并 errasynth 项。")
                     : panelText ("Copy failed. Select the private config below.", "复制失败。请手动选择下方私密配置。"));
        };
        hearing_.onClick = [this] { cancelCheck(); if (currentPage()) showConfig(); };
        guide_.onClick = [this] {
            cancelCheck();
            if (! currentPage()) return;
            if (showingGuide_) { showConfig(); return; }
            showingSummary_ = false;
            text_.setTitle (guide_.getButtonText());
            text_.setText (guideFile().loadFileAsString(), false);
            text_.setCaretPosition (0);
            showingGuide_ = true;
            resized();
            repaint();
            guide_.setButtonText ("VIEW CONFIG");
            message (panelText ("Guide open. No configuration changed.", "已打开指南，未更改配置。"));
        };
        skill_.onClick = [this] { cancelCheck(); if (currentPage()) exportSkill(); };
        test_.onClick = [this] { beginCheck (false); };
        if (canTarget) showPrompt();
        else
        {
            text_.setTitle (panelText ("Local connection help", "本机接入说明"));
            text_.setText (! installed
                ? panelText ("The Windows instrument supplies the Bridge for both products. "
                             "Reopen External Agent here after the Bridge is available.",
                             "Windows 乐器版提供乐器和 FX 共用的 Bridge。确认 Bridge 可用后，回到此窗口重新打开 External Agent。")
                : panelText ("A private prompt needs a listening instance with an ID. "
                             "Keep your project open and discard any previous prompt.",
                             "只有本机监听并能识别实例后才可复制私密提示。请保留当前工程，弃用旧提示。"), false);
        }
        if (canTarget && ! agentBridgeBuildMatches (bridgeBuild_))
            message (panelText ("Different or unknown Bridge build. The test checks live access only.",
                                "Bridge 版本不同或未知。连接测试只核验实时访问。"));
    }

    ~AgentPanelView() override
    {
        stopTimer();
        if (check_.isRunning()) check_.kill();
    }

    bool bridgeLocationChanged() const
    {
        if (stage_ == Stage::changed) return true;
        const auto current = Runtime::locate();
        return (target_ && (target_->getPort() != port_ || target_->instanceId() != id_))
            || root_ != current || bridgeBuild_ != agentBridgeBuild (current)
            || (root_ != juce::File() && (executable().getLastModificationTime() != bridgeTime_
                                        || executable().getSize() != bridgeBytes_));
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (osui::kPageBg);
        if (levels_.isEmpty()) return;
        const juce::String names[] = { panelText ("01    VERIFY", "01    核对目标"),
                                       panelText ("02    COMPARE", "02    对比声音"),
                                       panelText ("03    AUDITION", "03    试听") };
        const juce::String details[] = {
            panelText ("Ask your assistant to read back the instance, product and version.",
                       "请助手只读核对实例、产品和版本。"),
           #if ERRA_FX_ONLY
            panelText ("Compare the effect chain with the same host audio.",
                       "用同一段宿主音频对比效果链。"),
           #else
            panelText ("Compare offline notes at fixed pitch and velocity.",
                       "用相同的音高和力度对比离线音符。"),
           #endif
            panelText ("Listen locally. Share WAV only if you choose to.",
                       "在本机试听。仅在你同意时分享 WAV。")
        };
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
        const bool compact = getWidth() < 504 || getHeight() < 464;
        auto body = getLocalBounds().reduced (compact ? 8 : getWidth() < 720 ? 12 : 24);
        const auto width = body.getWidth();
        const bool narrow = width < 750;
        auto top = body.removeFromTop (compact ? 26 : 30);
        back_.setBounds (top.removeFromRight (narrow ? 70 : 110));
        title_.setBounds (top);
        body.removeFromTop (compact ? 4 : 8);
        if (width < 480)
        {
            for (auto* l : { &state_, &local_, &external_ })
                l->setBounds (body.removeFromTop (20).reduced (0, 1));
        }
        else
        {
            auto row = body.removeFromTop (30);
            const int side = width * 3 / 10;
            state_.setBounds (row.removeFromLeft (side).reduced (2, 0));
            external_.setBounds (row.removeFromRight (side).reduced (2, 0));
            local_.setBounds (row.reduced (2, 0));
        }
        hint_.setBounds (body.removeFromTop (compact ? 32 : narrow ? 38 : 26));
        hearing_.setBounds (body.removeFromTop (compact ? 24 : 26));
        body.removeFromTop (compact ? 4 : 6);
        juce::TextButton* actions[] = {
           #if JUCE_WINDOWS && ! ERRA_FX_ONLY
            &checkedCopy_,
           #endif
            &prompt_, &test_, &copy_, &guide_, &skill_
        };
        const int count = (int) std::size (actions);
        const int columns = width < 480 ? 2 : width < 145 * count ? 3 : count;
        for (int i = 0; i < count; i += columns)
        {
            auto row = body.removeFromTop (32);
            const int cells = juce::jmin (columns, count - i);
            for (int j = 0; j < cells; ++j)
                actions[i + j]->setBounds (row.removeFromLeft (row.getWidth() / (cells - j)).reduced (2, 1));
        }
        auto result = body.removeFromTop (compact ? 32 : 40);
        auto action = narrow ? body.removeFromTop (34) : result.removeFromRight (236);
        result_.setBounds (result);
        report_.setBounds (action.reduced (2, narrow ? 2 : compact ? 1 : 5));
        if (narrow) body.removeFromTop (4);
        levels_ = {};
        if (! showingGuide_ && ! showingSummary_ && width >= 630 && body.getHeight() >= 360)
        {
            levels_ = body.removeFromBottom (98);
            body.removeFromBottom (16);
        }
        text_.setBounds (body);
    }

private:
    juce::File executable() const { return root_.getChildFile ("ErraSynthBridge.exe"); }
    // A self-contained Windows launch can keep its discovery cards under the
    // bundle instead of the user's normal AppData. Only match that exact layout
    // and its current process environment. A DAW or ordinary install keeps the EXE.
    juce::File portableLauncher() const
    {
       #if JUCE_WINDOWS
        if (root_ == juce::File()) return {};
        const auto standalone = root_.getParentDirectory();
        if (standalone != juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory()
            || ! standalone.getFileName().equalsIgnoreCase ("Standalone")) return {};
        const auto bundle = standalone.getParentDirectory();
        const auto launcher = bundle.getChildFile ("Bridge.cmd");
        const auto home = bundle.getChildFile ("Profile/Home");
        auto matches = [] (const char* key, const juce::File& dir) {
            const auto path = juce::SystemStats::getEnvironmentVariable (key, {});
            return juce::File::isAbsolutePath (path) && juce::File (path) == dir;
        };
        if (launcher.existsAsFile() && bundle.getChildFile ("Start.cmd").existsAsFile()
            && matches ("USERPROFILE", home) && matches ("APPDATA", home.getChildFile ("AppData/Roaming"))
            && matches ("LOCALAPPDATA", home.getChildFile ("AppData/Local")))
            return launcher;
       #endif
        return {};
    }
    juce::File guideFile() const { return root_.getChildFile ("docs/AGENT_QUICKSTART_ZH.md"); }
    juce::File skillFile() const { return root_.getChildFile ("errasynth/SKILL.md"); }
    juce::String config() const
    {
        auto env = new juce::DynamicObject();
        env->setProperty ("ERRASYNTH_PROFILE", "sound");
        env->setProperty ("ERRASYNTH_HEARING", hearing_.getToggleState() ? "1" : "0");
        // A stdio host launches the native executable directly. Mirror only
        // these child process paths, never the rest of the synth environment.
        if (portableLauncher() != juce::File())
            for (auto* key : { "APPDATA", "LOCALAPPDATA", "USERPROFILE" })
                env->setProperty (key, juce::SystemStats::getEnvironmentVariable (key, {}));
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
        const auto launcher = portableLauncher();
        const auto exe = (launcher == juce::File() ? executable() : launcher).getFullPathName().replace ("'", "''");
        const auto target = juce::String (port_) + " " + id_;
        const auto command = "& '" + exe + "' --session " + target;
        if (! chinese())
            return "Run this read-only ErraSynth check in local PowerShell under the same account first. Use the path below even if an older skill lists another copy. Do not replace it with discovery, change ports or switch instances.\n\n" + command
                + "\n\nCheck the port and instanceId, then report the product type and version. "
                  "If the instance changed, stop and ask me to click COPY PROMPT again.\n"
                  "If it runs but times out or fails, or discovery is empty (no_instance), stop. Report the local result and any error code. "
                  "Ask me to run TEST CONNECTION in this plugin and share the support summary. Leave MCP unchanged.\n\n"
                  "Use ErraSynth MCP only if local commands cannot run and a local MCP client is available. "
                  "Only then ask for COPY MCP CONFIG if needed. Verify get_status(instance=\"port:" + juce::String (port_)
                + "\") returns instanceId " + id_
                + " before proceeding. Before any requested edit, match this port and instanceId in list_instances. "
                  "Use only that entry's editTarget. If absent, changed or ambiguous, stop and request a new prompt.\n\n"
                  "Never switch to offline edits for my project or current sound. Only for a new sound, if unreachable and I agree to work offline, "
                  "use the same Bridge without session arguments. Check --draft --help. Require available=true and explicit "
                  "support for saveAs and --draft --file PLAN.json before creating a new .errasynth file for me to import. "
                  "A successful exit alone is insufficient.\n\n"
                  "Check pluginKind. For effect, inspect effectChain and use host audio. "
                  "No DAW launch, source checkout, installation or global changes. Preserve my preset, project and undo history. "
                  "Edit only as requested. Without a task, report connection and capabilities only. "
                  "Distinguish measurements from listening. Reply in my language.\n\nMy request: ";
        const auto utf8 = [] (const char* s) { return juce::String::fromUTF8 (s); };
        return utf8 ("先在本机同一账户的 PowerShell 只读验证当前 ErraSynth 实例。使用下方路径，若旧技能记录了其他副本，以本次为准。不要用全局发现代替这条命令，不改端口，不换目标。\n\n") + command
            + utf8 ("\n\n请核对端口和 instanceId，报告产品类型与版本。实例已变更时，停止并请我重新点击 COPY PROMPT。\n命令已运行但超时或报错，或发现列表为空（no_instance）时，先停止操作，报告本机结果和已有错误码。"
                    "请我在当前插件点击 TEST CONNECTION 并反馈排查摘要，不要改配 MCP。\n\n"
                    "仅当无法执行本机命令且有可用的本机 MCP 客户端时，才用 ErraSynth MCP。尚未接入时才请我用 COPY MCP CONFIG。"
                    "调用 get_status(instance=\"port:") + juce::String (port_)
            + utf8 ("\")，确认 instanceId 等于 ") + id_
            + utf8 (" 后再继续。需要执行我指定的编辑时，请在 list_instances 同时核对原端口和 instanceId，"
                    "只用该项的 editTarget。若缺失、变化或有歧义，停止并请我重新复制提示。\n\n"
                    "修改工程或当前音色时，不得改走离线路径。仅当新建音色、无法连接且我同意离线时，才用同一 Bridge，去掉会话参数。"
                    "先查 --draft --help。只有返回 available=true 且明确支持 saveAs 和 --draft --file PLAN.json 时才继续，仅退出码为 0 不够。"
                    "通过 saveAs 另存新的 .errasynth 文件，由我导入。\n\n"
                    "先检查 pluginKind。若为 effect，读取 effectChain，使用宿主输入音频。\n"
                    "不要启动 DAW、查找源码、安装软件或修改全局设置。保留原预设、工程和撤销记录。\n"
                    "只执行我明确要求的任务。没有具体任务时仅报告连接状态和能力。区分测量结果和实际听感。\n\n我的需求：");
    }

    static juce::String panelText (const char* en, const char* zh)
    {
        return agentcheck::text (chinese(), en, zh);
    }

    void showPrompt()
    {
        showingSummary_ = showingGuide_ = false;
        text_.setTitle (panelText ("Private assistant prompt", "助手私密提示"));
        guide_.setButtonText ("VIEW GUIDE");
        text_.setText (handoff(), false);
        text_.setCaretPosition (0);
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        message (panelText ("COPY PROMPT skips the local check.",
                            "如需跳过检查，可用 COPY PROMPT 直接复制。"));
       #else
        message (panelText ("COPY PROMPT skips the local check.", "COPY PROMPT 直接复制，不检查连接。"));
       #endif
        if (getWidth() > 0) resized();
        repaint();
    }

    void showConfig()
    {
        showingSummary_ = showingGuide_ = false;
        text_.setTitle (panelText ("Private MCP configuration", "MCP 私密配置"));
        if (getWidth() > 0) resized();
        repaint();
        guide_.setButtonText ("VIEW GUIDE");
        text_.setText (config(), false);
        message (hearing_.getToggleState()
                 ? panelText ("Live WAV enabled for this MCP config.", "本次 MCP 配置启用实时 WAV。")
                 : panelText ("MCP config only. Live WAV capture is off.", "仅显示 MCP 配置。实时 WAV 录音已关闭。"));
    }
    static bool chinese() { return Runtime::chinese(); }
    void message (const juce::String& s) { result_.setText (s, juce::dontSendNotification); }

    void setStage (Stage value)
    {
        stage_ = value;
        const bool stale = stage_ == Stage::changed;
        state_.setText (stale ? panelText ("Control changed", "本机状态已变更")
                              : port_ > 0 ? panelText ("Local control listening", "本机控制已监听")
                                          : panelText ("Local control off", "本机控制未监听"),
                        juce::dontSendNotification);
        const auto local = (stage_ == Stage::launch || stage_ == Stage::missing || stale)
                         ? agentcheck::status (stage_, chinese())
                         : "Bridge   /   " + (stage_ == Stage::offline
                             ? panelText ("Not checked", "尚未核验") : agentcheck::status (stage_, chinese()));
        local_.setText (local, juce::dontSendNotification);
        local_.setColour (juce::Label::textColourId,
                          agentcheck::checked (stage_) ? osui::kAccentVoice.base : osui::kBodyText);
        hint_.setText (agentcheck::next (stage_, chinese()), juce::dontSendNotification);
        report_.setButtonText (stage_ == Stage::verified
                              ? panelText ("No instance? Copy summary", "找不到实例？复制排查摘要")
                              : panelText ("COPY SUPPORT SUMMARY", "复制排查摘要"));
        report_.setTooltip (stage_ == Stage::verified
            ? panelText ("Copy five fields reporting that your assistant cannot find the instance. No private prompt.",
                         "复制五项信息，其中注明你报告助手找不到实例。不含私密提示。")
            : panelText ("Copy five support fields without paths, commands or instance details.",
                         "仅复制五项排查信息，不含路径、命令或实例标识。"));
        report_.setTitle (report_.getButtonText());
        report_.setDescription (report_.getTooltip());
    }

    bool currentPage()
    {
        if (stage_ != Stage::changed && ! bridgeLocationChanged()) return true;
        setStage (Stage::changed);
        for (auto* b : { &prompt_, &test_, &copy_, &guide_, &skill_ }) b->setEnabled (false);
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        checkedCopy_.setEnabled (false);
       #endif
        hearing_.setEnabled (false);
        text_.clear();
        message (panelText ("Target changed. Nothing copied.", "目标已变更，未复制。"));
        return false;
    }
    bool validTarget()
    {
        return currentPage() && port_ > 0 && id_.isNotEmpty() && root_ != juce::File();
    }

    bool copyNow (const juce::String& text)
    {
        return Runtime::copy (*this, Runtime::sequence(), text);
    }

    void showSummary()
    {
        // Explicit intent wins over a pending asynchronous prompt copy.
        const bool reported = stage_ == Stage::verified;
        cancelCheck();
        currentPage();
        const auto summary = agentcheck::summary (stage_, chinese(), reported);
        showingGuide_ = false;
        showingSummary_ = true;
        guide_.setButtonText ("VIEW GUIDE");
        text_.setTitle (panelText ("Support summary", "排查摘要"));
        text_.setText (summary, false);
        text_.setCaretPosition (0);
        resized();
        repaint();
        if (copyNow (summary))
            message (panelText ("Copied five support fields. Nothing sent.", "已复制五项排查信息，未发送。"));
        else
        {
            message (panelText ("Copy failed. Copy the five fields below before pasting.", "复制失败。请先手动复制下方五项，再粘贴。"));
            text_.selectAll();
            if (isShowing()) text_.grabKeyboardFocus();
        }
    }

    bool canCheck (bool copyAfter) const
    {
        // The existing unattached, read-only ErraAgentProbe has no window.
        // A panel in an editor, or any copy, requires a visible window.
        return Runtime::visible (*this) || (! copyAfter && ! getParentComponent() && ! getPeer());
    }

    void beginCheck (bool copyAfter)
    {
        if (isTimerRunning() || ! test_.isEnabled() || ! canCheck (copyAfter) || ! validTarget()) return;
        if (copyAfter) clipboardSequence_ = Runtime::sequence();
        if (copyAfter || showingSummary_) showPrompt();
        // --session checks hello.instanceId before returning help. Never pipe its output.
        if (! check_.start (juce::StringArray { executable().getFullPathName(), "--session",
                                                juce::String (port_), id_, "--help" }, 0))
        {
            setStage (Stage::launch);
            message (panelText ("Bridge could not start. Nothing copied.", "无法启动 Bridge，未复制。"));
            return;
        }
        copying_ = copyAfter;
        setChecking (true);
        setStage (Stage::checking);
        message (panelText ("Checking the local port and instance ID…", "正在核对本机端口和实例 ID…"));
        testStarted_ = Runtime::now();
        startTimer (100);
    }

    void setChecking (bool busy)
    {
        test_.setEnabled (! busy);
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        checkedCopy_.setEnabled (! busy);
       #endif
    }

    void cancelCheck()
    {
        if (! isTimerRunning()) return;
        copying_ = false;
        stopTimer();
        if (check_.isRunning()) check_.kill();
        setChecking (false);
        setStage (Stage::cancelled);
        message (panelText ("Check cancelled. Nothing copied.", "检查已取消，未复制。"));
    }

    void timerCallback() override
    {
        if (! isTimerRunning()) return;
        if (! canCheck (copying_))
        {
            cancelCheck();
            return;
        }
        const bool running = check_.isRunning();
        const bool expired = Runtime::now() - testStarted_ >= 12000u;
        if (running && ! expired) return;
        stopTimer();
        if (running) check_.kill();
        setChecking (false);
        const bool copyAfter = std::exchange (copying_, false);
        if (! validTarget()) return;
        const auto verdict = agentcheck::complete (! copyAfter || text_.getText() == handoff(),
                                                  expired, expired ? -1 : (int) check_.getExitCode());
        setStage (verdict);
        if (verdict == Stage::changed) { currentPage(); return; }
        if (verdict != Stage::verified)
        {
            message (verdict == Stage::timeout
                     ? panelText ("Check timed out. Nothing copied.", "核验超时，未复制。")
                     : panelText ("Check failed. Nothing copied.", "核验未通过，未复制。"));
            return;
        }
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        if (copyAfter)
        {
            if (Runtime::copy (*this, clipboardSequence_, text_.getText()))
                message (panelText ("Local instance verified. Prompt copied. Paste it into Codex.",
                                    "已核验本机实例并复制提示。请粘贴到 Codex。"));
            else
            {
                setStage (Stage::clipboard);
                message (panelText ("Clipboard changed or unavailable. Use COPY PROMPT.",
                                    "剪贴板已变化或不可用，请用 COPY PROMPT。"));
            }
            return;
        }
       #endif
        message (panelText ("Local port and instance ID verified. Click COPY PROMPT.",
                            "本机端口和实例 ID 已核验。点击 COPY PROMPT。"));
    }

    void exportSkill()
    {
        chooser_ = std::make_unique<juce::FileChooser> ("Choose parent folder for errasynth/SKILL.md",
            juce::File::getSpecialLocation (juce::File::userDocumentsDirectory));
        chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
            [safe = juce::Component::SafePointer<AgentPanelView> (this)] (const juce::FileChooser& fc) {
                if (! safe || ! fc.getResult().isDirectory()) return;
                auto dest = fc.getResult().getChildFile ("errasynth/SKILL.md");
                if (dest.exists()) { safe->message ("SKILL.md exists. Choose another folder."); return; }
                bool ok = dest.getParentDirectory().createDirectory().wasOk() && safe->skillFile().copyFileTo (dest);
                safe->message (ok ? "Exported " + dest.getFullPathName() : juce::String ("Skill export failed."));
            });
    }
    juce::Rectangle<int> levels_;
    int port_;
    juce::uint32 testStarted_ = 0;
    bool showingGuide_ = false;
    const juce::String id_;
    juce::File root_;
    const juce::String bridgeBuild_;
    const typename Runtime::Server* target_ = nullptr; // processor owns the server for the editor lifetime
    juce::Time bridgeTime_;
    juce::int64 bridgeBytes_ = 0;
    Stage stage_ = Stage::ready;
    bool showingSummary_ = false;
    juce::Label title_, state_, local_, external_, hint_, result_;
    juce::TextEditor text_;
    juce::TextButton prompt_ { "COPY PROMPT" }, copy_ { "COPY MCP CONFIG" }, test_ { "TEST CONNECTION" }, guide_ { "VIEW GUIDE" },
                     skill_ { "EXPORT SKILL" }, back_ { "BACK" }, report_;
    juce::ToggleButton hearing_;
    typename Runtime::Process check_;
    bool copying_ = false;
   #if JUCE_WINDOWS && ! ERRA_FX_ONLY
    juce::TextButton checkedCopy_;
   #endif
    unsigned long clipboardSequence_ = 0;

    // A tab change can hide and re-show an ancestor between two timer ticks.
    struct PageWatch final : juce::ComponentMovementWatcher
    {
        explicit PageWatch (AgentPanelView& p) : ComponentMovementWatcher (&p), page (p) {}
        void componentMovedOrResized (bool, bool) override {}
        void componentPeerChanged() override { page.cancelCheck(); }
        void componentVisibilityChanged() override { page.cancelCheck(); }
        AgentPanelView& page;
    } watch_ { *this };
    std::unique_ptr<juce::FileChooser> chooser_;
};

using AgentPanel = AgentPanelView<WindowsAgentRuntime>;
}
