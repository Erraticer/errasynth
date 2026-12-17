// Can a continuous sound be cut anyway, and what does "anyway" actually give?
//
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\slice_force_test.ps1
//
// The refusal is the one sentence on TRANSCRIBE that has no way forward: a
// recording of sustained material produces hundreds of spectral changes, the
// density guard calls that "a loop, not a kit", and the row says so and stops.
// erra, 2026-10-29: "如果真是要搞的话是不是也可以，找个策略也是可行的对不对 ...
// 能不能出现另一个按钮，例如【无论如何进行生成】这种".
//
// So there are two questions here and they are not the same:
//
//   1. does the guard still refuse by default (it must - the guard is right
//      about most material, and a feature that quietly ignored it would make
//      the refusal pointless);
//   2. when the user does overrule it, what arrives.
//
// Question 2 is where the design lives. Lifting the guard on its own hands back
// the *first* maxSlices cuts, which on a 25.6 s selection is the opening 5.8 s -
// F5 measures exactly that - so the interesting number is not the count, it is
// how far into the material the last key reaches.
//
// 13 checks, no PASS/FAIL notion beyond "the numbers match".

#include "Slicer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int checks = 0;
int failures = 0;

void check (const char* what, bool ok, const std::string& detail)
{
    ++checks;
    if (! ok)
        ++failures;
    std::printf ("%s   %s\n         %s\n", ok ? "PASS" : "FAIL", what, detail.c_str());
    std::fflush (stdout);
}

std::string str (double v, int decimals = 2)
{
    char buffer[64];
    std::snprintf (buffer, sizeof (buffer), "%.*f", decimals, v);
    return buffer;
}

std::string str (int v)
{
    char buffer[32];
    std::snprintf (buffer, sizeof (buffer), "%d", v);
    return buffer;
}

//  A pulse train: a short two-partial tone with a 4 ms attack, repeated at
//  `pulsesPerSecond`. That is "continuous sound" in the only sense the detector
//  cares about - a spectral change every 90 ms - and it is what a legato line,
//  a bow change or a dense break looks like to a flux detector.
juce::AudioBuffer<float> makePulses (double sampleRate, double seconds,
                                     double pulsesPerSecond, double pulseSeconds,
                                     float amplitude)
{
    const int length = (int) std::lround (sampleRate * seconds);
    juce::AudioBuffer<float> audio (1, juce::jmax (1, length));
    audio.clear();

    auto* d = audio.getWritePointer (0);
    const int samples = audio.getNumSamples();
    const double period = 1.0 / pulsesPerSecond;
    const int pulse = (int) std::lround (pulseSeconds * sampleRate);
    const int attack = juce::jmax (1, (int) std::lround (0.004 * sampleRate));

    for (double t = 0.0; ; t += period)
    {
        const int start = (int) std::lround (t * sampleRate);
        if (start >= samples)
            break;

        for (int i = 0; i < pulse && start + i < samples; ++i)
        {
            const float env = (i < attack)
                                ? (float) i / (float) attack
                                : (float) std::exp (-3.0 * (double) (i - attack) / (double) pulse);

            const double phase = juce::MathConstants<double>::twoPi * (double) i / sampleRate;
            const double carrier = std::sin (phase * 440.0) + 0.5 * std::sin (phase * 1320.0);

            d[start + i] += amplitude * env * (float) carrier;
        }
    }

    return audio;
}

//  Where the n-th cut lands, as a fraction of the material. The single number
//  that separates "the first N" from "spread over all of it".
double cutPosition (const std::vector<int>& cuts, size_t index, int length)
{
    if (index >= cuts.size() || length <= 0)
        return 1.0;
    return (double) cuts[index] / (double) length;
}

std::vector<int> starts (const osslice::Result& result)
{
    std::vector<int> at;
    at.reserve (result.pieces.size());
    for (const auto& piece : result.pieces)
        at.push_back (piece.start);
    return at;
}

} // namespace

