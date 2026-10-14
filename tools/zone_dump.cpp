// A1 - the numeric no-regression for the sampler zone change.
//
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_dump.ps1 -Side new
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_dump.ps1 -Side old
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_compare.ps1
//
// ---------------------------------------------------------------------------
// The claim A1 makes, and why it is not the same claim as zone_test
// ---------------------------------------------------------------------------
//
// tools/zone_test.cpp asks what the *new* engine does when zones are used. A1
// asks the opposite question: when zones are NOT used - one zone covering every
// key, the default edit, the default root - does the engine still render exactly
// what it rendered before zones existed? "Nothing regressed" was M1's other
// half, and until now it rested on a screenshot whose md5 matched. An md5 of a
// window is not a statement about audio; a byte-for-byte comparison of the PCM
// is.
//
// ---------------------------------------------------------------------------
// How the two sides are built
// ---------------------------------------------------------------------------
//
// The engine's zone work touches one translation unit,
// src/synthesis/producers/sample_source.{h,cpp}; every other file in the tree is
// byte-identical before and after (checked: `git show 8fb8457^:patches/...`
// applied to the vital snapshot gives the same 47 other files). So instead of
// building the whole engine twice - minutes, and it would evict the C:\osb
// build a second line may be using - this compiles that one TU twice, once from
// each side, into two executables that link the *same* already-built archives.
//
// That is only sound if the rest of the tree cannot tell the two apart. It
// cannot, and the reason is in the headers: `SampleSource`'s own member list is
// unchanged (diff the class in both sample_source.h - not one line), and the
// class whose layout did change, `Sample`, is heap-allocated and only ever
// touched inside sample_source.cpp itself. `Sample::init()` is the one
// out-of-line Sample method the rest of the tree calls, and its signature is the
// same. The dump script prints the objects the linker actually pulled in if you
// want to re-check that claim rather than take it.
//
// ---------------------------------------------------------------------------
// What is dumped
// ---------------------------------------------------------------------------
//
// Fixed inputs only: no host, no device, no preset, no message thread. Every
// case loads its material, fires one note-on with reset on the first block (so
// each note starts at the head of the file and nothing carries over between
// cases) and renders kBlocks blocks. The floats are appended to one blob, and
// each case also gets a FNV-1a fingerprint over its own bytes - so if the two
// sides ever disagree, the text logs name the case before a hex editor does.
//
// The cases cover the paths the *old* engine had: mono and stereo material,
// keytrack on and off, loop on and off, bounce, transpose, tune, transpose
// quantize, pan, a short buffer (so the end-of-file edge is exercised) and the
// extreme keys 0 and 127. `random_phase` is deliberately left at 0 - it draws
// from utils::RandomGenerator, whose seeding is not part of this contract, and a
// case that can fail for a reason unrelated to zones is worse than no case.

#include "sample_source.h"
#include "common.h"
#include "synth_constants.h"      // constants::kFullMask, as sample_source.cpp itself takes it

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace vital;

namespace {

constexpr int kRate = 44100;
constexpr int kBlock = kMaxBufferSize;      // 128; the engine's own ceiling
constexpr int kSampleLength = 8192;
constexpr int kBlocks = 256;                // 32768 samples per case

std::vector<float> g_all;
int g_cases = 0;

double g_worst = 0.0;                       // largest |value| seen, as a sanity read

// ---------------------------------------------------------------------------
// material - deterministic, so "the same inputs" is a fact rather than a hope
// ---------------------------------------------------------------------------

std::vector<mono_float> tone(double hz, int n) {
  std::vector<mono_float> b(n);
  for (int i = 0; i < n; ++i)
    b[i] = (mono_float) std::sin(2.0 * 3.14159265358979323846 * hz * i / kRate);
  return b;
}

std::vector<mono_float> ramp(int n) {
  std::vector<mono_float> b(n);
  for (int i = 0; i < n; ++i)
    b[i] = (mono_float) (i / (double) (n - 1));
  return b;
}

// A fixed LCG rather than <random>: the point is that both sides read the same
// bytes, and every knob of a standard engine is a knob the two builds could in
// principle disagree about.
std::vector<mono_float> noise(int n, uint32_t seed) {
  std::vector<mono_float> b(n);
  uint32_t s = seed;
  for (int i = 0; i < n; ++i) {
    s = s * 1664525u + 1013904223u;
    b[i] = (mono_float) ((int32_t) (s >> 8) / 8388608.0);
  }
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
    fill(SampleSource::kLevel, 1.0f);
  }

  Sample* sample() { return src.getSample(); }

  void fill(int index, float v) {
    poly_float p(v);
    for (int i = 0; i < kMaxBufferSize; ++i)
      ins[index]->buffer[i] = p;
  }

