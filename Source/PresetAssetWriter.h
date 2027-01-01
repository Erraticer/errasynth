#pragma once

#include <juce_core/juce_core.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>
#if JUCE_MAC
 #include "MacPresetFiles.h"
#endif

namespace preset_assets
{
// Existing assets can be referenced by other presets or backups. Never infer
// ownership from their name. Only files created by this attempt can be undone.
class AssetWriter
{
public:
    AssetWriter() = default;
    AssetWriter (const AssetWriter&) = delete;
    AssetWriter& operator= (const AssetWriter&) = delete;

    ~AssetWriter()
    {
        rollback();
        if (locked) lock.exit();
    }

    void rollback()
    {
        for (const auto& file : created)
            file.deleteFile();
        for (const auto& dir : directories)
            dir.deleteFile(); // only succeeds for an empty directory
        commit();
    }

    void commit()
    {
        created.clear();
        directories.clear();
    }

    // Write new WAVs exclusively. Reuse an existing name only on byte-for-byte
    // equality. If users put their own WAV here, retain it and choose a suffix.
    bool store (const juce::File& desired, const void* data, size_t size, juce::File& saved)
    {
        if (! data || ! size) return false;
        // A second exporter must not reuse an uncommitted file that could
        // disappear on rollback. Keep the lock through document publication.
        if (! locked)
        {
            if (! lock.enter (1000)) return false;
            locked = true;
        }
        const auto dir = desired.getParentDirectory();
        if (! dir.isDirectory())
        {
            if (! dir.createDirectory()) return false;
            directories.push_back (dir);
        }
        auto file = desired;
        for (int i = 1; i < 10000; ++i)
        {
            if (i > 1)
                file = desired.getSiblingFile (desired.getFileNameWithoutExtension()
                        + "-" + juce::String (i) + desired.getFileExtension());
            if (file.exists() || file.isSymbolicLink())
            {
                if (file.isSymbolicLink() || ! matches (file, data, size)) continue;
            }
            else
            {
                if (! writeNew (file, data, size)) return false;
                created.push_back (file);
            }
            saved = file;
            return true;
        }
        return false;
    }

    bool publish (const juce::File& target, const void* data, size_t size)
    {
        if (! data || ! size || target.isDirectory()) return false;
        juce::TemporaryFile staged (target, juce::TemporaryFile::useHiddenFile);
        if (! writeNew (staged.getFile(), data, size)
            || ! staged.overwriteTargetFileWithTemporary()) return false;
        commit();
        return true;
    }

    // As for saveSnapshot, link a complete file into an unused name. A
    // competing writer wins safely, even after a chooser's existence check.
    static bool publishNew (const juce::File& target, const void* data, size_t size)
    {
        const auto temp = target.getSiblingFile (".erra-" + juce::Uuid().toString() + ".tmp");
        if (! data || ! size || ! writeNew (temp, data, size)) return false;
        const juce::ScopeGuard clean { [&] { temp.deleteFile(); } };
        std::error_code ec;
        std::filesystem::create_hard_link (std::filesystem::u8path (temp.getFullPathName().toRawUTF8()),
                                           std::filesystem::u8path (target.getFullPathName().toRawUTF8()), ec);
        return ! ec;
    }

private:
    static bool matches (const juce::File& file, const void* data, size_t size)
    {
        if (! file.existsAsFile() || file.getSize() != (juce::int64) size) return false;
        juce::FileInputStream stream (file);
        if (stream.failedToOpen()) return false;
        std::array<char, 16384> buffer;
        for (size_t offset = 0; offset < size;)
        {
            const auto count = std::min (buffer.size(), size - offset);
            if (stream.read (buffer.data(), (int) count) != (int) count
                || std::memcmp (buffer.data(), static_cast<const char*> (data) + offset, count) != 0)
                return false;
            offset += count;
        }
        return true;
    }

    static bool writeNew (const juce::File& file, const void* data, size_t size)
    {
        const auto path = file.getFullPathName();
       #if JUCE_MAC
        if (! erraMac::preset::writeNew (path.toRawUTF8(), data, size)) return false;
        if (matches (file, data, size)) return true;
       #else
        #if JUCE_WINDOWS
        std::FILE* stream = nullptr;
        if (_wfopen_s (&stream, path.toWideCharPointer(), L"wbx") != 0) return false;
        #else
        auto* stream = std::fopen (path.toRawUTF8(), "wbx");
        #endif
        if (! stream) return false;
        const bool complete = std::fwrite (data, 1, size, stream) == size;
        const bool closed = std::fclose (stream) == 0;
        if (complete && closed && matches (file, data, size)) return true;
       #endif
        file.deleteFile();
        return false;
    }

    juce::InterProcessLock lock { "ErraSynth-Preset-Assets" };
    bool locked = false;
    std::vector<juce::File> created, directories;
};
}
