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
    p->releaseResources();
    return failures ? 1 : 0;
}
