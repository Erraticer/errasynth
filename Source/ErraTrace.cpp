// ============================================================================
//  ErraTrace.cpp - the platform half of the teardown trace.
//
//  Its own translation unit for one reason, and the tree already pays for it
//  twice (see PluginProcessor.cpp:40 and SapiSpeech.cpp): <windows.h> defines
//  the 16-bit legacy macros `far` and `near` and declares the GDI function
//  `Rectangle`, and D:/vital's interface tree uses all three words as ordinary
//  identifiers.  In a header that reaches look_and_feel/paths.h this breaks the
//  build with C2513/C2059/C2872 - so <windows.h> lives here, behind an opaque
//  pair of declarations, and never in ErraTrace.h.
//
//  Windows and macOS do not get the same probe, and that is deliberate.  Both
//  get the narration - one flushed line per teardown step, which is what names
//  the step that never returned, and that answer is the same question on either
//  platform.  Only Windows gets the thread table: answering "is the blocked
//  thread spinning, or waiting on a lock?" needs CreateToolhelp32Snapshot and
//  GetThreadTimes, and there is no cheap equivalent worth writing for a platform
//  that has never shown the freeze the table was built to explain.
//
//  See the header for what the two files this writes are for.
// ============================================================================

#include "ErraTrace.h"

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

namespace erratrace
{
    namespace
    {
        unsigned long long nowMs()
        {
            return (unsigned long long) ::GetTickCount64();
        }

        unsigned long currentThreadId()
        {
            return (unsigned long) ::GetCurrentThreadId();
        }

        unsigned long currentProcessId()
        {
            return (unsigned long) ::GetCurrentProcessId();
        }

        bool enabled()
        {
            // Read once: the answer cannot change while the plugin is loaded,
            // and this runs on the teardown path.
            static const bool on = []
            {
                const char* v = std::getenv ("ERRA_SHUTDOWN_TRACE");
                return v == nullptr || *v != '0';
            }();
            return on;
        }

        // Elapsed since the first traced line in this process, and since the
        // line before it.  The delta is the point: it names the step that took
        // the time.
        unsigned long long& epoch()
        {
            static unsigned long long t0 = 0;
            return t0;
        }

        unsigned long long& previous()
        {
            static unsigned long long prev = 0;
            return prev;
        }

        // The step running *right now*, which is what the watchdog reports.  Set
        // by line()/begin() and cleared by line(), so a step that returned can
        // never be reported as stalled.
        std::atomic<const char*>& currentStep()
        {
            static std::atomic<const char*> p { nullptr };
            return p;
        }

        std::atomic<unsigned long long>& stepStarted()
        {
            static std::atomic<unsigned long long> t { 0 };
            return t;
        }

        std::FILE* openLog (const char* name)
        {
            const std::string dir = logDirectory();
            if (dir.empty())
                return nullptr;

            char path[1024];
            std::snprintf (path, sizeof path, "%s\\%s%lu.log",
                           dir.c_str(), name, currentProcessId());
            return std::fopen (path, "a");
        }

        void stampHeader (std::FILE* f, const char* what, bool started)
        {
            const unsigned long long t = nowMs();
            if (epoch() == 0)
                epoch() = t;

            const unsigned long long prev = previous();
            previous() = t;

            std::fprintf (f, "t=+%6llums  dt=+%5llums  tid %-6lu  %s%s\n",
                          t - epoch(),
                          prev == 0 ? 0ULL : t - prev,
                          currentThreadId(),
                          what,
                          started ? " ..." : "");
            std::fclose (f);        // flushed by fclose: a freeze keeps it
        }

        // ---- the thread table -------------------------------------------------

        struct ThreadCpu
        {
            unsigned long id = 0;
            unsigned long long cpuMs = 0;
            bool alive = false;
            char name[64] = {};
        };

