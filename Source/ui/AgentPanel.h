#pragma once
#include <JuceHeader.h>
#include "ErraSynthTheme.h"
#include "UiSettings.h"
#include "../ControlServer.h"
#include "erra_build_stamp.h"

#if JUCE_WINDOWS && ! ERRA_FX_ONLY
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
class AgentPanel final : public juce::Component, private juce::Timer
{
public:
    explicit AgentPanel (ControlServer* server)
        : port_ (server ? server->getPort() : 0), id_ (server ? server->instanceId() : juce::String()),
          root_ (locate()), bridgeBuild_ (agentBridgeBuild (root_))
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
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        addAndMakeVisible (checkedCopy_);
        checkedCopy_.setButtonText (panelText ("CHECK & COPY", "检查并复制"));
        checkedCopy_.setComponentID ("agentCheckCopy");
        checkedCopy_.setTooltip (panelText ("Verify this local instance and copy its prompt for Codex.",
                                            "核对本机实例并复制提示，供粘贴到 Codex。"));
        prompt_.setTooltip (panelText ("Copy the prompt without checking.", "直接复制提示，不检查连接。"));
        auto& primary = checkedCopy_;
       #else
        auto& primary = prompt_;
       #endif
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
        // Same local build flag as ControlServer's hello.pluginKind, even when offline.
       #if ERRA_FX_ONLY
        const auto kind = panelText ("Local effect", "本机效果器 (effect)");
       #else
        const auto kind = panelText ("Local instrument", "本机乐器 (instrument)");
       #endif
        state_.setText ((port_ > 0 ? panelText ("Listening   127.0.0.1:", "本机监听   127.0.0.1:") + juce::String (port_)
                                  : panelText ("Not listening", "未监听"))
                        + "     /     " + kind
                        + "     /     " + (installed ? panelText ("Bridge installed", "Bridge 已安装")
                                                     : panelText ("Bridge missing", "未找到 Bridge")),
                        juce::dontSendNotification);
        if (installed && port_ > 0) state_.setColour (juce::Label::textColourId, osui::kAccentVoice.base);
        const bool canTarget = installed && port_ > 0 && id_.isNotEmpty();
        auto hint = panelText ("COPY PROMPT works locally without an API key or MCP setup.",
                               "本机使用 COPY PROMPT 无需 API 密钥或配置 MCP。");
       #if JUCE_WINDOWS
       #if ! ERRA_FX_ONLY
        hint = panelText ("Paste the copied prompt into Codex with your request. No API key or MCP setup needed.",
                          "将复制的提示粘贴到 Codex，再写下需求。无需 API 密钥或配置 MCP。");
       #endif
        // A legacy Bridge can still reach this instance. Keep live controls
        // available and explain the mismatch without guessing its protocol.
        if (canTarget && ! agentBridgeBuildMatches (bridgeBuild_))
            hint = bridgeBuild_.isEmpty() || bridgeBuild_ == "0.0.0.0"
                ? panelText ("Unknown Bridge build. A successful check confirms live access. Offline tools may be limited.",
                             "无法确认 Bridge 版本。连接通过后可实时控制，离线功能可能受限。")
                : panelText ("Bridge is from another release. A successful check confirms live access only.",
                             "Bridge 与插件来自不同版本。连接测试只核验实时连接，离线功能需单独检查。");
        if (! installed)
            hint = panelText ("Install the Windows instrument to get the Bridge.",
                              "请安装 Windows 乐器版以获取 Bridge。");
        else if (! canTarget)
            hint = panelText ("Local control is unavailable. Reopen this instance before copying a prompt.",
                              "本机控制暂不可用。请保存工程后重新加载此实例，再复制提示。");
       #endif
        hint_.setText (hint, juce::dontSendNotification);
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        target_ = server;
        checkedCopy_.setEnabled (canTarget);
        checkedCopy_.onClick = [this] { beginCheck (true); };
       #endif
        prompt_.setEnabled (canTarget);
        prompt_.onClick = [this] {
            cancelCopy();
            showPrompt();
            juce::SystemClipboard::copyTextToClipboard (handoff());
            message ("Prompt copied. Copy again after restarting this instance.");
        };
        copy_.setEnabled (installed);
        test_.setEnabled (canTarget);
        skill_.setEnabled (installed && skillFile().existsAsFile());
        guide_.setEnabled (installed && guideFile().existsAsFile());
        hearing_.setEnabled (installed);
        back_.onClick = [this] { cancelCopy(); setVisible (false); };
        copy_.onClick = [this] {
            cancelCopy();
            juce::SystemClipboard::copyTextToClipboard (config());
            showConfig();
            message ("Copied MCP server configuration. Merge the errasynth entry with existing servers.");
        };
        hearing_.onClick = [this] { cancelCopy(); showConfig(); };
        guide_.onClick = [this] {
            cancelCopy();
            if (showingGuide_) { showConfig(); return; }
            text_.setText (guideFile().loadFileAsString(), false);
            text_.setCaretPosition (0);
            showingGuide_ = true;
            resized();
            repaint();
            guide_.setButtonText ("VIEW CONFIG");
        };
        skill_.onClick = [this] { cancelCopy(); exportSkill(); };
        test_.onClick = [this] { beginCheck (false); };
        if (canTarget) showPrompt();
        else if (installed) showConfig();
        else text_.setText ("Install ErraSynth Agent Bridge using the Windows synth installer.\n"
                            "For portable use, keep AgentBridge beside the standalone app.", false);
    }

    ~AgentPanel() override
    {
        stopTimer();
        if (check_.isRunning()) check_.kill();
    }

    bool bridgeLocationChanged() const
    {
        const auto current = locate();
        return root_ != current || bridgeBuild_ != agentBridgeBuild (current);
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
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        const int unit = row.getWidth() / 6;
        const auto extra = juce::jlimit (0, 14, 128 - unit);
        checkedCopy_.setBounds (row.removeFromLeft (unit).reduced (3, 0));
        prompt_.setBounds (row.removeFromLeft (unit).reduced (3, 0));
        test_.setBounds (row.removeFromLeft (unit + extra).reduced (3, 0));
        copy_.setBounds (row.removeFromLeft (unit + extra).reduced (3, 0));
        guide_.setBounds (row.removeFromLeft (unit - extra).reduced (3, 0));
        skill_.setBounds (row.reduced (3, 0));
       #else
        int width = row.getWidth() / 5;
        for (auto* button : { &prompt_, &copy_, &test_, &guide_, &skill_ })
            button->setBounds (row.removeFromLeft (width).reduced (3, 0));
       #endif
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
        if (! UiSettings::get().factLanguage().equalsIgnoreCase ("zh"))
            return "Run this read-only ErraSynth check in local PowerShell first. Use the path below even if an older skill lists another copy. Do not replace it with discovery, change ports or switch instances.\n\n" + command
                + "\n\nIf the instance changed, stop and ask me to click COPY PROMPT again.\n"
                  "If it runs but times out or fails, or discovery is empty (no_instance), stop. Report the local result and any error code. "
                  "Ask me to run TEST CONNECTION in this plugin and share the result. Leave MCP unchanged.\n\n"
                  "Use ErraSynth MCP only if local commands cannot run and a local MCP client is available. "
                  "Only then ask for COPY MCP CONFIG if needed. Verify get_status(instance=\"port:" + juce::String (port_)
                + "\") returns instanceId " + id_
                + " before proceeding.\n\n"
                  "Never switch to offline edits for my project or current sound. Only for a new sound, if unreachable and I agree to work offline, "
                  "use the same Bridge without session arguments. Check --draft --help. Require available=true and explicit "
                  "support for saveAs and --draft --file PLAN.json before creating a new .errasynth file for me to import. "
                  "A successful exit alone is insufficient.\n\n"
                  "Check pluginKind. For effect, inspect effectChain and use host audio. "
                  "No DAW launch, source checkout, installation or global changes. Preserve my preset, project and undo history. "
                  "Edit only as requested. Without a task, report connection and capabilities only. "
                  "Distinguish measurements from listening. Reply in my language.\n\nMy request: ";
        const auto utf8 = [] (const char* s) { return juce::String::fromUTF8 (s); };
        return utf8 ("先在本机 PowerShell 只读验证当前 ErraSynth 实例。使用下方路径，若旧技能记录了其他副本，以本次为准。不要用全局发现代替这条命令，不改端口，不换目标。\n\n") + command
            + utf8 ("\n\n实例已变更时，停止并请我重新点击 COPY PROMPT。\n命令已运行但超时或报错，或发现列表为空（no_instance）时，先停止操作，报告本机结果和已有错误码。"
                    "请我在当前插件点击 TEST CONNECTION 并反馈结果，不要改配 MCP。\n\n"
                    "仅当无法执行本机命令且有可用的本机 MCP 客户端时，才用 ErraSynth MCP。尚未接入时才请我用 COPY MCP CONFIG。"
                    "调用 get_status(instance=\"port:") + juce::String (port_)
            + utf8 ("\")，确认 instanceId 等于 ") + id_
            + utf8 (" 后再继续。\n\n"
                    "修改工程或当前音色时，不得改走离线路径。仅当新建音色、无法连接且我同意离线时，才用同一 Bridge，去掉会话参数。"
                    "先查 --draft --help。只有返回 available=true 且明确支持 saveAs 和 --draft --file PLAN.json 时才继续，仅退出码为 0 不够。"
                    "通过 saveAs 另存新的 .errasynth 文件，由我导入。\n\n"
                    "先检查 pluginKind。若为 effect，读取 effectChain，使用宿主输入音频。\n"
                    "不要启动 DAW、查找源码、安装软件或修改全局设置。保留原预设、工程和撤销记录。\n"
                    "只执行我明确要求的任务。没有具体任务时仅报告连接状态和能力。区分测量结果和实际听感。\n\n我的需求：");
    }

    static juce::String panelText (const char* en, const char* zh)
    {
        return juce::String::fromUTF8 (UiSettings::get().factLanguage().equalsIgnoreCase ("zh") ? zh : en);
    }

    void showPrompt()
    {
        showingGuide_ = false;
        guide_.setButtonText ("VIEW GUIDE");
        text_.setText (handoff(), false);
        text_.setCaretPosition (0);
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        message (panelText ("COPY PROMPT skips the local check.",
                            "如需跳过检查，可用 COPY PROMPT 直接复制。"));
       #else
        message ("Paste into your agent with a sound request.");
       #endif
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
    void beginCheck (bool copyAfter)
    {
        if (isTimerRunning() || ! test_.isEnabled()) return;
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        if (copyAfter)
        {
            if (! isShowing()) return;
            clipboardSequence_ = agentclipboard::GetClipboardSequenceNumber();
            showPrompt();
        }
       #endif
        // --session checks hello.instanceId before returning help. Do not pipe the output.
        if (! check_.start (juce::StringArray { executable().getFullPathName(), "--session",
                                                juce::String (port_), id_, "--help" }, 0))
        {
            message (panelText ("Bridge could not start. Nothing copied. Share this message.",
                                "无法启动 Bridge，未复制。请反馈本行提示。"));
            return;
        }
        copying_ = copyAfter;
        setChecking (true);
        message (panelText ("Checking this local port and instance ID...", "正在核对本机端口和实例 ID…"));
        testStarted_ = juce::Time::getMillisecondCounter();
        startTimer (100);
    }

    void setChecking (bool busy)
    {
        test_.setEnabled (! busy);
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        checkedCopy_.setEnabled (! busy);
       #endif
    }

    void cancelCopy()
    {
        if (! copying_) return;
        copying_ = false;
        stopTimer();
        if (check_.isRunning()) check_.kill();
        setChecking (false);
        message (panelText ("Check cancelled. Nothing copied.", "检查已取消，未复制。"));
    }

    void timerCallback() override
    {
        if (! isTimerRunning()) return;
        const bool running = check_.isRunning();
        const bool expired = juce::Time::getMillisecondCounter() - testStarted_ >= 12000u;
        if (running && ! expired) return;
        stopTimer();
        if (running) check_.kill();
        setChecking (false);
        const bool copyAfter = std::exchange (copying_, false);
        if (running || (copyAfter && expired))
        {
            message (panelText ("Check timed out. Nothing copied. Share this line and any session error code.",
                                "实例核验超时，未复制。请反馈本行和已有的会话错误码。"));
            return;
        }
        const auto code = check_.getExitCode();
        if (code != 0)
        {
            message (panelText ("Not verified. Nothing copied. Share this line and any session error code. Bridge exit ",
                                "未能核验实例，未复制。请反馈本行和已有的会话错误码。Bridge 退出码 ") + juce::String ((int) code));
            return;
        }
       #if JUCE_WINDOWS && ! ERRA_FX_ONLY
        if (copyAfter)
        {
            if (! isShowing() || ! target_ || target_->getPort() != port_ || target_->instanceId() != id_
                || bridgeLocationChanged() || text_.getText() != handoff())
            {
                message (panelText ("Target changed. Reopen External Agent. Nothing copied.",
                                    "目标已变更，未复制。请重新打开 External Agent。"));
                return;
            }
            message (agentclipboard::copyIfUnchanged (getWindowHandle(), clipboardSequence_, text_.getText())
                     ? panelText ("Local instance verified. Prompt copied. Paste it into Codex.",
                                  "已核验本机实例并复制提示。请粘贴到 Codex。")
                     : panelText ("Local instance verified. Clipboard unavailable or changed. Use COPY PROMPT.",
                                  "本机实例已核验。剪贴板已变化或不可用，请用 COPY PROMPT 手动复制。"));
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
            [safe = juce::Component::SafePointer<AgentPanel> (this)] (const juce::FileChooser& fc) {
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
    juce::Label title_, state_, hint_, result_;
    juce::TextEditor text_;
    juce::TextButton prompt_ { "COPY PROMPT" }, copy_ { "COPY MCP CONFIG" }, test_ { "TEST CONNECTION" }, guide_ { "VIEW GUIDE" },
                     skill_ { "EXPORT SKILL" }, back_ { "BACK" };
    juce::ToggleButton hearing_ { "Audio-capable model   /   enable live WAV capture in copied configuration" };
    juce::ChildProcess check_;
    bool copying_ = false;
   #if JUCE_WINDOWS && ! ERRA_FX_ONLY
    juce::TextButton checkedCopy_;
    const ControlServer* target_ = nullptr; // processor owns the server for the editor lifetime
    unsigned long clipboardSequence_ = 0;

    // A tab change can hide and re-show an ancestor between two timer ticks.
    struct PageWatch final : juce::ComponentMovementWatcher
    {
        explicit PageWatch (AgentPanel& p) : ComponentMovementWatcher (&p), page (p) {}
        void componentMovedOrResized (bool, bool) override {}
        void componentPeerChanged() override { page.cancelCopy(); }
        void componentVisibilityChanged() override { page.cancelCopy(); }
        AgentPanel& page;
    } watch_ { *this };
   #endif
    std::unique_ptr<juce::FileChooser> chooser_;
};
}