int main()
{
    constexpr double kRate = 44100.0;
    constexpr int    kMaxKeys = 64;

    osslice::Options options;
    options.maxSlices = kMaxKeys;
    options.onePerSound = false; // Time coverage is a property of hit mode.

    try
    {
        // --- F1. A dense selection is still refused by default ---------------
        // 25.6 s at ~10.9 changes a second: the number erra's screenshot showed
        // (280 cuts, 10.9/s). If this ever stops refusing, the offer below has
        // nothing to be an offer to.
        const auto dense = makePulses (kRate, 25.6, 10.9, 0.055, 0.7);
        auto sounds = options;
        sounds.onePerSound = true;
        const auto offer = osslice::slice (dense, kRate, sounds);
        sounds.force = true;
        const auto grouped = osslice::slice (dense, kRate, sounds);
        check ("sound mode offers the post-grouping count",
               ! offer.ok && offer.pieces.empty() && grouped.ok && grouped.forced
               && offer.forcedPieces == (int) grouped.pieces.size()
               && grouped.forcedPieces == offer.forcedPieces && offer.forcedPieces < kMaxKeys,
               "offered " + str (offer.forcedPieces) + ", delivered " + str ((int) grouped.pieces.size()));

        const auto refused = osslice::slice (dense, kRate, options);

        const bool refusedOk = ! refused.ok && refused.pieces.empty();
        check ("continuous material is still refused without force", refusedOk,
               "ok=" + str ((int) refused.ok) + "  pieces=" + str ((int) refused.pieces.size())
                   + "  onsets=" + str (refused.onsetsFound)
                   + "  density=" + str (refused.density) + "/s");

        // --- F2. The refusal carries the number the button will promise -----
        check ("the refusal says how many keys a forced cut would fill",
               refused.forcedPieces == kMaxKeys && refused.forcedPieces > 0,
               "forcedPieces=" + str (refused.forcedPieces)
                   + " of " + str (refused.onsetsFound) + " cuts");

        // --- F3. The same material, forced -----------------------------------
        osslice::Options forcedOptions = options;
        forcedOptions.force = true;
        const auto forced = osslice::slice (dense, kRate, forcedOptions);

        check ("force produces a kit", forced.ok && ! forced.pieces.empty(),
               "ok=" + str ((int) forced.ok) + "  pieces=" + str ((int) forced.pieces.size())
                   + "  forced=" + str ((int) forced.forced));

        // --- F4. ... and it is the count the refusal offered ----------------
        // The button and the delivery are the same arithmetic on the same onset
        // list; a button that says 64 and hands over 61 is worse than no button.
        check ("the delivered count is the offered count",
               (int) forced.pieces.size() == refused.forcedPieces,
               "offered " + str (refused.forcedPieces) + ", delivered "
                   + str ((int) forced.pieces.size()));

        // --- F5. It reaches the end of the selection -------------------------
        // The whole point of the design: the last key has to be material near
        // the end of the span the user framed, not a fifth of the way in.
        const double lastStart = cutPosition (starts (forced), forced.pieces.size() - 1,
                                              dense.getNumSamples());
        const bool reachesEnd = lastStart > 0.90
                                && forced.pieces.back().end == dense.getNumSamples();

        check ("the forced kit covers the whole selection", reachesEnd,
               "last cut at " + str (100.0 * lastStart, 1) + "% of the span, last piece ends at "
                   + str (forced.pieces.back().end) + " of "
                   + str (dense.getNumSamples()));

        // --- F6. Reverse evidence: lifting the guard alone would not ---------
        // What "keep the first maxSlices" does - the ceiling's own answer, which
        // is right for a drum loop. On 25.6 s it stops at the opening seconds,
        // and that is the number that makes the thinning worth its lines.
        const auto plainOnsets = osslice::detectOnsets (dense, kRate, options);
        const double firstNEnd = cutPosition (plainOnsets,
                                              juce::jmin ((size_t) kMaxKeys, plainOnsets.size()) - 1,
                                              dense.getNumSamples());

        check ("keeping the first N cuts would have stopped in the opening seconds",
               firstNEnd < 0.35 && firstNEnd < lastStart,
               "first " + str (kMaxKeys) + " cuts end at " + str (100.0 * firstNEnd, 1)
                   + "% versus " + str (100.0 * lastStart, 1) + "% with one per window");

        // --- F7. Every key holds something, and none of them is a grain ------
        // 91 ms pieces (the onset spacing) would be a granular texture, not a
        // kit; one per window is ~400 ms, which is what makes the result usable
        // as slices at all.
        int shortest = dense.getNumSamples();
        bool contiguous = true;
        for (size_t i = 0; i < forced.pieces.size(); ++i)
        {
            const auto& piece = forced.pieces[i];
            shortest = juce::jmin (shortest, piece.end - piece.start);

            if (i + 1 < forced.pieces.size() && piece.end != forced.pieces[i + 1].start)
                contiguous = false;
        }

        check ("the keys are window-length pieces, not 90 ms grains",
               contiguous && shortest > (int) (0.30 * kRate),
               "shortest piece " + str (shortest) + " samples = "
                   + str ((double) shortest / kRate, 3) + " s, pieces contiguous="
                   + str ((int) contiguous));

        // --- F8. Force does not change what the detector heard ---------------
        check ("the flag moves the cut, never the detection",
               forced.onsetsFound == refused.onsetsFound
                   && std::abs (forced.density - refused.density) < 1.0e-6f,
               "onsets " + str (forced.onsetsFound) + " vs " + str (refused.onsetsFound)
                   + ", density " + str (forced.density) + " vs " + str (refused.density));

        // --- F9. A drum loop is untouched by it ------------------------------
        // The flag is an override, not a mode: material the guard accepts has to
        // come out bit-identical, or "force" would be a second slicer.
        const auto drums = makePulses (kRate, 8.0, 4.0, 0.09, 0.8);
        const auto normal = osslice::slice (drums, kRate, options);
        const auto withFlag = osslice::slice (drums, kRate, forcedOptions);

        check ("a normal drum loop is unaffected by force",
               normal.ok && withFlag.ok && ! withFlag.forced
                   && starts (normal) == starts (withFlag),
               "4 hits/s: " + str ((int) normal.pieces.size()) + " pieces either way, forced="
                   + str ((int) withFlag.forced));

        // --- F10. Force cannot conjure hits out of silence -------------------
        // The other refusals are not opinions: no transients means no transients,
        // so there is no button - which is why the offer is a count and not a
        // flag on the refusal.
        juce::AudioBuffer<float> silence (1, (int) (kRate * 4.0));
        silence.clear();
        const auto quiet = osslice::slice (silence, kRate, forcedOptions);

        check ("silence is refused even with force on",
               ! quiet.ok && quiet.forcedPieces == 0,
               "ok=" + str ((int) quiet.ok) + "  forcedPieces=" + str (quiet.forcedPieces)
                   + "  note=[" + quiet.note.toStdString() + "]");

        // --- F11. A refusal that is not the density guard offers nothing ------
        // Not silence this time - material with hits but all of them under the
        // -80 dBFS floor, which is the third refusal and the one whose sentence
        // sounds most like the density one.
        auto whisper = makePulses (kRate, 4.0, 2.0, 0.05, 0.00005f);
        const auto faint = osslice::slice (whisper, kRate, forcedOptions);

        check ("a refusal no press can overrule offers no count",
               ! faint.ok && faint.forcedPieces == 0,
               "ok=" + str ((int) faint.ok) + "  forcedPieces=" + str (faint.forcedPieces)
                   + "  onsets=" + str (faint.onsetsFound));

        // --- F12. The sentence says what happened ----------------------------
        // The note travels to the control port and the preset bar; "64 pieces"
        // alone would read as a normal kit.
        const bool says = forced.note.containsIgnoreCase ("cut anyway")
                          && forced.note.contains (juce::String (forced.onsetsFound));
        check ("the note names both numbers", says,
               "note=[" + forced.note.toStdString() + "]");
    }
    catch (const std::exception& e)
    {
        std::printf ("\nFAIL   threw: %s\n", e.what());
        ++failures;
        ++checks;
    }

    std::printf ("\n%d checks, %d failed\n", checks, failures);
    std::printf ("RESULT: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