        int sampleThreads (ThreadCpu* out, int max)
        {
            // Windows 10 LTSB 2016 exposes this only via KernelBase at runtime.
            // Thread names are optional diagnostics, even on newer systems.
            using GetDescription = HRESULT (WINAPI*) (HANDLE, PWSTR*);
            const auto base = ::GetModuleHandleW (L"kernelbase.dll");
            const auto getDescription = base == nullptr ? nullptr
                : reinterpret_cast<GetDescription> (::GetProcAddress (base, "GetThreadDescription"));

            int n = 0;
            HANDLE snap = ::CreateToolhelp32Snapshot (TH32CS_SNAPTHREAD, 0);
            if (snap == INVALID_HANDLE_VALUE)
                return 0;

            const unsigned long me = currentProcessId();
            THREADENTRY32 te {};
            te.dwSize = sizeof te;

            if (::Thread32First (snap, &te))
            {
                do
                {
                    if (te.th32OwnerProcessID != me || n >= max)
                        continue;

                    ThreadCpu& t = out[n];
                    t = {};
                    t.id = (unsigned long) te.th32ThreadID;

                    // QUERY_INFORMATION, not QUERY_LIMITED_INFORMATION: only the
                    // wider right covers GetThreadTimes.  A thread that has
                    // already exited cannot be opened at all, and that failure
                    // is itself the answer - a thread we are waiting on that is
                    // gone.
                    HANDLE h = ::OpenThread (THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
                    if (h == nullptr)
                    {
                        t.alive = false;
                        ++n;
                        continue;
                    }

                    FILETIME created {}, exited {}, kernel {}, user {};
                    if (::GetThreadTimes (h, &created, &exited, &kernel, &user))
                    {
                        t.alive = true;
                        auto toMs = [] (const FILETIME& ft)
                        {
                            return (unsigned long long)
                                   (((((unsigned long long) ft.dwHighDateTime) << 32)
                                     | ft.dwLowDateTime) / 10000ULL);
                        };
                        t.cpuMs = toMs (kernel) + toMs (user);
                    }

                    // The name is what makes this readable: JUCE sets one on
                    // every thread it starts, so "ErraSynth Ctrl" and a bare
                    // tid are told apart without a map file.
                    PWSTR desc = nullptr;
                    if (getDescription != nullptr && SUCCEEDED (getDescription (h, &desc)) && desc != nullptr)
                    {
                        ::WideCharToMultiByte (CP_UTF8, 0, desc, -1, t.name,
                                               (int) sizeof t.name, nullptr, nullptr);
                        ::LocalFree (desc);
                    }

                    ::CloseHandle (h);
                    ++n;
                }
                while (::Thread32Next (snap, &te));
            }

            ::CloseHandle (snap);
            return n;
        }

        void writeStallReport (const char* step, unsigned long long elapsedMs)
        {
            std::FILE* f = openLog ("shutdown_stall_");
            if (f == nullptr)
                return;

            const int kMax = 64;
            static ThreadCpu first[kMax];
            static ThreadCpu second[kMax];

            const unsigned long long blocksBefore = audioBlocks().load (std::memory_order_relaxed);
            const int n1 = sampleThreads (first, kMax);

            // One second between samples: a thread at 100% of a core gains
            // ~1000 ms; a thread waiting on a lock gains ~0.  That difference is
            // the whole reason this file exists, and it is the difference
            // between the two candidate causes on this path - a spin on a flag
            // another thread will never set, and a std::mutex whose owner was
            // killed.
            std::this_thread::sleep_for (std::chrono::milliseconds (1000));

            const int n2 = sampleThreads (second, kMax);
            const unsigned long long blocksAfter = audioBlocks().load (std::memory_order_relaxed);

            std::fprintf (f, "\n==== stall: %s  (%.1f s and counting)  pid %lu  t=+%llums ====\n",
                          step, elapsedMs / 1000.0, currentProcessId(), nowMs() - epoch());

            const long long gain = (long long) blocksAfter - (long long) blocksBefore;
            std::fprintf (f, "audio callback: %lld block(s) in the last 1 s%s\n",
                          gain,
                          gain <= 0 ? "   <-- THE AUDIO THREAD IS NOT RUNNING ANY MORE" : "");

            std::fprintf (f, "%-8s %-38s %10s  %9s\n", "tid", "name", "cpu", "1 s delta");

            for (int i = 0; i < n2; ++i)
            {
                const ThreadCpu& b = second[i];
                bool seenBefore = false;
                unsigned long long before = 0;
                for (int j = 0; j < n1; ++j)
                    if (first[j].id == b.id)
                    {
                        before = first[j].cpuMs;
                        seenBefore = true;
                        break;
                    }

                const long long delta = seenBefore ? (long long) b.cpuMs - (long long) before : 0;
                const char* verdict = ! seenBefore ? ""
                                    : delta > 500 ? "  <-- SPINNING (burning a core)"
                                    : delta <= 2  ? "  <-- BLOCKED (on a lock or a join)"
                                                  : "";
                std::fprintf (f, "%-8lu %-38s %8llu ms  %+6lld ms%s\n",
                              b.id,
                              b.name[0] != '\0' ? b.name : (b.alive ? "(unnamed)" : "(gone)"),
                              b.cpuMs,
                              delta,
                              verdict);
            }

            // A thread in the first sample that is absent from the second ended
            // inside the second we were watching.  If that is the thread we are
            // waiting on, this is the moment the wait became permanent.
            for (int j = 0; j < n1; ++j)
            {
                bool stillThere = false;
                for (int i = 0; i < n2; ++i)
                    if (second[i].id == first[j].id)
                    {
                        stillThere = true;
                        break;
                    }

                if (! stillThere)
                    std::fprintf (f, "%-8lu %-38s %10s  %9s   <-- EXITED during the sample\n",
                                  first[j].id,
                                  first[j].name[0] != '\0' ? first[j].name : "(unnamed)",
                                  "-", "-");
            }

            std::fprintf (f, "==== end ====\n");
            std::fclose (f);
        }

        void startWatchdog()
        {
            std::thread ([]
            {
                // Tidy the pile on the way in: once per process, and on this
                // thread rather than the one being measured - this is the only
                // place in the trace system that deletes anything, and a few
                // hundred file removals have no business running on the
                // teardown path the trace exists to time.  See rotateLogs().
                rotateLogs();

                std::this_thread::sleep_for (std::chrono::milliseconds (300));
                for (;;)
                {
                    std::this_thread::sleep_for (std::chrono::milliseconds (250));

                    const char* step = currentStep().load (std::memory_order_acquire);
                    if (step == nullptr)
                        continue;

                    const unsigned long long started = stepStarted().load (std::memory_order_acquire);
                    const unsigned long long elapsed = nowMs() - started;
                    if (elapsed < 3000)
                        continue;

                    // Once per step.  A host left sitting frozen overnight must
                    // not fill the disk, and one report is all the question
                    // needs: the step cannot change while it is not returning.
                    writeStallReport (step, elapsed);
                    while (currentStep().load (std::memory_order_acquire) == step)
                        std::this_thread::sleep_for (std::chrono::milliseconds (1000));
                }
            }).detach();
        }

        void ensureWatchdog()
        {
            // A function-local static: the standard makes its initialisation
            // run exactly once even if several threads arrive together.
            static const bool started = [] { startWatchdog(); return true; }();
            (void) started;
        }

        // Shared by line() and begin(): announce the step as running *before*
        // writing anything, so the watchdog is already watching if the write is
        // where it stops.
        void announce (const char* what)
        {
            const unsigned long long t = nowMs();
            stepStarted().store (t, std::memory_order_release);
            currentStep().store (what, std::memory_order_release);
            ensureWatchdog();
        }
    }