  // One note-on, then `blocks` blocks of it; reset fires on the first block only.
  std::vector<float> note(int key, bool keytrack, bool loop, float transpose,
                          float tune, float quantize, float bounce, float pan,
                          int blocks) {
    fill(SampleSource::kMidi, (float) key);
    // OpenSynth fork patch. The sampler picks its zone from the held key and
    // transposes by the sounding pitch, so the dump fills both with `key`. Equal
    // numbers is what makes the two builds comparable: a dump whose kNote
    // differed from its kMidi would differ for a reason that is not the change
    // under test.
    //
    // The guard is not decoration. A1's `old` side is built against the pre-zone
    // tree, which has no kNote input at all - there the zone lookup still reads
    // kMidi, so filling kNote would be filling the same number twice under two
    // names, and without the guard this file would not compile at all. The
    // define comes from zone_dump.ps1, which is the only thing that knows which
    // side it is building.
#ifndef ZONE_DUMP_PRE_KNOTE
    fill(SampleSource::kNote, (float) key);
#endif
    fill(SampleSource::kKeytrack, keytrack ? 1.0f : 0.0f);
    fill(SampleSource::kLoop, loop ? 1.0f : 0.0f);
    fill(SampleSource::kBounce, bounce);
    fill(SampleSource::kTranspose, transpose);
    fill(SampleSource::kTune, tune);
    fill(SampleSource::kTransposeQuantize, quantize);
    fill(SampleSource::kPan, pan);
    fill(SampleSource::kRandomPhase, 0.0f);

    ins[SampleSource::kReset]->trigger(constants::kFullMask, poly_float((float) kVoiceOn),
                                       poly_int(0));

    std::vector<float> out;
    out.reserve(blocks * kBlock);
    for (int b = 0; b < blocks; ++b) {
      src.process(kBlock);
      const poly_float* y = src.output(SampleSource::kLevelled)->buffer;
      for (int i = 0; i < kBlock; ++i)
        out.push_back(y[i][0]);          // lane 0 is left
      ins[SampleSource::kReset]->clearTrigger();   // the router normally does this
    }
    return out;
  }
};

// ---------------------------------------------------------------------------
// reporting
// ---------------------------------------------------------------------------

uint64_t fnv(const std::vector<float>& v) {
  const uint8_t* p = reinterpret_cast<const uint8_t*>(v.data());
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < v.size() * sizeof(float); ++i) {
    h ^= p[i];
    h *= 1099511628211ull;
  }
  return h;
}

void emit(const std::string& name, const std::vector<float>& y) {
  double pk = 0.0;
  for (float v : y)
    pk = std::max(pk, (double) std::fabs(v));
  g_worst = std::max(g_worst, pk);
  std::printf("%-52s n=%-6d peak=%.9g fnv=%016llx\n",
              name.c_str(), (int) y.size(), pk, (unsigned long long) fnv(y));
  g_all.insert(g_all.end(), y.begin(), y.end());
  ++g_cases;
}

// ---------------------------------------------------------------------------
// the cases
// ---------------------------------------------------------------------------

