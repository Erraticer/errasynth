// Does the drag-out button carry the *selected* row, or always the same one?
//
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_drag_test.ps1
//
// erra, 2026-10-28: "sample 不是有一个拖拽的按钮嘛，在有 zone 的情况下那个拖拽的
// 貌似只有第一个，希望拖拽的是当前的。"
//
// The gesture itself lives in the interface, but nothing about it is GUI: it
// asks the engine which row is selected, copies that row's PCM, and bakes it.
// The two facts it stands on are testable without a window -
//
//     Sample::selectedSamples() / zoneSampleLength()   what the selected row is
//     sampleedit::fromSamples()                        what a copy of it is
//
// - and the wiring between them is one call site (ensurePcm in Visualisers.h),
// which is why this probe measures the facts rather than the button.
//
// What used to happen, and is what D2 pins down: the drag read
// Sample::last_browsed_file_ - one path for the whole instrument
// (sample_source.h:398) - so switching rows moved the picture but not the
// audio, and the export carried whichever clip was browsed to last.
//
// D8-D13 are the other half of the same question: not *which* row, but whether
// two rows can end up under one filename. They can - one clip dropped on two
// rows names both rows after it - and bakeToFile deletes and rewrites, so the
// second drag silently replaced the first one's file.
//
// 21 checks, no PASS/FAIL notion beyond "the numbers match".

#include "ui/SampleEdit.h"

#include "synthesis/producers/sample_source.h"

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

// Two clips that cannot be confused for one another, sample for sample.
std::vector<vital::mono_float> clip (float base, float step, int n)
{
    std::vector<vital::mono_float> out ((size_t) n);
    for (int i = 0; i < n; ++i)
        out[(size_t) i] = base + step * (float) i;
    return out;
}

bool sameAudio (const vital::mono_float* got, const std::vector<vital::mono_float>& want, int n)
{
    if (got == nullptr)
        return false;
    for (int i = 0; i < n; ++i)
        if (got[i] != want[(size_t) i])
            return false;
    return true;
}

}  // namespace

