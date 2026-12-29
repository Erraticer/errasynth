// Run only in a disposable test profile. No host or audio device needed.
#include "PluginProcessor.h"
#include "sample_source.h"
#include "usermod/wasm_module_chain.h"
#include <cmath>
#include <cstdio>

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto p = std::make_unique<ErraSynthAudioProcessor>();
    p->setRateAndBufferSizeDetails (48000, 128);
    p->prepareToPlay (48000, 128);
    auto* s = p->engine().getSample();
    int failures = 0;
    auto check = [&] (bool pass, const char* name)
    {
        std::printf ("%s %s\n", pass ? "PASS" : "FAIL", name);
        if (! pass) ++failures;
    };
    juce::AudioBuffer<float> audio (2, 128);
    juce::MidiBuffer midi;
    auto block = [&]
    {
        midi.clear();
        audio.clear();
        p->processBlock (audio, midi);
    };
    auto flat = [&] (float l, float r)
    {
        for (int i = 0; i < 128; ++i)
            if (! (std::abs (audio.getSample (0, i) - l) < 1.e-5f
                   && std::abs (audio.getSample (1, i) - r) < 1.e-5f)) return false;
        return true;
    };
    std::vector<float> zero (8192), a (8192, .25f), b (8192, -.25f);
    s->loadSample (a.data(), 8192, 48000);
    const int z = s->addZone (vital::Sample::Zone {});
    s->setZoneSample (z, zero.data(), a.data(), 8192, 24000);
    s->selectZone (z);
    p->setControlValue ("sample_level", 0.f);
    p->setControlValue ("sample_transpose", 12.f);
    p->setControlValue ("sample_pan", -1.f);
    s->setZoneGain (z, .5f);
    auto play = [&] { p->startSamplePreview(); block(); block(); };
    play();
    check (flat (0.f, .175f) && p->samplePreviewPeak() > .17f, "right-only raw source, module muted");
    check (std::abs (p->samplePreviewPhase() - 128.f / 8192) < 1.e-5f, "24 kHz source at 48 kHz");
    p->stopSamplePreview();
    block();
    check (audio.getSample (1, 0) > audio.getSample (1, 127) && audio.getSample (1, 127) > 0.f,
           "right-channel release ramp");
    block(); block(); block();
    check (flat (0, 0) && p->samplePreviewPhase() < 0, "release stops playback");
    s->setZoneSample (z, a.data(), b.data(), 8192, 96000);
    play();
    check (flat (.175f, -.175f), "opposite phase survives in stereo");
    check (std::abs (p->samplePreviewPhase() - 512.f / 8192) < 1.e-5f, "96 kHz source at 48 kHz");
    s->selectZone (0);
    play();
    check (flat (.175f, .175f), "zone change to mono clears previous right channel");
    for (int i = 2048; i < 6144; ++i) b[(size_t) i] = .5f;
    s->setZoneSample (z, zero.data(), b.data(), 8192, 48000);
    vital::Sample::Edit edit;
    edit.in = .25f;
    edit.out = .75f;
    edit.level_db = -6.f;
    s->setZoneEdit (z, edit);
    s->selectZone (z);
    play();
    check (flat (0, .35f) && std::abs (p->samplePreviewPhase() - .28125f) < 1.e-5f,
           "trim start and highlight, dry stereo");
    s->setZoneSample (z, zero.data(), zero.data(), 8192, 48000);
    block();
    check (flat (0, .35f), "playing private copy survives replacement");
    for (int i = 3; i < 31; ++i) block();
    check (flat (0, .35f) && p->samplePreviewPhase() > .73f, "trim end approached at source rate");
    block(); block();
    check (flat (0, 0) && p->samplePreviewPhase() < 0, "natural end");
    play();
    check (flat (0, 0) && p->samplePreviewPeak() == 0, "silent stereo");
    s->selectZone (s->addZone (vital::Sample::Zone {}));
    play();
    check (flat (0, 0) && p->samplePreviewPhase() < 0, "empty zone resets audition");
    juce::AudioBuffer<float> clip (2, 8192);
    clip.clear();
    clip.copyFrom (1, 0, a.data(), 8192);
    auto id = p->startWavePreview (clip, 48000);
    block(); block();
    check (p->ownsWavePreview (id) && flat (0, .175f), "AI stereo and ownership");
    s->selectZone (0);
    play();
    check (! p->ownsWavePreview (id) && flat (.175f, .175f), "new sample supersedes AI owner");
    clip.copyFrom (0, 0, a.data(), 8192);
    osui::sampleedit::Edit shape;
    shape.levelDb = -6.f;
    p->startTakePreview (clip, 48000, shape);
    block(); block();
    const float expected = .175f * shape.levelGain();
    check (flat (expected, expected), "REC shape and level");
    clip.clear (0, 0, 8192);
    p->startTakePreview (clip, 48000, shape);
    block(); block();
    check (flat (0.f, expected), "REC right channel and level");

    // Deliberately distinct channels, loud unselected regions, and a boost.
    // A left-only preview or an independent per-channel limiter cannot pass.
    shape.in = .25f;
    shape.out = .75f;
    shape.levelDb = 6.f;
    for (int i = 0; i < clip.getNumSamples(); ++i)
    {
        clip.setSample (0, i, i < 2048 || i >= 6144 ? 2.f : .50f);
        clip.setSample (1, i, -1.25f);
    }
    p->startTakePreview (clip, 48000, shape);
    block(); block();
    check (flat (.28f, -.7f) && std::abs (p->samplePreviewPhase() - .28125f) < 1.e-5f,
           "REC trim starts in place, linked gain matches stereo export");
    check (p->samplePreviewPeak() <= .70001f && clip.getSample (1, 4000) == -1.25f,
           "REC preview headroom without changing the take");

    shape.fadeIn = .125f;
    shape.fadeOut = .175f;
    osui::sampleedit::Pcm source;
    source.buffer.makeCopyOf (clip);
    source.sampleRate = 48000.;
    auto baked = osui::sampleedit::bake (source, shape);
    if (baked.getNumSamples() != 4096 || baked.getNumChannels() != 2)
    {
        check (false, "REC export window");
        return 1;
    }
    p->startTakePreview (clip, 48000, shape);
    clip.clear();
    float error = 0.f;
    for (int n = 0; n < 32; ++n)
    {
        block();
        if (n == 0) continue; // preview-only click suppression
        for (int i = 0; i < 128; ++i)
            for (int c = 0; c < 2; ++c)
                error = std::max (error, std::abs (audio.getSample (c, i)
                    - baked.getSample (c, n * 128 + i) * errasynth::SamplePreview::kGain));
    }
    check (error < 1.e-5f, "REC full stereo fades follow the exported edit on an independent copy");
    block();
    check (flat (0, 0) && p->samplePreviewPhase() < 0, "REC stops at trim end");
    shape.reset();
    juce::AudioBuffer<float> mono (1, 8192);
    mono.copyFrom (0, 0, a.data(), 8192);
    mono.setSample (0, 0, -.25f);
    p->startTakePreview (mono, 24000, shape);
    block(); block();
    check (flat (.175f, .175f) && std::abs (p->samplePreviewPhase() - .015625f) < 1.e-5f,
           "REC mono after stereo, 24 kHz into 48 kHz");
    for (int i = 2; i < 128; ++i) block();
    check (std::abs (audio.getSample (0, 0) - .175f) < 1.e-5f
           && audio.getSample (0, 100) > 0.f && audio.getSample (0, 100) < .175f
           && audio.getSample (0, 127) == 0.f, "REC one-shot softens only its edge without wrapping");
    block();
    check (flat (0, 0) && p->samplePreviewPhase() < 0, "REC one-shot ends at source length");
    source.buffer.clear();
    for (int i = 0; i < 8192; ++i)
        source.buffer.setSample (1, i, .95f * std::cos ((i - 4095) * 220.f * juce::MathConstants<float>::twoPi / 48000.f));
    const auto snapped = osui::sampleedit::snapToZeroCrossing (source, 4096, 256);
    check (std::abs (snapped - 4096) <= 256 && source.buffer.getMagnitude (snapped - 1, 2) < .03f,
           "right-only clip snaps near a real crossing");
    shape.out = .5f; // deliberate hard cut at the crest
    p->startTakePreview (source.buffer, 48000, shape);
    for (int i = 0; i < 32; ++i) block();
    float maxStep = 0.f;
    for (int i = 1; i < 128; ++i)
        maxStep = std::max (maxStep, std::abs (audio.getSample (1, i) - audio.getSample (1, i - 1)));
    check (audio.getSample (1, 127) == 0.f && maxStep < .035f && p->samplePreviewPeak() > .66f
           && osui::sampleedit::bake (source, shape).getSample (1, 4095) == .95f,
           "right-only hard edge softened in monitor only");
    shape.reset();
    const auto oldPress = p->startTakePreview (mono, 48000, shape);
    const auto newLoop = p->startSlicePreview (mono, 48000, true);
    check (oldPress && newLoop && ! p->stopOwnedPreview (oldPress), "late REC release cannot stop a newer slice");
    for (int i = 0; i < 6; ++i) block();
    check (flat (.175f, .175f) && p->stopOwnedPreview (newLoop), "slice owner can release its loop");
    p->startTakePreview (mono, 48000, shape);
    block(); block();
    check (flat (.175f, .175f), "REC audible before offline bounce");
    p->setNonRealtime (true);
    block();
    check (flat (0, 0) && p->samplePreviewPhase() < 0, "held REC audition excluded from first offline block");
    s->selectZone (0);
    check (! p->startTakePreview (mono, 48000, shape) && ! p->startSamplePreview()
           && ! p->startWavePreview (mono, 48000) && ! p->startSlicePreview (mono, 48000, true),
           "offline processing declines all monitor presses");
    p->setNonRealtime (false);
    block(); block();
    check (flat (0, 0) && p->samplePreviewPhase() < 0, "no stale audition after bounce");
    p->startTakePreview (mono, 48000, shape);
    block();
    p->releaseResources();
    p->prepareToPlay (48000, 128);
    block(); block();
    check (flat (0, 0) && p->samplePreviewPhase() < 0, "a reconfigured device cannot revive a held audition");
    p->releaseResources();
    return failures ? 1 : 0;
}
