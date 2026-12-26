// Included in PluginProcessor.cpp to reuse the existing walker and metadata parsers.
// Only the helper touches library files. The host polls a single bounded mailbox.
#include "PresetIndex.h"
#include "IndexSnapshotWin.h"
namespace erraindex
{
using namespace juce;
using P = ErraSynthAudioProcessor;
constexpr int capacity = 32 * 1024 * 1024;
struct Box
{
    volatile LONG state; // 0 free, 1 names, 2 cached, 3 validated
    volatile LONG heartbeat;
    int bytes;
    int reads;
    char data[capacity];
};

static String identity()
{
    const auto& s = osui::UiSettings::get();
    StringArray values { "index-v2", s.contentDir(), s.serumDir(), s.serum2Dir(), s.vitalDir() };
    for (auto name : { "ERRA_SYNTH_CONTENT_DIR", "ERRA_SYNTH_SERUM_DIR",
                       "ERRA_SYNTH_SERUM2_DIR", "ERRA_SYNTH_VITAL_DIR", "USERPROFILE" })
        values.add (SystemStats::getEnvironmentVariable (name, {}));
    return values.joinIntoString ("\n");
}

static uint64 checksum (const void* ptr, size_t n)
{
    auto* p = static_cast<const unsigned char*> (ptr);
    uint64 hash = 14695981039346656037ULL;
    while (n--) hash = (hash ^ *p++) * 1099511628211ULL;
    return hash;
}

static MemoryBlock pack (const String& key, const Rows& rows, const std::vector<int>& dup)
{
    MemoryOutputStream out;
    out.writeString (key);
    out.writeInt ((int) rows.size());
    size_t index = 0;
    for (auto& e : rows)
    {
        out.writeString (e.file.getFullPathName());
        out.writeInt (dup[index++]);
        out.writeString (e.library);
        out.writeString (e.relPath);
        out.writeString (e.name);
        out.writeInt64 (e.size);
        out.writeInt64 (e.modifiedMs);
        out.writeString (e.author);
        out.writeString (e.descriptionFull);
        out.writeString (e.style);
        out.writeByte ((char) e.styleFrom);
        out.writeInt (e.tags.size());
        for (auto& t : e.tags) out.writeString (t);
        if (out.getDataSize() > capacity - 8) return {};
    }
    out.writeInt64 ((int64) checksum (out.getData(), out.getDataSize()));
    return out.getMemoryBlock();
}

static bool unpack (const String& key, const void* data, size_t n, Rows& rows, std::vector<int>& dup)
{
    if (n < 13 || n > capacity) return false;
    MemoryInputStream in (data, n, false);
    in.setPosition ((int64) n - 8);
    if ((uint64) in.readInt64() != checksum (data, n - 8)) return false;
    in.setPosition (0);
    if (in.readString() != key) return false;
    const int count = in.readInt();
    if (count < 0 || count > 200000 || count > (int) n / 20) return false;
    std::vector<int> links;
    links.reserve ((size_t) count);
    Rows fresh;
    fresh.reserve ((size_t) count);
    for (int i = 0; i < count; ++i)
    {
        auto path = in.readString();
        if (! File::isAbsolutePath (path)) return false;
        auto& e = fresh.emplace_back();
        e.file = File (path);
        auto link = in.readInt();
        if (link < -1 || link >= count) return false;
        links.push_back (link);
        e.library = in.readString();
        e.relPath = in.readString();
        e.name = in.readString();
        if (e.relPath.isEmpty() || e.relPath.containsChar (':') || e.relPath.containsChar ('\\')
            || ("/" + e.relPath + "/").contains ("/../") || e.relPath.startsWithChar ('/')
            || ! path.replaceCharacter ('\\', '/').endsWith ("/" + e.relPath)
            || e.name != e.library + "/" + P::stripPresetExtension (e.relPath))
            return false;
        e.size = in.readInt64();
        e.modifiedMs = in.readInt64();
        e.author = in.readString();
        e.descriptionFull = in.readString();
        e.description = oneLine (e.descriptionFull);
        e.style = in.readString();
        e.styleFrom = (uint8) in.readByte();
        int tags = in.readInt();
        if (tags < 0 || tags > 4096 || e.styleFrom > 2 || e.size < 0) return false;
        while (tags--) e.tags.add (in.readString());
    }
    if (in.getPosition() != (int64) n - 8) return false;
    rows.swap (fresh);
    dup.swap (links);
    return true;
}

struct Mapping
{
    HANDLE handle = nullptr;
    Box* box = nullptr;
    bool map (const String& name, bool create)
    {
        handle = create ? CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                               0, sizeof (Box), name.toWideCharPointer())
                        : OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, name.toWideCharPointer());
        if (! handle || (create && GetLastError() == ERROR_ALREADY_EXISTS)) return false;
        box = (Box*) MapViewOfFile (handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof (Box));
        return box != nullptr;
    }
    ~Mapping() { if (box) UnmapViewOfFile (box); if (handle) CloseHandle (handle); }
};

