// No network or settings. Optional inputs are saved feeds for the current platform.
#include "ui/UpdateCheck.h"
#include <cstdio>

int main (int argc, char** argv)
{
    using namespace osui::update;
    using State = Result::State;
    int checks = 0, failures = 0;
    auto windows = [] (const juce::String& payload, const juce::String& current)
    {
        return parsePayload (payload, current, Channel::windows);
    };
    auto check = [&] (bool ok, const juce::String& label)
    {
        ++checks;
        if (! ok)
        {
            std::printf ("FAIL %s\n", label.toRawUTF8());
            ++failures;
        }
    };
    auto reject = [&] (const juce::String& payload)
    {
        auto r = windows (payload, "0.4.23");
        check (r.state == State::failed && r.version.isEmpty() && r.url.isEmpty()
               && r.detail.isNotEmpty(), payload);
    };

    for (const char* v : { "bad", "v", "vv0.4.24", ".4.24", "0.4.", "0..24", "0.4.24rc3",
                           "0.4.24-rc3", "v0.4.24-linux-pilot.1", "v0.4.24-macos-beta.1",
                           "0.4.24+dev", "0.4.24.0-rc", "0.4. 24", "0.4.2147483648", "1.2.3.4.5" })
    {
        auto s = juce::String (v);
        reject ("{\"version\":\"" + s + "\"}");
        reject ("{\"tag_name\":\"" + s + "\"}");
        check (! isNewerVersion (s, "0.4.23"), s);
    }
    for (const char* payload : {
             "{}", "<html>", R"({"version":123})", R"({"version":true})",
             R"({"tag_name":"v0.4.24","draft":true})",
             R"({"version":"0.4.24","prerelease":true})",
             R"({"tag_name":"v0.4.24","prerelease":"false"})",
             R"({"version":"0.4.24","draft":null})",
             R"({"version":"0.4.24","tag_name":"v0.4.24-rc3"})",
             R"({"version":"0.4.24","tag_name":"v0.4.25"})" })
        reject (payload);

    const auto winPage = releasePageUrl (Channel::windows);
   #if ERRA_FX_ONLY
    check (winPage == "https://errasynth.pages.dev/#windows-fx", "FX download tab");
   #else
    check (winPage == "https://errasynth.pages.dev/#windows", "Windows download tab");
   #endif
    const auto path = loadedBinaryPath();
   #if JUCE_WINDOWS
    check (path.endsWithIgnoreCase (".exe"), "probe resolves its own executable");
   #endif
    check (path.isEmpty() || juce::File::isAbsolutePath (path), "no guessed relative path");
    for (const auto zh : { false, true })
    {
        auto win = upgradeAdvice (Channel::windows, zh);
        check (win.contains ("ZIP") && win.contains ("VST3") && win.contains ("Bridge")
               && win.contains (".vst3") && win.contains ("Contents")
               && win.contains (juce::String::fromUTF8 (zh ? "原安装范围" : "original user scope"))
               && win.contains (juce::String::fromUTF8 (zh ? "新的空目录" : "new empty folder")),
               "setup and ZIP have different upgrade paths");
        auto arm = upgradeAdvice (Channel::macArm, zh);
        auto intel = upgradeAdvice (Channel::macIntel, zh);
        auto linuxGuide = upgradeAdvice (Channel::linuxX64, zh);
        check (arm.contains ("arm64") && ! arm.contains ("Intel") && arm.contains ("AU")
               && intel.contains ("x86_64") && ! intel.contains ("arm64") && intel.contains ("AU")
               && linuxGuide.contains ("Linux x86_64") && ! linuxGuide.contains ("AU")
               && linuxGuide.contains (".vst3") && linuxGuide.contains ("Contents")
               && upgradeAdvice (Channel::unsupported, zh).isEmpty(), "channel-specific upgrade hints");
    }
    auto r = windows (R"({"version":"  V0.4.24  ","url":"site"})", "0.4.9");
    check (r.state == State::newer && r.version == "0.4.24" && r.url == winPage, "site");
    r = windows (R"({"tag_name":"v0.4.24","draft":false,"prerelease":false,"url":"api","html_url":"page"})", "0.4.23");
    check (r.state == State::newer && r.version == "0.4.24" && r.url == winPage, "release");
    r = windows (R"({"version":"0.4.24","tag_name":"v0.4.24"})", "0.4.24");
    check (r.state == State::upToDate && r.url == winPage, "equal");
    check (isNewerVersion ("0.4.24.1", "0.4.24"), "revision");
    check (! isNewerVersion ("v0.4.24", "0.4.24.0"), "padded");
    r = windows (R"({"version":"0.4.23"})", "0.4.24");
    check (r.state == State::localAhead && r.detail.contains ("0.4.23")
           && r.detail.contains ("0.4.24") && ! r.detail.contains ("is the latest"), "ahead");

    struct Row { Channel channel; const char* platform; };
    for (auto row : { Row { Channel::macArm, "macos-arm64" }, Row { Channel::macIntel, "macos-x86_64" },
                      Row { Channel::linuxX64, "linux-x86_64" } })
    {
        const auto ch = row.channel;
        const auto name = juce::String (row.platform);
        const auto file = "version-" + name + ".json";
        const auto payload = "{\"platform\":\"" + name + "\",\"version\":\"0.4.30\",\"url\":\"ignored\"}";
        if (std::getenv ("ERRA_SYNTH_UPDATE_URL") == nullptr)
            check (versionJsonUrl (ch) == "https://errasynth.pages.dev/" + file, file);
        check (releasesApiUrl (ch) == "https://raw.githubusercontent.com/Erraticer/errasynth/main/site/" + file,
               name + " fallback");
        check (releasePageUrl (ch, true) == "https://errasynth.pages.dev/zh/#" + name, name + " zh");
        auto hit = parsePayload (payload, "0.4.29", ch);
        check (hit.state == State::newer && hit.url == "https://errasynth.pages.dev/#" + name, name);
        check (parsePayload (payload, "0.4.30", ch).state == State::upToDate, name + " same");
        check (parsePayload (payload, "0.4.31", ch).state == State::localAhead, name + " ahead");
        for (auto other : { Channel::windows, Channel::macArm, Channel::macIntel, Channel::linuxX64, Channel::unsupported })
            if (other != ch)
            {
                auto wrong = parsePayload (payload, "0.1.0", other);
                check (wrong.state == State::failed && wrong.url.isEmpty() && wrong.version.isEmpty(), name + " wrong channel");
            }
        for (const auto& bad : { juce::String ("{\"version\":\"9.9.9\"}"), juce::String ("{\"tag_name\":\"v9.9.9\"}"),
                                 payload.replace ("0.4.30", "0.4.31-rc.1"),
                                 payload.replace ("\"url\"", "\"draft\":true,\"url\""),
                                 payload.replace ("\"url\"", "\"tag_name\":\"v0.4.30\",\"url\"") })
            check (parsePayload (bad, "0.1.0", ch).state == State::failed, name + " reject");
    }
    check (versionJsonUrl (Channel::unsupported).isEmpty() && releasesApiUrl (Channel::unsupported).isEmpty()
           && releasePageUrl (Channel::unsupported).isEmpty(), "no implicit Windows fallback");

    for (int i = 1; i < argc; ++i)
    {
        auto file = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i]);
        auto text = file.loadFileAsString();
        auto data = juce::JSON::parse (text);
        auto v = data.getProperty ("tag_name", data.getProperty ("version", "")).toString();
        if (v.startsWithIgnoreCase ("v")) v = v.substring (1);
        r = parsePayload (text, "0.0.0");
        check (r.state == State::newer && r.version == v && r.url == releasePageUrl(), file.getFileName());
        check (parsePayload (text, v).state == State::upToDate, "same " + file.getFileName());
    }
    std::printf ("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
