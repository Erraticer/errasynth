#pragma once

#include <filesystem>
#include <string>

// Content and generated audio are user data. A bundle is never a destination,
// including when an existing parent is a symbolic link into one.
namespace erraMac
{
    inline bool outsideBundle (const std::filesystem::path& path)
    {
        if (! path.is_absolute()) return false;
        const auto allowed = [] (const std::filesystem::path& candidate)
        {
            for (const auto& part : candidate)
            {
                auto ext = part.extension().string();
                for (auto& ch : ext)
                    if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
                if (ext == ".app" || ext == ".component" || ext == ".vst3" || ext == ".bundle")
                    return false;
            }
            return true;
        };
        std::error_code error;
        auto resolved = std::filesystem::weakly_canonical (path, error);
        return ! error && allowed (path) && allowed (resolved);
    }

    inline bool absolute (const juce::String& s)
    {
        return s.startsWithChar ('/') || s.startsWith ("~/");
    }

    inline bool accepts (const juce::File& f)
    {
        return outsideBundle (std::filesystem::u8path (f.getFullPathName().toStdString()));
    }

    inline bool selectable (const juce::File& f, bool allowNewFolder)
    {
        if (! accepts (f)) return false;
        if (f.exists()) return f.isDirectory() && f.hasReadAccess() && f.hasWriteAccess();
        const auto parent = f.getParentDirectory();
        return allowNewFolder && parent.isDirectory() && parent.hasReadAccess() && parent.hasWriteAccess();
    }

    inline bool matches (const juce::String& input, const juce::File& f)
    {
        return absolute (input) && juce::File (input) == f;
    }
}
