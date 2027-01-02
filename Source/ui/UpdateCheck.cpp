#include "UpdateCheck.h"

#include <juce_events/juce_events.h>
#include <limits>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#elif JUCE_MAC || JUCE_LINUX
 #include <dlfcn.h>
#endif

namespace osui
{
namespace update
{
namespace
{
    //  Eight seconds per attempt. Measured against the address this asks first
    //  (https://errasynth.pages.dev/version.json): six probes came back in
    //  1.0-1.7s, and one cold edge start took 8.7s. Eight covers every warm
    //  answer with margin and still gives up before the startup card has been
    //  spinning long enough to look like a hang.
    //
    //  The one cold start measured longer than this, and it will time out if it
    //  happens again. That is the correct trade rather than an oversight: the
    //  next attempt is a retry the user can trigger, while a 10s stare at
    //  "CHECKING" on every launch is a bug nobody retries. If cold starts turn
    //  out to be common in the wild, raise this to 10000 -- do not lower it.
    constexpr int kTimeoutMs = 8000;

    /** Reads an address that is either an http(s) URL or a local file.

        The local-file branch is not a fallback: it is the probe path (see the
        banner in UpdateCheck.h), and it runs the same parse and the same
        comparison as the network one so a green test there means something.
    */
    juce::String readAddress (const juce::String& address, juce::String& why,
                              bool& gotReply)
    {
        gotReply = false;

        if (! address.startsWithIgnoreCase ("http://")
            && ! address.startsWithIgnoreCase ("https://"))
        {
            const juce::File f (address);
            if (! f.existsAsFile())
            {
                why = "the file named by ERRA_SYNTH_UPDATE_URL is not there";
                return {};
            }
            gotReply = true;   // a local file answers or it does not exist; no network in it
            return f.loadFileAsString();
        }

        int status = 0;
        auto stream = juce::URL (address).createInputStream (
            juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                .withConnectionTimeoutMs (kTimeoutMs)
                .withNumRedirectsToFollow (3)
                //  GitHub answers 403 to a request with no User-Agent, and a
                //  version in it is what makes our traffic identifiable in a log
                //  rather than an anonymous GET.
                .withExtraHeaders ("User-Agent: ErraSynth/" + currentVersion()
                                   + "\r\nAccept: application/json")
                .withStatusCode (&status));

        if (stream == nullptr)
        {
            why = "the server did not answer";
            return {};
        }

        //  Bytes came back, so the network works and anything that went wrong
        //  from here is about the content. getStatusCode() is filled in by then.
        gotReply = true;

        const auto text = stream->readEntireStreamAsString();

        //  A 2xx is necessary and NOT sufficient, which is why nothing here
        //  decides success from the status code. Cloudflare Pages answers any
        //  unknown path with index.html and a 200 (measured: /nonsense-xyz
        //  returns the home page), so a missing or misnamed version.json comes
        //  back as a page of HTML wearing a 200. The only real test is whether
        //  parsePayload() finds a version in what came back - do not "optimise"
        //  this into `if (status == 200) return true`.

        if (status != 0 && (status < 200 || status > 299))
        {
            why = "the server answered " + juce::String (status);
            return {};
        }

        if (text.isEmpty())
        {
            why = "an empty answer";
            return {};
        }

        return text;
    }

    /** What Windows is set to send every request through, and whether anything
        answers there.

        This exists because of one measured failure (2026-12-12, erra's machine):
        ProxyEnable=1 with ProxyServer=127.0.0.1:7897 and no proxy process
        running. Every request failed before a byte came back, and the only thing
        on screen was a red CHECK FAILED - which reads as "the plugin is broken"
        rather than "your proxy is off". The two causes are indistinguishable
        from inside a socket, and only one of them is fixable in five seconds, so
        the failure names the one it can prove.

        It cannot route around it: JUCE opens WinINET with
        INTERNET_OPEN_TYPE_PRECONFIG (juce_Network_windows.cpp), which takes the
        proxy from these same settings, and exposes no per-request override. A
        check that cannot get out through a dead proxy can only say why.
    */
    struct ProxyGuess
    {
        bool configured = false;
        bool answering  = false;
        juce::String spec;      // "host:port", as Windows spells it
    };

#if JUCE_WINDOWS
    juce::String hostPortOf (juce::String entry)
    {
        entry = entry.trim();

        //  Explicit index checks, not fromFirstOccurrenceOf: that one returns an
        //  EMPTY string when the separator is absent (juce_String.cpp:1591),
        //  while upTo/fromLast return the whole string - so the obvious
        //  "strip the scheme if there is one" spelling turns "127.0.0.1:7897"
        //  into "", and the diagnosis silently reports nothing.
        const int equals = entry.indexOfChar ('=');
        if (equals >= 0)
            entry = entry.substring (equals + 1);          // "http=host:port"

        const int scheme = entry.indexOf ("://");
        if (scheme >= 0)
            entry = entry.substring (scheme + 3);          // "http://host:port"

        return entry.trim();
    }

