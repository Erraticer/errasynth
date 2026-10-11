/* VST2 teardown probe - open the editor, then close it and the plugin the way a
 * host does when the user removes a plugin from a rack.
 *
 * Why this exists: every local attempt to reproduce "deleting the plugin from
 * the rack freezes the host" used the Standalone or a headless VST2 probe.
 * Both close the plugin without ever calling effEditOpen, so the editor - and
 * therefore the whole UI teardown path (vital's FullInterface + the fork's
 * toolbar + the AI page) - was never constructed and never destroyed.  FL
 * Studio loads the plain .dll (a VST2), and its delete path is
 *
 *     effEditClose  ->  effStopProcess  ->  effMainsChanged(0)  ->  effClose
 *
 * which is what this sequences, with a real Win32 window and a real message
 * pump underneath, because JUCE's timers and async updates are drained by the
 * host's pump.
 *
 * Every step is written to a log with a timestamp and flushed, so if the
 * process hangs the last line names the step that never returned - the same
 * trick the instrumented plugin uses on its own destructor path.
 *
 * Build (no JUCE involved; the vendored VST2 headers are enough):
 *     cl /O2 /TP /Fe:vst2_close_probe.exe /I"<repo>/third_party/vst2sdk" \
 *        tools/vst2_close_probe.c
 *
 * Run:
 *     vst2_close_probe.exe D:\errasynth\ErraSynth.dll
 *     vst2_close_probe.exe D:\errasynth\ErraSynth.dll --no-editor    (control)
 *     vst2_close_probe.exe D:\errasynth\ErraSynth.dll --pump 5 --chunk
 */

#define _CRT_SECURE_NO_WARNINGS
#define VST_FORCE_DEPRECATED 1
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>

#include "pluginterfaces/vst2.x/aeffectx.h"

#define BLOCK 512

static const char* g_name = "?";
static AEffect*   g_effect = NULL;
static HWND       g_parent = NULL;
static int        g_editorPrecision = 0;

/* ------------------------------------------------------------------ logging */

static FILE*  g_log = NULL;
static double g_t0  = 0.0;

static double now_ms (void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency (&f);
    QueryPerformanceCounter (&c);
    return (double) c.QuadPart * 1000.0 / (double) f.QuadPart;
}

static void step (const char* fmt, ...)
{
    char body[1024];
    va_list ap;
    va_start (ap, fmt);
    _vsnprintf (body, sizeof body - 1, fmt, ap);
    va_end (ap);
    body[sizeof body - 1] = '\0';

    char line[1200];
    _snprintf (line, sizeof line - 1, "t=+%8.1fms  %s", now_ms() - g_t0, body);
    line[sizeof line - 1] = '\0';

    printf ("%s\n", line);
    fflush (stdout);
    if (g_log) { fprintf (g_log, "%s\n", line); fflush (g_log); }
}

/* ------------------------------------------------------------- the host side */

