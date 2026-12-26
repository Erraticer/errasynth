// Run only inside regression.py's disposable profile.
#include "PresetIndex.h"
#include <cstdio>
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
    const auto a = bank.getChildFile ("Lead.ErraSynth"), b = bank.getChildFile ("lead.ErraSynth");
    const auto v = vital.getChildFile ("Test.vital");
    const auto cache = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("ErraSynth");
    CHECK (cache.isAChildOf (home));
    const auto legacy = cache.getChildFile ("fxp-meta.json");
    const auto exact = cache.getChildFile ("fxp-meta-exact.json");
    const auto phase = juce::SystemStats::getEnvironmentVariable ("ERRA_INDEX_PHASE", "");
    const juce::Time stamp (static_cast<juce::int64> (1700000000000LL));
    const auto pair = [&] (const erraindex::Rows& rows, const char* upper, const char* lower)
    {
        return rows.size() == 3 && has (rows, a, "ErraSynth", upper) && has (rows, b, "ErraSynth", lower)
            && has (rows, v, "Vital", "echo");
    };
    CHECK (P::presetRoots().size() == 4);
    CHECK (a.getSize() == b.getSize() && a.getLastModificationTime() == stamp && b.getLastModificationTime() == stamp);
    if (phase == "cold")
    {
        CHECK (! exact.exists() && ! legacy.exists());
        CHECK (cache.createDirectory().wasOk() && legacy.replaceWithText ("legacy"));
        const auto rows = P::scanPresetLibrary();
        CHECK (pair (rows, "alpha", "delta"));
        std::vector<int> dup;
        int count = 0;
        erraindex::duplicates (rows, dup, count);
        CHECK (count == 0 && dup.size() == rows.size());
        CHECK (pair (P::scanPresetLibrary(), "alpha", "delta"));
        std::puts ("PASS index roots=4 unicode spaces mixed-extension case-distinct Vital cold and warm");
    }
    else if (phase == "refresh")
    {
        CHECK (pair (P::scanPresetLibrary(), "alpha", "delta"));
        CHECK (a.replaceWithText ("{\"author\":\"bravo\"}") && a.setLastModificationTime (stamp));
        CHECK (a.getLastModificationTime() == stamp && a.getSize() == b.getSize());
        P::invalidatePresetLibraryCache();
        CHECK (pair (P::scanPresetLibrary(), "alpha", "delta"));
        std::puts ("PASS index control same-size same-mtime normal-scan=alpha");
        P::invalidatePresetLibraryCache();
        CHECK (pair (P::scanPresetLibrary (false, true), "bravo", "delta"));
        P::invalidatePresetLibraryCache();
        CHECK (pair (P::scanPresetLibrary(), "bravo", "delta"));
        std::puts ("PASS index manual-reread=bravo cached=bravo other=delta");
    }
    else if (phase == "reopen")
    {
        CHECK (pair (P::scanPresetLibrary(), "bravo", "delta"));
        CHECK (b.replaceWithText ("{\"author\":\"gamma\"}") && b.setLastModificationTime (stamp));
        CHECK (b.getLastModificationTime() == stamp && a.getSize() == b.getSize());
        CHECK (P::scanPresetLibrary (true).size() == 3);
        CHECK (pair (P::scanPresetLibrary (false, true), "bravo", "gamma"));
        std::puts ("PASS index reopen and reverse edit after menu");
    }
    else if (phase == "empty")
    {
        CHECK (pair (P::scanPresetLibrary(), "bravo", "gamma"));
        CHECK (b.deleteFile() && a.replaceWithText ("{\"author\":\"longer\"}"));
        P::invalidatePresetLibraryCache();
        const auto changed = P::scanPresetLibrary();
        CHECK (changed.size() == 2 && has (changed, a, "ErraSynth", "longer"));
        CHECK (a.deleteFile() && v.deleteFile() && P::scanPresetLibrary (false, true).empty());
        std::puts ("PASS index ordinary edit and removal then empty refresh");
    }
    else
    {
        CHECK (phase == "recreate");
        CHECK (pair (P::scanPresetLibrary(), "omega", "sigma"));
        std::puts ("PASS index recreated same names and timestamps");
    }
    CHECK (legacy.loadFileAsString() == "legacy" && exact.existsAsFile());
    return 0;
}
