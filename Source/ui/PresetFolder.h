#pragma once
#include <juce_core/juce_core.h>
#include <filesystem>
#if ! JUCE_WINDOWS
 #include <unistd.h>
#endif

namespace osui::presetfolder
{
    inline constexpr auto launchFailed = "Could not open the presets folder. Check folder permissions.";

    inline bool canBrowse (const std::filesystem::path& target)
    {
        if (! target.has_relative_path()) return false;
       #if JUCE_WINDOWS
        // A UNC share itself (\\server\share) also has a relative component.
        if (target.root_name().native().size() > 2 && target.relative_path().parent_path().empty())
            return false;
       #else
        if (::access (target.c_str(), R_OK | X_OK) != 0) return false;
       #endif
        std::error_code ec;
        const std::filesystem::directory_iterator first (target, ec);
        return ! ec;
    }

    // Read-only counterpart of erraSynthContentDir(). Calling presetRoots() here
    // would also create content folders and seed factory files. Keep the scanner's
    // fallback rule: a missing leaf with an existing parent stays configured.
    template <typename Open>
    juce::String open (const juce::String& setting, const juce::String& environment,
                       const juce::File& documents, Open launch)
    {
        namespace fs = std::filesystem;
        const auto& path = setting.isNotEmpty() ? setting : environment;
        juce::File root;
        if (path.isNotEmpty())
        {
           #if JUCE_WINDOWS
            if (! fs::path (path.toWideCharPointer()).is_absolute())
           #else
            if (! juce::File::isAbsolutePath (path))
           #endif
                return "Check the CONTENT path in Settings.";
            root = juce::File (path);
        }

        const bool fallback = path.isNotEmpty() && ! root.isDirectory() && ! root.getParentDirectory().isDirectory();
        if (path.isEmpty() || fallback)
        {
            if (documents.isRoot() || ! documents.isDirectory())
                return "Documents unavailable. Check CONTENT in Settings.";
            root = documents.getChildFile ("ErraSynth");
        }

        const auto folder = root.getChildFile ("Presets");
        if (! folder.isDirectory())
            return "Presets folder unavailable. Check CONTENT in Settings.";

        // Check the target too: a junction or symlink may point to a volume root.
        // Listing an empty or read-only folder is fine; no write probe is needed.
        std::error_code ec;
        const auto target = fs::canonical (fs::u8path (folder.getFullPathName().toRawUTF8()), ec);
        if (ec || ! canBrowse (target))
            return "Cannot access Presets. Check CONTENT and folder permissions.";

        if (! launch (folder)) return launchFailed;
        return fallback ? "Opened default Presets. Check CONTENT in Settings." : juce::String();
    }
}