void monoCases() {
  const int n = kSampleLength;
  auto t = tone(220.5, n);
  auto r = ramp(n);
  auto c = tone(630.0, n);

  for (int key : { 60, 40, 72, 0, 127 }) {
    Rig rig;
    rig.sample()->loadSample(t.data(), n, kRate);
    rig.sample()->init();
    emit("mono/tone220.5 key=" + std::to_string(key) + " keytrack=on loop=off",
         rig.note(key, true, false, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, kBlocks));
  }

  {
    Rig rig;
    rig.sample()->loadSample(t.data(), n, kRate);
    rig.sample()->init();
    emit("mono/tone220.5 key=40 keytrack=off loop=off",
         rig.note(40, false, false, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, kBlocks));
  }

  for (int key : { 60, 40, 127 }) {
    Rig rig;
    rig.sample()->loadSample(c.data(), n, kRate);
    rig.sample()->init();
    emit("mono/tone630 key=" + std::to_string(key) + " keytrack=on loop=on",
         rig.note(key, true, true, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, kBlocks));
  }

  for (int key : { 60, 72 }) {
    Rig rig;
    rig.sample()->loadSample(t.data(), n, kRate);
    rig.sample()->init();
    emit("mono/tone220.5 key=" + std::to_string(key) + " bounce=on loop=off",
         rig.note(key, true, false, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, kBlocks));
  }

  {
    Rig rig;
    rig.sample()->loadSample(t.data(), n, kRate);
    rig.sample()->init();
    emit("mono/tone220.5 key=127 bounce=on loop=on",
         rig.note(127, true, true, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, kBlocks));
  }

  {
    Rig rig;
    rig.sample()->loadSample(r.data(), n, kRate);
    rig.sample()->init();
    emit("mono/ramp key=60 keytrack=on loop=off",
         rig.note(60, true, false, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, kBlocks));
  }

  {
    Rig rig;
    rig.sample()->loadSample(r.data(), n, kRate);
    rig.sample()->init();
    emit("mono/ramp key=60 keytrack=on loop=on",
         rig.note(60, true, true, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, kBlocks));
  }

  // transpose / tune / quantize, the three that move the playback ratio
  for (float transpose : { 12.0f, -12.0f, 7.0f, -0.5f }) {
    Rig rig;
    rig.sample()->loadSample(t.data(), n, kRate);
    rig.sample()->init();
    char name[96];
    std::snprintf(name, sizeof name, "mono/tone220.5 key=60 transpose=%+.1f", transpose);
    emit(name, rig.note(60, true, true, transpose, 0.0f, 0.0f, 0.0f, 0.0f, kBlocks));
  }

  for (float tune : { 50.0f, -50.0f, 1200.0f }) {
    Rig rig;
    rig.sample()->loadSample(t.data(), n, kRate);
    rig.sample()->init();
    char name[96];
    std::snprintf(name, sizeof name, "mono/tone220.5 key=60 tune=%+.0f cents", tune);
    emit(name, rig.note(60, true, true, 0.0f, tune, 0.0f, 0.0f, 0.0f, kBlocks));
  }

  for (float q : { 1.0f, 2.0f }) {
    Rig rig;
    rig.sample()->loadSample(t.data(), n, kRate);
    rig.sample()->init();
    char name[96];
    std::snprintf(name, sizeof name, "mono/tone220.5 key=60 transpose=+7.3 quantize=%.0f", q);
    emit(name, rig.note(60, true, true, 7.3f, 0.0f, q, 0.0f, 0.0f, kBlocks));
  }

  // a short buffer: long enough that a full render runs off the end of the file
  // and the end-of-file rule (hold, not silence) is part of what is compared
  for (int n2 : { 300, 64, 8 }) {
    auto short_t = tone(220.5, n2);
    for (int loop = 0; loop < 2; ++loop) {
      Rig rig;
      rig.sample()->loadSample(short_t.data(), n2, kRate);
      rig.sample()->init();
      char name[96];
      std::snprintf(name, sizeof name, "short/%d key=60 keytrack=on loop=%s",
                    n2, loop ? "on" : "off");
      emit(name, rig.note(60, true, loop != 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, kBlocks));
    }
  }
}

void stereoCases() {
  const int n = kSampleLength;
  auto l = tone(220.5, n);
  auto rr = noise(n, 0x9e3779b9u);

  for (float pan : { 0.0f, -1.0f, 1.0f, -0.5f }) {
    Rig rig;
    rig.sample()->loadSample(l.data(), rr.data(), n, kRate);
    rig.sample()->init();
    char name[96];
    std::snprintf(name, sizeof name, "stereo key=60 pan=%+.1f loop=on", pan);
    emit(name, rig.note(60, true, true, 0.0f, 0.0f, 0.0f, 0.0f, pan, kBlocks));
  }

  {
    Rig rig;
    rig.sample()->loadSample(l.data(), rr.data(), n, kRate);
    rig.sample()->init();
    emit("stereo key=72 pan=+0.5 keytrack=off loop=off",
         rig.note(72, false, false, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, kBlocks));
  }
}

} // namespace

int main(int argc, char** argv) {
  const char* out_path = argc > 1 ? argv[1] : "zone_dump.bin";

  std::printf("sampler A1 numeric dump - vital::SampleSource driven directly\n");
  std::printf("sample rate %d, block %d, %d blocks/case\n\n", kRate, kBlock, kBlocks);

  monoCases();
  stereoCases();

  std::printf("\ncases %d, samples %d, |peak| overall %.9g\n",
              g_cases, (int) g_all.size(), g_worst);
  std::printf("blob fnv=%016llx\n", (unsigned long long) fnv(g_all));
  std::printf("RESULT: %s\n", g_cases > 0 && g_all.size() > 0 ? "DUMPED" : "EMPTY");

  FILE* f = std::fopen(out_path, "wb");
  if (!f) {
    std::printf("ERROR: cannot open %s for writing\n", out_path);
    return 2;
  }
  size_t wrote = std::fwrite(g_all.data(), sizeof(float), g_all.size(), f);
  std::fclose(f);
  if (wrote != g_all.size()) {
    std::printf("ERROR: short write (%d of %d)\n", (int) wrote, (int) g_all.size());
    return 2;
  }
  std::printf("wrote %s (%d bytes)\n", out_path, (int) (g_all.size() * sizeof(float)));
  return 0;
}
