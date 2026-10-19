/* MPE probe: does the SYSTEM switch actually reach the MIDI layer?
 *
 * Loads the VST2 .dll the way a host does and injects *raw* MIDI bytes, which
 * is exactly what an MPE controller sends - no VST3 parameter translation, no
 * editor, no hardware. For each scenario it renders offline and measures the
 * audio: fundamental by DFT peak, level by RMS.
 *
 *   S1  master-channel pitch bend  -> does the note on ch2 bend?
 *   S2  master-channel sustain     -> does the note on ch2 keep sounding?
 *   S3  master-channel all-notes-off -> does the note on ch2 stop?
 *   S4  member-channel bend (regression) -> still bends, and only itself
 *   S5  state restore (patch load path)  -> does a saved mpe=1 come back alive?
 *
 * Every scenario runs twice: switch off, then on. The switch is written through
 * the host parameter, i.e. the same call a DAW makes when it automates it.
 *
 * Measured 2026-10-19 against the build before the fix and after it:
 *
 *                     switch off        switch on
 *   S1 master bend      0.00 cents     0.00 -> 199.97 cents
 *   S2 pedal tail          0.00 x      0.00 -> 0.99 x
 *   S3 all-notes-off       0.99 x      1.00 -> 0.00 x
 *   S4 member bend     199.99 cents   199.99 -> 4799.65 cents (MPE: 48 semitones)
 *   S5 after a load       0.00 cents     0.00 -> 200.00 cents
 *
 * Build and run: powershell -File tools\mpe_probe.ps1 [path\to\ErraSynth.dll]
 */

#define _CRT_SECURE_NO_WARNINGS
#define VST_FORCE_DEPRECATED 1
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "pluginterfaces/vst2.x/aeffectx.h"

/* the SDK declares these two without a typedef, which is legal C++ and not C */
typedef struct VstEvents    VstEvents;
typedef struct VstMidiEvent VstMidiEvent;

#define BLOCK     512
#define SR        44100.0
#define REC_CAP   (44100 * 12)

typedef AEffect* (VSTCALLBACK *VstEntryProc) (audioMasterCallback);

static AEffect* g_e = NULL;
static float    g_rec[REC_CAP];
static int      g_recN = 0;
static int      g_mpeParam = -1;

static VstIntPtr VSTCALLBACK hostCallback (AEffect* effect, VstInt32 opcode,
                                           VstInt32 index, VstIntPtr value,
                                           void* ptr, float opt)
{
    (void) effect; (void) index; (void) value; (void) opt;

    switch (opcode)
    {
        case audioMasterVersion:              return 2400;
        case audioMasterGetSampleRate:        return 44100;
        case audioMasterGetBlockSize:         return BLOCK;
        case audioMasterGetCurrentProcessLevel: return 2;
        case audioMasterGetVendorVersion:     return 1;
        case audioMasterIdle:                 return 0;

        case audioMasterGetVendorString:
            if (ptr) strcpy ((char*) ptr, "mpe-probe");
            return 1;

        case audioMasterGetProductString:
            if (ptr) strcpy ((char*) ptr, "mpe-probe");
            return 1;

        case audioMasterGetTime:
        {
            static struct VstTimeInfo ti;
            ZeroMemory (&ti, sizeof ti);
            ti.sampleRate = SR;
            ti.samplePos  = 0.0;
            ti.tempo      = 120.0;
            ti.flags      = kVstTransportPlaying | kVstTempoValid;
            return (VstIntPtr) &ti;
        }

        case audioMasterCanDo:
            if (ptr)
            {
                const char* what = (const char*) ptr;
                if (strcmp (what, "sendVstEvents") == 0
                    || strcmp (what, "sendVstMidiEvent") == 0
                    || strcmp (what, "sendVstTimeInfo") == 0
                    || strcmp (what, "receiveVstEvents") == 0
                    || strcmp (what, "receiveVstMidiEvent") == 0
                    || strcmp (what, "receiveVstTimeInfo") == 0
                    || strcmp (what, "reportConnectionChanges") == 0
                    || strcmp (what, "acceptIOChanges") == 0
                    || strcmp (what, "sizeWindow") == 0
                    || strcmp (what, "offline") == 0
                    || strcmp (what, "startStopProcess") == 0
                    || strcmp (what, "sendVstMidiEventFlagIsRealtime") == 0
                    || strcmp (what, "shellCategory") == 0)
                    return 1;
            }
            return 0;

        default:
            return 0;
    }
}

/* ---------------------------------------------------------------- MIDI out */

