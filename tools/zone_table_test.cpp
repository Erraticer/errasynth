// Does a preset carry the whole zone table, and does an old preset still read?
//
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_table_test.ps1
//
// One question, asked four ways, because "M3 done" means four separate things:
//
//   C1  a table survives a save/load round trip - every row, every field, its
//       own audio, its own edit;
//   C2  a document written before `zones` existed still loads, as one zone,
//       down the path it always took;
//   C3  a one-zone preset serialises to the same shape it always did, so the
//       common case pays nothing for the format change;
//   C4  when both are present the table wins - the top-level length/samples are
//       a mirror of row 0 for readers that predate zones, and a mirror that can
//       disagree with the thing it mirrors must not be the one that is read.
//
// Plus the bounds: a document is a file, and a file can lie about its length.
//
// Like tools/zone_reload_test.ps1 this compiles D:\vital\...\sample_source.cpp
// into the test rather than linking the archive that holds it, so it measures
// the source and not the last build.

#include "sample_source.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

  constexpr int kRate = 44100;

  int failures = 0;
  int checks = 0;

  bool check(const char* what, bool ok, const std::string& detail) {
    ++checks;
    if (!ok) {
      ++failures;
      std::printf("FAIL   %s\n         %s\n", what, detail.c_str());
    }
    else
      std::printf("PASS   %s\n         %s\n", what, detail.c_str());
    return ok;
  }

  std::string num(double v) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%g", v);
    return buffer;
  }

  // "the documents differ" is not an answer anyone can act on, and a preset
  // document is deep enough that eyeballing two dumps is not either. This walks
  // both and names the first thing that does not match.
  std::string firstDifference(const json& a, const json& b, const std::string& path) {
    if (a == b)
      return {};
    if (a.type() != b.type())
      return path + ": " + a.type_name() + " vs " + b.type_name();

    if (a.is_object()) {
      for (auto it = a.begin(); it != a.end(); ++it) {
        if (! b.count(it.key()))
          return path + "." + it.key() + ": only in the first";
        std::string inside = firstDifference(it.value(), b[it.key()], path + "." + it.key());
        if (! inside.empty())
          return inside;
      }
      for (auto it = b.begin(); it != b.end(); ++it)
        if (! a.count(it.key()))
          return path + "." + it.key() + ": only in the second";
      return path + ": same keys, different order";
    }

    if (a.is_array()) {
      if (a.size() != b.size())
        return path + ": " + num((double) a.size()) + " entries vs " + num((double) b.size());
      for (size_t i = 0; i < a.size(); ++i) {
        std::string inside = firstDifference(a[i], b[i], path + "[" + num((double) i) + "]");
        if (! inside.empty())
          return inside;
      }
      return path + ": arrays equal";
    }

    return path + ": " + a.dump() + " vs " + b.dump();
  }

  // A zone's audio is a constant, and a different constant per zone. That makes
  // "which PCM did this row come back with" a question with one number for an
  // answer, which a sine would not give without also pinning the phase.
  std::vector<vital::mono_float> dc(float value, int length) {
    return std::vector<vital::mono_float>((size_t) length, value);
  }

  // The value a zone is actually playing, read back out of the engine. `buffer()`
  // points at the selected zone's band-limited pyramid, one sample in (the
  // filter's delay compensation), so a DC level is read from the middle of the
  // buffer where the edges cannot reach.
  float playing(vital::Sample& s, int index, int at) {
    s.selectZone(index);
    return s.buffer()[at];
  }

  struct Row {
    std::string name;
    int low, high, root;
    float gain;
    bool operator==(const Row& other) const {
      return name == other.name && low == other.low && high == other.high
             && root == other.root && std::abs(gain - other.gain) < 1e-5f;
    }
    std::string str() const {
      char b[160];
      std::snprintf(b, sizeof(b), "%s[%d..%d] root=%d gain=%.2f",
                    name.c_str(), low, high, root, gain);
      return b;
    }
  };

  Row rowOf(vital::Sample& s, int i) {
    const vital::Sample::Zone& z = s.zone(i);
    return Row{ z.name, z.low_key, z.high_key, z.root, z.gain };
  }

  // The same row without its label. Needed because the single-sample form has no
  // row to label: `data["name"]` is the *sample's* name and has been since before
  // zones, so a one-zone document saves the geometry but not the row name, and a
  // row loaded from one comes back called what a fresh engine calls its row.
  Row geometryOf(vital::Sample& s, int i) {
    Row row = rowOf(s, i);
    row.name.clear();
    return row;
  }

  // Three rows, three different key ranges, three different roots and gains,
  // three different lengths of audio, and one non-default edit. Nothing here is
  // symmetric, so a loader that confused two rows would show it.
  void build(vital::Sample& s) {
    auto a = dc(0.20f, 4410);
    s.setZoneSample(0, a.data(), (int) a.size(), kRate);
    s.setZoneRange(0, 0, 47);
    s.setZoneRoot(0, 36);
    s.setZoneGain(0, 1.0f);
    s.setZoneName(0, "low");

    vital::Sample::Zone second;
    int b_index = s.addZone(second);
    auto b = dc(0.40f, 2205);
    s.setZoneSample(b_index, b.data(), (int) b.size(), kRate);
    s.setZoneRange(b_index, 48, 71);
    s.setZoneRoot(b_index, 60);
    s.setZoneGain(b_index, 0.5f);
    s.setZoneName(b_index, "mid");

    vital::Sample::Edit edit;
    edit.in = 0.10f;
    edit.out = 0.90f;
    edit.level_db = -6.0f;
    edit.curve_in = 1.5f;
    s.setZoneEdit(b_index, edit);

    vital::Sample::Zone third;
    int c_index = s.addZone(third);
    auto c = dc(0.60f, 1102);
    s.setZoneSample(c_index, c.data(), (int) c.size(), kRate);
    s.setZoneRange(c_index, 72, 127);
    s.setZoneRoot(c_index, 84);
    s.setZoneGain(c_index, 2.0f);
    s.setZoneName(c_index, "high");

    s.selectZone(0);
  }

  // ---------------------------------------------------------------------
  // C1 - the table survives a round trip.
  // ---------------------------------------------------------------------
  void testRoundTrip() {
    std::printf("\n--- C1  three zones, saved and loaded ---\n");

    vital::Sample saved;
    build(saved);
    const json document = saved.stateToJson();

    vital::Sample loaded;
    loaded.jsonToState(document);

    check("the load brings back three zones", loaded.zoneCount() == 3,
          "zoneCount=" + num(loaded.zoneCount()));

    if (loaded.zoneCount() != 3)
      return;

    for (int i = 0; i < 3; ++i) {
      const Row before = rowOf(saved, i);
      const Row after = rowOf(loaded, i);
      check(("row " + num(i) + " keeps its name, keys, root and gain").c_str(),
            before == after, before.str() + "  vs  " + after.str());

      const int len = loaded.zoneSampleLength(i);
      check(("row " + num(i) + " keeps its audio length").c_str(),
            len == saved.zoneSampleLength(i),
            "length " + num(len) + " vs " + num(saved.zoneSampleLength(i)));
    }

    // Checked before anything reads audio: playing() selects the zone it reads,
    // so asking this afterwards measures the probe's own last call. (The first
    // version did exactly that and reported selected=2.)
    check("a load lands on row 0, as it always has", loaded.selectedZone() == 0,
          "selected=" + num(loaded.selectedZone()));

    // The audio itself, not just its length: each row's DC level is its identity.
    loaded.selectZone(0);
    const float low = playing(loaded, 0, 1000);
    const float mid = playing(loaded, 1, 1000);
    const float high = playing(loaded, 2, 500);
    check("each row comes back with its own audio, not a neighbour's",
          std::abs(low - 0.20f) < 0.02f && std::abs(mid - 0.40f) < 0.02f
              && std::abs(high - 0.60f) < 0.02f,
          "low=" + num(low) + " mid=" + num(mid) + " high=" + num(high));

    const vital::Sample::Edit& edit = loaded.zone(1).edit;
    check("row 1's own edit survives",
          std::abs(edit.in - 0.10f) < 1e-5f && std::abs(edit.out - 0.90f) < 1e-5f
              && std::abs(edit.level_db + 6.0f) < 1e-4f
              && std::abs(edit.curve_in - 1.5f) < 1e-5f,
          "in=" + num(edit.in) + " out=" + num(edit.out) + " level=" + num(edit.level_db)
              + " curve_in=" + num(edit.curve_in));

    check("and its neighbours are still default edits",
          loaded.zone(0).edit.isDefault() && loaded.zone(2).edit.isDefault(),
          std::string("row0 default=") + (loaded.zone(0).edit.isDefault() ? "yes" : "no")
              + " row2 default=" + (loaded.zone(2).edit.isDefault() ? "yes" : "no"));

    // Save what was loaded and the two documents must be the same document.
    const json again = loaded.stateToJson();
    check("round trip twice is a fixed point", again == document,
          again == document ? "identical documents" : firstDifference(document, again, "sample"));
  }

  // ---------------------------------------------------------------------
  // C2 - a document from before `zones` still loads.
  // ---------------------------------------------------------------------
  void testOldFormat() {
    std::printf("\n--- C2  a one-zone document, with and without geometry ---\n");

    vital::Sample single;
    auto tone = dc(0.30f, 3307);
    single.setZoneSample(0, tone.data(), (int) tone.size(), kRate);
    single.setZoneRange(0, 12, 96);
    single.setZoneRoot(0, 48);
    single.setZoneGain(0, 0.75f);
    single.setZoneName(0, "only");
    const json document = single.stateToJson();

    check("a one-zone document carries no zones field", document.count("zones") == 0,
          "keys=" + num((int) document.size())
              + " has zones=" + (document.count("zones") ? "yes" : "no"));

    // What a build from before M3 actually wrote: no zones, and none of the four
    // geometry fields either. Everything here has to mean "the default".
    json before_m3 = document;
    before_m3.erase("low_key");
    before_m3.erase("high_key");
    before_m3.erase("root");
    before_m3.erase("gain");

    vital::Sample busy;
    build(busy);
    busy.jsonToState(before_m3);

    check("a pre-M3 document loads onto a three-zone engine as one zone",
          busy.zoneCount() == 1, "zoneCount=" + num(busy.zoneCount()));
    if (busy.zoneCount() == 1) {
      const Row geometry = geometryOf(busy, 0);
      check("and its row is the engine's default row", geometry.low == 0
              && geometry.high == 127 && geometry.root == 60
              && std::abs(geometry.gain - 1.0f) < 1e-6f,
            geometry.str() + "  (expected [0..127] root=60 gain=1.00)");
      check("with the document's audio", std::abs(playing(busy, 0, 1000) - 0.30f) < 0.02f,
            "playing=" + num(playing(busy, 0, 1000)));
    }

    // And the same document as this build writes it: geometry now survives.
    busy.jsonToState(document);
    check("the same document with geometry keeps it",
          busy.zoneCount() == 1 && geometryOf(busy, 0) == geometryOf(single, 0),
          geometryOf(busy, 0).str() + "  vs  " + geometryOf(single, 0).str());
  }

  // ---------------------------------------------------------------------
  // C3 - the common case stays a single sample segment.
  // ---------------------------------------------------------------------
  void testOneZoneShape() {
    std::printf("\n--- C3  a one-zone document's shape ---\n");

    vital::Sample s;
    auto tone = dc(0.25f, 2205);
    s.setZoneSample(0, tone.data(), (int) tone.size(), kRate);

    const json document = s.stateToJson();
    std::vector<std::string> keys;
    for (auto it = document.begin(); it != document.end(); ++it)
      keys.push_back(it.key());

    std::string joined;
    for (const std::string& k : keys)
      joined += (joined.empty() ? "" : ",") + k;

    // The four fields real Vital reads out of a .vital and nothing else, so that
    // a multi-zone preset exported as .vital still plays its first row there.
    check("it still carries the fields a foreign reader needs",
          document.count("name") && document.count("length")
              && document.count("sample_rate") && document.count("samples"),
          "keys=" + joined);
    check("it carries no zones array", document.count("zones") == 0,
          "has zones=" + std::string(document.count("zones") ? "yes" : "no"));
    check("and it now carries the row's own geometry",
          document.count("low_key") && document.count("high_key")
              && document.count("root") && document.count("gain"),
          "keys=" + joined);
    check("length is the audio's", (int) document["length"] == 2205,
          "length=" + num(document["length"]));
  }

  // ---------------------------------------------------------------------
  // C4 - the mirror never wins.
  // ---------------------------------------------------------------------
  void testMirrorLoses() {
    std::printf("\n--- C4  the top-level mirror is not the source ---\n");

    vital::Sample saved;
    build(saved);
    json document = saved.stateToJson();

    check("a multi-zone document mirrors row 0 at the top level",
          (int) document["length"] == saved.zoneSampleLength(0),
          "top length=" + num(document["length"])
              + " row 0 length=" + num(saved.zoneSampleLength(0)));

    // Now make the mirror lie, in the way a hand edit or an older tool would.
    document["length"] = 1102;
    document["samples"] = document["zones"][2]["samples"];

    vital::Sample loaded;
    loaded.jsonToState(document);

    check("the table is what gets read, not the mirror", loaded.zoneCount() == 3,
          "zoneCount=" + num(loaded.zoneCount()));
    if (loaded.zoneCount() == 3) {
      const float low = playing(loaded, 0, 1000);
      check("row 0 keeps its own audio even though the mirror disagrees",
            std::abs(low - 0.20f) < 0.02f,
            "row 0 plays=" + num(low) + ", the mirror claimed " + num(0.60f));
      check("row 0 keeps its own length too", loaded.zoneSampleLength(0) == 4410,
            "length=" + num(loaded.zoneSampleLength(0)));
    }
  }

  // ---------------------------------------------------------------------
  // C5 - a document that lies about its length.
  // ---------------------------------------------------------------------
  void testBoundedRead() {
    std::printf("\n--- C5  length larger than the audio it carries ---\n");

    vital::Sample s;
    auto tone = dc(0.5f, 4410);
    s.setZoneSample(0, tone.data(), (int) tone.size(), kRate);

    vital::Sample::Zone second;
    int index = s.addZone(second);
    auto other = dc(0.5f, 4410);
    s.setZoneSample(index, other.data(), (int) other.size(), kRate);

    json document = s.stateToJson();
    document["zones"][1]["length"] = 40000;   // ten times what the base64 holds

    vital::Sample loaded;
    bool threw = false;
    try {
      loaded.jsonToState(document);
    }
    catch (...) {
      threw = true;
    }

    check("an over-long row loads rather than throwing", ! threw,
          threw ? "threw" : "loaded");
    if (! threw) {
      check("it is as long as it claimed", loaded.zoneSampleLength(1) == 40000,
            "length=" + num(loaded.zoneSampleLength(1)));
      const float inside = playing(loaded, 1, 2000);
      const float past = playing(loaded, 1, 30000);
      check("the samples it did carry are there, the rest is silence",
            std::abs(inside - 0.5f) < 0.02f && std::abs(past) < 0.02f,
            "at 2000=" + num(inside) + "  at 30000=" + num(past));
    }
  }

  // ---------------------------------------------------------------------
  // C6 - a table longer than the engine can hold.
  // ---------------------------------------------------------------------
  void testTooManyZones() {
    std::printf("\n--- C6  more rows than kMaxZones ---\n");

    vital::Sample s;
    auto tone = dc(0.5f, 4410);
    s.setZoneSample(0, tone.data(), (int) tone.size(), kRate);

    json document = s.stateToJson();
    json table = json::array();
    for (int i = 0; i < vital::Sample::kMaxZones + 1; ++i) {
      json entry = document;          // name/length/sample_rate/samples
      entry["low_key"] = i;
      entry["high_key"] = i;
      table.push_back(entry);
    }
    document["zones"] = table;

    vital::Sample busy;
    build(busy);
    const int before = busy.zoneCount();

    bool threw = false;
    try {
      busy.jsonToState(document);
    }
    catch (...) {
      threw = true;
    }

    check("it is refused", threw, threw ? "threw" : "loaded");
    check("and the engine still holds the table it had", busy.zoneCount() == before,
          "zoneCount=" + num(busy.zoneCount()) + " before=" + num(before));
  }

  // ---------------------------------------------------------------------
  // C7 - stereo stays stereo, per row.
  // ---------------------------------------------------------------------
  void testStereoRow() {
    std::printf("\n--- C7  one mono row and one stereo row ---\n");

    vital::Sample s;
    auto mono = dc(0.20f, 2205);
    s.setZoneSample(0, mono.data(), (int) mono.size(), kRate);

    vital::Sample::Zone second;
    int index = s.addZone(second);
    auto left = dc(0.40f, 2205);
    auto right = dc(-0.40f, 2205);
    s.setZoneSample(index, left.data(), right.data(), (int) left.size(), kRate);

    json document = s.stateToJson();
    check("the stereo row is marked as stereo",
          document["zones"][0].count("samples_stereo") == 0
              && document["zones"][1].count("samples_stereo") == 1,
          "row 0 stereo field=" + num(document["zones"][0].count("samples_stereo"))
              + " row 1=" + num(document["zones"][1].count("samples_stereo")));

    vital::Sample loaded;
    loaded.jsonToState(document);
    if (loaded.zoneCount() == 2) {
      const float a = playing(loaded, 0, 1000);
      const float b = playing(loaded, 1, 1000);
      check("both rows come back at their own level", std::abs(a - 0.20f) < 0.02f
                                                          && std::abs(b - 0.40f) < 0.02f,
            "mono=" + num(a) + " stereo-left=" + num(b));
    }
    else
      check("both rows come back", false, "zoneCount=" + num(loaded.zoneCount()));
  }
  // ---------------------------------------------------------------------
  // C8 - a file can hold numbers the setters would refuse.
  // ---------------------------------------------------------------------
  void testClamps() {
    std::printf("\n--- C8  out-of-range numbers in the document ---\n");

    vital::Sample s;
    auto tone = dc(0.5f, 2205);
    s.setZoneSample(0, tone.data(), (int) tone.size(), kRate);
    vital::Sample::Zone second;
    int index = s.addZone(second);
    s.setZoneSample(index, tone.data(), (int) tone.size(), kRate);

    json document = s.stateToJson();

    // The table form.
    json table = document;
    table["low_key"] = -5;
    table["high_key"] = 300;
    table["root"] = 999;
    table["gain"] = -3.0f;
    table["edit"] = json{ { "curve_in", 9.0f }, { "curve_out", -9.0f }, { "level_db", -20.0f } };
    table["zones"] = json::array({ table, table });

    vital::Sample loaded;
    loaded.jsonToState(table);
    if (loaded.zoneCount() == 2) {
      const vital::Sample::Zone& z = loaded.zone(0);
      check("keys are clamped to the keyboard", z.low_key == 0 && z.high_key == 127,
            "low=" + num(z.low_key) + " high=" + num(z.high_key));
      check("root is clamped to the keyboard", z.root == 127, "root=" + num(z.root));
      check("a negative gain becomes zero, not a phase flip", std::abs(z.gain) < 1e-6f,
            "gain=" + num(z.gain));
      check("curves are clamped to the range the interface can draw",
            std::abs(z.edit.curve_in - vital::Sample::Edit::kMaxCurve) < 1e-6f
                && std::abs(z.edit.curve_out - vital::Sample::Edit::kMinCurve) < 1e-6f,
            "curve_in=" + num(z.edit.curve_in) + " curve_out=" + num(z.edit.curve_out));
    }
    else
      check("the clamped table loads", false, "zoneCount=" + num(loaded.zoneCount()));

    // The same numbers in the single-sample form, which is the one real Vital
    // hands us and therefore the one most likely to be odd.
    json single = document;
    single.erase("zones");
    single["low_key"] = -5;
    single["high_key"] = 300;
    single["gain"] = -3.0f;

    vital::Sample one;
    one.jsonToState(single);
    check("the single-sample form is clamped the same way",
          one.zoneCount() == 1 && one.zone(0).low_key == 0 && one.zone(0).high_key == 127
              && std::abs(one.zone(0).gain) < 1e-6f,
          "low=" + num(one.zone(0).low_key) + " high=" + num(one.zone(0).high_key)
              + " gain=" + num(one.zone(0).gain));
  }
}

int main() {
  std::printf("zone table format (M3)\n");

  testRoundTrip();
  testOldFormat();
  testOneZoneShape();
  testMirrorLoses();
  testBoundedRead();
  testTooManyZones();
  testStereoRow();
  testClamps();

  std::printf("\n%d checks, %d failed\n", checks, failures);
  std::printf("RESULT: %s\n", failures == 0 ? "PASS" : "FAIL");
  return failures == 0 ? 0 : 1;
}
