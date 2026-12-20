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
//   C11  a one-row document stays inline and leaves existing files alone;
//   C12  a missing or unreadable sidecar is an error, not silence - and the
//        document is left untouched when it happens;
//   C13  a WAV with extra chunks (what an editor writes) still reads;
//   C14  a shorter table reuses identical audio and leaves older presets readable;
//   C15  aborted saves roll back new files without touching the previous save;
//   C16  FXP references preserve distinct same-name tables and UTF-8 names.

#include "PresetAssets.h"
#include "FxpVitalFx.h"
#include "FxpExporter.h"
#include "WavetableExport.h"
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
                         .getChildFile ("erra_preset_assets_test-" + juce::Uuid().toString());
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
    check ("a zone file from an older preset survives", sidecar.getChildFile ("zone-7.wav").loadFileAsString() == "stale",
          num (countWavs (sidecar)) + " WAVs left");
    check ("a file of the user's that was not ours survives",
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

    check ("both documents reload without duplicate WAVs",
          countWavs (sidecar) == 5 && preset_assets::unfold (state, preset).isEmpty()
          && preset_assets::unfold (smaller, preset).isEmpty()
          && state == documentOf (five) && smaller == documentOf (two),
          num (countWavs (sidecar)) + " WAVs");
  }

  void testRollback (const juce::File& dir) {
    const auto preset = dir.getChildFile ("rollback.errasynth");
    const auto sidecar = preset_assets::sidecarFor (preset);
    vital::Sample sample;
    buildTwoZones (sample);
    const auto old = documentOf (sample);
    auto folded = old;
    preset_assets::externalise (folded, preset);
    const auto previous = folded.dump();
    preset.replaceWithData (previous.data(), previous.size());
    const auto guide = sidecar.getChildFile ("zone-guide.wav");
    guide.replaceWithText ("user audio");

    auto other = dc (-0.8f, 2205);
    sample.setZoneSample (0, other.data(), (int) other.size(), kRate);
    const auto changed = documentOf (sample);
    auto broken = changed;
    sampleOf (broken)["zones"][1].erase ("samples");
    const auto before = broken;
    check ("C15 malformed second row rolls back the first row",
           preset_assets::externalise (broken, preset).isNotEmpty() && broken == before
               && countWavs (sidecar) == 3, "no partial fold");

    {
      preset_assets::AssetWriter writer;
      auto update = changed;
      check ("a changed row is staged under a fresh name",
             preset_assets::externalise (update, preset, &writer).isEmpty()
                 && countWavs (sidecar) == 4, "one additional WAV");
      const auto bytes = update.dump();
      check ("a directory cannot be replaced by the main file",
             ! writer.publish (dir, bytes.data(), bytes.size()), "publication rejected");
    }
    check ("rollback preserves the previous document, audio and user files",
           countWavs (sidecar) == 3 && guide.loadFileAsString() == "user audio"
               && preset.loadFileAsString().toStdString() == previous
               && preset_assets::unfold (folded, preset).isEmpty() && folded == old,
           "old save intact");
    {
      preset_assets::AssetWriter writer;
      auto update = changed;
      const auto result = preset_assets::externalise (update, preset, &writer);
      const auto bytes = update.dump();
      check ("replacement publishes only after the new audio is ready",
             result.isEmpty() && writer.publish (preset, bytes.data(), bytes.size()),
             result.toStdString());
    }
    auto reload = json::parse (preset.loadFileAsString().toStdString());
    check ("the new preset loads and leaves the previous files intact",
           countWavs (sidecar) == 4 && preset_assets::unfold (reload, preset).isEmpty()
             && reload == changed, "new audio intact");
  }

  void testFxp (const juce::File& dir) {
    const auto name = juce::String::fromUTF8 (u8"\u540c\u540d\u6ce2\u8868");
    const auto target = dir.getChildFile (name + ".wav");
    const auto preset = dir.getChildFile (name + ".fxp");
    juce::File a, b, same;
    preset_assets::AssetWriter writer;
    juce::String error;
    vital::Wavetable left (1), right (1);
    left.getBuffer (0)[0] = 0.25f;
    right.getBuffer (0)[0] = -0.25f;
    auto hasAudio = [] (const juce::File& file, vital::Wavetable& table) {
      juce::MemoryBlock bytes;
      constexpr size_t frameBytes = errawt_export::kSerumFrameSize * sizeof (float);
      if (! file.loadFileAsData (bytes) || bytes.getSize() != 136 + frameBytes) return false;
      const auto* p = static_cast<const juce::uint8*> (bytes.getData());
      return std::memcmp (p, "RIFF", 4) == 0 && preset_assets::read32 (p + 4) == bytes.getSize() - 8
          && std::memcmp (p + 128, "data", 4) == 0 && preset_assets::read32 (p + 132) == frameBytes
          && std::memcmp (p + 136, table.getBuffer (0), frameBytes) == 0;
    };
    check ("C16 same-name tables share only identical audio",
           errawt_export::writeSerumTableWav (writer, target, left, a, error)
             && errawt_export::writeSerumTableWav (writer, target, right, b, error)
             && errawt_export::writeSerumTableWav (writer, target, left, same, error)
             && a == same && a != b && hasAudio (a, left) && hasAudio (b, right),
           "distinct A/B");
    vital2fxp::Input input;
    input.programName = "fixture";
    input.wavetableRefA = a.getFileName();
    input.wavetableRefB = b.getFileName();
    juce::MemoryBlock bytes;
    serum::Preset parsed;
    check ("Chinese table filenames survive FXP export and import",
           vital2fxp::build (input, bytes, error)
             && writer.publish (preset, bytes.getData(), bytes.getSize())
             && serum::parse (preset, parsed)
             && parsed.wtPathA == input.wavetableRefA && parsed.wtPathB == input.wavetableRefB,
           error.toStdString());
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
    testRollback (dir);
    testFxp (dir);
  }
  catch (const std::exception& e) {
    std::printf ("\nFAIL   threw: %s\n", e.what());
    ++failures;
  }

  std::printf ("\n%d checks, %d failed\n", checks, failures);
  std::printf ("RESULT: %s\n", failures == 0 ? "PASS" : "FAIL");
  dir.deleteRecursively();
  return failures == 0 ? 0 : 1;
}
