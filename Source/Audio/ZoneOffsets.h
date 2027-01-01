#pragma once
#include "../PluginProcessor.h"
#include "sample_source.h"
#include <algorithm>
#include <cmath>

namespace erra_sample
{
    // Construct only for a real mutation. Selection, audition, live drag
    // previews and invalid input leave the current undo/redo branch intact.
    struct ZoneEdit
    {
        explicit ZoneEdit (ErraSynthAudioProcessor& p) : owner (p) { owner.beginSampleGesture(); }
        ~ZoneEdit() { owner.endUndoGesture(); }
        ZoneEdit (const ZoneEdit&) = delete;
        ZoneEdit& operator= (const ZoneEdit&) = delete;

    private:
        ErraSynthAudioProcessor& owner;
    };

    // One discrete edit in an initialised editor. Read the version when
    // opening the field and again after success. A row index alone cannot
    // identify a zone across bank changes.
    inline bool commitOffsets (ErraSynthAudioProcessor& processor, int index,
                               int expectedVersion, float cents, float pan)
    {
        if (! juce::MessageManager::existsAndIsCurrentThread() || processor.moduleEditBusy()
            || ! std::isfinite (cents) || ! std::isfinite (pan)) return false;
        auto* sample = processor.engine().getSample();
        if (! sample || expectedVersion != sample->getBankVersion()
            || index < 0 || index >= sample->zoneCount()) return false;
        cents = std::clamp (cents, -100.f, 100.f);
        pan = std::clamp (pan, -1.f, 1.f);
        if (sample->zone (index).fine_tune_cents == cents && sample->zone (index).pan_offset == pan)
            return false;

        ZoneEdit edit (processor);
        return sample->getBankVersion() == expectedVersion && sample->setZoneOffsets (index, cents, pan);
    }
}