    // The folder openLog() writes into, named once so the writer, the interface
    // and the diagnostics export cannot disagree about where "the logs" are.
    // %APPDATA% is unset in some service contexts, and an empty answer is the
    // same condition that turns the trace off.
    std::string logDirectory()
    {
        const char* appdata = std::getenv ("APPDATA");
        if (appdata == nullptr || *appdata == '\0')
            return {};

        return std::string (appdata) + "\\ErraSynth";
    }

    void line (const char* what)
    {
        if (! enabled() || what == nullptr)
            return;

        announce (what);

        if (std::FILE* f = openLog ("shutdown_trace_"))
            stampHeader (f, what, false);

        // Cleared *after* the line is on disk, so the last line written is
        // always a step that finished.
        currentStep().store (nullptr, std::memory_order_release);
        stepStarted().store (0, std::memory_order_release);
    }

    void begin (const char* what)
    {
        if (! enabled() || what == nullptr)
            return;

        announce (what);

        if (std::FILE* f = openLog ("shutdown_trace_"))
            stampHeader (f, what, true);
        // Left running on purpose: a begin() with no matching line() is the
        // stall, and the watchdog names it.
    }
}

#else   // macOS / Linux - the narration, without the thread table

// What survives off Windows is the half that carries the answer: one flushed
// line per teardown step, so the freeze leaves the last completed step on disk
// and the step after it is the one that blocked.  The thread table above does
// not, for the reason given in this file's header comment.
//
// The log directory moves because %APPDATA% does not exist here:
//   macOS  ~/Library/Logs/ErraSynth/
//   other  ~/.local/state/ErraSynth/
// It is created on demand; if that fails the trace is silently off, which is the
// same failure mode openLog() already had on Windows when %APPDATA% was unset.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <thread>
#include <unistd.h>

namespace erratrace
{
    namespace
    {
        unsigned long long nowMs()
        {
            using namespace std::chrono;
            return (unsigned long long) duration_cast<milliseconds>(
                       steady_clock::now().time_since_epoch()).count();
        }

