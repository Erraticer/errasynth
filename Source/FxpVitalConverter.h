#pragma once
// FxpVitalConverter: converts a parsed Serum .fxp into a Vital engine JSON state,
// directly loadable via SynthBase::loadFromJson. Option A of the roadmap:
// "import Serum presets inside the plugin".
//
// Conversion formulas ported from serum2vital (GPLv3, Ben Tesser) - env_time,
// cutoff_hz and sub-level calibration are their measured values.
// Coverage v1: osc A/B (wavetable embedded, level/transpose/tune/pan/unison/
// wave_frame/on), amp envelope, sub -> osc 3, filter 1, master routing.
// Not yet: FX mapping, LFO shapes, warp modes, mod matrix (phase 2).

#include <algorithm>
#include "FxpImporter.h"
#include "SerumTables.h"
#include "FxpVitalFilter.h"
#include "FxpVitalFx.h"
#include "json/json.h"
#include <juce_core/juce_core.h>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include <map>
#include <set>

namespace fxp2vital
{
    using json = nlohmann::json;

    inline float p(const std::map<int, float>& m, int idx, float def = 0.0f)
    {
        auto it = m.find(idx);
        return it == m.end() ? def : it->second;
    }

    // ---- name lookups over the generated serum tables ----------------------
    template <size_t N>
    inline std::string tableGet(const char* const (&t)[N][2], const std::string& key)
    {
        for (size_t i = 0; i < N; ++i)
            if (key == t[i][0]) return t[i][1];
        return std::string();
    }

    // normalised 0..1 value of a named Serum parameter (factory default if absent)
    inline float raw(const std::map<int, float>& P, const char* name)
    {
        const int i = serum_tables::paramIndex(name);
        if (i < 0) return 0.0f;
        auto it = P.find(i);
        return it == P.end() ? serum::normalisedDefault(i) : it->second;
    }

    // same value in the units Serum displays (matches serum_params.denormalise)
    inline float disp(const std::map<int, float>& P, const char* name)
    {
        const int i = serum_tables::paramIndex(name);
        if (i < 0) return 0.0f;
        const auto& r = serum_tables::kParamRanges[i];
        return r.lo + (r.hi - r.lo) * raw(P, name);
    }

    // std::string overloads (parameter names are built at run time for LFOs/envs)
    inline float raw(const std::map<int, float>& P, const std::string& name)
    {
        return raw(P, name.c_str());
    }
    inline float disp(const std::map<int, float>& P, const std::string& name)
    {
        return disp(P, name.c_str());
    }

    // ---- LFO ---------------------------------------------------------------
    constexpr int kMaxLfoPoints = 100;   // vital's LineGenerator::kMaxPoints

    inline int rateStep(float normalised)
    {
        const float n = juce::jlimit(0.0f, 1.0f, normalised);
        return (int)std::lround(n * 228.0f);
    }

    inline std::string lfoDivision(int step)
    {
        const size_t n = sizeof(serum_tables::kLfoBpmRuns) / sizeof(serum_tables::kLfoBpmRuns[0]);
        for (size_t i = 0; i < n; ++i)
            if (step >= serum_tables::kLfoBpmRuns[i].lo && step <= serum_tables::kLfoBpmRuns[i].hi)
                return serum_tables::kLfoBpmRuns[i].text;
        return n ? serum_tables::kLfoBpmRuns[n - 1].text : std::string("1/4");
    }

    inline int divisionToTempo(const std::string& division)
    {
        const std::string s = tableGet(serum_tables::kVitalTempo, division);
        return s.empty() ? 8 : std::atoi(s.c_str());
    }

    inline float log2Hz(float hz, float lo)
    {
        return std::log2(std::max(hz, lo));
    }

    // Serum LFO shape -> vital LineGenerator object.  Vital stores points as a
    // flat [x0,y0,x1,y1,...] list with y = 0 at the top and one power per point
    // (0 = straight segment).  `invertY` flips the stored y for a format whose
    // axis points the other way, `closeLoop` replaces the last point's value
    // with the first, `powerSign` flips the segment curvature.
    //
    // Serum 1: no inversion and the loop closes (settled by rendering
    // LFO-to-level routings through the plugin).  Serum 2 passes the reference's
    // own defaults, which *do* invert and do *not* close the loop.
    inline json lfoToVital(const serum::LfoRaw& s, const std::string& name,
                           bool invertY = false, bool closeLoop = true, float powerSign = 1.0f)
    {
        json lfo;
        if (!s.valid())
        {
            // vital's own default triangle, named the way its writer names it
            lfo["name"] = "Triangle";
            lfo["num_points"] = 3;
            lfo["points"] = json::array({ 0.0, 1.0, 0.5, 0.0, 1.0, 1.0 });
            lfo["powers"] = json::array({ 0.0, 0.0, 0.0 });
            lfo["smooth"] = false;
            return lfo;
        }
        lfo["name"] = name;

        size_t n = s.xs.size();
        bool truncated = false;
        if (n > (size_t)kMaxLfoPoints) { n = (size_t)kMaxLfoPoints; truncated = true; }

        std::vector<double> xs(s.xs.begin(), s.xs.begin() + (ptrdiff_t)n);
        std::vector<double> ys(s.ys.begin(), s.ys.begin() + (ptrdiff_t)n);
        if (truncated) xs[n - 1] = 1.0;   // keep the cycle spanning the full phase

        // an editor that ties the two ends together
        if (closeLoop && n >= 3)
        {
            std::vector<double> closed(ys.begin(), ys.end() - 1);
            closed.push_back(ys[0]);
            double lo = closed[0], hi = closed[0];
            for (double v : closed) { lo = std::min(lo, v); hi = std::max(hi, v); }
            // a flat curve collapses vital's voice, so never produce one
            if (hi - lo > 1e-3) ys = closed;
        }

        json points = json::array();
        for (size_t i = 0; i < n; ++i)
        {
            points.push_back(juce::jlimit(0.0, 1.0, xs[i]));
            points.push_back(juce::jlimit(0.0, 1.0, invertY ? (1.0 - ys[i]) : ys[i]));
        }
        json powers = json::array();
        for (size_t i = 0; i < n; ++i)
        {
            const double curve = i < s.curves.size() ? s.curves[i] : 0.5;
            powers.push_back(juce::jlimit(-20.0, 20.0,
                (double)powerSign * (curve - 0.5) * 2.0 * (double)serum_tables::kLfoPowerScale));
        }

        lfo["num_points"] = (int)n;
        lfo["points"] = points;
        lfo["powers"] = powers;
        lfo["smooth"] = false;
        return lfo;
    }

