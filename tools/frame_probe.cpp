// Differential test for the oscillator's alternating FFT buffers. See frame_reuse_test.py.
#include "PluginProcessor.h"
#include "wavetable_creator.h"
#include "wave_frame.h"
#include <chrono>
#include <cstdio>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc != 5) return 1;
    const int rate = juce::String (argv[1]).getIntValue();
    const int size = juce::String (argv[2]).getIntValue();
    const int mode = juce::String (argv[3]).getIntValue();
    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (argv[4]);
    if (rate < 8000 || rate > 192000 || size < 16 || size > 2048 ||
        mode < 0 || mode > 6 || file.exists()) return 2;

    std::unique_ptr<ErraSynthAudioProcessor> synths[2];
    const int instances = mode == 4 ? 2 : 1;
    for (int i = 0; i < instances; ++i)
    {
        synths[i] = std::make_unique<ErraSynthAudioProcessor>();
        auto& p = *synths[i];
        p.setRateAndBufferSizeDetails (rate, size);
        p.prepareToPlay (rate, size);
        p.engine().getWavetableCreator (0)->initPredefinedWaves();
        if (p.engine().getWavetable (0)->getAllData()->num_frames < 27) return 3;
        p.setControlValue ("osc_1_on", 1);
        p.setControlValue ("osc_2_on", 0);
        p.setControlValue ("osc_3_on", 0);
        p.setControlValue ("osc_1_random_phase", 0);
        p.setControlValue ("osc_1_unison_voices", 4);
        p.setControlValue ("osc_1_spectral_unison", 1);
        p.setControlValue ("osc_1_stereo_spread", 1);
        p.setControlValue ("osc_1_frame_blend", 1);
        p.setControlValue ("osc_1_wave_frame", 25.25f + i);
    }

    const int interval = (rate / 6 + size - 1) / size;
    const int blocks = interval * (mode == 1 ? 23 : 12);
    juce::AudioBuffer<float> audio (2, size);
    juce::MidiBuffer midi;
    std::vector<float> samples ((size_t) blocks * size * 2 * instances);
    auto out = samples.begin();
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    for (int block = 0; block < blocks; ++block)
    {
        const int step = block / interval;
        for (int i = 0; i < instances; ++i)
        {
            auto& p = *synths[i];
            midi.clear();
            if (block == 0)
                for (int note : { 45, 63 })
                    midi.addEvent (juce::MidiMessage::noteOn (1, note + i, 0.55f), 0);

            if (block % interval == 0)
            {
                if (mode == 0)
                {
                    constexpr int notes[] = { 0, 12, 22, 36, 46, 56, 71, 87, 96, 109, 120, 127 };
                    if (step) midi.addEvent (juce::MidiMessage::noteOff (1, notes[step - 1]), 0);
                    midi.addEvent (juce::MidiMessage::noteOn (1, notes[step], 0.72f), 0);
                    midi.addEvent (juce::MidiMessage::pitchWheel (1, step % 2 ? 14000 : 4800), size / 2);
                }
                else if (mode == 1)
                {
                    // Return to plain rendering after every spectral morph.
                    p.setControlValue ("osc_1_spectral_morph_type", step % 2 ? (step + 1) / 2 : 0);
                    p.setControlValue ("osc_1_spectral_morph_amount", 0.31f + 0.02f * step);
                }
                else if (mode == 2)
                {
                    p.setControlValue ("osc_1_unison_voices", step % 2 ? 8 : 3);
                    p.setControlValue ("osc_1_frame_spread", step % 2 ? 78.5f : -15.25f);
                    p.setControlValue ("osc_1_wave_frame", step * 23.125f);
                    p.setControlValue ("osc_1_frame_blend", step % 3 != 0);
                }
                else if ((mode == 3 || mode == 4) && i == 0 && step)
                {
                    auto* table = p.engine().getWavetable (0);
                    const auto version = table->getVersion();
                    vital::WaveFrame frame;
                    for (int j = 0; j < frame.kWaveformSize; ++j)
                        frame.time_domain[j] = 0.75f * std::sin (juce::MathConstants<float>::twoPi
                                                                 * (step + 1) * j / frame.kWaveformSize);
                    frame.toFrequencyDomain();
                    table->loadWaveFrame (&frame, 25 + step % 2);
                    if (table->getVersion() != version) return 4;
                }
            }
            if (mode == 5)
                p.setControlValue ("osc_1_wave_frame", 10.25f + std::fmod (block * 0.753f, 120.f));
            // Mode 6 holds a fractional frame for the full render.
            audio.clear();
            p.processBlock (audio, midi);
            for (int ch = 0; ch < 2; ++ch)
                out = std::copy_n (audio.getReadPointer (ch), size, out);
        }
    }
    const auto elapsed = std::chrono::duration<double, std::milli> (Clock::now() - start);
    bool audible = false;
    for (float sample : samples)
    {
        if (! std::isfinite (sample)) return 5;
        audible |= std::abs (sample) > 1.e-5f;
    }
    if (! audible || ! file.appendData (samples.data(), samples.size() * sizeof (float))) return 6;
    std::printf ("%.3f\n", elapsed.count() * rate / (blocks * size));
    return 0;
}