static void send3 (unsigned char status, unsigned char d1, unsigned char d2)
{
    char blob[sizeof (VstEvents) + sizeof (VstMidiEvent) + 64];
    ZeroMemory (blob, sizeof blob);

    VstEvents* ev = (VstEvents*) blob;
    VstMidiEvent* m = (VstMidiEvent*) (blob + sizeof (VstEvents));
    m->type        = kVstMidiType;
    m->byteSize    = sizeof (VstMidiEvent);
    m->deltaFrames = 0;
    m->midiData[0] = (char) status;
    m->midiData[1] = (char) d1;
    m->midiData[2] = (char) d2;
    m->midiData[3] = 0;

    ev->numEvents = 1;
    ev->events[0] = (VstEvent*) m;
    g_e->dispatcher (g_e, effProcessEvents, 0, 0, ev, 0.0f);
}

/* channels here are 1-based, like the MIDI byte itself */
static void noteOn  (int ch, int note, int vel) { send3 ((unsigned char) (0x90 | (ch - 1)), (unsigned char) note, (unsigned char) vel); }
static void noteOff (int ch, int note)          { send3 ((unsigned char) (0x80 | (ch - 1)), (unsigned char) note, 0); }
static void cc      (int ch, int num, int val)   { send3 ((unsigned char) (0xB0 | (ch - 1)), (unsigned char) num, (unsigned char) val); }

/* 14-bit pitch bend, 8192 = centre, 16383 = max up */
static void bend (int ch, int value14)
{
    if (value14 < 0)     value14 = 0;
    if (value14 > 16383) value14 = 16383;
    send3 ((unsigned char) (0xE0 | (ch - 1)), (unsigned char) (value14 & 0x7F),
           (unsigned char) ((value14 >> 7) & 0x7F));
}

/* MPE configuration message: lower zone, master = ch1, N member channels */
static void mpeLowerZone (int members)
{
    cc (1, 101, 0);        /* RPN MSB = 0 */
    cc (1, 100, 6);        /* RPN LSB = 6  (MPE configuration) */
    cc (1, 6,   members);  /* data entry    */
    cc (1, 38,  0);
    cc (1, 101, 127);      /* RPN null */
    cc (1, 100, 127);
}

/* ---------------------------------------------------------------- rendering */

static int recMark (void) { return g_recN; }

static void advance (double seconds)
{
    const int total = (int) (seconds * SR + 0.5);
    float* in[2]  = { NULL, NULL };
    float* out[2] = { (float*) calloc (BLOCK, sizeof (float)),
                      (float*) calloc (BLOCK, sizeof (float)) };

    for (int pos = 0; pos < total; pos += BLOCK)
    {
        ZeroMemory (out[0], BLOCK * sizeof (float));
        ZeroMemory (out[1], BLOCK * sizeof (float));
        g_e->processReplacing (g_e, in, out, BLOCK);

        for (int i = 0; i < BLOCK && g_recN < REC_CAP; ++i)
            g_rec[g_recN++] = out[0][i];
    }

    free (out[0]);
    free (out[1]);
}

static double rmsSince (int from)
{
    double s = 0.0;
    int n = 0;
    for (int i = from; i < g_recN; ++i) { s += (double) g_rec[i] * g_rec[i]; ++n; }
    return n > 0 ? sqrt (s / n) : 0.0;
}

/*  Magnitude of one frequency bin, by rotating phasor - no trig in the loop.
 *  `buf` is already windowed and DC-free.                                    */
static double magAt (const double* buf, int n, double f)
{
    const double w = 2.0 * M_PI * f / SR;
    const double cw = cos (w), sw = sin (w);
    double cr = 1.0, ci = 0.0;
    double re = 0.0, im = 0.0;

    for (int i = 0; i < n; ++i)
    {
        re += buf[i] * cr;
        im -= buf[i] * ci;
        const double t = cr * cw - ci * sw;
        ci = cr * sw + ci * cw;
        cr = t;
        if ((i & 255) == 255) { const double m = sqrt (cr * cr + ci * ci); cr /= m; ci /= m; }
    }
    return sqrt (re * re + im * im);
}

/*  Fundamental by direct DFT over 40 Hz .. 1200 Hz.
 *
 *  Autocorrelation was tried first and lied exactly where it matters: while a
 *  note is bent the period changes, and the normalised peak then lands on a
 *  sub-harmonic (-1702 cents where +200 was expected). A saw's fundamental is
 *  its strongest partial, so the magnitude peak answers the question directly
 *  and needs no octave guesswork.                                            */
