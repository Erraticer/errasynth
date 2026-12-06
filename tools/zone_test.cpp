// Behavioural acceptance for the sampler's zone table.
//
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_test.ps1
//
// This is the behavioural half of _notes/docs/SAMPLER_ZONE_PLAN.md section 3 - the
// judgements A2/A3/A4/A5/A7/A9/A10/A11/A12, which are questions about what comes
// out of the engine rather than about whether it compiles. Section 13 recorded
// them as owed, because M1 shipped with "it does not crash and nothing regressed"
// and nothing that had actually listened to a zone.
//
// A13 is a different kind of question - not what the engine does, but what an
// editor can ask it to do. M1 grew the zone table (add, remove, range, root,
// gain, name, edit) and every one of those setters went uncalled until M2's
// editor needed them, which is the same "it compiles" section 13 named for the
// pipeline itself. A13 is that vocabulary, read back.
//
// A12 is the last of them, and it is the question A9 left open: what a *cut*
// zone does once its playhead reaches `out`. Section 3.13 answers it and A12
// measures the answer - a short fade at a cut window, no fade at an uncut one,
// and no fade at all while the playhead is still being turned around.
//
// ---------------------------------------------------------------------------
// Why this drives SampleSource directly instead of a control-port script
// ---------------------------------------------------------------------------
//
// The other tools in this directory talk to a running instance. Two things stop
// that working here, and both are documented elsewhere in the tree rather than
// guessed at:
//
//   1. The only command that returns audio is analyze/render, and it is
//      deliberately disabled - Source/ControlServer_Analyze.cpp answers it with
//      "analysis tools are disabled (they froze the UI; need a worker thread)"
//      and keeps the old body under #if 0. Confirmed against a live instance:
//      `client.analyze(...)` returns exactly that string.
//
//   2. Even with it enabled the reading would not settle. tools/README.md
//      records it in its own words: repeated renders of one unchanged patch
//      "do not agree: the reading lands on a small set of values", measured at
//      6.07 dB and 42.6 Hz of scatter, and the first render after a change is a
//      transient on top of that. A trim window is a question about where the
//      playhead goes; 6 dB of level scatter is larger than the effect being
//      measured.
//
// Driving one processor with fixed inputs removes both. There is no host, no
// audio device and no preset loading, the reset input starts every note at the
// head of its window, and the numbers below are the sample values themselves
// rather than a fingerprint of them. It is a smaller claim than "the plugin
// renders this" and a much sharper one.
//
// It links the already-built engine archives, so it needs no build tree and no
// port and can run while another line owns C:\osb - the same bargain
// tools/ai_provider_test.ps1 makes.
//
// ---------------------------------------------------------------------------
// What is deliberately NOT here
// ---------------------------------------------------------------------------
//
// A1 (the numeric no-regression: identical output before and after the zone
// change) is not in this file. It became tools/zone_dump.cpp +
// tools/zone_compare.ps1 once it was done (2026-10-11): the pre-zone engine is
// compiled from the same driver into a second executable and the two PCM streams
// are diffed byte for byte. It passed - 34 cases, 1,114,112 samples, no
// differing byte. See _notes/docs/SAMPLER_ZONE_PLAN.md 3.12 for what it found.

#include "sample_source.h"
#include "common.h"
#include "synth_constants.h"      // constants::kFullMask, as sample_source.cpp itself takes it

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace vital;