static bool sendRows (Box& box, const MemoryBlock& bytes, LONG state)
{
    if (! bytes.getSize() || bytes.getSize() > capacity) return false;
    for (int i = 0; i < 1000; ++i)
    {
        if (InterlockedCompareExchange (&box.state, 0, 0) == 0)
        {
            memcpy (box.data, bytes.getData(), bytes.getSize());
            box.bytes = (int) bytes.getSize();
            InterlockedExchange (&box.state, state);
            return true;
        }
        Sleep (5);
    }
    return false;
}

int worker (const String& name, bool reread)
{
    Mapping channel;
    if (! name.startsWith ("Local\\ErraIndex2-") || ! channel.map (name, false)) return 2;
    auto& box = *channel.box;
    const auto key = identity();
    if (box.bytes != key.getNumBytesAsUTF8() || memcmp (box.data, key.toRawUTF8(), (size_t) box.bytes)) return 3;
    const auto file = metaCacheFile().getSiblingFile ("library-" + String::toHexString (key.hashCode64()) + ".idx");
    file.getParentDirectory().createDirectory();
    // Arm before enumeration so changes during a scan cannot be missed.
    // The host never opens a directory handle (including network paths).
    indexReader = true;
    struct Watches
    {
        std::vector<HANDLE> handles;
        ~Watches() { for (auto h : handles) FindCloseChangeNotification (h); }
    } watches;
    {
        // Only one writer. A process death releases the lock even mid-read.
        InterProcessLock writer ("ErraSynthIndex-" + String::toHexString (key.hashCode64()));
        if (! writer.enter (15000)) return 4;
        struct Release { InterProcessLock& lock; ~Release() { lock.exit(); } } release { writer };
        MemoryBlock disk;
        Rows old;
        std::vector<int> dup;
        if (file.getSize() <= capacity && file.loadFileAsData (disk)
            && unpack (key, disk.getData(), disk.getSize(), old, dup))
            sendRows (box, disk, 2);
        else
            disk.reset();

        const auto roots = P::presetRoots();
        for (auto& root : roots)
        {
            auto h = FindFirstChangeNotificationW (root.dir.getFullPathName().toWideCharPointer(), TRUE,
                FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE
                | FILE_NOTIFY_CHANGE_LAST_WRITE);
            if (h != INVALID_HANDLE_VALUE) watches.handles.push_back (h);
        }
        auto rows = scanPresetLibraryNow ({}, roots, 0, true);
        // A partial list is usable, but must never be saved as a complete snapshot.
        auto partial = [&] {
            if (rows.size() > 10000) rows.resize (10000);
            while (! rows.empty())
            {
                int count = 0;
                duplicates (rows, dup, count);
                auto preview = pack (key, rows, dup);
                if (preview.getSize()) return sendRows (box, preview, 5) ? 0 : 6;
                rows.resize (rows.size() / 2);
            }
            return 5;
        };
        if (rows.size() > 200000) return partial();
        int duplicateCount = 0;
        duplicates (rows, dup, duplicateCount);
        std::map<std::pair<String, String>, size_t> previous;
        // Explicit refresh also repairs same-length replacements with preserved timestamps.
        if (! reread)
            for (size_t i = 0; i < old.size(); ++i)
                previous.emplace (std::make_pair (old[i].file.getFullPathName(), old[i].name), i);
        std::vector<size_t> misses;
        for (size_t i = 0; i < rows.size(); ++i)
        {
            auto& e = rows[i];
            if (dup[i] >= 0) continue;
            auto found = previous.find ({ e.file.getFullPathName(), e.name });
            if (found != previous.end())
            {
                const auto& c = old[found->second];
                if (e.size == c.size && e.modifiedMs == c.modifiedMs && e.name == c.name)
                { e = c; continue; }
            }
            misses.push_back (i);
        }
        // The same file under nested roots has different labels and may inherit
        // different folder styles. Share the embedded metadata, never the label.
        auto copyAliases = [&] {
            for (size_t i = 0; i < rows.size(); ++i)
            {
                if (dup[i] < 0) continue;
                auto& alias = rows[i];
                auto kept = (size_t) dup[i];
                while (dup[kept] >= 0) kept = (size_t) dup[kept];
                const auto& source = rows[kept];
                alias.author = source.author;
                alias.description = source.description;
                alias.descriptionFull = source.descriptionFull;
                alias.tags = source.tags;
                if (source.styleFrom == P::PresetEntry::styleInFile)
                {
                    alias.style = source.style;
                    alias.styleFrom = source.styleFrom;
                }
                else
                {
                    alias.style = inferStyleFromPath (alias.relPath);
                    alias.styleFrom = alias.style.isEmpty() ? P::PresetEntry::styleNone : P::PresetEntry::styleFromPath;
                }
            }
        };
        if (! misses.empty())
        {
            // Keep cached metadata and filters usable until the replacement is complete.
            if (! reread || disk.getSize() == 0)
            {
                copyAliases();
                auto names = pack (key, rows, dup);
                if (! names.getSize()) return partial();
                if (! sendRows (box, names, 1)) return 6;
            }
            std::atomic<size_t> next { 0 };
            auto fill = [&] {
                for (;;)
                {
                    auto slot = next.fetch_add (1);
                    if (slot >= misses.size()) return;
                    auto& e = rows[misses[slot]];
                    // Never cache an exclusive sharing failure as an empty author.
                    bool readable = true;
                    const auto meta = readPresetMeta (e.file, &readable);
                    if (! readable) { e.modifiedMs = -1; continue; }
                    e.author = meta.author;
                    e.description = meta.description;
                    e.descriptionFull = meta.descriptionFull;
                    e.tags = meta.tags;
                    e.style = meta.style;
                    if (e.style.isNotEmpty()) e.styleFrom = P::PresetEntry::styleInFile;
                    else
                    {
                        e.style = inferStyleFromPath (e.relPath);
                        if (e.style.isNotEmpty()) e.styleFrom = P::PresetEntry::styleFromPath;
                    }
                }
            };
            std::vector<std::thread> threads;
            for (size_t i = 1; i < jmin ((size_t) 4, misses.size()); ++i) threads.emplace_back (fill);
            fill();
            for (auto& t : threads) t.join();
        }
        copyAliases();
        box.reads = (int) misses.size();
        auto bytes = pack (key, rows, dup);
        if (! bytes.getSize()) return partial();
        if (bytes != disk)
        {
            TemporaryFile tmp (file);
            if (tmp.getFile().replaceWithData (bytes.getData(), bytes.getSize()))
                tmp.overwriteTargetFileWithTemporary();
        }
        if (! sendRows (box, bytes, 3)) return 6;
    } // Release the writer lock and all metadata before waiting for a change.
    const auto start = GetTickCount();
    for (;;)
    {
        auto& handles = watches.handles;
        if (handles.empty()) Sleep (1000);
        else
        {
            auto result = WaitForMultipleObjects ((DWORD) handles.size(), handles.data(), FALSE, 1000);
            if (result == WAIT_FAILED)
            {
                for (auto h : handles) FindCloseChangeNotification (h);
                handles.clear();
            }
            else if (result != WAIT_TIMEOUT) break;
        }
        const auto now = GetTickCount();
        if (now - (DWORD) InterlockedCompareExchange (&box.heartbeat, 0, 0) > 12000) return 0;
        if (now - start >= 300000) break; // absent roots or providers without notifications
    }
    for (int i = 0; i < 1000; ++i)
    {
        if (InterlockedCompareExchange (&box.state, 4, 0) == 0) break;
        Sleep (5);
    }
    return 0;
}

