// Windows only. No network or settings. Optional inputs are saved site and releases/latest JSON.
#include "ui/UpdateCheck.h"
#include <cstdio>

int main (int argc, char** argv)
{
    using namespace osui::update;
    using State = Result::State;
    int checks = 0, failures = 0;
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
        auto r = parsePayload (payload, "0.4.23");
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

    auto r = parsePayload (R"({"version":"  V0.4.24  ","url":"site"})", "0.4.9");
    check (r.state == State::newer && r.version == "0.4.24" && r.url == "site", "site");
    r = parsePayload (R"({"tag_name":"v0.4.24","draft":false,"prerelease":false,"url":"api","html_url":"page"})", "0.4.23");
    check (r.state == State::newer && r.version == "0.4.24" && r.url == "page", "release");
    r = parsePayload (R"({"version":"0.4.24","tag_name":"v0.4.24"})", "0.4.24");
    check (r.state == State::upToDate && r.url == releasePageUrl(), "equal");
    check (isNewerVersion ("0.4.24.1", "0.4.24"), "revision");
    check (! isNewerVersion ("v0.4.24", "0.4.24.0"), "padded");
    r = parsePayload (R"({"version":"0.4.23"})", "0.4.24");
    check (r.state == State::localAhead && r.detail.contains ("0.4.23")
           && r.detail.contains ("0.4.24") && ! r.detail.contains ("is the latest"), "ahead");

    for (int i = 1; i < argc; ++i)
    {
        auto file = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i]);
        auto text = file.loadFileAsString();
        auto data = juce::JSON::parse (text);
        auto v = data.getProperty ("tag_name", data.getProperty ("version", "")).toString();
        if (v.startsWithIgnoreCase ("v")) v = v.substring (1);
        auto page = data.getProperty ("html_url", data.getProperty ("url", "")).toString();
        r = parsePayload (text, "0.0.0");
        check (r.state == State::newer && r.version == v && r.url == page, file.getFileName());
        check (parsePayload (text, v).state == State::upToDate, "same " + file.getFileName());
    }
    std::printf ("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