static VstIntPtr VSTCALLBACK hostCallback (AEffect* effect, VstInt32 opcode,
                                           VstInt32 index, VstIntPtr value,
                                           void* ptr, float opt)
{
    (void) effect; (void) index; (void) opt;

    switch (opcode)
    {
        case audioMasterVersion:                  return 2400;
        case audioMasterGetSampleRate:            return 44100;
        case audioMasterGetBlockSize:             return BLOCK;
        case audioMasterGetCurrentProcessLevel:   return 2;   /* off-line-ish */
        case audioMasterGetVendorVersion:         return 1;
        case audioMasterIdle:                     return 0;
        case audioMasterGetInputLatency:          return 0;
        case audioMasterGetOutputLatency:         return 0;
        case audioMasterGetLanguage:              return kVstLangEnglish;
        /* audioMasterGetNumAutomatableParameters is deprecated in VST 2.4, so
           DECLARE_VST_DEPRECATED renames it away - the default case answers 0,
           which is what a 2.4 host does. */
        case audioMasterUpdateDisplay:            return 1;
        case audioMasterBeginEdit:                return 1;
        case audioMasterEndEdit:                  return 1;
        case audioMasterIOChanged:                return 1;

        case audioMasterGetTime:
        {
            static struct VstTimeInfo ti;
            ZeroMemory (&ti, sizeof ti);
            ti.sampleRate = 44100.0;
            ti.samplePos  = 0.0;
            ti.tempo      = 120.0;
            ti.flags      = kVstTransportPlaying | kVstTempoValid;
            return (VstIntPtr) &ti;
        }

        case audioMasterGetDirectory:
        {
            static char dir[MAX_PATH];
            GetCurrentDirectoryA (sizeof dir, dir);
            if (ptr) strcpy ((char*) ptr, dir);
            return 1;
        }

        case audioMasterGetVendorString:
            if (ptr) strcpy ((char*) ptr, "ErraSynth vst2 close probe");
            return 1;

        case audioMasterGetProductString:
            if (ptr) strcpy ((char*) ptr, "ErraSynth vst2 close probe");
            return 1;

        /* Be permissive: a "no" here can silently stop the plugin from
           requesting MIDI or sizing its window. */
        case audioMasterCanDo:
            if (ptr)
            {
                const char* what = (const char*) ptr;
                static const char* yes[] = {
                    "sendVstEvents", "sendVstMidiEvent", "sendVstTimeInfo",
                    "receiveVstEvents", "receiveVstMidiEvent", "receiveVstTimeInfo",
                    "reportConnectionChanges", "acceptIOChanges", "sizeWindow",
                    "offline", "openFileSelector", "closeFileSelector",
                    "startStopProcess", "sendVstMidiEventFlagIsRealtime",
                    "shellCategory", "asyncProcessing", "supplyVstEvents",
                    "byPass", "1in1out", "1in2out", "2in2out", "midiProgramNames",
                    NULL
                };
                for (int i = 0; yes[i]; ++i)
                    if (strcmp (what, yes[i]) == 0) return 1;
            }
            return 0;

        default:
            return 0;
    }
}

/* ---------------------------------------------------------------- window side */

static LRESULT CALLBACK parentProc (HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_CLOSE) { return 0; }        /* the probe decides when to die */
    return DefWindowProcW (h, m, w, l);
}