static double pitchSince (int from, int want, double hi)
{
    int n = g_recN - from;
    if (n > want) n = want;
    if (n > 8192) n = 8192;
    if (n < 2048) return 0.0;

    from = g_recN - n;
    const float* x = g_rec + from;

    static double win[8192], buf[8192];
    static int winN = 0;
    if (winN != n)
    {
        for (int i = 0; i < n; ++i) win[i] = 0.5 - 0.5 * cos (2.0 * M_PI * i / (n - 1));
        winN = n;
    }

    double mean = 0.0;
    for (int i = 0; i < n; ++i) mean += x[i];
    mean /= n;

    double energy = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double d = x[i] - mean;
        energy += d * d;
        buf[i] = d * win[i];
    }
    if (energy / n < 1.0e-9) return 0.0;                  /* silent */

    double bestMag = -1.0, bestF = 0.0;
    for (double f = 40.0; f <= hi; f += 0.5)
    {
        const double m = magAt (buf, n, f);
        if (m > bestMag) { bestMag = m; bestF = f; }
    }

    /* a fine pass around the winner: 0.02 Hz is ~0.3 cents at 130 Hz */
    double fineMag = -1.0, fineF = bestF;
    for (double f = bestF - 0.6; f <= bestF + 0.6; f += 0.02)
    {
        const double m = magAt (buf, n, f);
        if (m > fineMag) { fineMag = m; fineF = f; }
    }

    return fineF;
}

/* ---------------------------------------------------------------- params */

static int findParam (const char* needle)
{
    char buf[256];
    for (int i = 0; i < (int) g_e->numParams; ++i)
    {
        ZeroMemory (buf, sizeof buf);
        g_e->dispatcher (g_e, effGetParamName, i, 0, buf, 0.0f);
        if (strstr (buf, needle)) return i;
    }
    return -1;
}

static void setMpe (int on)
{
    if (g_mpeParam >= 0)
        g_e->setParameter (g_e, g_mpeParam, on ? 1.0f : 0.0f);
}

static double getMpe (void)
{
    return g_mpeParam >= 0 ? g_e->getParameter (g_e, g_mpeParam) : -1.0;
}

/* ---------------------------------------------------------------- scenarios */

/* one clean starting point: no voices, no pedal, centred - and a fresh
   recording buffer, so a measurement can never read a previous scenario */
static void resetEngine (void)
{
    for (int ch = 1; ch <= 16; ++ch)
    {
        cc (ch, 64, 0);        /* sustain off  */
        cc (ch, 123, 0);       /* all notes off */
        bend (ch, 8192);
    }
    g_recN = 0;
    advance (0.35);
}

/*  S1/S5: note on ch2, then bend the master channel. Returns the interval in
 *  cents between "before" and "after"; the two raw frequencies are kept for
 *  the log so the number can be checked by eye.                              */
static double g_lastF0 = 0.0, g_lastF1 = 0.0;

static double masterBendCents (void)
{
    resetEngine();
    mpeLowerZone (15);                     /* master ch1, members 2..16 */

    noteOn (2, 48, 100);
    advance (0.30);
    const int before = recMark() - 8192;
    const double f0 = pitchSince (before < 0 ? 0 : before, 8192, 1200.0);

    bend (1, 16383);
    advance (0.45);
    const int after = recMark() - 8192;
    const double f1 = pitchSince (after < 0 ? 0 : after, 8192, 1200.0);

    bend (1, 8192);
    noteOff (2, 48);
    advance (0.25);

    g_lastF0 = f0;
    g_lastF1 = f1;
    if (f0 < 1.0 || f1 < 1.0) return 0.0;
    return 1200.0 * log (f1 / f0) / log (2.0);
}

/*  S2: pedal on the master channel, then let go of the note on ch2.  Returns
 *  the tail level as a fraction of the level while the key was still down.   */
static double masterPedalTail (void)
{
    resetEngine();
    mpeLowerZone (15);

    noteOn (2, 48, 100);
    advance (0.25);
    const int held = recMark() - 4096;
    const double heldRms = rmsSince (held < 0 ? 0 : held);

    cc (1, 64, 127);                       /* sustain down, master channel */
    advance (0.10);
    noteOff (2, 48);
    advance (0.55);
    const int tail = recMark() - 4096;
    const double tailRms = rmsSince (tail < 0 ? 0 : tail);

    cc (1, 64, 0);
    advance (0.25);

    return heldRms > 1.0e-9 ? tailRms / heldRms : 0.0;
}

/*  S3: all-notes-off on the master channel while a member note is sounding.
 *  Returns the tail level as a fraction of the level before the message.     */