struct Client::Run : Mapping
{
    HANDLE job = nullptr, process = nullptr;
    double started = 0;
    ~Run()
    {
        // No join, IPC flush or synchronous cancellation on the DAW thread.
        if (job) CloseHandle (job);
        if (process) CloseHandle (process);
    }
    bool launch (const String& request, bool reread)
    {
        const String name = "Local\\ErraIndex2-" + Uuid().toString();
        if (! map (name, true) || request.getNumBytesAsUTF8() >= capacity) return false;
        box->bytes = (int) request.getNumBytesAsUTF8();
        memcpy (box->data, request.toRawUTF8(), (size_t) box->bytes);
        job = CreateJobObjectW (nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info {};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (! job || ! SetInformationJobObject (job, JobObjectExtendedLimitInformation, &info, sizeof info)) return false;

        HMODULE mod = nullptr;
        wchar_t path[32768] {};
        if (! GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  reinterpret_cast<LPCWSTR> (&identity), &mod)
            || ! GetModuleFileNameW (mod, path, 32768)) return false;
        auto exe = File (String (path)).getSiblingFile ("ErraPresetIndex.exe");
        std::wstring command ((exe.getFullPathName().quoted() + " " + name + (reread ? " --refresh" : "")).toWideCharPointer());
        STARTUPINFOEXW si {};
        si.StartupInfo.cb = sizeof si;
        SIZE_T size = 0;
        InitializeProcThreadAttributeList (nullptr, 1, 0, &size);
        MemoryBlock attrs (size);
        si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST) attrs.getData();
        if (! InitializeProcThreadAttributeList (si.lpAttributeList, 1, 0, &size)) return false;
        PROCESS_INFORMATION pi {};
        // Associate atomically so even an abruptly exiting parent cannot orphan it.
        const bool ok = UpdateProcThreadAttribute (si.lpAttributeList, 0, ProcThreadAttributeValue (13, FALSE, TRUE, FALSE),
                                                    &job, sizeof job, nullptr, nullptr)
            && CreateProcessW (exe.getFullPathName().toWideCharPointer(), command.data(), nullptr, nullptr, FALSE,
                               CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT | BELOW_NORMAL_PRIORITY_CLASS,
                               nullptr, nullptr, &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList (si.lpAttributeList);
        if (! ok) return false;
        CloseHandle (pi.hThread);
        process = pi.hProcess;
        started = Time::getMillisecondCounterHiRes();
        return true;
    }
};