int main()
{
    std::printf ("zone drag-out source (sample editor)\n");

    try
    {
        constexpr int kFrames = 4096;
        constexpr int kRate = 48000;

        const auto a = clip (0.10f, 0.0001f, kFrames);   // row 1: small values
        const auto b = clip (-0.10f, -0.0001f, kFrames); // row 2: the negation, roughly

        vital::Sample sample;
        sample.setZoneSample (0, a.data(), kFrames, kRate);
        sample.setZoneName (0, "kick");

        const int second = sample.addZone (vital::Sample::Zone());
        sample.setZoneSample (second, b.data(), kFrames, kRate);
        sample.setZoneName (second, "snare");

        // --- D1. Two rows, and the first one reads back as itself -----------
        sample.selectZone (0);
        check ("row 1 is the first clip",
               sameAudio (sample.selectedSamples (false), a, kFrames),
               "selectedSamples(false) == clip A");

        check ("row 1 reports its own length and rate",
               sample.zoneSampleLength (0) == kFrames && sample.sampleRate() == kRate,
               "length=" + std::to_string (sample.zoneSampleLength (0))
                   + " rate=" + std::to_string (sample.sampleRate()));

        // --- D2. THE BUG. Selecting row 2 must change what a drag would carry.
        sample.selectZone (second);
        const vital::mono_float* rowTwo = sample.selectedSamples (false);
        check ("row 2 is the second clip, not the first",
               sameAudio (rowTwo, b, kFrames) && ! sameAudio (rowTwo, a, kFrames),
               "selectedSamples(false) == clip B after selectZone(1)");

        check ("the selection moved the length and rate with it",
               sample.zoneSampleLength (second) == kFrames && sample.sampleRate() == kRate,
               "still " + std::to_string (kFrames) + " frames at the row's own rate");

        // --- D3. A copy of the selected row is that row, sample for sample ---
        auto pcm = osui::sampleedit::fromSamples (sample.selectedSamples (false),
                                                       sample.selectedSamples (true),
                                                       sample.originalLength(),
                                                       (double) sample.sampleRate());

        check ("the copy is the selected row's audio",
               pcm.ok() && pcm.length() == kFrames && (int) pcm.sampleRate == kRate,
               "length=" + std::to_string (pcm.length())
                   + " rate=" + std::to_string ((int) pcm.sampleRate));

        bool identical = pcm.ok();
        for (int i = 0; identical && i < kFrames; ++i)
            identical = pcm.buffer.getReadPointer (0)[i] == b[(size_t) i];
        check ("every sample came across unchanged", identical,
               identical ? "bit-identical to clip B" : "at least one sample differs");

        check ("a mono row copies as one channel",
               pcm.ok() && pcm.buffer.getNumChannels() == 1,
               "channels=" + std::to_string (pcm.buffer.getNumChannels())
                   + ", selectedSamples(true) "
                   + (sample.selectedSamples (true) == nullptr ? "is null" : "is not null"));

        // --- D4. The copy owns its memory ------------------------------------
        // A baked export must not change the engine, so the two buffers cannot
        // be the same allocation.
        bool owns = pcm.ok();
        if (owns)
        {
            const float was = pcm.buffer.getReadPointer (0)[0];
            pcm.buffer.getWritePointer (0)[0] = was + 1.0f;
            owns = sample.selectedSamples (false)[0] == was
                && pcm.buffer.getReadPointer (0)[0] == was + 1.0f;
        }
        check ("the copy does not alias the engine's buffer", owns,
               owns ? "writing the copy left the engine's samples alone"
                    : "they share one allocation");

        // --- D5. Stereo stays stereo, and the channels stay apart ------------
        vital::Sample wide;
        wide.setZoneSample (0, a.data(), b.data(), kFrames, kRate);
        wide.selectZone (0);
        const auto two = osui::sampleedit::fromSamples (wide.selectedSamples (false),
                                                        wide.selectedSamples (true),
                                                        wide.originalLength(),
                                                        (double) wide.sampleRate());
        bool sides = two.ok() && two.buffer.getNumChannels() == 2;
        if (sides)
        {
            sides = two.buffer.getReadPointer (0)[37] == a[37]
                 && two.buffer.getReadPointer (1)[37] == b[37];
        }
        check ("a stereo row copies both channels, the right way round", sides,
               sides ? "L=clip A, R=clip B at sample 37" : "channels wrong or merged");

        // --- D6. An empty row is refused, which is the one guard worth keeping.
        // addZone hands the new row the shared silent buffer: a real pointer at
        // a length of nothing. canExport() asks zoneSampleLength for exactly
        // this reason, and so does ensurePcm.
        const int empty = wide.addZone (vital::Sample::Zone());
        wide.selectZone (empty);
        check ("a row with no audio reports no length",
               wide.zoneSampleLength (empty) == 0,
               "zoneSampleLength=" + std::to_string (wide.zoneSampleLength (empty))
                   + " (originalLength=" + std::to_string (wide.originalLength()) + ")");

        check ("so the drag-out button reads it as not exportable",
               wide.zoneSampleLength (wide.selectedZone()) <= 0,
               "canExport() is this comparison - Visualisers.h");

        // --- D7. What invalidates the cache, and what deliberately does not ---
        // ensurePcm caches by (selectedZone, getVersion). Both halves matter:
        // a row change must invalidate, and a trim handle must not - re-copying
        // megabytes per pixel is the cost of getting the second one wrong.
        const int versionBeforeSelect = sample.getVersion();
        sample.selectZone (0);
        sample.selectZone (second);
        check ("switching rows does not bump the version",
               sample.getVersion() == versionBeforeSelect,
               "getVersion() stayed " + std::to_string (versionBeforeSelect)
                   + ", so the row has to be compared separately");

        const int versionBeforeLoad = sample.getVersion();
        sample.setZoneSample (second, a.data(), kFrames, kRate);
        check ("loading a new clip into a row does bump it",
               sample.getVersion() != versionBeforeLoad,
               std::to_string (versionBeforeLoad) + " -> " + std::to_string (sample.getVersion()));

        const int versionBeforeEdit = sample.getVersion();
        vital::Sample::Edit trimmed = sample.zone (second).edit;
        trimmed.in = 0.25f;
        sample.setZoneEdit (second, trimmed);
        check ("moving the trim handles does not bump it",
               sample.getVersion() == versionBeforeEdit,
               "getVersion() stayed " + std::to_string (versionBeforeEdit)
                   + ", so a dragged handle costs no copy");

        // --- D8. Two rows may carry the same name, and then two exports are one
        // file. This is the premise the naming fix stands on, so it is measured
        // rather than assumed: setZoneName does not check for duplicates, and
        // dropping one clip onto two rows is how a kit gets two trims of it -
        // both rows are then named after that one file.
        vital::Sample twins;
        twins.setZoneSample (0, a.data(), kFrames, kRate);
        twins.setZoneName (0, "loop");
        const int twin = twins.addZone (vital::Sample::Zone());
        twins.setZoneSample (twin, b.data(), kFrames, kRate);
        twins.setZoneName (twin, "loop");

        check ("the engine lets two rows share a name",
               twins.zoneCount() == 2 && twins.zone (0).name == twins.zone (1).name,
               "zoneCount=" + std::to_string (twins.zoneCount())
                   + " names=\"" + twins.zone (0).name + "\"/\""
                   + twins.zone (1).name + "\"");

        auto stemsOf = [] (const vital::Sample& s)
        {
            juce::StringArray names;
            for (int i = 0; i < s.zoneCount(); ++i)
                names.add (juce::String (s.zone (i).name));
            return names;
        };

        auto stemFor = [&stemsOf] (const vital::Sample& s, int row)
        {
            return osui::sampleedit::uniqueExportStem (stemsOf (s), row);
        };

        const auto twinOne = stemFor (twins, 0);
        const auto twinTwo = stemFor (twins, 1);

        //  Both rows of the clash carry the number, not just the later one. The
        //  alternative - row 1 keeps `loop` - reads better until you have to
        //  answer "which of the two is loop_edit.wav"; an unnumbered name sitting
        //  in a table that has numbers in it looks like a third thing.
        check ("so each row of the pair exports under its own file",
               twinOne == "loop 1" && twinTwo == "loop 2",
               "row 1=\"" + twinOne.toStdString() + "\" row 2=\""
                   + twinTwo.toStdString() + "\"");

        // --- D9. A name nobody else has is left alone, byte for byte ----------
        // Everything already exported keeps its name; a fix that renamed every
        // file would break the "drag the same row twice, get the same file" case
        // that the export folder relies on.
        check ("a unique name is untouched",
               stemFor (sample, 0) == "kick" && stemFor (sample, 1) == "snare"
                   && stemsOf (sample).size() == 2,
               "\"kick\" -> \"" + stemFor (sample, 0).toStdString()
                   + "\", \"snare\" -> \"" + stemFor (sample, 1).toStdString() + "\"");

        // --- D10. Three of a kind all differ --------------------------------
        vital::Sample trio;
        trio.setZoneSample (0, a.data(), kFrames, kRate);
        for (int i = 0; i < 3; ++i)
        {
            if (i > 0)
                trio.addZone (vital::Sample::Zone());
            trio.setZoneName (i, "hit");
        }
        const auto t1 = stemFor (trio, 0), t2 = stemFor (trio, 1), t3 = stemFor (trio, 2);
        check ("three rows named alike give three files",
               t1 == "hit 1" && t2 == "hit 2" && t3 == "hit 3",
               "\"" + t1.toStdString() + "\" / \"" + t2.toStdString()
                   + "\" / \"" + t3.toStdString() + "\"");

        // --- D11. The comparison happens after legalising, not before --------
        // `/` is not a filename character: `a/b` and `ab` are two names in the
        // table and one file on disk (createLegalFileName drops the slash). A
        // check that compared the raw names would call these two files.
        vital::Sample odd;
        odd.setZoneSample (0, a.data(), kFrames, kRate);
        odd.setZoneName (0, "a/b");
        odd.addZone (vital::Sample::Zone());
        odd.setZoneName (1, "ab");
        const auto oddOne = stemFor (odd, 0), oddTwo = stemFor (odd, 1);
        check ("two names that legalise to one file are treated as one name",
               oddOne == "ab 1" && oddTwo == "ab 2" && oddOne != oddTwo,
               "\"a/b\" -> \"" + oddOne.toStdString() + "\", \"ab\" -> \""
                   + oddTwo.toStdString() + "\"");

        // --- D12. The `_edit` suffix is not a second way to collide ----------
        // bakeToFile appends it, so a row called `foo_edit` and a row called
        // `foo` are one file too - and the drag strips the suffix from its own
        // name, which means the strip has to happen before the comparison.
        vital::Sample suffix;
        suffix.setZoneSample (0, a.data(), kFrames, kRate);
        suffix.setZoneName (0, "foo_edit");
        suffix.addZone (vital::Sample::Zone());
        suffix.setZoneName (1, "foo");
        check ("the _edit suffix is stripped before names are compared",
               stemFor (suffix, 0) == "foo 1" && stemFor (suffix, 1) == "foo 2",
               "\"foo_edit\" -> \"" + stemFor (suffix, 0).toStdString()
                   + "\", \"foo\" -> \"" + stemFor (suffix, 1).toStdString() + "\"");

        // --- D13. An unnamed row hands the decision back to the caller ------
        vital::Sample unnamed;
        unnamed.setZoneSample (0, a.data(), kFrames, kRate);
        unnamed.setZoneName (0, "");
        check ("an unnamed row produces no stem",
               stemFor (unnamed, 0).isEmpty(),
               "the drag falls back to the sample's name, then to \"sample\"");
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
