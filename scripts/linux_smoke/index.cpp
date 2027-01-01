// Run only inside regression.py's disposable profile.
#include "PresetIndex.h"
#include <cstdio>
#include <curl/curl.h>
#include <cstring>
using P = ErraSynthAudioProcessor;
using File = juce::File;
#define CHECK(expr) do { if (!(expr)) { std::printf ("FAIL index line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

static File root (const char* name)
{
    return File (juce::SystemStats::getEnvironmentVariable (name, {}));
}

static bool has (const erraindex::Rows& rows, const File& file,
                 const char* library, const char* author)
{
    for (const auto& r : rows)
        if (r.file.getFullPathName() == file.getFullPathName())
            return r.library == library && r.author == author;
    return false;
}

int main()
{
    CHECK (juce::SystemStats::getEnvironmentVariable ("ERRA_LIVE_TEST", "") == "private");
    const auto* curl = curl_version_info (CURLVERSION_FIRST);
    CHECK (curl != nullptr && curl->ssl_version != nullptr && curl->protocols != nullptr);
    bool https = false;
    for (auto p = curl->protocols; *p != nullptr; ++p)
        if (std::strcmp (*p, "https") == 0) https = true;
    CHECK (https);
    std::printf ("PASS HTTPS available in libcurl %s\n", curl->version);
    juce::ScopedJuceInitialiser_GUI gui;
    const auto home = File::getCurrentWorkingDirectory();
    CHECK (root ("HOME") == home && root ("XDG_CONFIG_HOME").isAChildOf (home));
    const auto content = root ("ERRA_SYNTH_CONTENT_DIR");
    const auto vital = root ("ERRA_SYNTH_VITAL_DIR");
    const auto s1 = root ("ERRA_SYNTH_SERUM_DIR"), s2 = root ("ERRA_SYNTH_SERUM2_DIR");
    for (auto dir : {content, vital, s1, s2})
        CHECK (dir.isAChildOf (home) && dir.isDirectory());
    CHECK (s1.getChildFile ("Tables").createDirectory().wasOk());
    CHECK (s2.getChildFile ("Tables").createDirectory().wasOk());
    const auto bank = content.getChildFile ("Presets").getChildFile (juce::String::fromUTF8 ("测试 Bank"));
    CHECK (! bank.exists() && bank.createDirectory().wasOk());
    const auto a = bank.getChildFile ("Lead.ErraSynth"), b = bank.getChildFile ("lead.ErraSynth");
    const auto v = vital.getChildFile ("Test.vital");
    CHECK (a.replaceWithText ("{\"author\":\"alpha\"}"));
    CHECK (b.replaceWithText ("{\"author\":\"delta\"}"));
    CHECK (v.replaceWithText ("{\"author\":\"echo\"}"));
    const juce::Time stamp (static_cast<juce::int64> (1700000000000LL));
    CHECK (a.setLastModificationTime (stamp));
    CHECK (P::presetRoots().size() == 4);
    const auto rows = P::scanPresetLibrary();
    CHECK (has (rows, a, "ErraSynth", "alpha") && has (rows, b, "ErraSynth", "delta"));
    CHECK (has (rows, v, "Vital", "echo"));
    std::vector<int> dup;
    int count = 0;
    erraindex::duplicates (rows, dup, count);
    CHECK (count == 0 && dup.size() == rows.size());
    std::puts ("PASS index roots=4 unicode spaces mixed-extension case-distinct Vital");
    const auto size = a.getSize();
    CHECK (a.replaceWithText ("{\"author\":\"bravo\"}"));
    CHECK (a.setLastModificationTime (stamp) && a.getLastModificationTime() == stamp && a.getSize() == size);
    P::invalidatePresetLibraryCache();
    CHECK (has (P::scanPresetLibrary(), a, "ErraSynth", "alpha"));
    std::puts ("PASS index control same-size same-mtime normal-scan=alpha");
    P::invalidatePresetLibraryCache();
    const auto updated = P::scanPresetLibrary (false, true);
    CHECK (has (updated, a, "ErraSynth", "bravo") && has (updated, b, "ErraSynth", "delta"));
    P::invalidatePresetLibraryCache();
    const auto again = P::scanPresetLibrary();
    CHECK (has (again, a, "ErraSynth", "bravo") && has (again, b, "ErraSynth", "delta"));
    std::puts ("PASS index manual-reread=bravo cached=bravo");
    CHECK (b.deleteFile() && a.replaceWithText ("{\"author\":\"longer\"}"));
    P::invalidatePresetLibraryCache();
    const auto changed = P::scanPresetLibrary();
    CHECK (has (changed, a, "ErraSynth", "longer"));
    for (const auto& r : changed) CHECK (r.file.getFullPathName() != b.getFullPathName());
    std::puts ("PASS index ordinary edit and removal");
    return 0;
}
