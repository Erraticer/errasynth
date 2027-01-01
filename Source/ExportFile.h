#pragma once
#include <juce_core/juce_core.h>
#include <cstdio>
#include <filesystem>
#include <algorithm>
#include <array>
#include <cstring>
#if JUCE_LINUX
 #include <fcntl.h>
#endif

namespace errasynth::exportfile
{
    enum class Policy { createNew, replaceConfirmed };

    // The temporary file is always a sibling. Only an exact, confirmed path may
    // be replaced. Generated names must stay exclusive even across two instances.
    inline bool commit (const juce::File& staged, const juce::File& target, Policy mode)
    {
        const auto from = std::filesystem::u8path (staged.getFullPathName().toRawUTF8());
        const auto to   = std::filesystem::u8path (target.getFullPathName().toRawUTF8());
        std::error_code error;
        if (mode == Policy::replaceConfirmed)
        {
            std::filesystem::rename (from, to, error);
            return ! error;
        }

       #if JUCE_WINDOWS
        return ::_wrename (from.c_str(), to.c_str()) == 0;
       #elif JUCE_MAC && defined (RENAME_EXCL)
        return ::renamex_np (from.c_str(), to.c_str(), RENAME_EXCL) == 0;
       #elif JUCE_LINUX && defined (RENAME_NOREPLACE) && defined (AT_FDCWD)
        return ::renameat2 (AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0;
       #else
        std::filesystem::create_hard_link (from, to, error);
        return ! error; // TemporaryFile removes the staging name.
       #endif
    }

    struct Destination
    {
        juce::File file;
        Policy mode = Policy::createNew;
    };

    // Explicit permission applies only to the selected path, never an
    // extension we append or a filename we generated.
    inline Destination midiDestination (juce::File selected, Policy mode = Policy::createNew)
    {
        if (selected == juce::File{} || selected.isDirectory()) return {};
        if (selected.hasFileExtension ("mid;midi"))
            return { selected, mode };
        if (selected.getFileExtension().isNotEmpty()) return {};
        const auto withSuffix = selected.withFileExtension ("mid");
        if (withSuffix.exists()) return {};
        return { withSuffix, Policy::createNew };
    }

    // Preserve the original SMF bytes (including controllers and tempo).
    // File is passed by value so JUCE's path conversion cache stays local.
    inline bool writeBytes (juce::File file, const void* data, size_t size, Policy mode)
    {
        if (data == nullptr || size == 0 || file == juce::File{} || file.isDirectory())
            return false;
        if (! file.exists())
            mode = Policy::createNew;
        else if (mode == Policy::createNew)
            return false;

        const juce::TemporaryFile pending (file, file.getSiblingFile (juce::Uuid().toString() + ".tmp"));
        const auto& temp = pending.getFile();
        {
            juce::FileOutputStream out (temp);
            if (! out.openedOk() || out.getPosition() != 0 || ! out.write (data, size))
                return false;
            out.flush();
            if (out.getStatus().failed()) return false;
        }
        {
            juce::FileInputStream in (temp);
            if (! in.openedOk() || in.getTotalLength() != (juce::int64) size)
                return false;
            std::array<char, 8192> check;
            for (size_t offset = 0; offset < size;)
            {
                const auto n = (int) std::min (size - offset, check.size());
                if (in.read (check.data(), n) != n
                    || std::memcmp (check.data(), static_cast<const char*> (data) + offset, (size_t) n) != 0)
                    return false;
                offset += (size_t) n;
            }
        }
        return commit (temp, file, mode);
    }
}