static double masterAllNotesOffTail (void)
{
    resetEngine();
    mpeLowerZone (15);

    noteOn (2, 48, 100);
    advance (0.25);
    const int held = recMark() - 4096;
    const double heldRms = rmsSince (held < 0 ? 0 : held);

    cc (1, 123, 0);
    advance (0.40);
    const int tail = recMark() - 4096;
    const double tailRms = rmsSince (tail < 0 ? 0 : tail);

    noteOff (2, 48);
    advance (0.25);

    return heldRms > 1.0e-9 ? tailRms / heldRms : 0.0;
}

/*  S4: a member channel's own bend, twice - on itself (must work) and on a
 *  neighbour channel (must not touch it).                                    */
static void memberBend (double* selfCents, double* neighbourCents)
{
    resetEngine();
    mpeLowerZone (15);

    /* bend the channel the note is on */
    noteOn (2, 48, 100);
    advance (0.30);
    const int b1 = recMark() - 8192;
    const double f0 = pitchSince (b1 < 0 ? 0 : b1, 8192, 3200.0);
    bend (2, 16383);
    advance (0.45);
    const int a1 = recMark() - 8192;
    const double f1 = pitchSince (a1 < 0 ? 0 : a1, 8192, 3200.0);
    bend (2, 8192);
    noteOff (2, 48);
    advance (0.25);
    *selfCents = (f0 > 1.0 && f1 > 1.0) ? 1200.0 * log (f1 / f0) / log (2.0) : 0.0;
    g_lastF0 = f0; g_lastF1 = f1;

    /* bend a channel nobody is playing on */
    resetEngine();
    mpeLowerZone (15);
    noteOn (2, 48, 100);
    advance (0.30);
    const int b2 = recMark() - 8192;
    const double g0 = pitchSince (b2 < 0 ? 0 : b2, 8192, 3200.0);
    bend (3, 16383);
    advance (0.45);
    const int a2 = recMark() - 8192;
    const double g1 = pitchSince (a2 < 0 ? 0 : a2, 8192, 3200.0);
    bend (3, 8192);
    noteOff (2, 48);
    advance (0.25);
    *neighbourCents = (g0 > 1.0 && g1 > 1.0) ? 1200.0 * log (g1 / g0) / log (2.0) : 0.0;
}

/* ---------------------------------------------------------------- main */

static void header (const char* s)
{
    printf ("\n---- %s ----\n", s);
    fflush (stdout);
}

static void row (const char* label, double off, double on, const char* unit,
                 const char* expect)
{
    printf ("  %-34s off %8.2f %-9s on %8.2f %-9s   %s\n",
            label, off, unit, on, unit, expect);
    fflush (stdout);
}