    // serum2vital measured formulas -------------------------------------------------
    inline float envTime(float normalised, float maximum = 2.37842f)
    {
        float n = juce::jlimit(0.0f, 1.0f, normalised);
        return juce::jlimit(0.0f, maximum, 2.37842f * std::pow(n, 1.25f));
    }
    inline float cutoffHz(float n) { return 8.0f * std::pow(22050.0f / 8.0f, n); }
    inline float hzToNote(float hz) { return 69.0f + 12.0f * std::log2(juce::jmax(hz, 1e-6f) / 440.0f); }
    inline float serumCutoffToNote(float n) { return hzToNote(cutoffHz(n)); }

    inline std::string b64(const float* data, int numFloats)
    {
        juce::String s = juce::Base64::toBase64(data, (int)(numFloats * sizeof(float)));
        return s.toStdString();
    }

    // Build a vital wavetable JSON object from a .wav file (2048-sample frames).
    inline bool wavetableToJson(const juce::File& wav, const juce::String& name, json& out)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r(fm.createReaderFor(wav));
        if (r == nullptr) return false;

        constexpr int kFrame = 2048;
        juce::int64 total = r->lengthInSamples;
        if (total < kFrame) return false;
        int frames = (int)std::min<juce::int64>(total / kFrame, 256);

        json keyframes = json::array();
        std::vector<float> frame(kFrame);
        for (int i = 0; i < frames; ++i)
        {
            float* ch[1] = { frame.data() };
            r->read(&ch[0], 1, (juce::int64)i * kFrame, kFrame);
            json kf;
            kf["position"] = frames > 1 ? (int)std::round(i * 255.0 / (frames - 1)) : 0;
            kf["wave_data"] = b64(frame.data(), kFrame);
            kf["interpolation"] = 1;
            keyframes.push_back(kf);
        }

        json component;
        component["type"] = "Wave Source";
        component["keyframes"] = keyframes;
        component["interpolation"] = 1;
        component["interpolation_style"] = 1;

        json groups = json::array();
        groups.push_back(json{ { "components", json::array({ component }) } });