std::shared_ptr<Client> Client::acquire()
{
    static std::weak_ptr<Client> shared;
    auto owner = shared.lock();
    if (! owner) shared = owner = std::make_shared<Client>();
    return owner;
}
// Keep one immutable last view across editor closes, never a live job.
struct LastView
{
    String key;
    Rows rows;
    std::vector<int> links;
};
static LastView& lastView() { static LastView last; return last; }
Client::~Client()
{
    run.reset();
    if (ready && ! limited) lastView() = { key, std::move (rows), std::move (duplicates) };
}

void Client::poll (bool request, bool reread)
{
    const auto now = Time::getMillisecondCounterHiRes();
    auto gen = P::presetLibraryGeneration();
    auto current = identity();
    if (key != current || gen != generation)
    {
        if (key != current)
        {
            triedLocal = false;
            rows.clear();
            duplicates.clear();
            ready = false;
            limited = false;
            if (lastView().key == current)
            {
                rows = std::move (lastView().rows);
                duplicates = std::move (lastView().links);
                lastView().key.clear();
                ready = true;
            }
            digest = 0;
            ++revision;
        }
        key = current;
        generation = gen;
        local.reset();
        limited = false;
        run.reset();
        pending = complete = failed = false;
        due = 0;
    }
    // Race a bounded OS snapshot read against validation. Neither a cache
    // miss nor an unavailable helper should delay the other path.
    if (request && ! ready && ! triedLocal)
    {
        triedLocal = true;
        const auto file = metaCacheFile().getSiblingFile ("library-" + String::toHexString (key.hashCode64()) + ".idx");
        local = SnapshotRead::start (file.getFullPathName().toWideCharPointer(), capacity);
    }
    const bool fallback = local && pending && ! run;
    if (local && local->finished())
    {
        auto read = std::move (local);
        if (unpack (key, read->bytes(), read->size(), rows, duplicates))
        {
            memcpy (&digest, (const char*) read->bytes() + read->size() - 8, 8);
            ready = true;
            ++revision;
        }
    }
    if (fallback)
    {
        pending = local != nullptr;
        failed = ! pending;
        return;
    }
    if (! run && request && ! failed && ! limited && now >= due)
    {
        run = std::make_unique<Run>();
        ++launches;
        if (! run->launch (key, reread))
        {
            run.reset();
            pending = local != nullptr;
            failed = ! pending;
            return;
        }
        pending = true;
        complete = false;
    }
    if (! run) return;
    auto& box = *run->box;
    if (request) InterlockedExchange (&box.heartbeat, (LONG) GetTickCount());
    const bool exited = WaitForSingleObject (run->process, 0) == WAIT_OBJECT_0;
    auto state = InterlockedCompareExchange (&box.state, 0, 0);
    if (state == 4 || (complete && exited))
    {
        run.reset();
        due = now + (state == 4 ? 650 : 0);
        if (state != 4 && request) poll (true);
        return;
    }
    if (state)
    {
        if (state == 5 && ready)
        {
            limited = true;
            pending = false;
            run.reset();
            return;
        }
        auto size = box.bytes;
        if (size >= 8 && size <= capacity && (state != 2 || ! ready))
        {
            uint64 signature = 0;
            memcpy (&signature, box.data + size - 8, 8);
            if ((ready && digest == signature) || unpack (key, box.data, (size_t) size, rows, duplicates))
            {
                if (! ready || digest != signature) ++revision;
                local.reset();
                digest = signature;
                ready = true;
                limited = state == 5;
                complete = state == 3;
                if (complete) reads = box.reads;
            }
        }
        InterlockedExchange (&box.state, 0);
    }
    if (complete)
    {
        pending = false;
        failed = false;
        return;
    }
    if (limited || exited || now - run->started > 45000)
    {
        pending = local != nullptr;
        failed = ! pending && ! limited;
        run.reset();
    }
}
}