static HWND makeParent (int w, int h)
{
    WNDCLASSW wc;
    ZeroMemory (&wc, sizeof wc);
    wc.lpfnWndProc   = parentProc;
    wc.hInstance     = GetModuleHandleW (NULL);
    wc.lpszClassName = L"ErraProbeHostWnd";
    wc.hCursor       = LoadCursorA (NULL, IDC_ARROW);
    RegisterClassW (&wc);

    HWND hwnd = CreateWindowExW (0, L"ErraProbeHostWnd", L"ErraSynth host probe",
                                 WS_OVERLAPPEDWINDOW, 80, 80, w + 16, h + 39,
                                 NULL, NULL, wc.hInstance, NULL);
    if (hwnd)
    {
        ShowWindow (hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow (hwnd);
    }
    return hwnd;
}

/* Drain the queue the way a host does, and give the plugin its edit idle. */
static void pump (AEffect* e, double seconds)
{
    const double until = now_ms() + seconds * 1000.0;
    MSG msg;
    int idleCalls = 0;
    while (now_ms() < until)
    {
        while (PeekMessageW (&msg, NULL, 0, 0, PM_REMOVE))
        {
            TranslateMessage (&msg);
            DispatchMessageW (&msg);
        }
        if (e) { e->dispatcher (e, effEditIdle, 0, 0, NULL, 0.0f); ++idleCalls; }
        Sleep (5);
    }
    step ("          pumped %.1f s, %d effEditIdle calls", seconds, idleCalls);
}

static int countChildren (HWND parent)
{
    int n = 0;
    HWND c = GetWindow (parent, GW_CHILD);
    while (c) { ++n; c = GetWindow (c, GW_HWNDNEXT); }
    return n;
}

static double renderNote (AEffect* e, double seconds, int note)
{
    const int total = (int) (seconds * 44100.0);
    float* in[2]  = { NULL, NULL };
    float* out[2] = { (float*) calloc (BLOCK, sizeof (float)),
                      (float*) calloc (BLOCK, sizeof (float)) };
    double sumSq = 0.0;
    int counted = 0, sentOn = 0;

    for (int pos = 0; pos < total; pos += BLOCK)
    {
        char blob[sizeof (VstEvents) + sizeof (VstMidiEvent) + 64];
        ZeroMemory (blob, sizeof blob);
        VstEvents* ev = (VstEvents*) blob;
        int nEvents = 0;

        if (! sentOn)
        {
            VstMidiEvent* m = (VstMidiEvent*) (blob + sizeof (VstEvents));
            m->type = kVstMidiType; m->byteSize = sizeof (VstMidiEvent); m->deltaFrames = 0;
            m->midiData[0] = (char) 0x90; m->midiData[1] = (char) note;
            m->midiData[2] = (char) 100;  m->midiData[3] = 0;
            ev->events[nEvents++] = (VstEvent*) m;
            sentOn = 1;
        }

        if (nEvents > 0)
        {
            ev->numEvents = nEvents;
            e->dispatcher (e, effProcessEvents, 0, 0, ev, 0.0f);
        }

        ZeroMemory (out[0], BLOCK * sizeof (float));
        ZeroMemory (out[1], BLOCK * sizeof (float));
        e->processReplacing (e, in, out, BLOCK);

        for (int i = 0; i < BLOCK; ++i)
        {
            const double s = out[0][i];
            if (s != s) { free (out[0]); free (out[1]); return -1.0; }
            if (pos + i > 4410) { sumSq += s * s; ++counted; }
        }
    }

    free (out[0]); free (out[1]);
    return counted > 0 ? sqrt (sumSq / counted) : 0.0;
}

/* ----------------------------------------------------------------------- main */

int main (int argc, char** argv)
{
    const char* path = NULL;
    int   useEditor = 1, wantChunk = 0, hardExit = 0, unload = 0, cycles = 1;
    double pumpSeconds = 3.0;

    for (int i = 1; i < argc; ++i)
    {
        if (strcmp (argv[i], "--no-editor") == 0)      useEditor = 0;
        else if (strcmp (argv[i], "--chunk") == 0)     wantChunk = 1;
        else if (strcmp (argv[i], "--hard-exit") == 0) hardExit = 1;
        else if (strcmp (argv[i], "--unload") == 0)    unload = 1;
        else if (strcmp (argv[i], "--pump") == 0 && i + 1 < argc)   pumpSeconds = atof (argv[++i]);
        else if (strcmp (argv[i], "--cycles") == 0 && i + 1 < argc) cycles = atoi (argv[++i]);
        else path = argv[i];
    }
    if (! path) path = "ErraSynth.dll";

    {
        char tmp[MAX_PATH];
        GetTempPathA (sizeof tmp, tmp);
        char logPath[MAX_PATH];
        _snprintf (logPath, sizeof logPath - 1, "%svst2_close_probe_%lu.log",
                   tmp, (unsigned long) GetCurrentProcessId());
        g_log = fopen (logPath, "w");
        g_t0 = now_ms();
        step ("probe pid %lu   log %s", (unsigned long) GetCurrentProcessId(), logPath);
    }

    step ("LoadLibraryA %s", path);
    HMODULE mod = LoadLibraryA (path);
    if (! mod)
    {
        step ("FAIL LoadLibrary error %lu", (unsigned long) GetLastError());
        return 2;
    }

    typedef AEffect* (VSTCALLBACK *VstEntryProc) (audioMasterCallback);
    VstEntryProc entry = (VstEntryProc) (void*) GetProcAddress (mod, "VSTPluginMain");
    if (! entry) { step ("FAIL no VSTPluginMain export"); return 3; }

    step ("VSTPluginMain ...");
    AEffect* e = entry (hostCallback);
    if (! e) { step ("FAIL VSTPluginMain returned NULL"); return 4; }
    g_effect = e;

    char buf[256];
    ZeroMemory (buf, sizeof buf);
    e->dispatcher (e, effGetEffectName, 0, 0, buf, 0.0f);
    g_name = buf;
    step ("effect '%s'  numParams=%d  outputs=%d  flags=0x%08X",
          buf, (int) e->numParams, (int) e->numOutputs, (unsigned) e->flags);

    /* ---- open ------------------------------------------------------------- */
    step ("effOpen");
    e->dispatcher (e, effOpen, 0, 0, NULL, 0.0f);
    e->dispatcher (e, effSetSampleRate, 0, 0, NULL, 44100.0f);
    e->dispatcher (e, effSetBlockSize, 0, BLOCK, NULL, 0.0f);
    if (e->flags & effFlagsCanDoubleReplacing)
        e->dispatcher (e, effSetProcessPrecision, 0, kVstProcessPrecision32, NULL, 0.0f);

    step ("effMainsChanged(1)");
    e->dispatcher (e, effMainsChanged, 0, 1, NULL, 0.0f);
    step ("effStartProcess");
    e->dispatcher (e, effStartProcess, 0, 0, NULL, 0.0f);

    step ("rendering 1 s of audio ...");
    {
        const double rms = renderNote (e, 1.0, 57);
        step ("          rms = %.6f", rms);
    }

    for (int cycle = 1; cycle <= cycles; ++cycle)
    {
        step ("---- cycle %d/%d ----", cycle, cycles);

        if (useEditor)
        {
            struct ERect* rect = NULL;
            e->dispatcher (e, effEditGetRect, 0, 0, &rect, 0.0f);
            int ew = 900, eh = 600;
            if (rect) { ew = rect->right - rect->left; eh = rect->bottom - rect->top; }
            step ("effEditGetRect -> %dx%d", ew, eh);

            g_parent = makeParent (ew, eh);
            step ("host parent window %p", (void*) g_parent);
            if (! g_parent) { step ("FAIL could not create host window"); return 5; }

            step ("effEditOpen (this builds the whole editor) ...");
            e->dispatcher (e, effEditOpen, 0, 0, g_parent, 0.0f);
            step ("          effEditOpen returned; child windows under parent = %d",
                  countChildren (g_parent));

            pump (e, pumpSeconds);

            step ("effEditClose ...");
            e->dispatcher (e, effEditClose, 0, 0, NULL, 0.0f);
            step ("          effEditClose returned");

            DestroyWindow (g_parent);
            g_parent = NULL;
        }
        else
        {
            step ("(editor skipped)");
        }

        if (wantChunk)
        {
            void* chunk = NULL;
            step ("effGetChunk (state save) ...");
            const VstIntPtr n = e->dispatcher (e, effGetChunk, 0, 0, &chunk, 0.0f);
            step ("          effGetChunk returned %ld bytes", (long) n);
        }
    }

    /* ---- close, in the order a host uses ---------------------------------- */
    step ("effStopProcess");
    e->dispatcher (e, effStopProcess, 0, 0, NULL, 0.0f);
    step ("effMainsChanged(0)");
    e->dispatcher (e, effMainsChanged, 0, 0, NULL, 0.0f);

    step ("effClose (deletes the plugin object) ...");
    e->dispatcher (e, effClose, 0, 0, NULL, 0.0f);
    g_effect = NULL;
    step ("          effClose returned");

    if (unload)
    {
        step ("FreeLibrary ...");
        FreeLibrary (mod);
        step ("          FreeLibrary returned");
    }

    step ("=== closed cleanly ===");
    if (g_log) fclose (g_log);
    if (hardExit) { ExitProcess (0); }
    return 0;
}