        out["name"] = name.toStdString();
        out["author"] = "";
        // A *string* at least "0.7.7", or WavetableCreator::updateJson walks its
        // migration path: below 0.3.3 it reads `type` as an integer index, which
        // throws on our "Wave Source" string and makes the whole preset fail to
        // load. Numeric versions throw too, one step earlier.
        out["version"] = "99999.9.9";
        out["full_normalize"] = false;
        out["remove_all_dc"] = false;
        out["groups"] = groups;
        return true;
    }

    // A single-frame sine, used for any slot with no usable external reference.
    // Vital's loadWavetables only overwrites the creators it is handed, so a
    // preset that ships no tables at all would otherwise inherit whatever the
    // previously loaded preset left behind. Filling all slots keeps the indices
    // meaningful and the result reproducible.
    inline json defaultWavetable(const char* name)
    {
        constexpr int kFrame = 2048;
        std::vector<float> frame((size_t)kFrame);
        for (int i = 0; i < kFrame; ++i)
            frame[(size_t)i] = (float)std::sin(2.0 * juce::MathConstants<double>::pi * i / kFrame);

        json keyframe;
        keyframe["position"] = 0;
        keyframe["wave_data"] = b64(frame.data(), kFrame);
        keyframe["interpolation"] = 1;

        json component;
        component["type"] = "Wave Source";
        component["keyframes"] = json::array({ keyframe });
        component["interpolation"] = 1;

        json group;
        group["components"] = json::array({ component });

        json out;
        out["name"] = name;
        out["author"] = "";
        out["version"] = "99999.9.9";
        out["full_normalize"] = false;
        out["remove_all_dc"] = false;
        out["groups"] = json::array({ group });
        return out;
    }

    // Vital's Sample::jsonToState reads name/length/sample_rate/samples and decodes
    // `samples` as base64 *int16* PCM (mono, with an optional samples_stereo half).
    inline bool sampleReaderToJson(juce::AudioFormatReader& reader, const juce::String& name, json& out)
    {
        // samples are inlined as PCM, so a huge file would bloat the state
        const int total = (int)std::min<juce::int64>(reader.lengthInSamples, 1 << 22);
        if (total <= 0) return false;

        juce::AudioBuffer<float> buf(juce::jmax(1, (int)reader.numChannels), total);
        if (!reader.read(&buf, 0, total, 0, true, true)) return false;

        auto encode = [&](int channel)
        {
            const float* src = buf.getReadPointer(juce::jmin(channel, buf.getNumChannels() - 1));
            std::vector<juce::int16> pcm((size_t)total);
            for (int i = 0; i < total; ++i)
                pcm[(size_t)i] = (juce::int16)juce::jlimit(-32767, 32767,
                                      (int)std::lround((double)src[i] * 32767.0));
            return juce::Base64::toBase64(pcm.data(),
                                          (int)(pcm.size() * sizeof(juce::int16))).toStdString();
        };

        out["name"] = name.toStdString();
        out["length"] = total;
        out["sample_rate"] = (int)reader.sampleRate;
        out["samples"] = encode(0);
        if (buf.getNumChannels() > 1)
            out["samples_stereo"] = encode(1);
        return true;
    }

    inline bool sampleToJson(const juce::File& wav, const juce::String& name, json& out)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader(fm.createReaderFor(wav));
        return reader && sampleReaderToJson(*reader, name, out);
    }

    // A preset stores a *reference* to an external .wav, and writes it the way the
    // authoring machine saw it: "/Analog/4088.wav", "\Analog\Basic Shapes.wav",
    // "Organics/AC hum1.wav", or a full "C:\Users\someone\...\Noises\X.wav" left
    // over from another box. Wavetable slots resolve under Tables/, the noise slot
    // under Noises/. Normalise the string, then walk down a fallback ladder - the
    // point being that Serum behaves the same way, looking the file up rather than
    // requiring the reference to be exactly right:
    //   1. the reference as written
    //   2. the tail after the library's own name, for foreign absolute paths
    //   3. the trailing "category/name.wav", dropping any folder chain before it
    //   4. the bare file name anywhere below the expected library
    //   5. the bare file name in the *other* library, in case the reference points
    //      at the wrong one (users drop tables into Noises and vice versa)
    //
    // The two libraries prefix their references differently, so the prefix list is
    // per-library rather than shared.  Measured over the Serum 2 pack (1313 table
    // refs, 531 noise refs): 958 table refs carry their own "S2 Tables/" segment
    // and the rest are relative to Tables/ directly, while noise refs start with
    // their own subfolder ("S2 Noises/", "Organics/", "Analog/") and never with a
    // table prefix.  Trying "S2 Tables/" on a noise reference could only ever
    // match a table file, which is the wrong library.
    /// Per-library folder prefixes, tried between rung 1 and rung 2 of the ladder.
    struct Prefixes
    {
        juce::StringArray tables, noises;
        static Prefixes tablesOnly(juce::StringArray p)
        {
            Prefixes r; r.tables = std::move(p); return r;
        }
    };

    /// A reference whose file name matched more than one file inside one root.
    /// Reported with this prefix rather than as "not found": the file is here,
    /// the importer just refuses to pick between the candidates. See
    /// RefResolver::index for why picking is the worse outcome.
    inline constexpr const char* kAmbiguousPrefix = "ambiguous: ";

    /// The wav roots a preset library is resolved against: where it keeps its own
    /// tables and samples, and the sibling library to fall back on when it does
    /// not ship the file.
    ///
    /// Serum 2 is why the fallback exists.  Its noise samples are not under a
    /// `Noises` folder at the pack root - they sit in
    /// `Samples/Factory Non-Tonal/Noises`, as .flac, and the Serum 1 library holds
    /// the ones it does not ship.  So the Serum 2 import points `noises` there and
    /// `fallbackNoises` at the Serum 1 `Noises` folder.
    struct LibraryRoots
    {
        juce::File tables, noises;
        juce::File fallbackTables, fallbackNoises;
        /// Upper bound for a reference that walks upwards with "..".  Empty means
        /// "never step above the root itself", which is what the Serum 1 path
        /// wants: its references are already library-relative.
        juce::File boundary;
    };

    class RefResolver
    {
    public:
        /// `fallbackTables` / `fallbackNoises` are a second pair of roots searched
        /// by basename once this library's own ladder is exhausted.  A missing root
        /// is simply not indexed, so passing {} costs nothing.
        ///
        /// `boundary` caps how far a ".." in a reference may climb.  Empty means
        /// the root itself is the cap.
        RefResolver(const juce::File& tablesRoot, const juce::File& noisesRoot,
                    Prefixes subfolders = {},
                    const juce::File& fallbackTables = {},
                    const juce::File& fallbackNoises = {},
                    const juce::File& boundary = {})
            : tables(tablesRoot), noises(noisesRoot),
              prefixTables(std::move(subfolders.tables)),
              prefixNoises(std::move(subfolders.noises)),
              fbTables(fallbackTables), fbNoises(fallbackNoises), limit(boundary)
        {
            index(tables, tablesByName, tablesAmb);
            index(noises, noisesByName, noisesAmb);
            index(fbTables, fbTablesByName, fbTablesAmb);
            index(fbNoises, fbNoisesByName, fbNoisesAmb);
        }

        RefResolver(const LibraryRoots& roots, Prefixes subfolders = {})
            : RefResolver(roots.tables, roots.noises, std::move(subfolders),
                          roots.fallbackTables, roots.fallbackNoises, roots.boundary)
        {
        }

        /// `ambiguous`, when given, is set to true if the lookup failed because
        /// the name matched more than one file instead of matching none.
        juce::File find(const juce::String& ref, bool wantNoise,
                        bool* ambiguous = nullptr) const
        {
            const juce::File& root = wantNoise ? noises : tables;
            const juce::String rel = normalise(ref);   // ".." kept, "." dropped
            if (rel.isEmpty()) return {};

            // The pre-".." reading of the same reference: segments deleted rather
            // than walked. Serum 1 references were written by hand and always
            // resolved this way, so it stays as a rung instead of being replaced.
            const juce::String flat = flatten(rel);

            // the basename, in its original case, for the indexed rungs
            const juce::String base = rel.fromLastOccurrenceOf("/", false, false);
            const juce::String baseLower = base.toLowerCase();

            if (root.isDirectory())
            {
                // 1. the reference taken literally, ".." walking one level at a
                //    time and stopping at the library boundary. Serum 2's noise
                //    references are relative to the noise browser's own root, so
                //    "../Drum/Snare/x.flac" has to climb before it descends.
                {
                    const juce::File f = walk(root, rel, limit);
                    if (f != juce::File() && f.existsAsFile()) return f;
                }

                // 2. the same reference with its ".." segments removed
                if (flat != rel && flat.isNotEmpty())
                {
                    const juce::File f = root.getChildFile(flat);
                    if (f.existsAsFile()) return f;
                }

                // 3. the library's own subfolder put back in front
                for (const auto& pfx : (wantNoise ? prefixNoises : prefixTables))
                {
                    const juce::File f = root.getChildFile(pfx + flat);
                    if (f.existsAsFile()) return f;
                }

                // 4. the tail after the library's own folder name
                const juce::String marker = wantNoise ? "noises/" : "tables/";
                const int mk = flat.toLowerCase().indexOf(marker);
                if (mk >= 0)
                {
                    const juce::File f = root.getChildFile(flat.substring(mk + marker.length()));
                    if (f.existsAsFile()) return f;
                }

                // 5. the trailing "category/name.wav"
                const int slash = flat.lastIndexOfChar('/');
                if (slash > 0)
                {
                    const int prev = flat.substring(0, slash).lastIndexOfChar('/');
                    const juce::File f = root.getChildFile(flat.substring(prev + 1));
                    if (f.existsAsFile()) return f;
                }
            }

            // A name that appears twice inside one tree cannot pick between the
            // two files, and every rung below would only guess with less
            // information. A preset playing the wrong table is broken in a way
            // nobody can trace back to the import; a missing one gets reported.
            auto stops = [&](const std::set<juce::String>& amb) -> bool
            {
                if (amb.count(baseLower) == 0) return false;
                if (ambiguous != nullptr) *ambiguous = true;
                return true;
            };

            const auto& own = wantNoise ? noisesByName : tablesByName;
            auto it = own.find(baseLower);
            if (it != own.end()) return it->second;
            if (stops(wantNoise ? noisesAmb : tablesAmb)) return {};

            // A table can legitimately sit under Noises and the reverse (Serum
            // 1's own folders mix them), so try the sibling index too.
            const auto& other = wantNoise ? tablesByName : noisesByName;
            it = other.find(baseLower);
            if (it != other.end()) return it->second;
            if (stops(wantNoise ? tablesAmb : noisesAmb)) return {};

            // Last resort: the other library's roots, by basename.
            const juce::File& fbRoot = wantNoise ? fbNoises : fbTables;
            if (fbRoot.isDirectory())
            {
                const juce::File direct = fbRoot.getChildFile(flat);
                if (direct.existsAsFile()) return direct;
            }
            const auto& fbOwn = wantNoise ? fbNoisesByName : fbTablesByName;
            it = fbOwn.find(baseLower);
            if (it != fbOwn.end()) return it->second;
            if (stops(wantNoise ? fbNoisesAmb : fbTablesAmb)) return {};

            const auto& fbOther = wantNoise ? fbTablesByName : fbNoisesByName;
            it = fbOther.find(baseLower);
            if (it != fbOther.end()) return it->second;
            stops(wantNoise ? fbTablesAmb : fbNoisesAmb);
            return {};
        }

        /// Backslashes to slashes, drive letter dropped, empty and "." segments
        /// gone. ".." is *kept*: Serum 2's noise references are relative to the
        /// noise browser root and climb out of it ("../Drum/Snare/x.flac"), so
        /// deleting them pointed every such reference at the wrong file.
        static juce::String normalise(const juce::String& ref)
        {
            juce::String r = ref.replaceCharacter('\\', '/').trim();
            if (r.length() > 1 && r[1] == ':') r = r.substring(2);        // strip "C:"

            juce::StringArray parts;
            parts.addTokens(r.trimCharactersAtStart("/ "), "/", "");
            parts.removeEmptyStrings();
            parts.removeString(".");
            return parts.joinIntoString("/");
        }

        /// The reference with every ".." segment deleted - how Serum 1 references
        /// were always read, kept as its own rung.
        static juce::String flatten(const juce::String& rel)
        {
            juce::StringArray parts;
            parts.addTokens(rel, "/", "");
            parts.removeEmptyStrings();
            parts.removeString("..");
            parts.removeString(".");
            return parts.joinIntoString("/");
        }

        /// Walks `rel` down from `base`, applying each ".." as one level up. Stops
        /// the moment that would leave `limit` (or, with no limit, the root), so a
        /// hand-written reference can never read a file outside the library.
        /// Returns {} when the walk is refused.
        static juce::File walk(const juce::File& base, const juce::String& rel,
                               const juce::File& limit)
        {
            const juce::File cap = limit == juce::File() ? base : limit;
            juce::File cur = base;

            for (const auto& seg : juce::StringArray::fromTokens(rel, "/", ""))
            {
                if (seg.isEmpty() || seg == ".") continue;

                if (seg == "..")
                {
                    const juce::File up = cur.getParentDirectory();
                    if (up == cur || ! isWithin(up, cap)) return {};
                    cur = up;
                    continue;
                }
                cur = cur.getChildFile(seg);
            }
            return cur;
        }

        static bool isWithin(const juce::File& f, const juce::File& scope)
        {
            if (scope == juce::File()) return true;
            // getFullPathName() is backslash-separated on Windows, so both sides
            // are folded to '/' before the prefix test - comparing a forward-slash
            // prefix against a backslash path silently refused every "..".
            const juce::String s = scope.getFullPathName().replaceCharacter('\\', '/');
            const juce::String p = f.getFullPathName().replaceCharacter('\\', '/');
            if (p.equalsIgnoreCase(s)) return true;
            return p.startsWithIgnoreCase(s.endsWithChar('/') ? s : s + "/");
        }

    private:
        /// Indexes one tree by lower-cased file name. A name found twice is
        /// *removed* from the map and remembered in `collided` instead: the map
        /// is only ever consulted by basename, so keeping the first hit would
        /// answer a question the data cannot answer - and `emplace` silently
        /// keeping the first was exactly that. A preset naming a wavetable that
        /// exists twice would then load whichever copy the directory iterator
        /// reached first, which is a wrong sound with no visible cause. Refusing
        /// the name turns it into a reported ambiguity instead.
        static void index(const juce::File& root,
                          std::map<juce::String, juce::File>& into,
                          std::set<juce::String>& collided)
        {
            if (!root.isDirectory()) return;
            // .flac and .aif matter: Serum 2's pack ships 661 flac and 20 aif under
            // Samples/ and 69 of its references point at them, all of which used to
            // be invisible because only *.wav was indexed.
            for (const auto& e : juce::RangedDirectoryIterator(root, true,
                                                              "*.wav;*.flac;*.aif;*.aiff;*.ogg",
                                                              juce::File::findFiles))
            {
                const juce::String key = e.getFile().getFileName().toLowerCase();
                if (collided.count(key) > 0) continue;   // already known to tie

                const auto ins = into.emplace(key, e.getFile());
                if (! ins.second)
                {
                    into.erase(ins.first);
                    collided.insert(key);
                }
            }
        }

        juce::File tables, noises, fbTables, fbNoises, limit;
        juce::StringArray prefixTables, prefixNoises;
        std::map<juce::String, juce::File> tablesByName, noisesByName,
                                          fbTablesByName, fbNoisesByName;
        std::set<juce::String> tablesAmb, noisesAmb, fbTablesAmb, fbNoisesAmb;
    };

    // The three wavetable slots Vital expects, in the order it wires them: entry
    // n goes to WavetableCreator n, which is the creator oscillator n reads, so
    // every slot has to be present. A creator the array never reaches keeps
    // whatever the previously loaded preset left in it, which is how a preset
    // with no tables of its own used to inherit the last one's sound. Missing or
    // unreadable references fall back to a single-frame sine and are reported
    // through `missing` instead of silently dropped.
    inline json threeSlotWavetables(const RefResolver& refs,
                                    const juce::String& refA,
                                    const juce::String& refB,
                                    const juce::String& refC,
                                    std::vector<std::string>* missing = nullptr)
    {
        json wavetables = json::array();
        auto add = [&](const juce::String& ref, const char* fallbackName)
        {
            if (ref.isNotEmpty())
            {
                bool amb = false;
                auto f = refs.find(ref, false, &amb);
                if (f.existsAsFile())
                {
                    json wt;
                    if (wavetableToJson(f, f.getFileNameWithoutExtension(), wt))
                    {
                        wavetables.push_back(wt);
                        return true;
                    }
                }
                else if (missing != nullptr)
                {
                    missing->push_back((amb ? std::string(kAmbiguousPrefix) : std::string())
                                       + ref.toStdString());
                }
            }
            wavetables.push_back(defaultWavetable(fallbackName));
            return false;
        };
        add(refA, "Init");
        add(refB, "Init");
        add(refC, "Sine");            // entry 2 is osc 3, the sub oscillator
        return wavetables;
    }

    // Sink over the converter's own settings object, for the filter catalog:
    // writes take the clamping path, reads fall back to Vital's factory default
    // (that is what the reference's Conversion.get does).
    struct SettingsCtx
    {
        json& settings;
        std::vector<std::string>* dropped;
        void set(const std::string& k, float v) { writeVitalSetting(settings, k, v, dropped); }
        float get(const std::string& k) const
        {
            auto it = settings.find(k);
            return it != settings.end() ? it->get<float>() : serum_tables::vitalDefault(k.c_str());
        }
    };

    // Serum 1 stores a fraction. Preserve legacy positioning unless it would
    // start the only source with a nonzero base level on a silent first frame.
    inline float recoverSilentStart(const json& table, float pos)
    {
        if (!(pos > 0.0f && pos <= 1.0f)) return pos;
        const auto& keys = table.at("groups").at(0).at("components").at(0).at("keyframes");
        if (keys.size() < 2) return pos;
        const auto index = (size_t)std::lround(pos * (float)(keys.size() - 1));
        if (index == 0) return pos;

        auto extent = [&](size_t i, float& span)
        {
            juce::MemoryOutputStream bytes;
            if (!juce::Base64::convertFromBase64(bytes, juce::String(keys.at(i).at("wave_data").get<std::string>()))
                || bytes.getDataSize() != 2048 * sizeof(float)) return false;
            float samples[2048];
            std::memcpy(samples, bytes.getData(), sizeof(samples));
            float lo = samples[0], hi = lo;
            for (float v : samples)
            {
                if (!std::isfinite(v)) return false;
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
            span = hi - lo;
            return std::isfinite(span);
        };
        float start = 0.0f, target = 0.0f;
        if (!extent(0, start) || start > 1.0e-7f || !extent(index, target) || target < 1.0e-4f)
            return pos;
        return keys.at(index).at("position").get<float>();
    }

    // Main conversion: serum preset -> vital json state
    // `dropped` (optional) collects setting names Vital does not know about; the
    // converter skips them, exactly like serum2vital's Conversion.set() does.
    // `missing` (optional) collects references that no external library could
    // satisfy, so the caller can report which wavetables a preset is short of.
    // `fallbackTables` / `fallbackNoises` are a second pair of roots searched
    // only after this library's own ladder is exhausted, and only by basename.
    // The Serum 2 import has always had the Serum 1 library on that rung; the
    // Serum 1 import needs the reverse for the packs that were authored against
    // the Serum 2 layout. Passing nothing keeps the old behaviour exactly.
    inline json convert(const serum::Preset& sp,
                        const juce::File& tablesRoot,
                        const juce::File& noisesRoot = {},
                        std::vector<std::string>* dropped = nullptr,
                        std::vector<std::string>* missing = nullptr,
                        const juce::File& fallbackTables = {},
                        const juce::File& fallbackNoises = {})
    {
        const auto& P = sp.p;
        json state;
        state["synth_version"] = "99999.9.9";
        json settings;

        SettingsCtx ctx{ settings, dropped };
        auto set = [&](const std::string& name, float v) { ctx.set(name, v); };

        const RefResolver refs(tablesRoot, noisesRoot, {}, fallbackTables, fallbackNoises);
        auto noteMissing = [&](const juce::String& ref, bool amb = false)
        {
            if (missing != nullptr)
                missing->push_back((amb ? std::string(kAmbiguousPrefix) : std::string())
                                   + ref.toStdString());
        };

        // ---- wavetables (osc A, osc B, sub) ----
        // Vital does not pick a wavetable by index - there is no such control.
        // LoadSave::loadWavetables walks this array and hands entry n to
        // WavetableCreator n, which is the creator oscillator n reads. So the
        // *order* is the wiring, and every slot has to be filled: a creator the
        // array never reaches keeps whatever the previous preset left in it.
        json wavetables = threeSlotWavetables(refs, sp.wtPathA, sp.wtPathB, {}, missing);

        // ---- oscillators ----
        struct OscMap { int on, vol, pan, oct, semi, fine, uni, det, wtpos; const char* prefix; };
        auto mapOsc = [&](const OscMap& m)
        {
            std::string pfx = m.prefix;
            set(pfx + "_on", p(P, m.on) > 0.25f ? 1.0f : 0.0f);
            set(pfx + "_level", p(P, m.vol));
            float oct  = std::round(p(P, m.oct) * 6.0f - 3.0f);
            float semi = std::round(p(P, m.semi) * 24.0f - 12.0f);
            set(pfx + "_transpose", 12.0f * oct + semi);
            set(pfx + "_tune", (p(P, m.fine, 0.5f) - 0.5f) * 200.0f);
            set(pfx + "_pan", p(P, m.pan, 0.5f) * 2.0f - 1.0f);
            set(pfx + "_unison_voices", 1.0f + std::round(juce::jlimit(0.0f, 1.0f, p(P, m.uni)) * 15.0f));
            set(pfx + "_unison_detune", p(P, m.det) * 0.5f);
            const float pos = p(P, m.wtpos, 0.35f);
            const bool isA = m.vol == serum::AVol;
            const int otherLevel = isA ? serum::BVol : serum::AVol;
            const bool soleBase = p(P, m.on) > 0.25f && p(P, m.vol) > 0.0f
                && (raw(P, isA ? "Osc B On" : "Osc A On") <= 0.25f || p(P, otherLevel) == 0.0f)
                && raw(P, "Osc S On") <= 0.25f && raw(P, "Osc N On") <= 0.25f;
            set(pfx + "_wave_frame", soleBase && P.count(m.wtpos) != 0
                ? recoverSilentStart(wavetables[isA ? 0 : 1], pos) : pos);
            set(pfx + "_random_phase", 1.0f);
        };
        // the on-toggles read from the validated name table: the enum block's
        // 210..213 point at Mod16/Sub slots, and reading them made every osc
        // look switched on (real presets hold 0.5 in the Mod16 amount slot).
        mapOsc({ serum_tables::paramIndex ("Osc A On"), serum::AVol, serum::APan, serum::AOct, serum::ASemi,
                 serum::AFine, serum::AUni, serum::AUniDet, serum::AWtPos, "osc_1" });
        mapOsc({ serum_tables::paramIndex ("Osc B On"), serum::BVol, serum::BPan, serum::BOct, serum::BSemi,
                 serum::BFine, serum::BUni, serum::BUniDet, serum::BWtPos, "osc_2" });

        // osc routing: 1 = into filter 1, else direct (vital destination 0 = filter, 3 = direct)
        set("osc_1_destination", p(P, serum::OscAFil) == 1.0f ? 0.0f : 3.0f);
        set("osc_2_destination", p(P, serum::OscBFil) == 1.0f ? 0.0f : 3.0f);

        // ---- envelopes 1..3 (serum2vital measured time formula) ----
        {
            struct EnvMap { int slot; const char* atk; const char* hold; const char* dec;
                            const char* sus; const char* rel; const char* curve; };
            const EnvMap envs[] = {
                { 1, "Env1 Atk", "Env1 Hold", "Env1 Dec", "Env1 Sus", "Env1 Rel", "curve1" },
                { 2, "Env2 Atk", "Env2 Hld",  "Env2 Dec", "Env2 Sus", "Env2 Rel", "curve2" },
                { 3, "Env3 Atk", "Env3 Hld",  "Env3 Dec", "Env3 Sus", "Env3 Rel", "curve3" },
            };
            for (const auto& e : envs)
            {
                const std::string pfx = "env_" + std::to_string(e.slot);
                set(pfx + "_attack",  envTime(raw(P, e.atk)));
                set(pfx + "_hold",    envTime(raw(P, e.hold), 1.4142135624f));   // vital's hold tops out at 4 s
                set(pfx + "_decay",   envTime(raw(P, e.dec)));
                set(pfx + "_release", envTime(raw(P, e.rel)));
                // env 1 sustain is quadratic in amplitude and so is vital's amp envelope;
                // envs 2/3 are plain percentages.
                set(pfx + "_sustain", e.slot == 1 ? raw(P, e.sus) : disp(P, e.sus) / 100.0f);

                const bool amplitude = e.slot == 1;
                const char* stages[3] = { "A", "D", "R" };
                const char* powers[3] = { "attack_power", "decay_power", "release_power" };
                for (int st = 0; st < 3; ++st)
                {
                    const float curve = disp(P, std::string(stages[st]) + " " + e.curve) / 100.0f;
                    float base = -17.5f * (curve - 0.5f);
                    if (amplitude) base += (st == 0) ? 3.0f : 2.0f;
                    set(pfx + "_" + powers[st], juce::jlimit(-20.0f, 20.0f, base));
                }
            }
        }

        // ---- sub oscillator -> vital osc 3 (sine default, calibrated level) ----
        bool subOn = p(P, serum_tables::paramIndex ("Osc S On")) > 0.25f;
        set("osc_3_on", subOn ? 1.0f : 0.0f);
        if (subOn)
        {
            float lvl = p(P, serum::SubLevel);
            set("osc_3_level", std::sqrt(lvl) * std::pow(10.0f, -3.7f / 40.0f));
            set("osc_3_transpose", 12.0f * std::round(p(P, serum::SubOct, 0.4f) * 2.0f - 1.0f));
            set("osc_3_pan", 0.0f);
            set("osc_3_phase", 0.5f);
            set("osc_3_random_phase", 0.0f);
            set("osc_3_destination", p(P, 171) > 0.5f ? 0.0f : 3.0f);   // OscS>Fil
        }

        // ---- noise layer -> vital's sample (serum's noise is a loaded sample) ----
        // The waveform is an external file too, so an unloadable reference leaves
        // the layer silent rather than failing the whole preset.
        json sample = { { "name", "" }, { "length", 0 }, { "sample_rate", 44100 }, { "samples", "" } };
        bool noiseLoaded = false;
        if (sp.noiseRef.isNotEmpty())
        {
            bool amb = false;
            auto f = refs.find(sp.noiseRef, true, &amb);
            if (f.existsAsFile())
                noiseLoaded = sampleToJson(f, f.getFileNameWithoutExtension(), sample);
            else
                noteMissing(sp.noiseRef, amb);
        }
        set("sample_on", (noiseLoaded && p(P, serum_tables::paramIndex ("Osc N On")) > 0.25f) ? 1.0f : 0.0f);
        if (noiseLoaded)
        {
            set("sample_level", raw(P, "Noise Level"));
            set("sample_pan",    disp(P, "Noise Pan") / 50.0f);              // serum shows -50..50 %
            set("sample_transpose", (raw(P, "Noise Pitch") - 0.5f) * 96.0f); // centre 0, +/-48 semitones
            set("sample_tune",   disp(P, "Noise Fine") / 100.0f);            // serum shows -100..100 cents
            set("sample_random_phase", raw(P, "Noise RandPhase"));
            set("sample_destination", p(P, 171) > 0.5f ? 0.0f : 3.0f);       // serum "Noise>Fil"
        }

        // ---- macros: serum's four macro knobs are vital's four as well, and
        // both store plain 0..1 ----
        for (int m = 1; m <= 4; ++m)
            set("macro_control_" + std::to_string (m),
                raw(P, "Macro " + std::to_string (m)));

        // ---- filter 1 (serum2vital _filter_from_serum1) ----
        const bool filOn = raw(P, "Filter On") > 0.5f;
        set("filter_1_on", filOn ? 1.0f : 0.0f);
        if (filOn)
        {
            const float cutoff = serumCutoffToNote(raw(P, "Fil Cutoff"));
            set("filter_1_cutoff", cutoff);
            // these three are 0..100 percent, so disp/100 == the stored value
            set("filter_1_resonance", raw(P, "Fil Reso"));
            set("filter_1_drive",  20.0f * raw(P, "Fil Driv"));
            set("filter_1_mix",     raw(P, "Fil Mix"));
            set("filter_1_filter_input", 0.0f);
            set("filter_1_keytrack", sp.filterKeytrack ? 1.0f : 0.0f);

            const int index = flt::serumFilterIndex(raw(P, "Fil Type"));
            if (index < 0)
            {
                // the stored menu value did not decode: analog 12 dB low-pass substitute
                set("filter_1_model", 0.0f);
                set("filter_1_style", 0.0f);
            }
            else
            {
                flt::applyFilterTarget(ctx, "filter_1", index, raw(P, "Fil Var"), cutoff);
            }
        }

        // ---- LFOs: shape + rate/sync/trigger/smooth ----
        json lfoArray = json::array();
        for (int slot = 1; slot <= 8; ++slot)
        {
            const serum::LfoRaw empty;
            const serum::LfoRaw& s = (size_t)(slot - 1) < sp.lfos.size() ? sp.lfos[slot - 1] : empty;
            lfoArray.push_back(lfoToVital(s, "Serum LFO " + std::to_string(slot)));

            const std::string lpfx = "lfo_" + std::to_string(slot);
            const std::string rateName = "LFO" + std::to_string(slot) + "Rate";
            const float rate = raw(P, rateName);
            if (s.hzMode)
            {
                set(lpfx + "_sync", 0.0f);                                  // SYNC_SECONDS
                set(lpfx + "_frequency", log2Hz(100.0f * std::pow(rate, 4.0f), std::pow(2.0f, -7.0f)));
            }
            else
            {
                set(lpfx + "_tempo", (float)divisionToTempo(lfoDivision(rateStep(rate))));
                set(lpfx + "_sync", s.dotted ? 2.0f : (s.triplet ? 3.0f : 1.0f));   // dotted / triplet / tempo
            }
            set(lpfx + "_sync_type", (float)s.mode);                        // 0 trig, 1 off, 2 env

            // Serum's smooth knob is nearly inert until its top (measured): 0.5*s^6
            // seconds reproduces the plugin, where a linear 0.5*s smeared step sequences.
            const float smooth = raw(P, "LFO" + std::to_string(slot) + " smooth");
            const float smoothSeconds = 0.5f * std::pow(smooth, 6.0f);
            set(lpfx + "_smooth_mode", smoothSeconds > 0.003f ? 1.0f : 0.0f);
            if (smoothSeconds > 0.003f)
                set(lpfx + "_smooth_time", std::log2(smoothSeconds));
            set(lpfx + "_fade_time",  4.0f * raw(P, "LFO" + std::to_string(slot) + " Rise"));
            set(lpfx + "_delay_time", 4.0f * raw(P, "LFO" + std::to_string(slot) + " Delay"));
        }

        // ---- FX rack (serum2vital order: envelopes -> lfos -> effects -> modulations) ----
        {
            fx::Ctx ctx{ settings, P, false, dropped };
            fx::applyEffects(ctx, sp);
        }

        // ---- modulation matrix: Serum's 32 slots -> vital routings ----
        json modulations = json::array();
        auto addModulation = [&](const std::string& source, const std::string& dest,
                                 float amount, bool bipolar) -> int
        {
            if (modulations.size() >= 64) return -1;
            const int index = (int)modulations.size() + 1;
            json m;
            m["source"] = source;
            m["destination"] = dest;
            modulations.push_back(m);
            set("modulation_" + std::to_string(index) + "_amount", amount);
            set("modulation_" + std::to_string(index) + "_bipolar", bipolar ? 1.0f : 0.0f);
            return index;
        };

        for (const auto& slot : sp.modSlots)
        {
            if (!slot.active()) continue;

            const std::string destName = (slot.dest >= 0 && slot.dest < serum_tables::kNumParams)
                                       ? std::string(serum_tables::kParamNames[slot.dest]) : std::string();
            if (destName.empty()) continue;

            std::string vitalDest = tableGet(serum_tables::kDestToVital, destName);
            if (vitalDest == "<dynamic>")
            {
                // LFO{n}Rate lands on frequency or tempo depending on that LFO's own mode
                const int n = std::atoi(destName.c_str() + 3);
                const bool hz = (n >= 1 && n <= 8 && (size_t)(n - 1) < sp.lfos.size()) ? sp.lfos[n - 1].hzMode : false;
                vitalDest = "lfo_" + std::to_string(n) + (hz ? "_frequency" : "_tempo");
            }
            if (vitalDest.empty()) continue;      // no vital counterpart

            const std::string srcName = (slot.source > 0 && slot.source < serum_tables::kNumModSources)
                                      ? std::string(serum_tables::kModSourceNames[slot.source]) : std::string();
            const std::string vitalSrc = tableGet(serum_tables::kSourceToVital, srcName);
            if (vitalSrc.empty()) continue;       // no vital counterpart

            // A Serum amount is a fraction of Serum's range, a vital amount a fraction
            // of vital's; rescale where the two ranges differ (pitch parameters).
            float amount = slot.amount * juce::jlimit(0.0f, 1.0f, slot.outRange);
            const std::string scale = tableGet(serum_tables::kDestAmountScale, destName);
            if (!scale.empty()) amount *= std::strtof(scale.c_str(), nullptr);

            bool bipolar = slot.bipolar;
            for (const auto& b : serum_tables::kBipolarSources)
                if (vitalSrc == b) bipolar = true;

            const std::string auxName = (slot.auxSource > 0 && slot.auxSource < serum_tables::kNumModSources)
                                      ? std::string(serum_tables::kModSourceNames[slot.auxSource]) : std::string();
            const std::string vitalAux = auxName.empty() ? std::string()
                                                         : tableGet(serum_tables::kSourceToVital, auxName);
            if (!vitalAux.empty())
            {
                // Serum multiplies source by aux. Vital can modulate a routing's own
                // amount, so the primary amount starts at zero and the aux drives it;
                // an amount parameter spans -1..1, so halve to make a full aux yield `amount`.
                const int index = addModulation(vitalSrc, vitalDest, 0.0f, bipolar);
                if (index > 0)
                    addModulation(vitalAux, "modulation_" + std::to_string(index) + "_amount",
                                  amount / 2.0f, false);
            }
            else
            {
                addModulation(vitalSrc, vitalDest, amount, bipolar);
            }
        }

        // vital's loadModulations reads ["source"]/["destination"] off every entry,
        // so the array must always hold 64 well-formed objects with both keys.
        while (modulations.size() < 64)
        {
            json m;
            m["source"] = "";
            m["destination"] = "";
            modulations.push_back(m);
        }

        // vital's jsonToState iterates these unconditionally - they must exist
        settings["modulations"] = modulations;
        settings["lfos"] = lfoArray;
        // must always be present: Sample::jsonToState reads length unconditionally
        settings["sample"] = sample;
        // always present, and always at least the three slots above, so no
        // oscillator can fall through to a table from a previously loaded preset
        settings["wavetables"] = wavetables;
        state["settings"] = settings;
        state["preset_name"] = sp.name.toStdString();
        //  What the .fxp said about itself, carried across instead of dropped.
        //  Serum 1 has one free-text slot (0x49D0) and our own exports put the
        //  first line of the preset's notes there, so an .fxp that came from
        //  ErraSynth reads back with its note already in the field - and a
        //  library patch arrives labelled with whatever series it belongs to.
        state["author"] = sp.author.toStdString();
        state["comments"] = sp.notes.toStdString();
        state["preset_style"] = "";
        return state;
    }
}