        // Only ever used to tell threads apart in the log, so the standard
        // library's own id is enough and no platform thread call is needed.
        unsigned long currentThreadId()
        {
            return (unsigned long) std::hash<std::thread::id> {} (std::this_thread::get_id());
        }

        unsigned long currentProcessId()
        {
            return (unsigned long) ::getpid();
        }

        bool enabled()
        {
            static const bool on = []
            {
                const char* v = std::getenv ("ERRA_SHUTDOWN_TRACE");
                return v == nullptr || *v != '0';
            }();
            return on;
        }

        unsigned long long& epoch()
        {
            static unsigned long long t0 = 0;
            return t0;
        }

        unsigned long long& previous()
        {
            static unsigned long long prev = 0;
            return prev;
        }

        std::FILE* openLog (const char* name)
        {
            const std::string dir = logDirectory();
            if (dir.empty())
                return nullptr;

            ::mkdir (dir.c_str(), 0755);   // EEXIST is the common case and fine

            char path[1024];
            std::snprintf (path, sizeof path, "%s/%s%lu.log",
                           dir.c_str(), name, currentProcessId());
            return std::fopen (path, "a");
        }

        void stampHeader (std::FILE* f, const char* what, bool started)
        {
            const unsigned long long t = nowMs();
            if (epoch() == 0)
                epoch() = t;

            const unsigned long long prev = previous();
            previous() = t;

            std::fprintf (f, "t=+%6llums  dt=+%5llums  tid %-6lu  %s%s\n",
                          t - epoch(),
                          prev == 0 ? 0ULL : t - prev,
                          currentThreadId(),
                          what,
                          started ? " ..." : "");
            std::fclose (f);        // flushed by fclose: a freeze keeps it
        }

        // Windows gets its rotation for free from the watchdog thread it starts
        // anyway; there is no watchdog here, so it gets one of its own.  Once per
        // process, detached - see the Windows side for why it must not be the
        // caller's thread.
        void ensureRotation()
        {
            static const bool started = []
            {
                std::thread ([] { rotateLogs(); }).detach();
                return true;
            }();
            (void) started;
        }
    }

    // The folder openLog() writes into, named once so the writer, the interface
    // and the diagnostics export cannot disagree about where "the logs" are.
    // $HOME is unset in some service contexts, and an empty answer is the same
    // condition that turns the trace off.
    //
    // Not %APPDATA%: it does not exist here.  The trace's own directory is used
    // rather than the application support one because a log is a log - macOS
    // collects them under ~/Library/Logs, and that is where anyone looking for
    // one will look.
    std::string logDirectory()
    {
        const char* home = std::getenv ("HOME");
        if (home == nullptr || *home == '\0')
            return {};

#if defined(__APPLE__)
        return std::string (home) + "/Library/Logs/ErraSynth";
#else
        return std::string (home) + "/.local/state/ErraSynth";
#endif
    }

    void line (const char* what)
    {
        if (! enabled() || what == nullptr)
            return;

        ensureRotation();

        if (std::FILE* f = openLog ("shutdown_trace_"))
            stampHeader (f, what, false);
    }