int main (int argc, char** argv)
{
    const char* path = argc > 1 ? argv[1] : "D:\\errasynth\\ErraSynth.dll";

    /* An optional second argument writes the report straight into a file: piping
       a native exe through PowerShell's Out-File turned CRLF into merged lines. */
    if (argc > 2 && freopen (argv[2], "w", stdout) == NULL)
        return 5;

    printf ("=== MPE probe ===\nplugin: %s\n", path);

    HMODULE mod = LoadLibraryA (path);
    if (! mod) { printf ("FAIL: LoadLibrary error %lu\n", (unsigned long) GetLastError()); return 2; }

    VstEntryProc entry = (VstEntryProc) (void*) GetProcAddress (mod, "VSTPluginMain");
    if (! entry) { printf ("FAIL: no VSTPluginMain\n"); return 3; }

    g_e = entry (hostCallback);
    if (! g_e || g_e->magic != kEffectMagic) { printf ("FAIL: bad AEffect\n"); return 4; }

    char name[256];
    ZeroMemory (name, sizeof name);
    g_e->dispatcher (g_e, effGetEffectName, 0, 0, name, 0.0f);
    printf ("effect: %s   numParams=%d\n", name, (int) g_e->numParams);

    g_e->dispatcher (g_e, effOpen, 0, 0, NULL, 0.0f);
    g_e->dispatcher (g_e, effSetSampleRate, 0, 0, NULL, (float) SR);
    g_e->dispatcher (g_e, effSetBlockSize, 0, BLOCK, NULL, 0.0f);
    if (g_e->flags & effFlagsCanDoubleReplacing)
        g_e->dispatcher (g_e, effSetProcessPrecision, 0, kVstProcessPrecision32, NULL, 0.0f);
    g_e->dispatcher (g_e, effMainsChanged, 0, 1, NULL, 0.0f);

    /* the switch, as the host sees it */
    g_mpeParam = findParam ("MPE");
    printf ("MPE parameter: ");
    if (g_mpeParam < 0) { printf ("NOT FOUND (the switch cannot be reached at all)\n"); }
    else
    {
        ZeroMemory (name, sizeof name);
        g_e->dispatcher (g_e, effGetParamName, g_mpeParam, 0, name, 0.0f);
        printf ("[%d] '%s'  value now %.3f\n", g_mpeParam, name, getMpe());
    }

    /* silence check: the probe is worthless if the patch does not sound */
    resetEngine();
    noteOn (2, 48, 100);
    advance (0.40);
    {
        const int from = recMark() - 8192;
        const double f0 = pitchSince (from < 0 ? 0 : from, 8192, 1200.0);
        printf ("baseline: note on ch2  rms=%.5f  f0=%.1f Hz\n",
                rmsSince (from < 0 ? 0 : from), f0);
        if (rmsSince (from < 0 ? 0 : from) < 1.0e-4)
            printf ("  *** NOTHING SOUNDS - every measurement below would be 0 ***\n");
    }
    noteOff (2, 48);
    advance (0.5);

    /* a state snapshot of the clean patch, for the load-path scenario */
    (void) 0;

    double s1off, s1on, s2off, s2on, s3off, s3on;
    double s4selfOff, s4selfOn, s4nbOff, s4nbOn;
    double s5off, s5on;

    header ("S1  master-channel pitch bend (ch1) while a note sounds on ch2");
    setMpe (0); s1off = masterBendCents();
    setMpe (1); s1on  = masterBendCents();
    row ("interval after master bend", s1off, s1on, "cents", "off ~0, on ~+200");
    printf ("  last master bend    f0 %.2f -> %.2f Hz\n", g_lastF0, g_lastF1);

    header ("S2  sustain pedal on the master channel, then key-up on ch2");
    setMpe (0); s2off = masterPedalTail();
    setMpe (1); s2on  = masterPedalTail();
    row ("tail level / held level", s2off, s2on, "x", "off ~0, on ~1");

    header ("S3  all-notes-off (CC123) on the master channel");
    setMpe (0); s3off = masterAllNotesOffTail();
    setMpe (1); s3on  = masterAllNotesOffTail();
    row ("tail level / held level", s3off, s3on, "x", "off ~1, on ~0");

    header ("S4  member-channel bend: on its own note / on a silent neighbour");
    setMpe (0); memberBend (&s4selfOff, &s4nbOff);
    setMpe (1); memberBend (&s4selfOn,  &s4nbOn);
    row ("own channel, interval", s4selfOff, s4selfOn, "cents", "off +200, on +4800 (MPE)");
    printf ("  last self-bend      f0 %.2f -> %.2f Hz\n", g_lastF0, g_lastF1);
    row ("neighbour channel, interval", s4nbOff, s4nbOn, "cents", "both ~0");

    header ("S5  patch load: save with MPE on, turn it off, restore the patch");
    {
        resetEngine();
        setMpe (1);

        void* raw = NULL;
        const VstInt32 size = (VstInt32) g_e->dispatcher (g_e, effGetChunk, 0, 0, &raw, 0.0f);

        /* the pointer is only valid until the next dispatch, so copy it now */
        void* copy = NULL;
        if (raw != NULL && size > 0)
        {
            copy = malloc ((size_t) size);
            memcpy (copy, raw, (size_t) size);
        }
        printf ("  saved patch: %d bytes, switch reads %.2f\n", (int) size, getMpe());

        setMpe (0);
        s5off = masterBendCents();
        printf ("  switch off:        %7.1f cents   (f0 %.1f -> %.1f Hz)\n", s5off, g_lastF0, g_lastF1);

        if (copy != NULL)
            g_e->dispatcher (g_e, effSetChunk, 0, (VstIntPtr) size, copy, 0.0f);
        printf ("  after loading it:  switch reads %.2f\n", getMpe());

        s5on = masterBendCents();
        printf ("  after loading it:  %7.1f cents   (f0 %.1f -> %.1f Hz)\n", s5on, g_lastF0, g_lastF1);

        free (copy);
    }
    row ("interval after master bend", s5off, s5on, "cents", "off ~0, on ~+200 if load re-applies");

    g_e->dispatcher (g_e, effMainsChanged, 0, 0, NULL, 0.0f);
    g_e->dispatcher (g_e, effClose, 0, 0, NULL, 0.0f);
    printf ("\n=== done ===\n");
    return 0;
}
