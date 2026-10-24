#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

#include <string>
#include <vector>

#include "wavetable_creator.h"     // WavetableCreator
#include "wavetable_group.h"       // WavetableGroup
#include "file_source.h"           // FileSource, its fade and phase styles
#include "wave_frame.h"            // vital::WaveFrame::kWaveformSize

// ============================================================================
//  One 2048-point period in, one wavetable out.
//
//  Why this is not `applyAudioFile` (Source/WavetableImport.h)
//  -----------------------------------------------------------
//  That helper hands a *recording* to vital's own converters: it decides the
//  window, walks the start positions, and produces up to 257 frames. Here the
//  cycle has already been chosen - Syntheon cut it, resampled it to 2048 points
//  and min/max normalised it - so any converter that re-derives the window
//  would be re-deciding something that has already been decided, and every
//  re-decision is a place the result can drift from the model's.
//
//  What is used instead is the plainest thing in vital's wavetable model: a
//  FileSource whose buffer *is* the cycle, whose window is exactly one frame
//  (2048 samples), with a single keyframe at position 0. `kWaveformSize` of
//  buffer + a 2048-sample window + `kNoInterpolate` means frame i reads
//  samples [i, i + 2048) of the buffer with no fade, no phase reset and no
//  cross-frame blend - i.e. it hands back the cycle untouched. One keyframe at
//  position 0 makes the table exactly one frame long (WavetableCreator::render
//  sizes the table to last_keyframe + 1), which is what a single-cycle table is.
//
//  Why it must go through the creator at all
//  -----------------------------------------
//  The table is *state*, not a picture. A preset stores the creator's groups
//  (FileSource::stateToJson base64s the buffer as int16 PCM), and loading it
//  back re-renders from that state. Writing samples straight into
//  Wavetable::loadWaveFrame would produce the right sound for exactly as long as
//  the editor stayed open, then lose it on save - the kind of bug that looks
//  like "the wavetable does not survive a reload".
// ============================================================================
namespace osmatch
{
    /**
        Replaces osc-0's wavetable with `table` (2048 points in [-1, 1]).

        Returns false when the creator is not there or the table is the wrong
        size; both are programming errors, not user errors, so the caller is
        expected to say so rather than to soldier on with a half-built table.
    */
    inline bool installSingleFrameTable (WavetableCreator& creator,
                                         const std::vector<float>& table,
                                         const juce::String& name)
    {
        if ((int) table.size() != vital::WaveFrame::kWaveformSize)
            return false;

        creator.clear();

        auto* group  = new WavetableGroup();
        auto* source = new FileSource();

        //  loadBuffer copies, so the caller's vector does not have to outlive
        //  the render.
        const int size = (int) table.size();
        source->loadBuffer (table.data(), size, (int) vital::WaveFrame::kDefaultSampleRate);

        //  The window is one whole frame, so `frequency_ratio` comes out as
        //  window/frame = 1.0 and the table plays at whatever note it is played
        //  at. A shorter window would make the oscillator read the cycle faster
        //  and put the patch in the wrong octave.
        source->setWindowSize ((double) size);
        source->setFadeStyle (FileSource::kNoInterpolate);
        source->setPhaseStyle (FileSource::PhaseStyle::kNone);

        //  One keyframe at 0. Not two: the second keyframe is what makes a
        //  table multi-frame, and this table is a single cycle by construction.
        source->insertNewKeyframe (0);
        source->getKeyframe (0)->setStartPosition (0.0);

        group->addComponent (source);
        creator.addGroup (group);

        //  The name is not decoration: it is what the wavetable display and the
        //  preset browser show, and leaving it as the init table's name means
        //  every converted patch claims to be "Basic Shapes".
        if (name.isNotEmpty())
            creator.setName (name.toStdString());

        creator.render();
        return creator.getWavetable() != nullptr
            && creator.getWavetable()->numFrames() >= 1;
    }
}