    ProxyGuess probeWindowsProxy()
    {
        ProxyGuess guess;

        const juce::String key ("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows"
                                "\\CurrentVersion\\Internet Settings");

        if (juce::WindowsRegistry::getValue (key + "\\ProxyEnable", "0").getIntValue() == 0)
            return guess;

        const auto spec = juce::WindowsRegistry::getValue (key + "\\ProxyServer", {}).trim();
        if (spec.isEmpty())
            return guess;   // auto-detect with no fixed server: nothing to name

        //  "http=a:1;https=b:2" is the shape Windows writes when the two differ.
        //  https is the one this check needs, http is the next best answer.
        juce::String chosen;
        for (const auto& part : juce::StringArray::fromTokens (spec, ";", ""))
        {
            const auto p = part.trim();
            if (p.isEmpty() || p.startsWithIgnoreCase ("socks"))
                continue;

            if (p.contains ("="))
            {
                const auto scheme = p.upToFirstOccurrenceOf ("=", false, false);
                if (scheme.equalsIgnoreCase ("https"))
                {
                    chosen = hostPortOf (p);
                    break;
                }
                if (scheme.equalsIgnoreCase ("http") && chosen.isEmpty())
                    chosen = hostPortOf (p);
            }
            else
            {
                chosen = hostPortOf (p);
                break;
            }
        }

        const auto host = chosen.upToLastOccurrenceOf (":", false, false).trim();
        const int port = chosen.fromLastOccurrenceOf (":", false, false).getIntValue();

        if (host.isEmpty() || port <= 0)
            return guess;   // configured, but not in a shape we can dial

        guess.configured = true;
        guess.spec = host + ":" + juce::String (port);

        //  A TCP connect is the honest test: the proxy answering on its port is
        //  exactly what "the proxy is running" means. Short timeout, because this
        //  runs on a worker thread after the check has already failed and must
        //  not add a second wait to it.
        juce::StreamingSocket socket;
        guess.answering = socket.connect (host, port, 800);
        socket.close();

        return guess;
    }
#else
    //  Only Windows is diagnosed: it is where the failure was seen, and where a
    //  system-wide proxy is written down in a place that can be read.
    ProxyGuess probeWindowsProxy() { return {}; }
#endif

    // Every channel uses three numbers, optionally a fourth revision.
    // Validate before the permissive comparison can discard a channel suffix.
    bool stableVersion (juce::String v)
    {
        v = v.trim();
        if (v.startsWithIgnoreCase ("v"))
            v = v.substring (1);

        const auto parts = juce::StringArray::fromTokens (v, ".", "");
        if (parts.size() != 3 && parts.size() != 4)
            return false;
        for (const auto& part : parts)
            if (part.isEmpty() || part.length() > 10 || ! part.containsOnly ("0123456789")
                || part.getLargeIntValue() > std::numeric_limits<int>::max())
                return false;
        return true;
    }

    juce::String platform (Channel c)
    {
        switch (c)
        {
            case Channel::windows:  return "windows";
            case Channel::macArm:   return "macos-arm64";
            case Channel::macIntel: return "macos-x86_64";
            case Channel::linuxX64: return "linux-x86_64";
            default:                return {};
        }
    }

