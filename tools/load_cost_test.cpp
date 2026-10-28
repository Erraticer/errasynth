// What does one zone cost to load - and therefore what could streaming save?
//
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\load_cost_test.ps1
//
// The HISE question turned into a measurement. Two numbers decide whether
// borrowing a streaming engine would buy anything:
//
//   memory   bytes held per second of sample, once the band-limited pyramid is
//            built. The code says 32 B/frame mono (2x upsample + base + the
//            halving series, times two because play and loop are separate
//            copies) - this measures whether that is what actually happens;
//   time     milliseconds to load one zone. Streaming would skip both the read
//            and the pyramid, so this is the load-time saving, and unlike
//            memory it is felt on every preset switch.
//
// Nothing here measures streaming itself - that code is not in the tree. It
// measures the *denominator*: how big today's cost is. If 128 zones load in a
// blink and sit in a third of a gigabyte, then 64 GB of RAM says the answer is
// "not yet" no matter how good the borrowed code is.
//
// Peak resident size is the honest figure for "would this hurt", but working
// set is what a process reports without a profiler, and consecutive zones raise
// it monotonically - so the deltas are read, not the absolute.

#include "sample_source.h"

#include <juce_core/juce_core.h>

// JUCE dropped Process::getMemoryUsage, so this reads the counter directly.
// PrivateUsage rather than WorkingSetSize: a buffer that has been written but
// not yet faulted in is committed either way, and that is the number a "will
// this preset hurt" question is really about.
#include <windows.h>
#include <psapi.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

  std::uint64_t rss() {
    PROCESS_MEMORY_COUNTERS_EX counters = {};
    counters.cb = sizeof (counters);
    if (! K32GetProcessMemoryInfo (GetCurrentProcess(),
                                   (PROCESS_MEMORY_COUNTERS*) &counters,
                                   sizeof (counters)))
      return 0;
    return (std::uint64_t) counters.PrivateUsage;
  }

  constexpr int kRate = 48000;
  constexpr int kFrames = kRate * 5;   // one 5-second sample, the usual case

  using Clock = std::chrono::steady_clock;

  double nowMs() {
    return std::chrono::duration<double, std::milli> (Clock::now().time_since_epoch()).count();
  }

  // A tone with a moving harmonic rather than a constant: a flat buffer is the
  // one input an upsample/downsample pair could special-case without anyone
  // noticing, and the point is to measure the real path.
  std::vector<vital::mono_float> tone (float phase0) {
    std::vector<vital::mono_float> out ((size_t) kFrames);
    double phase = phase0;
    for (int i = 0; i < kFrames; ++i) {
      phase += 2.0 * 3.14159265358979 * 220.0 / kRate;
      float v = (float) (0.30 * std::sin (phase) + 0.10 * std::sin (phase * 3.0));
      out[(size_t) i] = (vital::mono_float) v;
    }
    return out;
  }

  std::uint64_t mb (std::uint64_t bytes) { return bytes / (1024ull * 1024ull); }

  // ---------------------------------------------------------------------------
  // Adds zones one at a time and reports the cost at the sizes that matter.
  // `stereo` doubles every buffer, which is the only difference that changes
  // the per-frame constant.
  void measure (const char* label, int zones, bool stereo) {
    std::printf ("\n--- %s: %d zones, %.0f s each ---\n", label, zones, kFrames / (double) kRate);
    std::printf ("%6s %10s %10s %10s %10s %9s\n",
                 "zones", "elapsed", "ms/zone", "held MB", "MB/zone", "B/frame");

    const auto mono = tone (0.0f);
    const auto right = tone (1.7f);

    const std::uint64_t base = rss();
    const double start = nowMs();

    std::uint64_t held = 0;
    double freeStart = 0.0;

    {
      // Zone 0 exists on construction; every other row is added. Each gets its
      // own copy of the PCM because setZoneSample builds a fresh SampleData -
      // which is exactly the cost being measured.
      vital::Sample s;

      for (int i = 0; i < zones; ++i) {
        int index = 0;
        if (i > 0) {
          vital::Sample::Zone zone;
          index = s.addZone (zone);
        }
        if (stereo)
          s.setZoneSample (index, mono.data(), right.data(), kFrames, kRate);
        else
          s.setZoneSample (index, mono.data(), kFrames, kRate);

        // Report at powers of two, plus the last one, so the table stays
        // readable at 128 while still showing whether the cost is linear.
        const bool report = (i + 1) == zones || ((i + 1) & i) == 0;
        if (! report)
          continue;

        const std::uint64_t bytes = rss() - base;
        const double ms = nowMs() - start;

        const double perZoneMb = (bytes / (1024.0 * 1024.0)) / (double) (i + 1);
        const double perFrame = perZoneMb * 1024.0 * 1024.0 / (double) kFrames;

        std::printf ("%6d %8.0fms %9.1f %10llu %10.2f %9.2f\n",
                     i + 1, ms, ms / (double) (i + 1),
                     (unsigned long long) mb (bytes), perZoneMb, perFrame);
      }

      held = rss() - base;
      freeStart = nowMs();
    }

    // The destructor is part of what a preset switch pays - the old table is
    // freed before the new one is built - so it is timed rather than ignored.
    const double freeMs = nowMs() - freeStart;
    std::printf ("%6s %8.0fms   released %llu MB\n", "free", freeMs,
                 (unsigned long long) mb (held));
  }

}

int main() {
  std::printf ("zone load cost (M3 / HISE denominator)\n");
  std::printf ("pyramid = 2x upsample + base + halving series, play and loop copies\n");
  std::printf ("theory: 32 B/frame mono, 64 B/frame stereo, at 48 kHz\n");

  measure ("mono", 1, false);
  measure ("mono", 8, false);
  measure ("mono", 32, false);
  measure ("mono", 128, false);
  measure ("stereo", 32, true);

  std::printf ("\nRESULT: measured\n");
  return 0;
}
