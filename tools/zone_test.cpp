// Behavioural acceptance for the sampler's zone table.
//
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_test.ps1
//
// This is the behavioural half of docs/SAMPLER_ZONE_PLAN.md section 3 - the
// judgements A2/A3/A4/A5/A7/A9/A10/A11, which are questions about what comes out
// of the engine rather than about whether it compiles. Section 13 recorded them
// as owed, because M1 shipped with "it does not crash and nothing regressed" and
// nothing that had actually listened to a zone.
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
// differing byte. See docs/SAMPLER_ZONE_PLAN.md 3.12 for what it found.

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
  std::vector<float> note(int key, int blocks, bool keytrack, bool loop) {
    fill(SampleSource::kMidi, (float) key);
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
  const double lo = *std::min_element(y.begin(), y.end());
  const double hi = *std::max_element(y.begin(), y.end());

  // The zone's window is [round(0.25*8192), round(0.5*8192)] in sample points,
  // so the ramp - whose value *is* its position - must come out spanning them.
  // The start has 128 samples of slack because the render begins at the head of
  // the window and the first assertion is taken after the first block.
  report(lo >= 0.25 - 0.01 && lo <= 0.25 + 0.03, "playback begins at `in`",
         f1("first value seen = %.5f, `in` = 0.25", lo));
  near(hi, 0.5, 0.02, "playback reaches `out` and stops");
  report(hi < 0.75, "it does not run past `out` into the rest of the file",
         f1("peak = %.5f, the file runs to 1.0", hi));

  // Monotone, then flat: rising while the playhead moves, held once it parks.
  // The hold is worth knowing about - with loop off the playhead is clamped to
  // `out` and keeps reading that sample, so the zone holds its last value rather
  // than falling silent. That is the same thing the engine did at the end of a
  // file before zones existed (the old `min(audio_length, index)`), carried over
  // to the window; whether "end" should mean silence is a question for M2.
  const size_t tail = y.size() - 256;
  double flat = 0.0;
  for (size_t i = tail; i < y.size(); ++i)
    flat = std::max(flat, std::fabs((double) y[i] - hi));
  report(flat < 1e-4, "it parks at `out` and holds",
         f1("last 256 samples within %.2g of the peak", flat));

  size_t firstPeak = 0;
  for (size_t i = 0; i < y.size(); ++i)
    if (std::fabs((double) y[i] - hi) < 1e-4) { firstPeak = i; break; }
  double lowestAfter = hi;
  for (size_t i = firstPeak; i < y.size(); ++i)
    lowestAfter = std::min(lowestAfter, (double) y[i]);
  report(lowestAfter > hi - 1e-3, "it never falls back to `in` (no wrap, loop is off)",
         f1("lowest value after the peak = %.5f", lowestAfter));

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

} // namespace

int main() {
  std::printf("sampler zone behaviour - vital::SampleSource driven directly\n");
  std::printf("sample rate %d, block %d, %d-sample material\n", kRate, kBlock, kSampleLength);

  testZoneSelection();
  testRoot();
  testInZoneTranspose();
  testSilentGap();
  testTrimWindow();
  testLevel();
  testZoneIsolation();

  std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
  std::printf("RESULT: %s\n", g_fail == 0 ? "PASS" : "FAIL");
  return g_fail == 0 ? 0 : 1;
}
