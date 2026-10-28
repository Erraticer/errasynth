/* Copyright 2013-2019 Matt Tytel
 *
 * vital is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * vital is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with vital.  If not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

#include <juce_core/juce_core.h>

#include "json/json.h"

// Same line every other header in this project writes: json/json.h only names
// the template, and the alias is per-header rather than global. Declaring it
// twice in one translation unit is a redeclaration of the same alias, which is
// legal, so this does not fight load_save.h or sample_source.h.
using json = nlohmann::json;

#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// OpenSynth fork patch. M3. Where a preset's samples live on disk.
//
// The rule is a count, not a size, and that is deliberate: a user can predict
// "one sample is a preset, two or more is a sample library" and cannot predict
// "24 MiB". So the same table produces the same container every time it is
// saved, whatever the samples happen to weigh.
//
// What it buys is the case the embedded form cannot serve at all: 20 zones of
// 5 s stereo is ~24 MiB of base64 inside the JSON, and a 128-zone table of 40 s
// samples would be a document no text editor and no preset browser should be
// asked to handle. What it costs is that a preset becomes two things on disk,
// which is why the save asks first (PresetBar::startSave) and why a missing
// sidecar is an error rather than silence.
//
// The sidecar holds 16-bit PCM because that is exactly what the embedded form
// holds: the two containers are the same bytes in a different place, so folding
// and unfolding a preset is a move and not a conversion. Nothing here touches
// float samples, and nothing here re-quantises.
namespace preset_assets {

  // Two rows is the first count that needs a container. One row is what every
  // preset was before zones existed, and it stays a plain single-sample
  // document - which is also the form real Vital reads out of a .vital.
  static constexpr int kFoldAtZones = 2;

  static constexpr const char* kFileKey = "file";
  static constexpr const char* kSidecarSuffix = "_samples";

  inline juce::File sidecarFor (const juce::File& preset) {
    return preset.getSiblingFile (preset.getFileNameWithoutExtension() + kSidecarSuffix);
  }

  inline const json* sampleOf (const json& state) {
    if (! state.is_object() || ! state.count ("settings"))
      return nullptr;
    const json& settings = state["settings"];
    if (! settings.is_object() || ! settings.count ("sample"))
      return nullptr;
    return &settings["sample"];
  }

  inline json* sampleOf (json& state) {
    if (! state.is_object() || ! state.count ("settings"))
      return nullptr;
    json& settings = state["settings"];
    if (! settings.is_object() || ! settings.count ("sample"))
      return nullptr;
    return &settings["sample"];
  }

  // Rows in the document's table, or 0 when it has none.
  inline int zoneCountOf (const json& state) {
    const json* sample = sampleOf (state);
    if (sample == nullptr || ! sample->is_object() || ! sample->count ("zones"))
      return 0;
    const json& zones = (*sample)["zones"];
    return zones.is_array() ? (int) zones.size() : 0;
  }

  // One node of the sample document that may hold audio: the top-level mirror or
  // one row of the table. Everything that walks them walks them through these
  // two, so "the mirror and the table are the same kind of thing" is a fact in
  // the code rather than a comment nobody re-reads.
  template <typename Fn>
  inline void forEachAudioNode (json& sample, Fn&& fn) {
    if (! sample.is_object())
      return;
    fn (sample);
    if (sample.count ("zones") && sample["zones"].is_array())
      for (json& zone : sample["zones"])
        fn (zone);
  }

  template <typename Fn>
  inline void forEachAudioNode (const json& sample, Fn&& fn) {
    if (! sample.is_object())
      return;
    fn (sample);
    if (sample.count ("zones") && sample["zones"].is_array())
      for (const json& zone : sample["zones"])
        fn (zone);
  }

  inline bool hasExternalAssets (const json& state) {
    const json* sample = sampleOf (state);
    if (sample == nullptr)
      return false;

    bool found = false;
    forEachAudioNode (*sample, [&found] (const json& node) {
      if (node.is_object() && node.count (kFileKey))
        found = true;
    });
    return found;
  }

  // ---------------------------------------------------------------- RIFF ----
  //
  // Written and read by hand rather than through juce::WavAudioFormat, for one
  // reason: the payload is already exactly the bytes a 16-bit WAV holds. Going
  // through an AudioFormatReader would turn int16 into float and back, and
  // "folding a preset and unfolding it gives the same document" would then be a
  // claim about rounding rather than a claim about equality. It also keeps this
  // header free of juce_audio_formats, which is what lets tools/preset_assets_test
  // compile it on its own.
  //
  // Same choice as Source/WavetableExport.h, and for a related reason: a format
  // this small is easier to be certain about than to negotiate with.

  inline void put16 (std::vector<juce::uint8>& out, juce::uint16 value) {
    out.push_back ((juce::uint8) (value & 0xff));
    out.push_back ((juce::uint8) (value >> 8));
  }

  inline void put32 (std::vector<juce::uint8>& out, juce::uint32 value) {
    for (int i = 0; i < 4; ++i)
      out.push_back ((juce::uint8) ((value >> (8 * i)) & 0xff));
  }

  inline void putTag (std::vector<juce::uint8>& out, const char* tag) {
    for (int i = 0; i < 4; ++i)
      out.push_back ((juce::uint8) tag[i]);
  }

  // `pcm` holds one channel's samples as little-endian int16; `right` is either
  // empty (mono) or the same length (stereo). Interleaved on the way out,
  // because that is what a WAV is.
  inline std::vector<juce::uint8> buildWav (const std::vector<juce::uint8>& left,
                                            const std::vector<juce::uint8>& right,
                                            int sampleRate) {
    const int channels = right.empty() ? 1 : 2;
    const int frames = (int) (left.size() / 2);
    const juce::uint32 dataBytes = (juce::uint32) (frames * channels * 2);

    std::vector<juce::uint8> out;
    out.reserve (44 + dataBytes);

    putTag (out, "RIFF");
    put32 (out, 36 + dataBytes);
    putTag (out, "WAVE");
    putTag (out, "fmt ");
    put32 (out, 16);                                   // PCM header size
    put16 (out, 1);                                    // format: PCM
    put16 (out, (juce::uint16) channels);
    put32 (out, (juce::uint32) sampleRate);
    put32 (out, (juce::uint32) (sampleRate * channels * 2));   // byte rate
    put16 (out, (juce::uint16) (channels * 2));                // block align
    put16 (out, 16);                                   // bits per sample
    putTag (out, "data");
    put32 (out, dataBytes);

    for (int i = 0; i < frames; ++i) {
      out.push_back (left[i * 2]);
      out.push_back (left[i * 2 + 1]);
      if (channels == 2) {
        out.push_back (right[i * 2]);
        out.push_back (right[i * 2 + 1]);
      }
    }

    return out;
  }

  inline juce::uint32 read32 (const juce::uint8* p) {
    return (juce::uint32) p[0] | ((juce::uint32) p[1] << 8)
           | ((juce::uint32) p[2] << 16) | ((juce::uint32) p[3] << 24);
  }

  inline juce::uint16 read16 (const juce::uint8* p) {
    return (juce::uint16) ((juce::uint16) p[0] | ((juce::uint16) p[1] << 8));
  }

  // Walks the chunks rather than assuming the header is exactly 44 bytes: a WAV
  // written by an editor (or by Audition, which this project uses) carries LIST
  // and fact chunks, and "bit 44 onward is the audio" is the kind of assumption
  // that works until someone opens the file.
  inline bool parseWav (const void* bytes, size_t size,
                        std::vector<juce::uint8>& left, std::vector<juce::uint8>& right,
                        int& sampleRate, juce::String& whyNot) {
    if (size < 44) {
      whyNot = "not a WAV (too short)";
      return false;
    }

    const juce::uint8* data = static_cast<const juce::uint8*> (bytes);
    if (memcmp (data, "RIFF", 4) != 0 || memcmp (data + 8, "WAVE", 4) != 0) {
      whyNot = "not a WAV (no RIFF/WAVE)";
      return false;
    }

    int channels = 0, bits = 0;
    sampleRate = 0;
    const juce::uint8* audio = nullptr;
    juce::uint32 audioBytes = 0;

    size_t at = 12;
    while (at + 8 <= size) {
      const juce::uint32 length = read32 (data + at + 4);
      const juce::uint8* body = data + at + 8;

      if (memcmp (data + at, "fmt ", 4) == 0 && length >= 16) {
        channels = read16 (body + 2);
        sampleRate = (int) read32 (body + 4);
        bits = read16 (body + 14);
      }
      else if (memcmp (data + at, "data", 4) == 0) {
        audio = body;
        audioBytes = (juce::uint32) std::min<size_t> (length, size - (at + 8));
      }

      // Chunks are word aligned; an odd length is followed by a pad byte.
      at += 8 + length + (length & 1);
    }

    if (audio == nullptr) {
      whyNot = "no data chunk";
      return false;
    }
    if (bits != 16 || (channels != 1 && channels != 2)) {
      whyNot = "only 16-bit mono or stereo WAVs can be folded in";
      return false;
    }

    const int frames = (int) (audioBytes / (size_t) (channels * 2));
    left.assign ((size_t) frames * 2, 0);
    if (channels == 2)
      right.assign ((size_t) frames * 2, 0);

    for (int i = 0; i < frames; ++i) {
      left[(size_t) i * 2] = audio[(size_t) i * channels * 2];
      left[(size_t) i * 2 + 1] = audio[(size_t) i * channels * 2 + 1];
      if (channels == 2) {
        right[(size_t) i * 2] = audio[(size_t) i * channels * 2 + 2];
        right[(size_t) i * 2 + 1] = audio[(size_t) i * channels * 2 + 3];
      }
    }

    return true;
  }

  // ------------------------------------------------------------ base64 ----

  inline std::vector<juce::uint8> decodeBase64 (const json& node) {
    if (! node.is_string())
      return {};

    const juce::String text = juce::String::fromUTF8 (node.get<std::string>().c_str());
    juce::MemoryOutputStream decoded ((size_t) text.length() * 3 / 4 + 8);
    if (! juce::Base64::convertFromBase64 (decoded, text))
      return {};

    std::vector<juce::uint8> bytes ((size_t) decoded.getDataSize());
    if (! bytes.empty())
      memcpy (bytes.data(), decoded.getData(), bytes.size());
    return bytes;
  }

  inline std::string encodeBase64 (const std::vector<juce::uint8>& bytes) {
    if (bytes.empty())
      return {};
    return juce::Base64::toBase64 (bytes.data(), (size_t) bytes.size()).toStdString();
  }

  // ------------------------------------------------------------- folding ----

  // Every file this module writes is named zone-<n>.wav, and nothing else in the
  // sidecar is ever removed. That is the whole safety argument for the cleanup
  // below: a user who keeps their own notes in there keeps them.
  inline bool isOurs (const juce::File& f) {
    return f.getFileName().startsWith ("zone-") && f.hasFileExtension ("wav");
  }

  inline void removeZoneFiles (const juce::File& dir) {
    if (! dir.isDirectory())
      return;
    juce::Array<juce::File> stale;
    dir.findChildFiles (stale, juce::File::findFiles, false, "zone-*.wav");
    for (const juce::File& f : stale)
      if (isOurs (f))
        f.deleteFile();
  }

  // Two callers, two different intents, which is why this is not one function:
  // fold() is about to write into the folder and must not have it disappear
  // under it, while "this preset no longer needs a container" wants the folder
  // gone. The first version of this file conflated them and deleted the folder
  // it had just created - the symptom was every fold reporting "cannot write
  // zone-0.wav" on an empty directory.
  inline void discardSidecar (const juce::File& dir) {
    removeZoneFiles (dir);
    if (dir.isDirectory() && dir.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 0)
      dir.deleteRecursively();
  }

  // Moves every row's PCM out of `state` and into `preset`'s sidecar, leaving a
  // relative reference behind. Returns an empty string on success, or what went
  // wrong - in which case `state` may be half rewritten and the caller must not
  // write it (externalise() below is the one that owns that promise).
  inline juce::String fold (json& state, const juce::File& preset) {
    json* sample = sampleOf (state);
    if (sample == nullptr || ! (*sample).is_object() || ! (*sample).count ("zones"))
      return "no zone table to fold";

    const juce::File dir = sidecarFor (preset);
    if (! dir.isDirectory() && ! dir.createDirectory())
      return "cannot create " + dir.getFullPathName();

    removeZoneFiles (dir);

    const juce::String relativeDir = dir.getFileName();
    std::map<int, juce::String> fileNameByRow;

    int row = 0;
    for (json& zone : (*sample)["zones"]) {
      if (! zone.is_object() || ! zone.count ("samples"))
        return "row " + juce::String (row) + " carries no audio";

      const std::vector<juce::uint8> left = decodeBase64 (zone["samples"]);
      const std::vector<juce::uint8> right = zone.count ("samples_stereo")
                                                 ? decodeBase64 (zone["samples_stereo"])
                                                 : std::vector<juce::uint8>();
      if (left.empty())
        return "row " + juce::String (row) + " has unreadable audio";

      const int sampleRate = zone.count ("sample_rate") ? (int) zone["sample_rate"] : 44100;
      const std::vector<juce::uint8> wav = buildWav (left, right, sampleRate);

      const juce::String name = "zone-" + juce::String (row) + ".wav";
      const juce::File file = dir.getChildFile (name);
      if (! file.replaceWithData (wav.data(), wav.size()))
        return "cannot write " + file.getFullPathName();

      fileNameByRow[row] = relativeDir + "/" + name;

      zone.erase ("samples");
      zone.erase ("samples_stereo");
      zone[kFileKey] = fileNameByRow[row].toStdString();
      ++row;
    }

    // The top-level block is row 0 written for readers that predate the table,
    // so it points at row 0's file rather than at a copy of it. Writing a second
    // file with the same bytes would be the same audio twice - and the two
    // would be free to drift apart the first time anyone edited one.
    if (fileNameByRow.count (0)) {
      (*sample).erase ("samples");
      (*sample).erase ("samples_stereo");
      (*sample)[kFileKey] = fileNameByRow[0].toStdString();
    }

    return {};
  }

  // The reverse of fold(), plus the promise fold() does not make: on failure
  // `state` is left exactly as it was, because a half-inlined document would be
  // handed to the engine as a smaller preset rather than as an error.
  inline juce::String unfold (json& state, const juce::File& preset) {
    json* sample = sampleOf (state);
    if (sample == nullptr)
      return {};

    json working = *sample;
    juce::String failure;

    forEachAudioNode (working, [&] (json& node) {
      if (! failure.isEmpty() || ! node.is_object() || ! node.count (kFileKey))
        return;

      const juce::String relative = juce::String::fromUTF8 (
          node[kFileKey].is_string() ? node[kFileKey].get<std::string>().c_str() : "");
      if (relative.isEmpty()) {
        failure = "a row names no file";
        return;
      }

      const juce::File file = preset.getParentDirectory().getChildFile (relative);
      if (! file.existsAsFile()) {
        failure = "missing " + file.getFullPathName();
        return;
      }

      juce::MemoryBlock bytes;
      if (! file.loadFileAsData (bytes)) {
        failure = "cannot read " + file.getFullPathName();
        return;
      }

      std::vector<juce::uint8> left, right;
      int sampleRate = 44100;
      juce::String whyNot;
      if (! parseWav (bytes.getData(), bytes.getSize(), left, right, sampleRate, whyNot)) {
        failure = file.getFileName() + ": " + whyNot;
        return;
      }

      node.erase (kFileKey);
      node["samples"] = encodeBase64 (left);
      if (! right.empty())
        node["samples_stereo"] = encodeBase64 (right);
      // The file's own rate wins over whatever the document claims: the WAV is
      // the audio, and a preset that says 44100 while the file says 48000 would
      // otherwise be played at the wrong speed.
      node["sample_rate"] = sampleRate;
      node["length"] = (int) (left.size() / 2);
    });

    if (failure.isEmpty())
      *sample = working;

    return failure;
  }

  // Fold if the document warrants a container, otherwise make sure no stale
  // sidecar is left claiming to be this preset's audio. Returns an error string
  // or empty; on error the caller writes the document unfolded, which is always
  // a valid document - large, but valid.
  inline juce::String externalise (json& state, const juce::File& preset) {
    if (zoneCountOf (state) < kFoldAtZones) {
      discardSidecar (sidecarFor (preset));
      return {};
    }

    json working = state;
    juce::String why = fold (working, preset);
    if (why.isEmpty())
      state = std::move (working);
    else
      discardSidecar (sidecarFor (preset));

    return why;
  }
}
