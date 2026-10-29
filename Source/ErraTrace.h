// ============================================================================
//  ErraTrace.h - "which step of teardown was it on?"
//
//  Why this exists
//  ---------------
//  Removing the plugin from an FL Studio rack can freeze the host.  Windows
//  says so (Application event 1002, HangType=Cross-thread) but not where, and
//  it cannot be made to say: the WER hang signature is the same generic bucket
//  for every hang this machine has recorded, no hang dump is kept, and the
//  Wait Chain API (GetThreadWaitChain) returns ERROR_INVALID_PARAMETER on this
//  Windows build even for the caller's own thread.
//
//  What is left is to have the plugin narrate its own teardown.  One line per
//  step, appended and flushed immediately, so the freeze leaves the last step
//  written to disk.  The step *after* the last line is the one that blocked -
//  which is a stronger statement than any amount of stack guessing, because it
//  names our code rather than an address in a build whose symbols may since
//  have been overwritten.
//
//  Two files, both under %APPDATA%\ErraSynth\
//  -----------------------------------------
//    shutdown_trace_<pid>.log    one line per step, written as each step
//                                finishes.  The last line names the step that
//                                completed; the step that never returned is the
//                                next one in the source.
//    shutdown_stall_<pid>.log    written by the watchdog, and only when a step
//                                has been running too long.  It answers the
//                                question the trace cannot: is the blocked
//                                thread spinning (100% of a core, waiting for a
//                                flag another thread will never set) or waiting
//                                on a lock (0% - the shape HangType=Cross-thread
//                                actually describes)?  It measures each thread's
//                                CPU twice, a second apart, so the answer is a
//                                number rather than an opinion.
//
//  "Under %APPDATA%\ErraSynth\" is the Windows answer; the folder is whichever
//  logDirectory() below returns, and that is the only place it is decided.
//
//  Why this header must stay free of <windows.h>
//  ---------------------------------------------
//  Learned by breaking the build, 2026-10-07.  This header is included from
//  PluginProcessor.cpp, aiPage.h, FxBridge.h and the two editors, and those
//  translation units also reach D:/vital's interface tree.  <windows.h> drags
//  in <windef.h>, which *still* defines the 16-bit legacy macros
//
//      #define far
//      #define near
//
//  so `float far = 0.5f + kLineWidth * 0.5f;` in look_and_feel/paths.h:238
//  becomes `float = ...` -> error C2513, and `path.lineTo(start, far);` becomes
//  `lineTo(start, )` -> error C2059.  <wingdi.h> additionally declares the GDI
//  function `BOOL Rectangle(HDC, int, int, int, int)`, which makes every
//  unqualified `Rectangle` ambiguous with juce::Rectangle (error C2872) across
//  open_gl_component.h and friends.
//
//  The tree already keeps this lesson twice - PluginProcessor.cpp:40 and
//  SapiSpeech.cpp each own a translation unit for it - so the Win32 half of
//  this file lives in ErraTrace.cpp and only the audio-thread counter, which
//  needs nothing but <atomic>, stays here.
//
//  Cost: one append of ~60 bytes per teardown step, a handful of steps per
//  plugin destruction, plus one mostly-idle thread that only starts when a step
//  is first announced.  Always on, deliberately - a diagnostic you have to
//  enable first is one you do not have when the freeze happens.  Set
//  ERRA_SHUTDOWN_TRACE=0 to silence it.
// ============================================================================

#pragma once

#include <atomic>
#include <string>

namespace erratrace
{
    // ---- the audio-thread counter -------------------------------------------
    //  How many times the audio callback has run.  The watchdog samples this
    //  across the same second it samples thread CPU, so "the audio thread is
    //  gone" and "the audio thread is alive and being starved" stop looking the
    //  same.  One relaxed add per block - nothing next to the block itself -
    //  and inline here because a call into another translation unit on the
    //  audio thread is a habit worth not starting.
    inline std::atomic<unsigned long long>& audioBlocks()
    {
        static std::atomic<unsigned long long> n { 0 };
        return n;
    }

    inline void countAudioBlock()
    {
        audioBlocks().fetch_add (1, std::memory_order_relaxed);
    }

    // ---- declared, defined in ErraTrace.cpp ---------------------------------
    //  Both append one line to shutdown_trace_<pid>.log and flush it.
    //
    //  line()  - a step finished.  Also clears the "running now" marker the
    //            watchdog reads, so a step that returned can never be reported
    //            as stalled.
    //  begin() - a step *started*, and its duration is the thing being
    //            measured.  Used around the two waits on the teardown path
    //            (the chain's mutex, the control server's stopThread), where a
    //            completion line would name the wrong step if it never came.
    void line (const char* what);
    void begin (const char* what);

    // ---- where the logs are, and keeping the pile finite --------------------
    //  Both are what the SETTINGS page's diagnostics export is built on: it has to
    //  name the folder to the user, read from it, and leave behind something
    //  smaller than what it found.

    //  The folder every trace file in this header is written to:
    //      Windows   %APPDATA%\ErraSynth
    //      macOS     ~/Library/Logs/ErraSynth
    //      other     ~/.local/state/ErraSynth
    //  Empty when the environment does not say, which is the same condition
    //  that turns the trace itself off.  One definition, so the interface, the
    //  export and the writers cannot disagree about where "the logs" are.
    std::string logDirectory();

    //  Deletes the oldest per-process trace files.
    //
    //  There is one shutdown_trace_<pid>.log per plugin instantiation and
    //  nothing ever removed them: a working machine had collected 495 of them,
    //  and %APPDATA%\ErraSynth had grown to 149 MB.  A diagnostic that
    //  eventually costs the user 100 MB a year is a diagnostic that gets
    //  switched off, so the pile has to be bounded.
    //
    //  The rule is deliberately conservative, because the file it is most
    //  important not to delete is the one describing the freeze that just
    //  happened: a file is removed only when it is BOTH older than the newest
    //  keepNewest of its family AND last written more than maxAgeDays ago.
    //  A negative count or age disables that half of the rule.  The append-only
    //  import_trace.log is not counted but is rotated aside once it passes a
    //  size limit, so its history survives as import_trace.1.log.
    //
    //  Safe to call from any thread and cheap enough for a background one; every
    //  failure is silent, and a file another host still has open simply stays.
    //
    //  Returns how many files it removed - or, with `dryRun` set, how many it
    //  *would* remove. The export preview has to say "and this will tidy away N
    //  old ones" before the user agrees to anything, and that number has to come
    //  from here rather than from a second copy of the rule: the whole point of
    //  the paragraph above is that "what gets deleted" and "what is left" cannot
    //  be allowed to disagree about what a family is.
    int rotateLogs (int keepNewest = 30, int maxAgeDays = 14, bool dryRun = false);
}

// Short enough to sit inline in a destructor without hiding the real code.
#define ERRA_TRACE(what)        ::erratrace::line (what)
// For a wait whose duration is the thing being measured.
#define ERRA_TRACE_BEGIN(what)  ::erratrace::begin (what)
