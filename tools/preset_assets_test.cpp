// Does a multi-zone preset fold into a sidecar folder, and unfold back?
//
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\preset_assets_test.ps1
//
// M3's container half. The rule is a count - one row is a preset, two or more is
// a sample library with its audio beside it - so the questions are:
//
//   C9   a two-row document folds: a folder appears, the audio moves into it,
//        and the document keeps a reference rather than a copy;
//   C10  unfolding gives back the same document, byte for byte, so the two
//        containers really are interchangeable;
//   C11  a one-row document does not fold, and a sidecar left over from when it
//        did is removed;
//   C12  a missing or unreadable sidecar is an error, not silence - and the
//        document is left untouched when it happens;
//   C13  a WAV with extra chunks (what an editor writes) still reads;
//   C14  re-saving a shorter table removes the rows that no longer exist.

#include "PresetAssets.h"
#include "sample_source.h"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

  constexpr int kRate = 44100;

  int failures = 0;
  int checks = 0;

  bool check (const char* what, bool ok, const std::string& detail) {
    ++checks;
    if (! ok)
      ++failures;
    std::printf ("%s   %s\n         %s\n", ok ? "PASS" : "FAIL", what, detail.c_str());
    // Flushed per line: this test is run with stdout redirected to a file, and
    // a crash would otherwise throw away every line written before it - which
    // is exactly the run where the output matters most.
    std::fflush (stdout);
    return ok;
  }

  std::string num (double v) {
    char buffer[64];
    std::snprintf (buffer, sizeof (buffer), "%g", v);
    return buffer;
  }

  std::vector<vital::mono_float> dc (float value, int length) {
    return std::vector<vital::mono_float> ((size_t) length, value);
  }

  // The document as the engine writes it, wrapped the way LoadSave wraps it.
  json documentOf (vital::Sample& s) {
    json state;
    state["settings"]["sample"] = s.stateToJson();
    return state;
  }

  json& sampleOf (json& state) { return state["settings"]["sample"]; }

  int zoneCount (const json& state) { return preset_assets::zoneCountOf (state); }

  int countWavs (const juce::File& dir) {
    if (! dir.isDirectory())
      return 0;
    juce::Array<juce::File> found;
    dir.findChildFiles (found, juce::File::findFiles, false, "*.wav");
    return found.size();
  }

  juce::File scratch() {
    juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile ("erra_preset_assets_test");
    dir.deleteRecursively();
    dir.createDirectory();
    return dir;
  }

  void buildTwoZones (vital::Sample& s) {
    auto a = dc (0.20f, 2205);
    s.setZoneSample (0, a.data(), (int) a.size(), kRate);
    s.setZoneRange (0, 0, 59);
    s.setZoneName (0, "low");

    vital::Sample::Zone second;
    int index = s.addZone (second);
    auto left = dc (0.40f, 1103);
    auto right = dc (-0.40f, 1103);
    s.setZoneSample (index, left.data(), right.data(), (int) left.size(), kRate);
    s.setZoneRange (index, 60, 127);
    s.setZoneName (index, "high");
    s.selectZone (0);
  }

  // ---------------------------------------------------------------------------
  void testFold (const juce::File& dir) {
    std::printf ("\n--- C9  a two-row preset folds ---\n");

    const juce::File preset = dir.getChildFile ("patch.errasynth");
    vital::Sample s;
    buildTwoZones (s);
    json state = documentOf (s);
    const json original = state;

    const juce::String why = preset_assets::externalise (state, preset);
    check ("folding reports no error", why.isEmpty(),
           why.isEmpty() ? "two rows folded" : why.toStdString());

    const juce::File sidecar = preset_assets::sidecarFor (preset);
    check ("a folder appeared beside the preset", sidecar.isDirectory(),
          sidecar.getFullPathName().toStdString());
    check ("it holds one WAV per row", countWavs (sidecar) == 2,
          num (countWavs (sidecar)) + " WAVs");

    check ("the document now points at files",
          preset_assets::hasExternalAssets (state), "file references present");

    json& sample = sampleOf (state);
    const std::string row0 = sample["zones"][0]["file"].is_string()
                                 ? sample["zones"][0]["file"].get<std::string>() : "";
    const std::string mirror = sample["file"].is_string()
                                   ? sample["file"].get<std::string>() : "";

    check ("no row keeps its audio inline any more",
          ! sample["zones"][0].count ("samples") && ! sample["zones"][1].count ("samples")
              && ! sample.count ("samples") && ! sample.count ("samples_stereo"),
          "samples fields=" + num (sample.count ("samples"))
              + " rows holding samples="
              + num (sample["zones"][0].count ("samples") + sample["zones"][1].count ("samples")));

    check ("the mirror names row 0's file, not a copy of it", ! row0.empty() && row0 == mirror,
          "mirror=" + mirror + "  row0=" + row0);

    // ---------------------------------------------------------------- C10 ----
    std::printf ("\n--- C10  unfolding gives the document back ---\n");

    json round = state;
    const juce::String back = preset_assets::unfold (round, preset);
    check ("unfolding reports no error", back.isEmpty(),
           back.isEmpty() ? "two rows inlined" : back.toStdString());
    check ("and the result is the document that was folded", round == original,
          round == original ? "identical"
                            : "differs (samples field count now "
                                  + num (sampleOf (round).count ("samples")) + ")");
  }

  // ---------------------------------------------------------------------------
  void testSingleZone (const juce::File& dir) {
    std::printf ("\n--- C11  a one-row preset stays a single file ---\n");

    const juce::File preset = dir.getChildFile ("single.errasynth");

    // Start from a folder left behind by an earlier, larger table.
    const juce::File sidecar = preset_assets::sidecarFor (preset);
    sidecar.createDirectory();
    sidecar.getChildFile ("zone-7.wav").replaceWithText ("stale");
    sidecar.getChildFile ("notes.txt").replaceWithText ("mine");

    vital::Sample s;
    auto tone = dc (0.30f, 2205);
    s.setZoneSample (0, tone.data(), (int) tone.size(), kRate);
    json state = documentOf (s);

    const juce::String why = preset_assets::externalise (state, preset);
    check ("a one-row document folds nothing", why.isEmpty() && ! preset_assets::hasExternalAssets (state),
          why.isEmpty() ? "stayed inline" : why.toStdString());
    check ("its stale zone files are gone", countWavs (sidecar) == 0,
          num (countWavs (sidecar)) + " WAVs left");
    check ("but a file of the user's that was not ours survives",
          sidecar.getChildFile ("notes.txt").existsAsFile(),
          "notes.txt " + std::string (sidecar.getChildFile ("notes.txt").existsAsFile()
                                          ? "kept" : "deleted"));
  }

  // ---------------------------------------------------------------------------
  void testMissing (const juce::File& dir) {
    std::printf ("\n--- C12  a missing or wrong sidecar is an error ---\n");

    const juce::File preset = dir.getChildFile ("broken.errasynth");
    vital::Sample s;
    buildTwoZones (s);
    json state = documentOf (s);
    preset_assets::externalise (state, preset);
    const json folded = state;

    // Delete one row's file.
    json& table = sampleOf (state);
    const std::string name = table["zones"][1]["file"].get<std::string>();
    preset.getParentDirectory().getChildFile (name).deleteFile();

    json round = state;
    const juce::String why = preset_assets::unfold (round, preset);
    check ("a missing file is reported, not skipped", why.contains ("missing"),
          why.toStdString());
    check ("and the document is handed back untouched", round == folded,
          round == folded ? "unchanged" : "was modified anyway");

    // A file that exists but is not the PCM we fold: 24-bit is the export
    // format, and a 24-bit file in a sidecar is a thing a user will do by hand.
    // Laid out by hand rather than via buildWav, because buildWav only makes
    // the one format this module accepts.
    const juce::File twentyFour = preset.getParentDirectory().getChildFile (name);
    std::vector<juce::uint8> bogus (44, 0);
    memcpy (bogus.data(), "RIFF", 4);            // 0   chunk id
    memcpy (bogus.data() + 8, "WAVE", 4);        // 8   form type
    memcpy (bogus.data() + 12, "fmt ", 4);       // 12  fmt chunk starts
    bogus[16] = 16;                              // 16  fmt body length
    bogus[20] = 1;                               // 20  format: PCM
    bogus[22] = 1;                               // 22  channels: mono
    bogus[34] = 24;                              // 34  bits per sample (body+14)
    memcpy (bogus.data() + 36, "data", 4);       // 36  data chunk, zero length
    twentyFour.replaceWithData (bogus.data(), bogus.size());

    json again = state;
    const juce::String second = preset_assets::unfold (again, preset);
    check ("a 24-bit WAV is refused with a reason", second.contains ("16-bit"),
          second.toStdString());
  }

  // ---------------------------------------------------------------------------
  void testChunked (const juce::File& dir) {
    std::printf ("\n--- C13  a WAV with extra chunks still reads ---\n");

    const juce::File preset = dir.getChildFile ("chunked.errasynth");
    vital::Sample s;
    buildTwoZones (s);
    json state = documentOf (s);
    const json original = state;
    preset_assets::externalise (state, preset);

    // Rebuild row 1's file with a LIST chunk in front of the audio, the way an
    // editor writes it.
    const std::string name = sampleOf (state)["zones"][1]["file"].get<std::string>();
    const juce::File file = preset.getParentDirectory().getChildFile (name);
    juce::MemoryBlock bytes;
    file.loadFileAsData (bytes);

    const juce::uint8* p = static_cast<const juce::uint8*> (bytes.getData());
    const size_t size = bytes.getSize();
    size_t at = 12;
    size_t dataAt = 0;
    while (at + 8 <= size) {
      const juce::uint32 length = preset_assets::read32 (p + at + 4);
      if (memcmp (p + at, "data", 4) == 0) {
        dataAt = at;
        break;
      }
      at += 8 + length + (length & 1);
    }

    std::vector<juce::uint8> rebuilt (p, p + dataAt);
    // "LIST" + 5 bytes + pad, to prove the word alignment is handled too.
    const char list[] = "LIST";
    rebuilt.insert (rebuilt.end(), (const juce::uint8*) list, (const juce::uint8*) list + 4);
    preset_assets::put32 (rebuilt, 5);
    for (int i = 0; i < 5; ++i)
      rebuilt.push_back ((juce::uint8) 'x');
    rebuilt.push_back (0);
    rebuilt.insert (rebuilt.end(), p + dataAt, p + size);

    // The RIFF size field describes the whole file, so it has to grow by the
    // chunk we just added (8 header bytes + 6 padded bytes).
    const juce::uint32 riffSize = preset_assets::read32 (rebuilt.data() + 4) + 14;
    for (int i = 0; i < 4; ++i)
      rebuilt[4 + i] = (juce::uint8) ((riffSize >> (8 * i)) & 0xff);

    file.replaceWithData (rebuilt.data(), rebuilt.size());

    json round = state;
    const juce::String why = preset_assets::unfold (round, preset);
    check ("a chunked WAV unfolds", why.isEmpty(), why.toStdString());
    check ("and gives back the same document", round == original,
          round == original ? "identical" : "differs");
  }

  // ---------------------------------------------------------------------------
  void testShrink (const juce::File& dir) {
    std::printf ("\n--- C14  re-saving a shorter table ---\n");

    const juce::File preset = dir.getChildFile ("shrink.errasynth");
    const juce::File sidecar = preset_assets::sidecarFor (preset);

    vital::Sample five;
    auto tone = dc (0.20f, 1103);
    five.setZoneSample (0, tone.data(), (int) tone.size(), kRate);
    for (int i = 1; i < 5; ++i) {
      vital::Sample::Zone zone;
      int index = five.addZone (zone);
      five.setZoneSample (index, tone.data(), (int) tone.size(), kRate);
    }
    json state = documentOf (five);
    preset_assets::externalise (state, preset);
    check ("five rows write five files", countWavs (sidecar) == 5,
          num (countWavs (sidecar)) + " WAVs");

    // The same preset, cut down to two rows. Written as a second *fresh*
    // document rather than by editing the folded one, because that is what the
    // engine always hands the saver: stateToString() reads the live bank, and
    // the live bank still holds PCM. A folded document is a thing on disk, not
    // a thing in the engine.
    vital::Sample two;
    two.setZoneSample (0, tone.data(), (int) tone.size(), kRate);
    vital::Sample::Zone second;
    two.setZoneSample (two.addZone (second), tone.data(), (int) tone.size(), kRate);
    json smaller = documentOf (two);
    preset_assets::externalise (smaller, preset);

    check ("two rows leave two files, the other three are removed",
          countWavs (sidecar) == 2, num (countWavs (sidecar)) + " WAVs");
  }
}

int main() {
  std::printf ("preset asset container (M3)\n");

  const juce::File dir = scratch();

  // A thrown json exception is a failure with a reason, not a crash: the point
  // of the run is to learn which check went wrong, and 0xC0000409 tells nobody
  // anything.
  try {
    testFold (dir);
    testSingleZone (dir);
    testMissing (dir);
    testChunked (dir);
    testShrink (dir);
  }
  catch (const std::exception& e) {
    std::printf ("\nFAIL   threw: %s\n", e.what());
    ++failures;
  }

  std::printf ("\n%d checks, %d failed\n", checks, failures);
  std::printf ("RESULT: %s\n", failures == 0 ? "PASS" : "FAIL");
  return failures == 0 ? 0 : 1;
}