    void begin (const char* what)
    {
        if (! enabled() || what == nullptr)
            return;

        ensureRotation();

        if (std::FILE* f = openLog ("shutdown_trace_"))
            stampHeader (f, what, true);
        // No watchdog here, so an unmatched begin() is only visible as a last
        // line ending in "...".  Still worth writing: it dates the step.
    }
}

#endif

// ============================================================================
//  Rotation - the one part of this file that is written once rather than twice.
//
//  Nothing in it is platform-specific, because the folder comes from
//  logDirectory(), so it sits outside the split above rather than being copied
//  into both halves.  The rule and the reasoning are in the header; the two
//  things worth repeating here are that every failure is silent - a trace file
//  that cannot be removed because a host still has it open is left alone, which
//  is exactly what a live instance's log should be - and that the files it does
//  remove are the ones that are BOTH past the newest keepNewest of their family
//  AND older than maxAgeDays, so the trace of the freeze that just happened can
//  never be the one it deletes.
// ============================================================================

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <vector>

namespace erratrace
{
    namespace
    {
        // import_trace.log is append-only and shared by every instance, so it
        // cannot be counted per process; it gets a size cap instead.
        constexpr std::uintmax_t kImportTraceRotateBytes = 4u * 1024u * 1024u;
    }

    int rotateLogs (int keepNewest, int maxAgeDays, bool dryRun)
    {
        namespace fs = std::filesystem;

        int removed = 0;

        const std::string dir = logDirectory();
        if (dir.empty())
            return 0;

        // One at a time. The export button calls this from the message thread
        // and the watchdog from its own, and two enumerations deleting the same
        // file is a race with no upside.
        static std::mutex lock;
        const std::scoped_lock guard (lock);

        std::error_code ec;

        // A family each, not one pattern: every one of these is "one file per
        // plugin instantiation", so counting them together would let a machine
        // that used the drag trace twice evict every shutdown trace it had.
        static const char* const families[] =
        {
            "shutdown_trace_",
            "shutdown_stall_",
            "drag_trace_",
            "hang_trace_"
        };

        const auto now = fs::file_time_type::clock::now();

        for (const char* family : families)
        {
            const size_t flen = std::strlen (family);

            std::vector<fs::directory_entry> found;
            for (fs::directory_iterator it (dir, ec), end; ! ec && it != end; it.increment (ec))
            {
                std::error_code e;
                if (! it->is_regular_file (e))
                    continue;

                const std::string name = it->path().filename().string();
                if (name.size() <= flen || name.size() < 4
                    || name.compare (0, flen, family) != 0
                    || name.compare (name.size() - 4, 4, ".log") != 0)
                    continue;

                found.push_back (*it);
            }

            if (ec || found.empty())
                continue;

            // Newest first, so "position < keepNewest" reads as "recent enough".
            std::sort (found.begin(), found.end(),
                       [] (const fs::directory_entry& a, const fs::directory_entry& b) noexcept
            {
                std::error_code e1, e2;
                return a.last_write_time (e1) > b.last_write_time (e2);
            });

            for (size_t i = 0; i < found.size(); ++i)
            {
                if (keepNewest < 0 || (int) i < keepNewest)
                    continue;

                if (maxAgeDays >= 0)
                {
                    std::error_code e;
                    const auto written = found[i].last_write_time (e);
                    if (e)
                        continue;   // unreadable, so not ours to remove

                    const auto hours = std::chrono::duration_cast<std::chrono::hours>
                                           (now - written).count();
                    if (hours <= (long long) maxAgeDays * 24)
                        continue;
                }

                std::error_code e;

                if (! dryRun)
                {
                    fs::remove (found[i].path(), e);

                    // A file another host still has open simply stays. Not a
                    // failure - but not a removal either, so it is not counted
                    // as one: the preview and the report have to add up.
                    if (e)
                        continue;
                }

                ++removed;
            }
        }

        // Rotated aside rather than truncated, so the history survives and a host
        // writing to it right now is only disturbed if it happens to be mid-line.
        // Two generations deep, which is enough for "what did the last session
        // do" and bounded.
        std::error_code e;
        const fs::path breadcrumb = fs::path (dir) / "import_trace.log";
        const auto size = fs::file_size (breadcrumb, e);
        if (! dryRun && ! e && size > kImportTraceRotateBytes)
        {
            std::error_code e2;
            const fs::path previous = fs::path (dir) / "import_trace.1.log";
            fs::remove (previous, e2);
            fs::rename (breadcrumb, previous, e2);
        }

        return removed;
    }
}