    juce::Array<int> versionNumbers (juce::String v)
    {
        v = v.trim();
        if (v.startsWithIgnoreCase ("v"))
            v = v.substring (1);

        // Local build suffixes do not take part in numeric ordering.
        v = v.upToFirstOccurrenceOf ("-", false, false);
        v = v.upToFirstOccurrenceOf ("+", false, false);

        juce::Array<int> out;
        for (const auto& part : juce::StringArray::fromTokens (v, ".", ""))
            out.add (part.trim().getIntValue());
        return out;
    }
}

Channel currentChannel()
{
   #if JUCE_WINDOWS
    return Channel::windows;
   #elif JUCE_MAC && (defined (__aarch64__) || defined (__arm64__))
    return Channel::macArm;
   #elif JUCE_MAC && defined (__x86_64__)
    return Channel::macIntel;
   #elif JUCE_LINUX && defined (__x86_64__)
    return Channel::linuxX64;
   #else
    return Channel::unsupported;
   #endif
}

juce::String versionJsonUrl (Channel c)
{
    if (platform (c).isEmpty()) return {};
    const auto overrideUrl = juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_UPDATE_URL", {});
    if (overrideUrl.isNotEmpty()) return overrideUrl;
    if (c == Channel::windows) return "https://errasynth.pages.dev/version.json";
    return "https://errasynth.pages.dev/version-" + platform (c) + ".json";
}

juce::String releasesApiUrl (Channel c)
{
    if (platform (c).isEmpty()) return {};
    if (c == Channel::windows) return "https://api.github.com/repos/Erraticer/errasynth/releases/latest";
    return "https://raw.githubusercontent.com/Erraticer/errasynth/main/site/version-" + platform (c) + ".json";
}

juce::String releasePageUrl (Channel c, bool chinese)
{
    auto product = platform (c);
    if (product.isEmpty()) return {};
   #if ERRA_FX_ONLY
    if (c == Channel::windows) product += "-fx";
   #endif
    return juce::String ("https://errasynth.pages.dev/") + (chinese ? "zh/#" : "#") + product;
}

juce::String loadedBinaryPath()
{
    // A host can load several copies of this build. Use an address local to
    // this image. Do not guess a directory from a registry entry or the cwd.
    static int anchor;
    juce::String path;
   #if JUCE_WINDOWS
    HMODULE module = nullptr;
    if (! ::GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                                  | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                 reinterpret_cast<LPCWSTR> (&anchor), &module) || module == nullptr)
        return {};
    constexpr DWORD capacity = 32768;
    juce::HeapBlock<wchar_t> buffer (capacity);
    const auto n = ::GetModuleFileNameW (module, buffer.getData(), capacity);
    if (n == 0 || n >= capacity) return {};
    path = juce::String (buffer.getData(), n);
   #elif JUCE_MAC || JUCE_LINUX
    Dl_info info {};
    if (! ::dladdr (&anchor, &info) || info.dli_fname == nullptr || info.dli_fname[0] != '/') return {};
    if (! juce::CharPointer_UTF8::isValidString (info.dli_fname, std::numeric_limits<int>::max())) return {};
    path = juce::String::fromUTF8 (info.dli_fname);
   #endif
    return juce::File::isAbsolutePath (path) && ! path.containsAnyOf ("\r\n\t")
             ? path : juce::String();
}

juce::String upgradeAdvice (Channel channel, bool chinese)
{
    auto text = [chinese] (const char* en, const char* zh)
    {
        return juce::String::fromUTF8 (chinese ? zh : en);
    };
    auto note = text ("Back up projects, presets and settings. Quit the host, app and Bridge.\n\n",
                      "先备份工程、预设和设置，退出宿主、独立程序和 Bridge。\n\n");
    switch (channel)
    {
        case Channel::windows:
            note += text ("For Setup, choose the original user scope and folder. No uninstall needed.\n"
                          "For ZIP, extract everything to a new empty folder. Copies may share presets.\n"
                          "For manual VST3 updates, copy the entire .vst3 folder including Contents. Scan only one copy.\n",
                          "安装版沿用原安装范围和目录，无需先卸载。\n"
                          "ZIP 版完整解压到新的空目录。不同副本可能共用预设库。\n"
                          "手动更新 VST3 时，复制包含 Contents 的整个 .vst3 文件夹，让宿主只扫描一份。\n");
            break;
        case Channel::macArm:
        case Channel::macIntel:
            note += text ("Replace the entire app, VST3 or AU bundle for ", "请整体替换对应的 app、VST3 或 AU 包，使用 ")
                  + (channel == Channel::macArm ? "Apple Silicon (arm64)" : "Intel (x86_64)")
                  + text (".\n", " 版。\n");
            break;
        case Channel::linuxX64:
            note += text ("Unpack Linux x86_64 into a new empty folder. For VST3, copy the entire .vst3 folder including Contents.\n",
                          "Linux x86_64 版解压到新的空目录。手动更新 VST3 时，复制包含 Contents 的整个 .vst3 文件夹。\n");
            break;
        default: return {};
    }
    note += text ("\nAfter rescanning, verify the version and path here.\n",
                  "\n重新扫描后，在这里核对版本和路径。\n");
   #if ERRA_FX_ONLY
    note += text ("FX uses the instrument's Bridge. Check its path and copy a fresh prompt from the target FX instance.",
                  "FX 使用乐器版的 Bridge。核对其路径，再从目标 FX 实例复制新提示。");
   #else
    note += text ("For external agents, check the Bridge path and copy a fresh prompt from the target instance.",
                  "如需外接助手，核对 Bridge 路径，再从目标实例复制新提示。");
   #endif
    return note;
}

bool isNewerVersion (const juce::String& candidate, const juce::String& current)
{
    if (! stableVersion (candidate))
        return false;
    const auto a = versionNumbers (candidate);
    const auto b = versionNumbers (current);

    if (a.isEmpty())
        return false;

    for (int i = 0; i < juce::jmax (a.size(), b.size()); ++i)
    {
        const int x = i < a.size() ? a[i] : 0;
        const int y = i < b.size() ? b[i] : 0;
        if (x != y)
            return x > y;
    }

    return false;   // equal, including "0.5.0" against "0.5.0.0"
}

Result parsePayload (const juce::String& payload, const juce::String& current, Channel channel)
{
    Result r;

    const auto parsed = juce::JSON::parse (payload);
    const auto* obj = parsed.getDynamicObject();
    if (obj == nullptr)
    {
        r.state = Result::State::failed;
        r.detail = "the answer was not JSON";
        return r;
    }

    //  `version` is our own file's field; `tag_name` is GitHub's. One parser for
    //  both sources is the point - see the banner in the header.
    auto version = obj->getProperty ("version").toString().trim();
    if (version.isEmpty())
        version = obj->getProperty ("tag_name").toString().trim();

    if (version.isEmpty())
    {
        r.state = Result::State::failed;
        r.detail = "no version in it";
        return r;
    }

    // The old Windows feed and GitHub Latest have no platform property.
    // The other channels require an exact architecture and a plain version.
    const auto name = platform (channel);
    const auto& target = obj->getProperty ("platform");
    if (name.isEmpty() || (obj->hasProperty ("platform") && (! target.isString() || target.toString() != name))
        || (channel != Channel::windows && (! obj->hasProperty ("platform")
            || ! obj->hasProperty ("version") || obj->hasProperty ("tag_name"))))
    {
        r.state = Result::State::failed;
        r.detail = "no release for this platform";
        return r;
    }

    // A rejected answer must leave no download target and let fetch try its fallback.
    for (const auto* key : { "draft", "prerelease" })
    {
        const auto& flag = obj->getProperty (key);
        if (obj->hasProperty (key) && (! flag.isBool() || static_cast<bool> (flag)))
        {
            r.state = Result::State::failed;
            r.detail = "not a published channel update";
            return r;
        }
    }
    const auto tag = obj->getProperty ("tag_name").toString().trim();
    if (! stableVersion (version)
        || (obj->hasProperty ("version") && ! obj->getProperty ("version").isString())
        || (obj->hasProperty ("tag_name") && (! obj->getProperty ("tag_name").isString()
                                              || ! stableVersion (tag)
                                              || versionNumbers (tag) != versionNumbers (version))))
    {
        r.state = Result::State::failed;
        r.detail = "no valid numeric release version";
        return r;
    }

    //  A tag is written `v0.4.1`; the `version` field of version.json is written
    //  `0.4.1`. One shape for the button, whichever source answered - without
    //  this the same build says "GET v0.4.1" when the API replies and
    //  "GET 0.4.1" when the file does.
    if (version.startsWithIgnoreCase ("v"))
        version = version.substring (1);

    // Never open a URL supplied by a feed, mirror or test override.
    r.version = version;
    r.url = releasePageUrl (channel);

    if (isNewerVersion (version, current))
    {
        r.state = Result::State::newer;
        r.detail = "v" + version + " is available";
    }
    else
    {
        r.state = Result::State::upToDate;
        r.detail = "v" + current + " is the latest";
        if (isNewerVersion (current, version))
        {
            r.state = Result::State::localAhead;
            r.detail = "Installed v" + current + " is newer than published v" + version;
        }
    }

    return r;
}

Result fetch (const juce::String& current)
{
    juce::String why;

    if (currentChannel() == Channel::unsupported)
        return {};

    // Always try the site first. The backup must describe this same platform.
    //  An override is a probe, and a probe must be the only thing consulted - so
    //  it skips the API entirely and *is* the file.
    const bool overridden = std::getenv ("ERRA_SYNTH_UPDATE_URL") != nullptr;

    juce::String whyFile;
    bool fileReplied = false;
    const auto file = readAddress (versionJsonUrl(), whyFile, fileReplied);

    bool apiReplied = false;

    if (file.isNotEmpty())
    {
        auto r = parsePayload (file, current);
        if (r.state != Result::State::failed)
            return r;

        why = r.detail;   // "the answer was not JSON" - a reply, but the wrong one
    }
    else
    {
        why = whyFile;
    }

    if (! overridden)
    {
        juce::String whyApi;
        const auto api = readAddress (releasesApiUrl(), whyApi, apiReplied);

        if (api.isNotEmpty())
        {
            auto r = parsePayload (api, current);
            if (r.state != Result::State::failed)
                return r;

            if (why.isEmpty())
                why = r.detail;
        }
        else if (why.isEmpty())
        {
            why = whyApi;
        }
    }

    Result r;
    r.state = Result::State::failed;
    r.detail = why.isNotEmpty() ? why : juce::String ("no answer");

    //  Neither address produced a byte: that is a network-level failure, and the
    //  proxy is the usual reason on a Windows machine where the check used to
    //  work. Say which one it was, in words a user can act on - "the server did
    //  not answer" is true and useless. Nothing is replaced when a source did
    //  reply (a 404, an HTML page): those are answers, and they are already
    //  described precisely.
    if (! overridden && ! fileReplied && ! apiReplied)
    {
        const auto proxy = probeWindowsProxy();

        if (proxy.configured)
            r.detail = proxy.answering
                ? "no answer - Windows routes this through the proxy " + proxy.spec
                      + ", which is running but did not deliver it"
                : "no answer - Windows routes this through the proxy " + proxy.spec
                      + ", and nothing is running there (start it, or turn the proxy off"
                        " in Windows settings)";
    }

    return r;
}

// ---------------------------------------------------------------------------

Checker::~Checker()
{
    if (state_ != nullptr)
        state_->cancelled.store (true);
}

const Result& Checker::result() const
{
    static const Result never;
    return state_ != nullptr ? state_->result : never;
}

void Checker::start (Callback done)
{
    //  A second start abandons the first: its callback finds this flag set and
    //  returns without touching anything, so the newest request is the only one
    //  whose answer is delivered.
    if (state_ != nullptr)
        state_->cancelled.store (true);

    auto state = std::make_shared<State>();
    state->result.state = Result::State::checking;
    state_ = state;

    const juce::String current = currentVersion();
    std::weak_ptr<State> weak = state;

    juce::Thread::launch ([weak, done, current]
    {
        const auto answer = fetch (current);

        juce::MessageManager::callAsync ([weak, done, answer]
        {
            auto s = weak.lock();
            if (s == nullptr || s->cancelled.load())
                return;

            s->result = answer;
            if (done != nullptr)
                done (s->result);
        });
    });
}
}
}
