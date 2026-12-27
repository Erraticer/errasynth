#pragma once
#include "PluginProcessor.h"
#include <map>

namespace erraindex
{
    using Rows = std::vector<ErraSynthAudioProcessor::PresetEntry>;
    inline void duplicates (const Rows& all_, std::vector<int>& dupOf_, int& dupCount_)
    {
        //  Kept after the scanner started pruning links (collectPresets in
        //  PluginProcessor.cpp): that fix removes the one overlap this machine
        //  had, but a root pair can still overlap in ways the scan cannot see -
        //  two SETTINGS paths beneath one another, a copy made by hand.
        //
        //  What it was built for: Serum 2 Presets\Presets\S1 Presets is a
        //  junction onto the Serum tree, so the walk (findChildFiles follows it
        //  by default) reported every Serum preset a second time under the
        //  Serum 2 root.  Measured then: 7916 entries, 4362 distinct files,
        //  3553 duplicates, and every one of the 3553 groups was the same
        //  preset under the names "Serum" and "Serum 2" - the Serum 2 side
        //  always arriving through "S1 Presets".
        //
        //  The test is where the file really is, because the two paths differ
        //  and the names are identical. File::getLinkedTarget() is the one API
        //  for that on Windows (juce_Files_windows.cpp :954 - CreateFile with
        //  FILE_FLAG_BACKUP_SEMANTICS, then GetFinalPathNameByHandle), and it is
        //  called per *folder* and memoised: 257 calls, 51 ms, against 7916
        //  calls and 4119 ms if it were done per file.
        dupOf_.assign (all_.size(), -1);
        dupCount_ = 0;

        // Equal keys below require identical filenames, including the extension.
        // Avoid opening a folder to resolve links unless a name occurs twice.
        std::map<juce::String, int> nameCounts;
        for (const auto& entry : all_)
            ++nameCounts[entry.file.getFileName()];
        if (nameCounts.size() == all_.size()) return;

        const auto sep = juce::String (juce::File::getSeparatorChar());
        std::map<juce::String, juce::String> folderCanon;
        std::map<juce::String, int> keeper;

        for (int i = 0; i < (int) all_.size(); ++i)
        {
            const auto full = all_[(size_t) i].file.getFullPathName();
            const int slash = full.lastIndexOfChar (juce::File::getSeparatorChar());
            const auto dir  = slash < 0 ? juce::String() : full.substring (0, slash);
            const auto leaf = slash < 0 ? full : full.substring (slash + 1);
            if (nameCounts[leaf] == 1) continue;

            auto it = folderCanon.find (dir);
            if (it == folderCanon.end())
                it = folderCanon.emplace (dir, juce::File (dir).getLinkedTarget().getFullPathName()).first;

            const auto key = it->second + sep + leaf;

            auto k = keeper.find (key);
            if (k == keeper.end())
            {
                keeper.emplace (key, i);
                continue;
            }

            //  Same file twice. Keep the one that is *not* reached through the
            //  junction, so the survivor is the entry whose library and folder
            //  are the file's own - measured to be possible for all 3553 groups.
            const int held = k->second;
            const bool heldIsLink = all_[(size_t) held].relPath.contains ("S1 Presets");
            const bool thisIsLink = all_[(size_t) i].relPath.contains ("S1 Presets");

            if (heldIsLink && ! thisIsLink)
            {
                dupOf_[(size_t) held] = i;
                dupOf_[(size_t) i] = -1;
                k->second = i;
            }
            else
            {
                dupOf_[(size_t) i] = held;
            }

            ++dupCount_;
        }
    }

   #if JUCE_WINDOWS
    // Message thread only. One shared owner per loaded plugin module.
    struct Client
    {
        static std::shared_ptr<Client> acquire();
        ~Client();
        void poll (bool request, bool reread = false);
        Rows rows;
        std::vector<int> duplicates;
        unsigned revision = 0;
        bool ready = false, pending = false, failed = false, complete = false;
        struct Run;
        std::unique_ptr<Run> run;
        std::shared_ptr<struct SnapshotRead> local;
        bool triedLocal = false;
        juce::String key;
        int generation = -1, reads = 0;
        unsigned launches = 0;
        bool limited = false;
        juce::uint64 digest = 0;
        double due = 0;
    };
    int worker (const juce::String&, bool reread);
   #endif
}