namespace {

constexpr int kRate = 44100;
constexpr int kBlock = kMaxBufferSize;      // 128; the engine's own ceiling
constexpr int kSampleLength = 8192;

int g_pass = 0;
int g_fail = 0;

std::string f1(const char* f, double a) {
  char b[200];
  std::snprintf(b, sizeof b, f, a);
  return b;
}

std::string f3(const char* f, double a, double b) {
  char s[220];
  std::snprintf(s, sizeof s, f, a, b);
  return s;
}

std::string f4(const char* f, double a, double b, double c) {
  char s[240];
  std::snprintf(s, sizeof s, f, a, b, c);
  return s;
}

void report(bool ok, const std::string& what, const std::string& detail) {
  std::printf("  [%s] %-56s %s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.c_str());
  if (ok) ++g_pass; else ++g_fail;
}

void near(double got, double want, double tol, const std::string& what) {
  char d[200];
  std::snprintf(d, sizeof d, "got %.6g, want %.6g (tol %.3g)", got, want, tol);
  report(std::fabs(got - want) <= tol, what, d);
}

// ---------------------------------------------------------------------------
// the sample material
// ---------------------------------------------------------------------------

// A tone whose period is a whole number of samples (44100/220.5 = 200), so a
// looped zone rejoins itself without a seam and the zero-crossing count is the
// note's own frequency rather than the seam's.
std::vector<mono_float> tone(double hz, int n = kSampleLength) {
  std::vector<mono_float> b(n);
  for (int i = 0; i < n; ++i)
    b[i] = (mono_float) std::sin(2.0 * 3.14159265358979323846 * hz * i / kRate);
  return b;
}

// Every sample is its own position in the file. Read through the zone, the
// output *is* the playhead, so "which part of the file is being played" becomes
// an amplitude that can be read off directly - which is what makes A9 a
// measurement rather than a listen.
std::vector<mono_float> ramp(int n = kSampleLength) {
  std::vector<mono_float> b(n);
  for (int i = 0; i < n; ++i)
    b[i] = (mono_float) (i / (double) (n - 1));
  return b;
}

// ---------------------------------------------------------------------------
// one processor, driven by hand
// ---------------------------------------------------------------------------

struct Rig {
  SampleSource src;
  std::vector<std::unique_ptr<Output>> ins;

  Rig() {
    src.setSampleRate(kRate);
    for (int i = 0; i < SampleSource::kNumInputs; ++i) {
      ins.emplace_back(std::make_unique<Output>());
      src.plug(ins.back().get(), i);
    }
  }

  Sample* sample() { return src.getSample(); }

  void fill(int index, float v) {
    poly_float p(v);
    for (int i = 0; i < kMaxBufferSize; ++i)
      ins[index]->buffer[i] = p;
  }

  // One note-on, then `blocks` blocks of it. The reset input fires on the first
  // block only: without it a second render would start wherever the last one
  // parked the playhead, and the first block would carry the phase and pan ramps
  // - which is the "first render after a change is a transient" the README warns
  // about, except here it can be removed instead of tolerated.
  //
  // The key and the pitch are the same number here, which is what every test
  // that is not about gliding wants. glide() below is this with the two told
  // apart; kNote is filled with the key either way, so a build whose sampler
  // reads kNote instead of kMidi reads the same number it read before.
  std::vector<float> note(int key, int blocks, bool keytrack, bool loop) {
    return glide(key, (float) key, blocks, keytrack, loop);
  }

  // The same, with the key that was pressed (`key`) and the pitch the voice has
  // been bent or glided to (`midi`) as separate arguments.
  //
  // They are one number until a glide or a bend starts, so this is the only way
  // to ask which of the two the zone lookup follows. Two inputs rather than one
  // is the whole of the M2 change: kMidi carries bent_midi_ (what portamento
  // produced) and kNote carries note() (what it is heading for, i.e. the key
  // under the finger), and the sampler takes its zone from the second and its
  // transposition from the first.
  std::vector<float> glide(int key, float midi, int blocks, bool keytrack, bool loop) {
    fill(SampleSource::kMidi, midi);
    fill(SampleSource::kNote, (float) key);
    fill(SampleSource::kKeytrack, keytrack ? 1.0f : 0.0f);
    fill(SampleSource::kLevel, 1.0f);
    fill(SampleSource::kPan, 0.0f);
    fill(SampleSource::kLoop, loop ? 1.0f : 0.0f);
    fill(SampleSource::kBounce, 0.0f);
    fill(SampleSource::kRandomPhase, 0.0f);

    ins[SampleSource::kReset]->trigger(constants::kFullMask, poly_float((float) kVoiceOn),
                                       poly_int(0));

    std::vector<float> out;
    out.reserve(blocks * kBlock);
    for (int b = 0; b < blocks; ++b) {
      src.process(kBlock);
      const poly_float* y = src.output(SampleSource::kLevelled)->buffer;
      for (int i = 0; i < kBlock; ++i)
        out.push_back(y[i][0]);          // lane 0 is left; pan 0 puts it at unity
      ins[SampleSource::kReset]->clearTrigger();   // the router normally does this
    }
    return out;
  }
};

// ---------------------------------------------------------------------------
// measurements
// ---------------------------------------------------------------------------

// Frequency from the *span* between the first and the last upward zero crossing,
// each interpolated to sub-sample time.
//
// The obvious version - count crossings, divide by the window - is a ruler that
// is too short to read this with: at 220 Hz over 4096 samples one whole crossing
// is 5.4 Hz, while a semitone is 12.8 Hz and the tolerance here is 1% of the
// note. The span costs a fraction of one sample over the whole window instead,
// which is two orders of magnitude finer. The first and last 5% are dropped so
// that neither the zone's playhead starting at `in` nor the band-limited
// pyramid's own startup transient can move an endpoint.
double pitchHz(const std::vector<float>& y) {
  const size_t from = y.size() / 20;
  const size_t to = y.size() - y.size() / 20;
  double first = -1.0;
  double last = -1.0;
  int count = 0;

  for (size_t i = from + 1; i < to; ++i) {
    if (y[i - 1] < 0.0f && y[i] >= 0.0f) {
      const double t = (double) (i - 1) + (double) (-y[i - 1]) / (double) (y[i] - y[i - 1]);
      if (count == 0)
        first = t;
      last = t;
      ++count;
    }
  }
  if (count < 3 || last <= first)
    return 0.0;
  return (count - 1) * kRate / (last - first);
}

double peak(const std::vector<float>& y) {
  double m = 0.0;
  for (float v : y) m = std::max(m, (double) std::fabs(v));
  return m;
}

double db(double ratio) { return 20.0 * std::log10(std::max(ratio, 1e-12)); }

// Half a semitone of slack: enough to absorb a zero crossing lost at an edge,
// tight enough that a wrong root or a wrong octave cannot pass.
constexpr double kNoteTol = 0.01;

// ---------------------------------------------------------------------------
// A2 + A7 - the key picks the zone, and with keytrack off each zone plays at its
// own root.
// ---------------------------------------------------------------------------

void testZoneSelection() {
  std::printf("\nA2 / A7  the key picks the zone\n");

  Rig rig;
  Sample* s = rig.sample();

  // Zone 0 covers the low half with a 220.5 Hz tone; zone 1 the high half with a
  // 630 Hz one. Two tones an octave and a half apart, so the reading says which
  // zone sounded and cannot confuse it with a transposition.
  auto low = tone(220.5);
  auto high = tone(630.0);

  s->setZoneSample(0, low.data(), (int) low.size(), kRate);
  s->setZoneRange(0, 0, 59);
  s->setZoneRoot(0, 60);

  const int z1 = s->addZone(Sample::Zone());
  s->setZoneSample(z1, high.data(), (int) high.size(), kRate);
  s->setZoneRange(z1, 60, 127);
  s->setZoneRoot(z1, 60);

  report(s->zoneCount() == 2, "the bank holds two zones",
         f1("zoneCount = %.0f", (double) s->zoneCount()));

  // keytrack off: the zone plays at its own root whatever key was pressed, which
  // is the /Vital/ semantics A7 asks for.
  const double fLow = pitchHz(rig.note(40, 32, false, true));
  const double fHigh = pitchHz(rig.note(80, 32, false, true));
  near(fLow, 220.5, 220.5 * kNoteTol, "key 40 reads zone 0 (220.5 Hz)");
  near(fHigh, 630.0, 630.0 * kNoteTol, "key 80 reads zone 1 (630 Hz)");
  report(std::fabs(fHigh - fLow) > 300.0, "the two keys are not the same sample",
         f3("centres %.1f Hz and %.1f Hz", fLow, fHigh));
}

// ---------------------------------------------------------------------------
// A3 - root correction: the root key plays the sample un-transposed.
// ---------------------------------------------------------------------------

void testRoot() {
  std::printf("\nA3  the root plays the sample at its own pitch\n");

  Rig rig;
  Sample* s = rig.sample();
  auto t = tone(220.5);
  s->setZoneSample(0, t.data(), (int) t.size(), kRate);
  s->setZoneRange(0, 0, 127);
  s->setZoneRoot(0, 48);              // deliberately not the default 60

  near(pitchHz(rig.note(48, 32, true, true)), 220.5, 220.5 * kNoteTol,
       "key 48 (the root) is un-transposed");
  near(pitchHz(rig.note(60, 32, true, true)), 441.0, 441.0 * kNoteTol,
       "key 60 is one octave up from the root");
  near(pitchHz(rig.note(36, 32, true, true)), 110.25, 110.25 * kNoteTol,
       "key 36 is one octave down from the root");
}

// ---------------------------------------------------------------------------
// A5 - inside a zone the key transposes, in semitones, from the root.
// ---------------------------------------------------------------------------

void testInZoneTranspose() {
  std::printf("\nA5  inside a zone the key transposes by semitones\n");

  Rig rig;
  Sample* s = rig.sample();
  auto t = tone(220.5);
  s->setZoneSample(0, t.data(), (int) t.size(), kRate);
  s->setZoneRange(0, 55, 58);
  s->setZoneRoot(0, 56);

  const double semitone = std::pow(2.0, 1.0 / 12.0);
  near(pitchHz(rig.note(56, 32, true, true)), 220.5, 220.5 * kNoteTol,
       "key 56 (root)  = 0 semitones");
  near(pitchHz(rig.note(55, 32, true, true)), 220.5 / semitone, 220.5 / semitone * kNoteTol,
       "key 55        = -1 semitone");
  near(pitchHz(rig.note(58, 32, true, true)), 220.5 * semitone * semitone,
       220.5 * semitone * semitone * kNoteTol, "key 58        = +2 semitones");
}

// ---------------------------------------------------------------------------
// A16 - a glide across a zone boundary moves the pitch, not the sample.
//
// This is what the kNote input is for (_notes/docs/SAMPLER_ZONE_PLAN.md 13, item 5).
// Before it the zone was looked up from round(bent_midi_), so a note that glided
// from the low zone into the high one changed sample halfway through itself: the
// note that began on one sample finished on another. The lookup follows the held
// key now, and only the transposition follows the bend.
//
// The two zones hold tones an octave and a half apart, so the reading says which
// sample sounded and cannot be mistaken for a transposition of the other one.
// ---------------------------------------------------------------------------

void testGlideKeepsZone() {
  std::printf("\nA16  a glide across a zone boundary keeps the zone\n");

  Rig rig;
  Sample* s = rig.sample();

  auto low = tone(220.5);
  auto high = tone(630.0);

  s->setZoneSample(0, low.data(), (int) low.size(), kRate);
  s->setZoneRange(0, 0, 59);
  s->setZoneRoot(0, 60);

  const int z1 = s->addZone(Sample::Zone());
  s->setZoneSample(z1, high.data(), (int) high.size(), kRate);
  s->setZoneRange(z1, 60, 127);
  s->setZoneRoot(z1, 60);

  // Both roots are 60, so a lane sounding at 80 is +20 semitones and one at 40 is
  // -20, whichever zone the lookup lands in. The pitch says "how far the glide
  // has travelled"; the tone says "which sample is underneath it".
  const double up20 = std::pow(2.0, 20.0 / 12.0);

  // The control. With nothing bending, the key and the pitch are the same number
  // and the two lookups agree - which is why this change is a no-op on every
  // note that is not sliding, and why it cannot be read off these two.
  near(pitchHz(rig.glide(40, 40.0f, 32, true, true)), 220.5 / up20,
       220.5 / up20 * kNoteTol, "key 40, bent to 40, reads zone 0");
  near(pitchHz(rig.glide(80, 80.0f, 32, true, true)), 630.0 * up20,
       630.0 * up20 * kNoteTol, "key 80, bent to 80, reads zone 1");

  // The change. The finger is on key 40 (zone 0); the pitch has glided up to 80.
  // The sample must stay zone 0's, and the pitch must follow the glide - 700 Hz is
  // zone 0's 220.5 at +20, and 69.45 Hz is what it would read if the *key* were
  // used for the transposition too.
  const double held = pitchHz(rig.glide(40, 80.0f, 32, true, true));
  near(held, 220.5 * up20, 220.5 * up20 * kNoteTol,
       "key 40 glided to 80 still reads zone 0, transposed by the glide");

  // ...and the number it would have read before the change, spelled out. Without
  // this, a regression back to reading the bend would only have to be "not
  // obviously the other zone" instead of 2000 Hz.
  const double ifItFollowedTheBend = 630.0 * up20;
  report(std::fabs(held - ifItFollowedTheBend) > 0.25 * ifItFollowedTheBend,
         "and not the zone the glide arrived in",
         f3("%.1f Hz, against %.1f Hz if the bend picked the zone",
            held, ifItFollowedTheBend));
}

// ---------------------------------------------------------------------------
// A4 - a key no zone covers is silent, not a fall back to the first zone.
// ---------------------------------------------------------------------------

void testSilentGap() {
  std::printf("\nA4  a key between zones is silent\n");

  Rig rig;
  Sample* s = rig.sample();
  auto a = tone(220.5);
  auto b = tone(630.0);

  s->setZoneSample(0, a.data(), (int) a.size(), kRate);
  s->setZoneRange(0, 0, 59);
  const int z1 = s->addZone(Sample::Zone());
  s->setZoneSample(z1, b.data(), (int) b.size(), kRate);
  s->setZoneRange(z1, 70, 127);

  const auto inGap = rig.note(65, 8, false, false);
  const auto onZone = rig.note(40, 8, false, true);

  // Exactly zero, not "quiet": the uncovered key points at the silent buffer, so
  // every sample of it is 0.0f and the assertion is an equality rather than a
  // threshold that a fallback to zone 0 played quietly could slip under.
  const double gap = peak(inGap);
  report(gap == 0.0, "key 65 (no zone) is exactly silent", f1("peak = %.10g", gap));
  report(peak(onZone) > 0.1, "key 40 (covered) is not",
         f1("peak = %.4g", peak(onZone)));
}

// ---------------------------------------------------------------------------
// A9 - the edit's trim is the play window.
// ---------------------------------------------------------------------------

void testTrimWindow() {
  std::printf("\nA9  the edit's in/out is the play window\n");

  Rig rig;
  Sample* s = rig.sample();
  auto r = ramp();
  s->setZoneSample(0, r.data(), (int) r.size(), kRate);
  s->setZoneRange(0, 0, 127);
  s->setZoneRoot(0, 60);

  Sample::Edit e;
  e.in = 0.25f;
  e.out = 0.5f;
  s->setEdit(e);

  // long enough to run past `out` and see what happens there
  const auto y = rig.note(60, 40, true, false);
  const double hi = *std::max_element(y.begin(), y.end());

  // The zone's window is [round(0.25*8192), round(0.5*8192)] in sample points,
  // so the ramp - whose value *is* its position - must come out spanning them.
  //
  // The head is read off the first sample rather than off the smallest one in
  // the render. The minimum was a shortcut that only worked while the output
  // never went below the window's own value, and 3.13 ended that: the smallest
  // sample of a cut zone is now the exact zero the fade lands on. The tolerance
  // is the window's head plus the pyramid's few-sample offset.
  report((double) y[0] >= 0.25 - 0.01 && (double) y[0] <= 0.25 + 0.03,
         "playback begins at `in`",
         f1("first sample = %.5f, `in` = 0.25", (double) y[0]));
  near(hi, 0.5, 0.02, "playback reaches `out` and stops");
  report(hi < 0.75, "it does not run past `out` into the rest of the file",
         f1("peak = %.5f, the file runs to 1.0", hi));

  // Monotone while the playhead moves, then a ramp down: for a cut zone `out` is
  // an end rather than a hold. Past it the gain walks to zero over
  // kEndFadeSeconds and the zone is silent from then on (_notes/docs/SAMPLER_ZONE_PLAN.md
  // 3.13; A12 measures the ramp itself). Before 3.13 this held the last value -
  // the same thing the engine has done at the end of a file since before zones
  // existed, carried over to the window - and an *uncut* zone still does exactly
  // that, which is what keeps the no-regression dump byte-identical.
  const size_t tail = y.size() - 256;
  double tailPeak = 0.0;
  for (size_t i = tail; i < y.size(); ++i)
    tailPeak = std::max(tailPeak, std::fabs((double) y[i]));
  report(tailPeak == 0.0, "past `out` it is exactly silent",
         f1("peak of the last 256 samples = %.10g", tailPeak));

  size_t firstPeak = 0;
  for (size_t i = 0; i < y.size(); ++i)
    if (std::fabs((double) y[i] - hi) < 1e-4) { firstPeak = i; break; }
  // Nothing rises after the peak. The old failure this guarded against was a
  // wrap back to `in` - a step up of about 0.25 - and the fade only descends.
  double maxRise = 0.0;
  for (size_t i = firstPeak + 1; i < y.size(); ++i)
    maxRise = std::max(maxRise, (double) y[i] - (double) y[i - 1]);
  report(maxRise < 1e-3, "it never jumps back up (no wrap, loop is off)",
         f1("largest rise after the peak = %.6f", maxRise));

  // Whole file still reachable with the default edit - otherwise "the trim is
  // the window" would also be satisfied by a window that is always short.
  Rig full;
  Sample* fs = full.sample();
  fs->setZoneSample(0, r.data(), (int) r.size(), kRate);
  fs->setZoneRange(0, 0, 127);
  fs->setZoneRoot(0, 60);
  const auto yAll = full.note(60, 80, true, false);
  near(peak(yAll), 1.0, 0.02, "the default edit still plays the whole file");
}

// ---------------------------------------------------------------------------
// A12 - what a cut zone does once the playhead reaches `out` (3.13).
// ---------------------------------------------------------------------------

void testTrimFade() {
  std::printf("\nA12 after `out`: a cut zone fades out, an uncut one still holds\n");

  // A flat 0.5 rather than a ramp: with one value in the signal, "the playhead
  // is holding it" and "the playhead has ended" are the whole of the
  // measurement, and there is nothing else in the material to confuse them with.
  std::vector<mono_float> flat(4096, 0.5f);

  Sample::Edit cut;
  cut.out = 0.25f;                     // window = [0, 1024) of a 4096-point file

  // ---- uncut: the legacy hold, which 3.13 deliberately leaves alone ----
  {
    Rig rig;
    Sample* s = rig.sample();
    s->setZoneSample(0, flat.data(), (int) flat.size(), kRate);
    s->setZoneRange(0, 0, 127);
    s->setZoneRoot(0, 60);
    // no setEdit: the default edit is the point of this half

    const auto y = rig.note(60, 40, true, false);       // 5120 samples: past the file
    double lo = 1e9, hi = -1e9;
    for (size_t i = y.size() - 256; i < y.size(); ++i) {
      lo = std::min(lo, (double) y[i]);
      hi = std::max(hi, (double) y[i]);
    }
    report(hi - lo < 1e-6, "uncut: the parked playhead holds a flat value",
           f1("spread over the last 256 samples = %.3g", hi - lo));
    near(hi, 0.5, 1e-3, "uncut: and it holds the sample, not silence");
  }

  // ---- cut: the same playhead fades to nothing ----
  {
    Rig rig;
    Sample* s = rig.sample();
    s->setZoneSample(0, flat.data(), (int) flat.size(), kRate);
    s->setZoneRange(0, 0, 127);
    s->setZoneRoot(0, 60);
    s->setEdit(cut);

    const auto y = rig.note(60, 40, true, false);       // room for window, fade, tail
    // Read the plateau out of the signal rather than assuming 0.5: everything
    // below is measured against it, and a hard-coded 0.5 would make a panic
    // ramp's own error look like a fade.
    const double plateau = (double) y[800];             // inside the window, past the pan ramp
    near(plateau, 0.5, 1e-3, "cut: the window itself is untouched");

    // Where the value first leaves the plateau (the park at `out`) and the last
    // sample that is not exactly zero. Both are found from the numbers, not from
    // the arithmetic, because the read carries the pyramid's own small offset.
    size_t park = y.size();
    for (size_t i = 200; i < y.size(); ++i)
      if ((double) y[i] < plateau - 1e-3) { park = i; break; }
    size_t last_non_zero = 0;
    for (size_t i = y.size(); i-- > 0;)
      if (y[i] != 0.0f) { last_non_zero = i; break; }

    near((double) park, 1024.0, 8.0, "cut: the playhead parks at `out`");

    // A ramp, not a step. This is the part that matters: a cut zone that jumped
    // straight to zero would satisfy "silent" and be the click this was for.
    const size_t mid = park + (last_non_zero - park) / 2;
    near((double) y[mid], 0.25, 0.05, "cut: past `out` it ramps down, not steps");

    double max_rise = 0.0;
    for (size_t i = park + 1; i <= last_non_zero; ++i)
      max_rise = std::max(max_rise, (double) y[i] - (double) y[i - 1]);
    report(max_rise < 1e-3, "cut: it only ever descends",
           f1("largest rise inside the fade = %.6f", max_rise));

    const double fade_ms = 1000.0 * (double) (last_non_zero - park + 1) / kRate;
    report(fade_ms > 4.0 && fade_ms < 6.0, "cut: and it takes the 5 ms it claims",
           f1("plateau to silence = %.2f ms (kEndFadeSeconds = 5)", fade_ms));

    // Exactly zero, not "small": end_fade_ floors at 0.0 rather than being
    // allowed to run negative, which would bring the sample back inverted.
    double tail_peak = 0.0;
    for (size_t i = y.size() - 256; i < y.size(); ++i)
      tail_peak = std::max(tail_peak, (double) std::fabs(y[i]));
    report(tail_peak == 0.0, "cut: and then it is exactly silent",
           f1("peak of the last 256 samples = %.10g", tail_peak));
  }

  // ---- loop on: the playhead is turned around, so there is no end to fade at ----
  {
    Rig rig;
    Sample* s = rig.sample();
    s->setZoneSample(0, flat.data(), (int) flat.size(), kRate);
    s->setZoneRange(0, 0, 127);
    s->setZoneRoot(0, 60);
    s->setEdit(cut);

    const auto y = rig.note(60, 40, true, true);        // loop on
    double tail_peak = 0.0;
    for (size_t i = y.size() - 256; i < y.size(); ++i)
      tail_peak = std::max(tail_peak, (double) std::fabs(y[i]));
    report(tail_peak > 0.4, "looped: the cut window repeats instead of fading away",
           f1("peak of the last 256 samples = %.4f", tail_peak));
  }
}

// ---------------------------------------------------------------------------
// A10 - the edit's level reaches the audio.
// ---------------------------------------------------------------------------

void testLevel() {
  std::printf("\nA10 the edit's level reaches the audio\n");

  Rig rig;
  Sample* s = rig.sample();
  auto t = tone(220.5);
  s->setZoneSample(0, t.data(), (int) t.size(), kRate);
  s->setZoneRange(0, 0, 127);
  s->setZoneRoot(0, 60);

  const double unity = peak(rig.note(60, 16, true, true));

  Sample::Edit e;
  e.level_db = -12.0f;
  s->setEdit(e);
  const double quiet = peak(rig.note(60, 16, true, true));

  near(db(quiet / unity), -12.0, 0.5, "level_db = -12 measures -12 dB");

  Sample::Edit plus;
  plus.level_db = 6.0f;
  s->setEdit(plus);
  const double loud = peak(rig.note(60, 16, true, true));
  near(db(loud / unity), 6.0, 0.5, "level_db = +6 measures +6 dB");
}

// ---------------------------------------------------------------------------
// A11 - one zone's edit does not reach another zone.
// ---------------------------------------------------------------------------

void testZoneIsolation() {
  std::printf("\nA11 a zone's edit is its own\n");

  auto t = tone(220.5);
  Sample::Edit quiet;
  quiet.level_db = -12.0f;

  Rig rig;
  Sample* s = rig.sample();
  s->setZoneSample(0, t.data(), (int) t.size(), kRate);
  s->setZoneRange(0, 0, 59);
  s->setZoneRoot(0, 60);
  s->selectZone(0);
  s->setEdit(quiet);                  // -12 dB on the low zone only

  const int z1 = s->addZone(Sample::Zone());
  s->setZoneSample(z1, t.data(), (int) t.size(), kRate);
  s->setZoneRange(z1, 60, 127);
  s->setZoneRoot(z1, 60);
  s->selectZone(z1);
  s->setEdit(Sample::Edit());         // and nothing on the high one

  // Both zones are the same tone at the same root, so any difference between
  // these two readings is the edit crossing zones and nothing else.
  Rig both_unity;
  Sample* u = both_unity.sample();
  u->setZoneSample(0, t.data(), (int) t.size(), kRate);
  u->setZoneRange(0, 0, 59);
  u->setZoneRoot(0, 60);
  const int uz = u->addZone(Sample::Zone());
  u->setZoneSample(uz, t.data(), (int) t.size(), kRate);
  u->setZoneRange(uz, 60, 127);
  u->setZoneRoot(uz, 60);
  const double reference = peak(both_unity.note(80, 16, false, true));

  const double low = peak(rig.note(40, 16, false, true));
  const double high = peak(rig.note(80, 16, false, true));

  near(db(low / reference), -12.0, 0.5, "the low zone is 12 dB down");
  near(db(high / reference), 0.0, 0.2, "the high zone is untouched");

  // ...and selecting a different zone for the *interface* moves neither of them,
  // which is what selected_zone_ living outside the published Bank buys.
  s->selectZone(0);
  near(db(peak(rig.note(80, 16, false, true)) / reference), 0.0, 0.2,
       "selecting the quiet zone does not change what a key plays");
}

// ---------------------------------------------------------------------------
// A13 - the zone table's own API, as an editor drives it.
//
// M1 grew this table - add, remove, range, root, gain, name - and the suite
// that arrived with it drove process() and nothing else, so every setter below
// was written and never called. That is the same "it compiles" section 13 called
// out for the zone pipeline itself: a setter that clamps wrongly, or one that
// moves the selection when it should not, changes what an editor can build
// without changing a single sample of the engine's output. The engine's own
// behaviour is A2-A12; this is the vocabulary the ui is written in.
//
// Only selected_zone_ and the two counters are readable without going through
// process(): the table itself is message-thread state, so these assertions are
// read-backs rather than measurements.
// ---------------------------------------------------------------------------

void testZoneApi() {
  std::printf("\nA13  the zone table's API\n");

  Rig rig;
  Sample* s = rig.sample();
  auto t = tone(220.5);
  s->setZoneSample(0, t.data(), (int) t.size(), kRate);
  s->setZoneRange(0, 0, 59);

  report(s->zoneCount() == 1, "a fresh sample has one zone",
         f1("zoneCount = %.0f", (double) s->zoneCount()));
  report(s->selectedZone() == 0, "and it is the selected one",
         f1("selectedZone = %.0f", (double) s->selectedZone()));

  // ---- add ---------------------------------------------------------------
  const int z1 = s->addZone(Sample::Zone());
  report(z1 == 1 && s->zoneCount() == 2,
         "addZone appends and returns the new index",
         f3("index = %.0f, zoneCount = %.0f", (double) z1, (double) s->zoneCount()));
  report(s->selectedZone() == 1, "adding a zone moves the selection to it",
         f1("selectedZone = %.0f", (double) s->selectedZone()));
  report(s->zoneSampleLength(z1) == 0 && s->zoneSampleRate(z1) == 0,
         "a new zone reports no audio until it is given one",
         f1("length = %.0f", (double) s->zoneSampleLength(z1)));

  // A default Zone is the whole keyboard at middle C - the same shape as the
  // one-zone engine, which is what makes "add a row" start from somewhere the
  // user can hear rather than from silent-and-unmapped.
  {
    Sample::Zone fresh;
    report(fresh.low_key == 0 && fresh.high_key == kMidiSize - 1
             && fresh.root == kMidiTrackCenter,
           "a default Zone covers every key, rooted at middle C",
           f4("low = %.0f, high = %.0f, root = %.0f",
              (double) fresh.low_key, (double) fresh.high_key, (double) fresh.root));
  }

  // ---- range, root, gain, name -------------------------------------------
  s->setZoneRange(z1, -20, 400);
  report(s->zone(z1).low_key == 0 && s->zone(z1).high_key == kMidiSize - 1,
         "setZoneRange clamps to the keyboard",
         f3("low = %.0f, high = %.0f",
            (double) s->zone(z1).low_key, (double) s->zone(z1).high_key));

  s->setZoneRoot(z1, 400);
  report(s->zone(z1).root == kMidiSize - 1, "setZoneRoot clamps to the keyboard",
         f1("root = %.0f", (double) s->zone(z1).root));

  s->setZoneGain(z1, -3.0f);
  report(s->zone(z1).gain == 0.0f, "setZoneGain floors at zero",
         f1("gain = %.4f", (double) s->zone(z1).gain));

  s->setZoneName(z1, "upper");
  report(s->zone(z1).name == "upper", "setZoneName round-trips",
         "name = " + s->zone(z1).name);

  // ---- selection ---------------------------------------------------------
  s->selectZone(-5);
  report(s->selectedZone() == 0, "selectZone clamps below zero",
         f1("selectedZone = %.0f", (double) s->selectedZone()));
  s->selectZone(99);
  report(s->selectedZone() == 1, "selectZone clamps above the table",
         f1("selectedZone = %.0f", (double) s->selectedZone()));

  // ---- setZoneEdit is not setEdit ---------------------------------------
  // The distinction an editor's zone list is built on: changing a row's trim
  // must not be the same gesture as moving to that row, or typing into a cell
  // scrolls the table under the mouse.
  Sample::Edit loud;
  loud.level_db = -6.0f;
  s->selectZone(1);
  s->setZoneEdit(0, loud);
  report(s->zone(0).edit.level_db == -6.0f && s->selectedZone() == 1,
         "setZoneEdit writes the named zone, leaves the selection alone",
         f3("zone 0 db = %.2f, selectedZone = %.0f",
            (double) s->zone(0).edit.level_db, (double) s->selectedZone()));

  s->selectZone(0);
  s->setEdit(Sample::Edit());
  report(s->zone(0).edit.isDefault() && s->zone(1).edit.level_db == 0.0f,
         "setEdit writes only the selected zone",
         f1("zone 1 db = %.2f", (double) s->zone(1).edit.level_db));

  // ---- remove ------------------------------------------------------------
  const int z2 = s->addZone(Sample::Zone());
  report(s->zoneCount() == 3, "a third zone can be added",
         f1("zoneCount = %.0f", (double) s->zoneCount()));
  s->removeZone(z2);
  report(s->zoneCount() == 2, "removeZone drops the row it is asked for",
         f1("zoneCount = %.0f", (double) s->zoneCount()));
  s->removeZone(0);
  report(s->zoneCount() == 1, "and can take the table down to one",
         f1("zoneCount = %.0f", (double) s->zoneCount()));
  s->removeZone(0);
  report(s->zoneCount() == 1, "removeZone refuses to leave the table empty",
         f1("zoneCount = %.0f", (double) s->zoneCount()));

  // ---- the key map -------------------------------------------------------
  // Rebuilt by every publish, so it is the one part of the table a caller
  // cannot read back. Gain is the marker: a key's peak says which zone the map
  // chose for it.
  {
    Rig map;
    Sample* m = map.sample();
    auto a = tone(220.5);
    auto b = tone(630.0);
    m->setZoneSample(0, a.data(), (int) a.size(), kRate);
    m->setZoneRange(0, 0, 63);
    m->setZoneGain(0, 1.0f);
    const int zb = m->addZone(Sample::Zone());
    m->setZoneSample(zb, b.data(), (int) b.size(), kRate);
    m->setZoneGain(zb, 0.25f);

    m->setZoneRange(zb, 0, 127);      // deliberately over zone 0
    near(peak(map.note(30, 4, false, true)), 0.25, 0.02,
         "an overlapped key plays the later zone");

    m->setZoneRange(zb, 64, 127);     // and now not overlapping
    near(peak(map.note(30, 4, false, true)), 1.0, 0.02,
         "a key below the split plays zone 0");
    near(peak(map.note(90, 4, false, true)), 0.25, 0.02,
         "a key above the split plays zone 1");
  }

  // ---- the read-backs an editor's "has audio" column uses ----------------
  {
    Rig len;
    Sample* l = len.sample();
    auto short_tone = tone(220.5, 1024);
    l->setZoneSample(0, short_tone.data(), (int) short_tone.size(), 22050);
    report(l->zoneSampleLength(0) == 1024 && l->zoneSampleRate(0) == 22050,
           "zoneSampleLength/Rate report the zone's own PCM",
           f3("length = %.0f, rate = %.0f",
              (double) l->zoneSampleLength(0), (double) l->zoneSampleRate(0)));
    report(l->zoneSampleLength(9) == 0 && l->zoneSampleRate(9) == 0,
           "an index past the table reads as no audio",
           f1("length = %.0f", (double) l->zoneSampleLength(9)));
  }

  // ---- the table version -------------------------------------------------
  // getVersion() answers "is this the same sample" and deliberately ignores the
  // setters that do not replace the audio; an editor's zone list needs the other
  // question, or a dragged gain would never be repainted.
  {
    Rig ver;
    Sample* v = ver.sample();
    const int bank0 = v->getBankVersion();
    const int sample0 = v->getVersion();
    v->setZoneGain(0, 0.5f);
    report(v->getBankVersion() != bank0, "a zone edit bumps the bank version",
           f3("bank %.0f -> %.0f", (double) bank0, (double) v->getBankVersion()));
    report(v->getVersion() == sample0, "and leaves the sample version alone",
           f1("sample version = %.0f", (double) v->getVersion()));
  }
}

// ---------------------------------------------------------------------------
// A14. An index that is not a row.
// ---------------------------------------------------------------------------
//
// M2c gives the table's cells an editor, and that is the first writer able to
// aim at a row index it captured *before* the table changed - a field left open
// while someone presses `-` is enough. Four setters used to index `zones` with
// whatever they were handed. The guard's answer to a stale index is "nothing
// happens"; these cases pin that, and pin that it is a refusal rather than a
// clamp, so an index outside the table cannot silently land on row 0.
//
// getBankVersion() is inside the signature on purpose. A refused call must not
// republish either: a table being edited would otherwise repaint itself from a
// write that never happened, which reads as "it worked".
void testZoneApiBounds() {
  std::printf("\nA14  an index that is not a row\n");

  Rig rig;
  Sample* s = rig.sample();
  auto t = tone(220.5);
  s->setZoneSample(0, t.data(), (int) t.size(), kRate);
  const int z1 = s->addZone(Sample::Zone());
  s->setZoneRange(0, 10, 40);
  s->setZoneRoot(0, 30);
  s->setZoneGain(0, 0.5f);
  s->setZoneName(0, "lower");
  s->setZoneRange(z1, 50, 90);
  s->setZoneRoot(z1, 70);
  s->setZoneGain(z1, 0.25f);
  s->setZoneName(z1, "upper");
  s->selectZone(0);

  auto signature = [&] {
    std::string out = f4("zones %.0f, selected %.0f, bank version %.0f",
                         (double) s->zoneCount(), (double) s->selectedZone(),
                         (double) s->getBankVersion());
    for (int i = 0; i < s->zoneCount(); ++i) {
      const Sample::Zone& z = s->zone(i);
      char d[200];
      std::snprintf(d, sizeof d, " | [%d] %d-%d root %d gain %.4f %s",
                    i, z.low_key, z.high_key, z.root, (double) z.gain, z.name.c_str());
      out += d;
    }
    return out;
  };

  const std::string before = signature();

  // zoneCount() is in the list deliberately: it is the index a caller is left
  // holding after deleting the last row, which is the case the guard is for.
  // The extremes are there because they used to be a wild write, not a wrong row.
  const int stale[] = { -1, s->zoneCount(), 99, 1000, -1000 };

  auto refused = [&](const char* what) {
    const std::string after = signature();
    report(after == before, what, after == before
             ? std::string("table and both versions unchanged")
             : "became " + after);
  };

  for (int i : stale) s->setZoneRange(i, 11, 22);
  refused("setZoneRange refuses an index that is not a row");

  for (int i : stale) s->setZoneRoot(i, 64);
  refused("setZoneRoot refuses an index that is not a row");

  for (int i : stale) s->setZoneGain(i, 0.125f);
  refused("setZoneGain refuses an index that is not a row");

  for (int i : stale) s->setZoneName(i, "wrong");
  refused("setZoneName refuses an index that is not a row");

  // A refusal, not a clamp: the real rows are untouched too, and the valid
  // index still writes - the guard must not have cost the normal path anything.
  s->setZoneRoot(0, 31);
  report(s->zone(0).root == 31 && s->zone(z1).root == 70,
         "a valid index still writes, and only into its own row",
         f3("root of zone 0 = %.0f, of zone 1 = %.0f",
            (double) s->zone(0).root, (double) s->zone(z1).root));

  // setZoneSample is the deliberate exception. It is given an index and *grows*
  // the table to reach it, so it must not be tidied into the same guard as the
  // four above - that would quietly break "load into zone 3" for a one-row table,
  // which is the whole of what M2b's import landed.
  const int grown = s->zoneCount() + 2;
  s->setZoneSample(grown, t.data(), (int) t.size(), kRate);
  report(s->zoneCount() == grown + 1 && s->zoneSampleLength(grown) > 0,
         "setZoneSample still grows the table to reach its index",
         //  %.0f for the index as well: these helpers take doubles only, so a
         //  %d here would read a double as an int and print a number from
         //  nowhere (it printed 0 for 4 before this line was corrected).
         f4("zoneCount %.0f, length at index %.0f = %.0f",
            (double) s->zoneCount(), (double) grown,
            (double) s->zoneSampleLength(grown)));
  report(s->zone(grown).gain == 1.0f && s->zone(grown).name.empty(),
         "and the row it grew is a fresh zone, not a reused one",
         f1("gain of the grown row = %.4f", (double) s->zone(grown).gain));
}

// ---------------------------------------------------------------------------
// A17 - splitting a zone at a key (M2c's `Split here`).
// ---------------------------------------------------------------------------
//
// The gesture is the last of M2c's, and it is the one whose obvious
// implementation is wrong: a second zone with the same audio could be built by
// reading the first one's PCM back and passing it to setZoneSample, which would
// double the sample's memory for a table edit that changes no audio at all.
// Bank::data is a vector of shared_ptr and cloneBank() copies the table rather
// than the audio, so the split shares the PCM - and the question a test has to
// ask is therefore not "does it sound the same" but "is it the *same* buffer",
// which is why the last case gives one half its own sample and watches the
// other half keep the original length.
//
// The refusals are the other half of the contract. A cut at either end would
// leave a row no key can reach, and clamping would silently divide a range the
// user did not point at - the same reasoning as A14, one level up.
void testZoneSplit() {
  std::printf("\nA17  splitting a zone at a key\n");

  Rig rig;
  Sample* s = rig.sample();
  auto t = tone(220.5);
  const int len = (int) t.size();
  s->setZoneSample(0, t.data(), len, kRate);
  s->setZoneRange(0, 20, 80);
  s->setZoneRoot(0, 60);
  s->setZoneGain(0, 0.5f);
  s->setZoneName(0, "poly");

  const int at = s->splitZone(0, 48);
  report(at == 1 && s->zoneCount() == 2,
         "split inserts the new zone directly after the original",
         f3("returned %.0f, zoneCount %.0f", (double) at, (double) s->zoneCount()));

  report(s->zone(0).low_key == 20 && s->zone(0).high_key == 47,
         "the original keeps the keys below the cut",
         f3("range = %.0f..%.0f", (double) s->zone(0).low_key,
            (double) s->zone(0).high_key));

  report(s->zone(1).low_key == 48 && s->zone(1).high_key == 80,
         "the new zone takes the cut and everything above it",
         f3("range = %.0f..%.0f", (double) s->zone(1).low_key,
            (double) s->zone(1).high_key));

  // The point of the split: same audio, no copy. Length equality is the
  // readable half of that; the shared_ptr is what it actually means.
  report(s->zoneSampleLength(0) == len && s->zoneSampleLength(1) == len,
         "both halves carry the original's audio",
         f4("length %.0f vs %.0f, source %.0f",
            (double) s->zoneSampleLength(0), (double) s->zoneSampleLength(1),
            (double) len));

  report(s->zone(1).root == 60 && s->zone(1).gain == 0.5f
           && s->zone(1).name == "poly" && s->zone(1).edit.isDefault(),
         "and the same root, gain, name and edit",
         //  Built rather than formatted: f1/f3/f4 take doubles only, and the one
         //  field here that says whether the *copy* happened is the name.
         f3("root %.0f, gain %.4f, name ", (double) s->zone(1).root,
            (double) s->zone(1).gain)
             + (s->zone(1).name.empty() ? std::string("(empty)") : s->zone(1).name));

  report(s->selectedZone() == 1, "the new zone is the selected one",
         f1("selectedZone = %.0f", (double) s->selectedZone()));

  //  The two halves are separate rows: giving one new audio must not change the
  //  other. Note what this can and cannot show - "the PCM was shared, not
  //  copied" is invisible through this API (a shared buffer and two identical
  //  copies answer every getter the same way), so the sharing itself rests on
  //  cloneBank() copying the table (sample_source.cpp:310-316) and splitZone
  //  handing the second row the same shared_ptr. What is checkable is the
  //  consequence: they are two rows, not one row reached twice.
  //
  //  The lengths have to differ or the case cannot tell a replaced buffer from
  //  the original one handed back - the first version used tone() twice, which
  //  is kSampleLength both times, and passed whether or not anything worked.
  auto u = tone(330.0, kSampleLength / 2);
  s->setZoneSample(1, u.data(), (int) u.size(), kRate);
  report(s->zoneSampleLength(0) == len && s->zoneSampleLength(1) == (int) u.size(),
         "giving one half new audio leaves the other half's alone",
         f4("left %.0f, right %.0f, new material %.0f",
            (double) s->zoneSampleLength(0), (double) s->zoneSampleLength(1),
            (double) u.size()));

  // ---- refusals ----------------------------------------------------------
  const int count = s->zoneCount();
  report(s->splitZone(0, 20) == -1 && s->zoneCount() == count,
         "a cut at the low key is refused (the left half would have no keys)",
         f1("zoneCount = %.0f", (double) s->zoneCount()));
  report(s->splitZone(0, 48) == -1 && s->zoneCount() == count,
         "a cut past the high key is refused",
         f1("zoneCount = %.0f", (double) s->zoneCount()));
  report(s->splitZone(-1, 30) == -1 && s->splitZone(99, 30) == -1
           && s->zoneCount() == count,
         "an index that is not a row is refused",
         f1("zoneCount = %.0f", (double) s->zoneCount()));

  // The ceiling is addZone's own: 128 keys, so 128 zones is where two rows must
  // overlap. Splitting is the third way to grow the table, so it has to stop at
  // the same place rather than one row later.
  {
    Rig full;
    Sample* f = full.sample();
    while (f->zoneCount() < Sample::kMaxZones)
      f->addZone(Sample::Zone());

    const int refused = f->splitZone(0, 64);
    report(refused == -1 && f->zoneCount() == Sample::kMaxZones,
           "splitZone refuses to grow the table past kMaxZones",
           f4("returned %.0f, zoneCount %.0f / %.0f", (double) refused,
              (double) f->zoneCount(), (double) Sample::kMaxZones));
  }

  // The one-key half is legal and is the boundary the two refusals bracket:
  // a cut exactly at high_key leaves the new zone a single key.
  {
    Rig edge;
    Sample* e = edge.sample();
    e->setZoneRange(0, 40, 52);
    const int one = e->splitZone(0, 52);
    report(one == 1 && e->zone(0).high_key == 51 && e->zone(1).low_key == 52
             && e->zone(1).high_key == 52,
           "a cut at the high key leaves the new zone one key wide",
           f4("left high %.0f, right %.0f..%.0f", (double) e->zone(0).high_key,
              (double) e->zone(1).low_key, (double) e->zone(1).high_key));
  }
}

// ---------------------------------------------------------------------------
// A15 - the fade's shape is a number now, not one of three.
// ---------------------------------------------------------------------------
//
// The parameter was an int holding 0/1/2. The two ways widening it can go wrong
// are both about the widening rather than about curves: a value between the old
// three being cut back to an integer, and a preset written before the change
// coming back as a different shape. Neither would show up in the audio -
// refreshZoneWindow deliberately leaves the fade to the export - so both are
// asked of the edit itself, which is where the interface reads it from.
//
// What is *not* here is the shape: which of t^2, t and t^0.5 a parameter picks
// is a question about Source/ui/SampleEdit.h, and this file links the engine
// archives without a line of juce behind them. The picture is where that is
// measured, by the drag probe, against the same function the bake uses.
void testEditCurve() {
  std::printf("\nA15 the fade curve survives as a number\n");

  Rig rig;
  Sample* s = rig.sample();
  auto t = tone(220.5);
  s->setZoneSample(0, t.data(), (int) t.size(), kRate);

  // ---- a value the old type could not hold ----
  {
    Sample::Edit e;
    e.fade_in   = 0.20f;      // a fade, because a curve with no fade is not on screen
    e.fade_out  = 0.20f;
    e.curve_in  =  0.375f;    // an int would have kept the 0 and dropped the rest
    e.curve_out = -0.625f;
    s->setEdit(e);

    const Sample::Edit back = s->getEdit();
    near((double) back.curve_in,   0.375, 1e-6,
         "a curve between the old three survives the setter");
    near((double) back.curve_out, -0.625, 1e-6,
         "and so does one on the new negative side");
  }

  // ---- the three values it could already hold, untouched ----
  {
    Sample::Edit e;
    e.curve_in  = -1.0f;      // the exponential the old `1` selected
    e.curve_out =  2.0f;      // the S the old `2` selected
    s->setEdit(e);

    const Sample::Edit back = s->getEdit();
    near((double) back.curve_in,  -1.0, 1e-6, "the old exponential is still -1");
    near((double) back.curve_out,  2.0, 1e-6, "the old S is still 2");
  }

  // ---- through a preset, which is where a widening has to hold ----
  {
    Sample::Edit e;
    e.fade_in   = 0.10f;
    e.fade_out  = 0.10f;
    e.curve_in  = 0.375f;
    e.curve_out = 1.0f;
    s->setEdit(e);

    const std::string saved = s->stateToJson().dump();
    const std::size_t at = saved.find("\"curve_in\"");
    report(at != std::string::npos && saved.find("0.375", at) != std::string::npos,
           "the curve is written as a fraction, not as an index",
           at == std::string::npos ? std::string("curve_in is absent from the preset")
                                   : saved.substr(at, 20));

    // Serialised *before* the wipe, not after: stateToJson writes the edit only
    // when there is one, so wiping first would have this test round-trip an
    // absence and call the zero that came back a lost curve. (It was written
    // that way first, and that is exactly what it measured.)
    const json state = s->stateToJson();
    s->setEdit(Sample::Edit());
    s->jsonToState(state);

    const Sample::Edit back = s->getEdit();
    near((double) back.curve_in,  0.375, 1e-6, "the curve survives a preset round trip");
    near((double) back.curve_out, 1.0,   1e-6, "and both edges do");
  }

  // ---- out of range, which only a hand-edited preset can be ----
  {
    Sample::Edit e;
    e.fade_in  = 0.10f;
    e.curve_in =  0.5f;
    s->setEdit(e);

    json state = s->stateToJson();
    state["edit"]["curve_in"] = 99.0;
    s->setEdit(Sample::Edit());
    s->jsonToState(state);

    // Clamped to the S, which is the top of the range - not dropped, and not
    // kept at 99 where the interface has no shape to draw for it.
    near((double) s->getEdit().curve_in, 2.0, 1e-6,
         "a curve past the top of the range loads clamped, not ignored");
  }
}

} // namespace

int main() {
  std::printf("sampler zone behaviour - vital::SampleSource driven directly\n");
  std::printf("sample rate %d, block %d, %d-sample material\n", kRate, kBlock, kSampleLength);

  testZoneSelection();
  testRoot();
  testInZoneTranspose();
  testGlideKeepsZone();
  testSilentGap();
  testTrimWindow();
  testTrimFade();
  testLevel();
  testZoneIsolation();
  testZoneApi();
  testZoneApiBounds();
  testZoneSplit();
  testEditCurve();

  std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
  std::printf("RESULT: %s\n", g_fail == 0 ? "PASS" : "FAIL");
  return g_fail == 0 ? 0 : 1;
}
