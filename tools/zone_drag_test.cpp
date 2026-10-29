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
// D14-D22 are the save-as exit, which is the same bake under a name the *user*
// chose. Those rules cannot live in bakeToFile, so the writer was split into a
// nameless half (writeBakedFile) and a naming half (bakeToFile) - and the two
// have to keep producing the same bytes.
//
// 30 checks, no PASS/FAIL notion beyond "the numbers match".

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

        // --- D14-D21. Save as: the user names the file, this code does not ----
        //
        // bakeToFile's three naming rules are right for Generated\ and wrong
        // everywhere else - a suffix on a name the user typed, a folder the
        // synth picked, and "take the next free name" where the user meant
        // "replace this one". So the writer was split in two and Save as goes
        // through the nameless half.
        //
        // What is asserted here is the split, not the dialog: the dialog is a
        // system window, and the only part of it worth testing is whether the
        // writer behind it honours what it was handed.
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("errasynth_saveas_test");
        dir.deleteRecursively();
        dir.createDirectory();

        osui::sampleedit::Pcm baked;
        baked.buffer.setSize (1, kFrames);
        baked.buffer.copyFrom (0, 0, a.data(), kFrames);
        baked.sampleRate = kRate;

        const osui::sampleedit::Edit plain;        // the whole file, no fades, no level

        // D14. The name is used verbatim - no `_edit`, nothing appended.
        {
            const auto target = dir.getChildFile ("my hit.wav");
            juce::String why;
            const bool ok = osui::sampleedit::writeBakedFile (baked, plain, target, why);
            check ("Save as uses the name it was given, not the drag's rule",
                   ok && target.existsAsFile() && target.getFileName() == "my hit.wav",
                   "wrote \"" + target.getFileName().toStdString() + "\""
                       + " why=\"" + why.toStdString() + "\"");
        }

        // D15. A folder that does not exist yet is made rather than refused.
        {
            const auto target = dir.getChildFile ("a").getChildFile ("b").getChildFile ("deep.wav");
            juce::String why;
            const bool ok = osui::sampleedit::writeBakedFile (baked, plain, target, why);
            check ("a folder the user typed is created if it is missing",
                   ok && target.existsAsFile(),
                   target.getFullPathName().toStdString() + " why=\"" + why.toStdString() + "\"");
        }

        // D16. Saving over a name replaces that file. The dialog already asked
        // "replace it?" - moving aside to `name 2.wav` would answer that
        // question with something the user did not ask for.
        {
            const auto target = dir.getChildFile ("replace.wav");
            juce::String why;
            osui::sampleedit::writeBakedFile (baked, plain, target, why);
            const auto firstSize = target.getSize();

            osui::sampleedit::Edit half = plain;
            half.out = 0.5f;
            osui::sampleedit::writeBakedFile (baked, half, target, why);
            const auto secondSize = target.getSize();

            int wavs = 0;
            for (const auto& entry : juce::RangedDirectoryIterator (dir, false, "replace*"))
                if (entry.getFile().hasFileExtension ("wav"))
                    ++wavs;

            check ("saving over the same name replaces it instead of moving aside",
                   wavs == 1 && secondSize > 0 && secondSize < firstSize,
                   "files named replace*= " + std::to_string (wavs)
                       + ", bytes " + std::to_string (firstSize) + " -> "
                       + std::to_string (secondSize));
        }

        // D17. The writer's own guard, for the case the page catches first.
        {
            osui::sampleedit::Pcm nothing;                 // no buffer, no rate
            const auto target = dir.getChildFile ("nothing.wav");
            juce::String why;
            const bool ok = osui::sampleedit::writeBakedFile (nothing, plain, target, why);
            check ("nothing behind the picture is refused, with a reason",
                   ! ok && ! target.existsAsFile() && why.isNotEmpty(),
                   "ok=" + std::to_string (ok ? 1 : 0) + " why=\"" + why.toStdString() + "\"");
        }

        // D18-D20. The name the dialog offers first.
        {
            const auto one  = osui::sampleedit::saveAsDefaultFile (dir, "kick");
            const auto two  = osui::sampleedit::saveAsDefaultFile (dir, "kick_edit");
            const auto none = osui::sampleedit::saveAsDefaultFile (dir, "   ");

            check ("the offered name carries no _edit",
                   one.getFileName() == "kick.wav",
                   "\"kick\" -> \"" + one.getFileName().toStdString() + "\"");

            check ("a name that already ends in _edit is not doubled",
                   two.getFileName() == "kick.wav",
                   "\"kick_edit\" -> \"" + two.getFileName().toStdString() + "\"");

            check ("a blank name still offers something",
                   none.getFileName() == "sample.wav",
                   "\"   \" -> \"" + none.getFileName().toStdString() + "\"");
        }

        // D21. The drag's path is unchanged by the split - it still names the
        // file itself, `_edit` and all. A refactor that quietly made the drag
        // adopt Save as's naming would break every host that already imported
        // the previous export.
        {
            juce::String why;
            const auto out = osui::sampleedit::bakeToFile (baked, plain, dir, "kick", why);
            check ("the drag's own path still appends _edit",
                   out.existsAsFile() && out.getFileName() == "kick_edit.wav",
                   "\"" + out.getFileName().toStdString() + "\" why=\""
                       + why.toStdString() + "\"");
        }

        // D22. And the two share the audio: same baked, same edit, same bytes.
        // This is the whole reason for the split - "a clip that sounds right in
        // one cannot be wrong in the other".
        {
            osui::sampleedit::Edit shaped = plain;
            shaped.in = 0.1f;
            shaped.out = 0.9f;
            shaped.fadeIn = 0.05f;
            shaped.fadeOut = 0.07f;
            shaped.curveIn = osui::sampleedit::kCurveMin;
            shaped.curveOut = osui::sampleedit::kCurveS;
            shaped.levelDb = -3.0f;

            juce::String why;
            const auto viaDrag = osui::sampleedit::bakeToFile (baked, shaped, dir, "same", why);
            const auto viaSave = dir.getChildFile ("saved elsewhere.wav");
            const bool wrote = osui::sampleedit::writeBakedFile (baked, shaped, viaSave, why);

            juce::MemoryBlock left, right;
            const bool readLeft  = viaDrag.loadFileAsData (left);
            const bool readRight = viaSave.loadFileAsData (right);

            check ("both exits write the same bytes for the same edit",
                   wrote && readLeft && readRight && left == right,
                   std::to_string (left.getSize()) + " bytes from the drag, "
                       + std::to_string (right.getSize()) + " from Save as");
        }

        dir.deleteRecursively();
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
