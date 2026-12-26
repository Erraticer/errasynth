// Run only with a disposable profile and a local library. Arguments:
// absolute .SerumPreset, ordinary zone count, extended zone count (0 for no offer), replaces noise (0/1).
#include "PluginProcessor.h"
#include "sample_source.h"
#include <cstdio>

#define VERIFY(x) do { if (!(x)) { std::fprintf (stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (false)

int main (int argc, char** argv)
{
    VERIFY (argc == 5 && std::getenv ("ERRA_SYNTH_SETTINGS_DIR") && std::getenv ("ERRA_SYNTH_PORT"));
    juce::ScopedJuceInitialiser_GUI gui;
    auto p = std::make_unique<ErraSynthAudioProcessor>();
    p->setRateAndBufferSizeDetails (48000, 128);
    p->prepareToPlay (48000, 128);
    const juce::File file (argv[1]);
    const int ordinary = std::atoi (argv[2]), extended = std::atoi (argv[3]);
    const bool noise = std::atoi (argv[4]) != 0;
    VERIFY (p->canQueueSerum2 (file));
    auto wait = [] (const bool& finished)
    {
        for (int i = 0; ! finished && i < 3000; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        return finished;
    };
    auto state = [&]
    {
        juce::MemoryBlock bytes;
        p->getStateInformation (bytes);
        return bytes;
    };
    using Approval = ErraSynthAudioProcessor::BankApproval;
    Approval offer;
    bool finished = false, loaded = false, stale = false;
    auto review = [&]
    {
        finished = false;
        offer.reset();
        p->requestSerum2 (file, {}, {}, [&] (Approval result)
        {
            offer = std::move (result);
            finished = true;
        });
        return wait (finished);
    };
    auto load = [&] (Approval approval)
    {
        finished = false;
        p->requestSerum2 (file, [&] (bool ok, bool cancelled)
        {
            loaded = ok;
            stale = cancelled;
            finished = true;
        }, {}, {}, std::move (approval));
        return wait (finished);
    };
    auto count = [&] { return p->engine().getSample()->zoneCount(); };
    VERIFY (load ({}) && loaded && ! stale);
    std::printf ("standard %d zones, %zu project bytes\n", count(), state().getSize());
    VERIFY (count() == ordinary);
    const auto initial = state();
    const auto pos = p->undoPosition(), depth = p->undoDepth();
    auto unchanged = [&] { return initial == state() && p->undoPosition() == pos && p->undoDepth() == depth; };
    VERIFY (initial.getSize() > 0 && review() && unchanged());
    VERIFY ((bool) offer == (extended != 0));
    if (offer)
    {
        std::printf ("offer osc %d, %d zones, %llu playback bytes, %llu embedded bytes, noise %d\n",
                     offer->oscillator, offer->zones, (unsigned long long) offer->playback,
                     (unsigned long long) offer->encoded, (int) offer->replacesNoise);
        VERIFY (offer->zones == extended && offer->replacesNoise == noise);
        VERIFY (offer->playback > 0 && offer->playback <= (256ull << 20) && offer->encoded > 0);
        // Cancelling the dialog just drops this token. No second job is queued.
        offer.reset();
        VERIFY (unchanged() && review() && offer);
        auto mismatch = std::make_shared<serum2::BankOffer> (*offer);
        mismatch->replacesNoise = ! noise;
        VERIFY (load (mismatch) && ! loaded && ! stale && unchanged());
        VERIFY (review() && offer);
        VERIFY (p->setControlValue ("osc_1_wave_frame", 123.f));
        const auto edited = state();
        VERIFY (load (offer) && ! loaded && stale && state() == edited);
        VERIFY (review() && offer && load (offer) && loaded && ! stale && count() == extended);
        auto saved = state();
        std::printf ("expanded %d zones, %zu project bytes\n", count(), saved.getSize());
        VERIFY (saved.getSize() > 0);
        VERIFY (load (offer) && stale && ! loaded && count() == extended);
        VERIFY (p->undo() && count() == ordinary);
        VERIFY (p->redo() && count() == extended);
        VERIFY (load ({}) && loaded && count() == ordinary);
        p->setStateInformation (saved.getData(), (int) saved.getSize());
        VERIFY (count() == extended);
        std::puts ("PASS decline, layer mismatch, edit invalidation, one-shot, undo/redo, standard, reopen");
    }
    else
        std::puts ("PASS no expanded offer, standard state and undo cursor preserved");
    p->setStateInformation (initial.getData(), (int) initial.getSize());
    VERIFY (count() == ordinary);
    p->releaseResources();
    return 0;
}
