// Disposable ErraSynth processor probe. Build with ZONE_REFERENCE=1 against
// the original library to compare unmodified PCM and parameter IDs.
#include "PluginProcessor.h"
#include "sample_source.h"
#include "usermod/wasm_module_chain.h"
#if ! ZONE_REFERENCE
 #include "Audio/ZoneOffsets.h"
#endif
#include <cmath>
#include <cstdio>
#include <limits>
#include <fstream>

#define REQUIRE(x) do { if (!(x)) { std::printf ("FAIL %d %s\n", __LINE__, #x); return 1; } } while (false)

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto p = std::make_unique<ErraSynthAudioProcessor>();
    p->setRateAndBufferSizeDetails (48000, 128);
    p->prepareToPlay (48000, 128);
    auto* s = p->engine().getSample();
    std::vector<float> a (96000), b (96000);
    for (int i = 0; i < 96000; ++i)
    {
        a[(size_t) i] = .18f * (float) std::sin (juce::MathConstants<double>::twoPi * 220 * i / 48000);
        b[(size_t) i] = .18f * (float) std::sin (juce::MathConstants<double>::twoPi * 660 * i / 48000);
    }
    s->loadSample (a.data(), 96000, 48000);
    s->setZoneRange (0, 0, 59);
    s->setZoneRoot (0, 59);
    REQUIRE (s->addZone (vital::Sample::Zone {}) == 1);
    s->setZoneSample (1, b.data(), 96000, 48000);
    s->setZoneRange (1, 60, 127);
    s->setZoneRoot (1, 60);
    for (auto n : { "osc_1_on", "osc_2_on", "osc_3_on", "sample_random_phase",
                    "sample_loop", "sample_bounce", "sample_pan", "sample_tune", "sample_transpose" })
        p->setControlValue (n, 0.f);
    p->setControlValue ("sample_on", 1);
    p->setControlValue ("sample_level", .55f);
    p->setControlValue ("sample_keytrack", 1);
    juce::AudioBuffer<float> audio (2, 128);
    juce::MidiBuffer midi;
    auto block = [&] { audio.clear(); p->processBlock (audio, midi); midi.clear(); };
    struct Stats { double hz, l, r; };
    std::ofstream pcm;
    if (argc == 2)
    {
        pcm.open (argv[1], std::ios::binary | std::ios::trunc);
        REQUIRE (pcm.is_open());
        std::ofstream ids (std::string (argv[1]) + ".ids");
        for (auto* param : p->getParameters())
            ids << p->getParameterID (param->getParameterIndex()).toStdString() << '\t'
                << param->getName (256).toStdString() << '\n';
    }
    auto hear = [&] (int note, const char* label)
    {
        const bool both = note < 0;
        for (int i = 0; i < 375; ++i) block();
        for (int key : { 59, 60 })
            if (both || key == note) midi.addEvent (juce::MidiMessage::noteOn (1, key, .8f), 0);
        double l = 0, r = 0, first = 0, last = 0, prev = 0;
        int count = 0;
        for (int h = 0; h < 375; ++h)
        {
            block();
            if (pcm.is_open())
                for (int ch = 0; ch < 2; ++ch)
                    pcm.write ((const char*) audio.getReadPointer (ch), 128 * sizeof (float));
            if (h < 100) continue;
            for (int i = 0; i < 128; ++i)
            {
                const double x = audio.getSample (0, i), y = audio.getSample (1, i);
                l += x*x;
                r += y*y;
                const double v = x + y;
                if (prev < 0 && v >= 0)
                {
                    last = h * 128 + i - v / (v - prev);
                    if (count++ == 0) first = last;
                }
                prev = v;
            }
        }
        for (int key : { 59, 60 })
            if (both || key == note) midi.addEvent (juce::MidiMessage::noteOff (1, key), 0);
        block();
        Stats m { count > 1 ? 48000.0 * (count - 1) / (last - first) : 0,
                  std::sqrt (l / 35200), std::sqrt (r / 35200) };
        std::printf ("%s key %d Hz %.4f RMS %.7f %.7f\n", label, note, m.hz, m.l, m.r);
        return m;
    };
    const auto plain = hear (59, "plain");
    const auto next = hear (60, "plain");
    REQUIRE (std::abs (plain.hz - 220) < .3 && std::abs (next.hz - 660) < .3);
    p->setControlValue ("sample_tune", .25f);
    p->setControlValue ("sample_pan", -.25f);
    const auto global = hear (59, "global");
    hear (60, "global");
    hear (-1, "global chord");
    REQUIRE (std::abs (global.hz - 220 * std::exp2 (25. / 1200)) < .3 && global.l > global.r);
    if (pcm.is_open()) pcm.close();
   #if ! ZONE_REFERENCE
    auto settle = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (350); };
    settle();
    p->commitUndoPoint();
    const auto depth = p->undoDepth();
    const int version = s->getBankVersion();
    using erra_sample::commitOffsets;
    REQUIRE (! commitOffsets (*p, 0, version, 0, 0));
    REQUIRE (! commitOffsets (*p, 0, version, std::numeric_limits<float>::infinity(), 0));
    REQUIRE (! commitOffsets (*p, 2, version, 5, 0));
    REQUIRE (s->getBankVersion() == version);
    REQUIRE (commitOffsets (*p, 1, version, 75, .75f));
    REQUIRE (s->getBankVersion() == version + 1 && ! commitOffsets (*p, 0, version, 20, .1f));
    settle();
    REQUIRE (p->undoDepth() == depth + 1);
    const auto neighbour = hear (59, "unchanged neighbour");
    REQUIRE (std::abs (global.l - neighbour.l) < .00001 && std::abs (global.hz - neighbour.hz) < .01);
    const auto shifted = hear (60, "local + global");
    REQUIRE (std::abs (shifted.hz - 660 * std::exp2 (100. / 1200)) < .3 && shifted.r > 2 * shifted.l);
    REQUIRE (p->undo());
    REQUIRE (s->zone (1).fine_tune_cents == 0 && s->zone (1).pan_offset == 0);
    REQUIRE (p->redo());
    REQUIRE (s->zone (1).fine_tune_cents == 75 && s->zone (1).pan_offset == .75f);
    REQUIRE (commitOffsets (*p, 0, s->getBankVersion(), -25, -.75f));
    settle();
    const auto left = hear (59, "cancel tuning + hard left");
    REQUIRE (std::abs (left.hz - 220) < .3 && left.l > .01 && left.r < 1.e-5);
    const auto chord = hear (-1, "adjacent chord");
    REQUIRE (chord.l > .01 && chord.r > .01);
    juce::MemoryBlock project;
    p->getStateInformation (project);
    REQUIRE (project.getSize() > 0);
    REQUIRE (s->setZoneOffsets (1, 999, -5));
    REQUIRE (s->zone (1).fine_tune_cents == 100 && s->zone (1).pan_offset == -1);
    p->setStateInformation (project.getData(), (int) project.getSize());
    REQUIRE (s->zoneCount() == 2 && s->zone (0).fine_tune_cents == -25 && s->zone (0).pan_offset == -.75f);
    REQUIRE (s->zone (1).fine_tune_cents == 75 && s->zone (1).pan_offset == .75f);
    auto reopened = hear (60, "project");
    REQUIRE (std::abs (reopened.hz - shifted.hz) < .01 && std::abs (reopened.l - shifted.l) < .00001);
    const auto file = juce::File::getCurrentWorkingDirectory().getNonexistentChildFile ("zone-test", ".errasynth");
    REQUIRE (p->savePreset (file));
    REQUIRE (s->setZoneOffsets (1, 0, 0));
    REQUIRE (p->importPreset (file));
    REQUIRE (s->zone (0).fine_tune_cents == -25 && s->zone (1).pan_offset == .75f);
    // Changes to a single field must survive snapshot deduplication on their own.
    settle();
    REQUIRE (commitOffsets (*p, 1, s->getBankVersion(), 20, .75f));
    settle();
    REQUIRE (p->undo() && s->zone (1).fine_tune_cents == 75 && s->zone (1).pan_offset == .75f);
    REQUIRE (p->redo() && s->zone (1).fine_tune_cents == 20);
    REQUIRE (commitOffsets (*p, 1, s->getBankVersion(), 20, .25f));
    settle();
    REQUIRE (p->undo() && s->zone (1).fine_tune_cents == 20 && s->zone (1).pan_offset == .75f);
    REQUIRE (p->redo() && s->zone (1).pan_offset == .25f);
    REQUIRE (s->zone (0).fine_tune_cents == -25 && s->zone (0).pan_offset == -.75f);
    std::puts ("PASS tune-only and pan-only undo and redo");
    vital::Sample mono;
    mono.loadSample (a.data(), 96000, 48000);
    auto old = mono.stateToJson();
    REQUIRE (! old.count ("fine_tune_cents") && ! old.count ("pan_offset"));
    REQUIRE (mono.setZoneOffsets (0, 11.5f, -.4f));
    auto saved = mono.stateToJson();
    mono.jsonToState (old);
    REQUIRE (mono.zone (0).fine_tune_cents == 0 && mono.zone (0).pan_offset == 0);
    mono.jsonToState (saved);
    REQUIRE (mono.zone (0).fine_tune_cents == 11.5f && mono.zone (0).pan_offset == -.4f);
    REQUIRE (mono.splitZone (0, 60) >= 0);
    REQUIRE (mono.zone (1).fine_tune_cents == 11.5f && mono.zone (1).pan_offset == -.4f);
    std::puts ("PASS offsets, adjacent notes, project and native reload, undo/redo, legacy defaults and split");
   #endif
    return 0;
}
