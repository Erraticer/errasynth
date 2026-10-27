// Does loading an old single-zone preset replace the zone table?
//
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_reload_test.ps1
//
// This started as a measurement of a reading: Sample::jsonToState ends in
// loadSample(), which forwards to setZoneSample(0, ...), and setZoneSample edits
// a *clone* of the current bank (cloneBank copies zones and data wholesale). The
// only place that built an empty Bank was Sample::init(), which runs once, in
// the constructor.
//
//   2026-10-27, measured before the fix -> a single-zone preset loaded into a
//   three-zone instance left three zones: zone 0 was the preset, zones 1 and 2
//   were the previous sample's audio and mapping, still audible on the keys they
//   cover, and the next save laundered the hybrid into a clean one-zone preset.
//   jsonToState now clears the table first, and this file is the regression test
//   for that clear.
//
// Two runs, so a result cannot be an artefact of "it never had three":
//
//   B  fresh Sample ->                              load it           -> count
//   A  fresh Sample -> grow to 3 zones -> load the old-format json -> count
//
// B is the control. It must be 1 either way: a fresh Sample has one zone, and
// the preset carries one. If B is not 1 the probe is wrong, not the engine.
// B's zone is also what A has to end up identical to - a clear that left the old
// name or key range behind would pass a bare count.
//
// The json is "old format" by construction rather than by hand: it is the
// output of stateToJson() on a fresh Sample, and that function writes only the
// selected zone ("Writing the whole table is M3"), so it cannot contain a zones
// field to disagree about.
//
// Which is also why this test will keep its point after M3: "a preset is the
// whole table" has to hold for the old format too, and an old-format preset read
// by a build that understands zones is exactly the compatibility case M3's C2
// asks about.

#include "sample_source.h"

#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace {

  constexpr int kRate = 44100;

  // 100 ms of DC so a zone's audio has a length we can recognise later. The
  // length is the tell: the preset's sample is kDefaultSampleLength (44100),
  // so any zone still reporting 4410 after the load is carrying audio from
  // before it.
  constexpr int kFiller = 4410;

  // What one zone looks like, so "the same table" is one comparison and not
  // four scattered ones.
  struct ZoneShape {
    std::string name;
    int low = 0, high = 0, root = 0;
    float gain = 0.0f;

    explicit ZoneShape(const vital::Sample& s, int index)
      : name(s.zone(index).name), low(s.zone(index).low_key), high(s.zone(index).high_key),
        root(s.zone(index).root), gain(s.zone(index).gain) {}

    bool operator==(const ZoneShape& other) const {
      return name == other.name && low == other.low && high == other.high
             && root == other.root && std::abs(gain - other.gain) < 1e-6f;
    }

    std::string str() const {
      char buffer[160];
      std::snprintf(buffer, sizeof(buffer), "name=%s low=%d high=%d root=%d gain=%.2f",
                    name.c_str(), low, high, root, gain);
      return buffer;
    }
  };

  void describe(const char* tag, vital::Sample& s) {
    std::printf("  %s zoneCount=%d selected=%d name=%s\n",
                tag, s.zoneCount(), s.selectedZone(), s.getName().c_str());
    for (int i = 0; i < s.zoneCount(); ++i) {
      const vital::Sample::Zone& z = s.zone(i);
      std::printf("      [%d] name=%-12s len=%-6d low=%-3d high=%-3d root=%-3d gain=%.2f\n",
                  i, z.name.c_str(), s.zoneSampleLength(i),
                  z.low_key, z.high_key, z.root, z.gain);
    }
  }

  bool check(const char* what, bool ok, const std::string& detail) {
    std::printf("%-6s %-52s %s\n", ok ? "PASS" : "FAIL", what, detail.c_str());
    return ok;
  }

}  // namespace

int main() {
  bool all_ok = true;

  // ---------------------------------------------------------------------
  // The preset: what an old, single-zone save looks like.
  // ---------------------------------------------------------------------
  vital::Sample fresh;
  json preset = fresh.stateToJson();

  std::printf("preset (old format): length=%d rate=%d samples=%d chars zones=%d\n",
              (int) preset["length"], (int) preset["sample_rate"],
              (int) preset["samples"].get<std::string>().size(),
              (int) preset.count("zones"));

  all_ok &= check("the preset carries no zones field", preset.count("zones") == 0,
                  "so there is nothing for a loader to prefer over the old fields");

  // ---------------------------------------------------------------------
  // B, the control: the same preset into a fresh Sample.
  // ---------------------------------------------------------------------
  std::printf("\n--- B  control: fresh Sample (1 zone) loads the preset ---\n");
  std::optional<ZoneShape> control_shape;
  {
    vital::Sample s;
    describe("before", s);
    s.jsonToState(preset);
    describe("after ", s);
    all_ok &= check("control stays at one zone", s.zoneCount() == 1,
                    "zoneCount=" + std::to_string(s.zoneCount()));
    all_ok &= check("control carries the preset's audio",
                    s.zoneSampleLength(0) == (int) preset["length"],
                    "len=" + std::to_string(s.zoneSampleLength(0)));
    control_shape = ZoneShape(s, 0);
  }

  // ---------------------------------------------------------------------
  // A, the question: the same preset into a Sample that has three zones.
  // ---------------------------------------------------------------------
  std::printf("\n--- A  three zones load the preset ---\n");
  {
    vital::Sample s;

    std::vector<vital::mono_float> filler((size_t) kFiller, 0.5f);
    s.setZoneSample(1, filler.data(), kFiller, kRate);   // grows the table to 2
    s.setZoneSample(2, filler.data(), kFiller, kRate);   // and to 3
    s.setZoneName(0, "zone-A");
    s.setZoneName(1, "zone-B");
    s.setZoneName(2, "zone-C");
    s.setZoneRange(1, 48, 59);
    s.setZoneRoot(1, 50);
    s.setZoneRange(2, 60, 71);
    s.setZoneRoot(2, 62);
    s.setZoneGain(2, 0.5f);

    describe("before", s);
    all_ok &= check("the table really has three zones before the load",
                    s.zoneCount() == 3, "zoneCount=" + std::to_string(s.zoneCount()));

    s.jsonToState(preset);
    describe("after ", s);

    const int count = s.zoneCount();
    bool empty = true;
    for (int i = 1; i < count; ++i)
      empty &= (s.zoneSampleLength(i) == 0);

    all_ok &= check("the load leaves exactly one zone", count == 1,
                    "zoneCount=" + std::to_string(count)
                    + (count == 1 ? "" : "  <- the table survived the load"));
    all_ok &= check("no zone carries the previous sample's audio", empty,
                    empty ? "nothing outside zone 0 holds audio"
                          : "leftover PCM is still reachable on the keys it covers");
    all_ok &= check("zone 0 is the preset", s.zoneSampleLength(0) == (int) preset["length"],
                    "len=" + std::to_string(s.zoneSampleLength(0)));

    // A count is not enough: a clear that wiped the table and then let the old
    // zone's name, keys or gain ride along would still report 1. The table after
    // this load has to be the table a *fresh* engine gets - same name, same
    // full-range mapping, same unity gain.
    const bool same = control_shape.has_value() && ZoneShape(s, 0) == *control_shape;
    all_ok &= check("the load lands on a fresh engine's table", same,
                    same ? "identical to the control's zone 0"
                         : "got " + ZoneShape(s, 0).str()
                           + " / control " + (control_shape ? control_shape->str() : "?"));
  }

  std::printf("\nRESULT: %s\n", all_ok ? "PASS" : "FAIL");
  return all_ok ? 0 : 1;
}
