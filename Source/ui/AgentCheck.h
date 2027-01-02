#pragma once
#include <juce_core/juce_core.h>
#include "erra_build_stamp.h"

namespace osui::agentcheck
{
// These are observations from this panel only. No exit code identifies the
// assistant's environment. Keep the shareable strings independent of all
// commands, descriptors, labels, paths and child process output.
enum class Stage { offline, missing, noIdentity, ready, checking, launch, timeout, failed,
                   cancelled, changed, verified, clipboard, posixPython, posixBridge, posixMcp,
                   posixReady, posixCopyFailed };

inline juce::String text (bool zh, const char* en, const char* cn)
{
    return juce::String::fromUTF8 (zh ? cn : en);
}

inline Stage initial (bool listening, bool installed, bool identity)
{
    if (! listening) return Stage::offline;
    if (! installed) return Stage::missing;
    return identity ? Stage::ready : Stage::noIdentity;
}

inline Stage complete (bool current, bool expired, int exitCode)
{
    if (! current) return Stage::changed;
    if (expired) return Stage::timeout;
    return exitCode == 0 ? Stage::verified : Stage::failed;
}

inline bool checked (Stage stage) { return stage == Stage::verified || stage == Stage::clipboard; }

inline juce::String status (Stage stage, bool zh)
{
    switch (stage)
    {
        case Stage::posixPython:     return text (zh, "Python path missing", "未找到 Python 路径");
        case Stage::posixBridge:     return text (zh, "Bridge files missing", "缺少 Bridge 文件");
        case Stage::posixMcp:        return text (zh, "Existing local MCP only", "仅可用已有本机 MCP");
        case Stage::posixReady:      return text (zh, "Files found. Assistant unconfirmed.", "已找到文件，助手待确认");
        case Stage::posixCopyFailed: return text (zh, "Copy failed. Assistant unconfirmed.", "复制失败，助手待确认");
        case Stage::offline:    return text (zh, "Local control is off", "本机控制未监听");
        case Stage::missing:    return text (zh, "Bridge missing", "未找到 Bridge");
        case Stage::noIdentity: return text (zh, "Instance unavailable", "当前实例暂不能核验");
        case Stage::ready:      return text (zh, "Instance not checked", "当前实例未核验");
        case Stage::checking:   return text (zh, "Checking this instance", "正在核验本机实例");
        case Stage::launch:     return text (zh, "Bridge could not start", "无法启动 Bridge");
        case Stage::timeout:    return text (zh, "Local check timed out", "本机核验超时");
        case Stage::failed:     return text (zh, "Instance not verified", "本机实例未通过核验");
        case Stage::cancelled:  return text (zh, "Local check cancelled", "已取消本机核验");
        case Stage::changed:    return text (zh, "Target or Bridge changed", "目标或 Bridge 已变更");
        case Stage::verified:   return text (zh, "Instance verified locally", "本机已核验此实例");
        case Stage::clipboard:  return text (zh, "Verified locally, copy failed", "本机已核验，提示未复制");
    }
    return text (zh, "Check unavailable", "无法确定检查阶段");
}

inline juce::String next (Stage stage, bool zh)
{
    switch (stage)
    {
        case Stage::posixPython:
            return text (zh, "Check the local Python 3.10+ path. Reopen External Agent in the intended window.",
                             "检查本机 Python 3.10 或更高版本的路径，再在目标窗口重新打开 External Agent。");
        case Stage::posixBridge:
            return text (zh, "Check the instrument's AgentBridge files, then reopen External Agent here.",
                             "检查乐器包中的 AgentBridge 文件，再从此窗口重新打开 External Agent。");
        case Stage::posixMcp:
            return text (zh, "Use COPY PROMPT with an existing local MCP connection. If unavailable, stop.",
                             "用 COPY PROMPT 交给已有本机 MCP 连接的助手核对。没有该连接时请停止。");
        case Stage::posixReady:
            return text (zh, "Use COPY PROMPT. Ask the assistant on this computer and account to check this instance read-only.",
                             "点 COPY PROMPT，请本机同一账户的助手只读核对此实例。");
        case Stage::posixCopyFailed:
            return text (zh, "Copy the intended text manually. Keep prompts and MCP configuration private.",
                             "请手动复制所需文本。提示和 MCP 配置仅供私下使用。");
        case Stage::offline:
            return text (zh, "Save the project and any takes before reloading the intended plug-in.",
                             "先保存工程并另存需要的录音，再重新加载目标插件。");
        case Stage::missing:
            return text (zh, "Check the Windows instrument installation or its portable AgentBridge folder.",
                             "请检查 Windows 乐器版安装或便携版中的 AgentBridge 目录。");
        case Stage::launch:
            return text (zh, "Check the Windows instrument installation, then retry TEST CONNECTION here.",
                             "检查 Windows 乐器版安装是否完整，再在本窗口点 TEST CONNECTION。");
        case Stage::noIdentity:
        case Stage::changed:
            return text (zh, "Reopen External Agent in the intended window. Discard the old prompt.",
                             "在目标窗口重新打开 External Agent，弃用旧提示。");
        case Stage::checking:
            return text (zh, "Stay on this page. The check is read-only.", "请留在此页等待只读核验。");
        case Stage::timeout:
            return text (zh, "Keep this instance open. Retry TEST CONNECTION when the host responds.",
                             "保持本实例打开，等宿主恢复响应后再点 TEST CONNECTION。");
        case Stage::failed:
            return text (zh, "Keep this instance open. Retry TEST CONNECTION here without switching targets.",
                             "保留当前实例，在这里重试 TEST CONNECTION，不要换目标。");
        case Stage::verified:
            return text (zh, "Ask the assistant on this computer and account to verify this instance read-only.",
                             "请同一电脑、同一账户的助手按新提示只读核对此实例，勿换目标。");
        case Stage::clipboard:
            return text (zh, "Use COPY PROMPT here. Ask the assistant on this computer and account to check the instance read-only.",
                             "在此点 COPY PROMPT，再请本机同一账户的助手只读核对此实例。");
        case Stage::cancelled:
        case Stage::ready:
           #if ERRA_FX_ONLY
            return text (zh, "Use TEST CONNECTION, then COPY PROMPT for your local assistant on the same account.",
                             "先点 TEST CONNECTION，再用 COPY PROMPT 将提示交给本机同一账户的助手。");
           #else
            return text (zh, "Use CHECK & COPY. Share the prompt only with a trusted local assistant on the same account.",
                             "点「检查并复制」。提示仅交给本机同一账户的可信助手。");
           #endif
    }
    return text (zh, "Reopen External Agent in the intended window.", "在目标窗口重新打开 External Agent。");
}

// A missing instance is a user-reported symptom only when the matching
// action was shown and chosen. Never infer it from Bridge exit status.
inline juce::String summary (Stage stage, bool zh, bool reported = false)
{
   #if JUCE_MAC || JUCE_LINUX
    // These panels check for files only. Never project a Windows probe
    // result, successful or otherwise, onto a Python-based installation.
    switch (stage)
    {
        case Stage::offline: case Stage::noIdentity: case Stage::changed:
        case Stage::posixPython: case Stage::posixBridge: case Stage::posixMcp:
        case Stage::posixReady: case Stage::posixCopyFailed: break;
        default: stage = Stage::noIdentity; break;
    }
   #endif
    auto phase = status (stage, zh);
    if (stage == Stage::verified)
        phase = reported ? text (zh, "User reports the assistant cannot find this instance. Local check passed.",
                                     "用户报告助手找不到实例，本机核验通过")
                         : text (zh, "Local check passed. Assistant unconfirmed.",
                                     "本机核验通过，外部助手尚未确认");
   #if ERRA_FX_ONLY
    const auto product = "ErraSynth FX";
   #else
    const auto product = "ErraSynth";
   #endif
   #if JUCE_MAC
    const auto platform = "macOS";
   #elif JUCE_LINUX
    const auto platform = "Linux";
   #else
    const auto platform = "Windows";
   #endif
    return text (zh, "Product  ", "产品　") + product
         + text (zh, "\nPlatform  ", "\n平台　") + platform
         + text (zh, "\nVersion  ", "\n版本　") + ERRA_VERSION
         + text (zh, "\nStage  ", "\n错误阶段　") + phase
         + text (zh, "\nNext step  ", "\n下一步　") + next (stage, zh);
}
}
