// Offline regression for the FX processor. Run with an isolated user profile.
#include "PluginProcessor.h"
#include "sound_engine.h"
#include "value.h"
#include "value_bridge.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace
{
using Fx = ErraSynthAudioProcessor;
using Buffer = juce::AudioBuffer<float>;
#define REQUIRE(x) do { if (! (x)) { std::printf ("FAIL %d %s\n", __LINE__, #x); std::exit (1); } } while (false)

void prepare (Fx& fx, double rate)
{
    fx.setRateAndBufferSizeDetails (rate, 128);
    fx.prepareToPlay (rate, 128);
    REQUIRE (fx.getLatencySamples() == 2);
}

void checkBypass()
{
    auto fx = std::make_unique<Fx>();
    fx->reset();
    prepare (*fx, 48000);
    juce::MidiBuffer midi;
    auto* bypass = fx->getBypassParameter();
    REQUIRE (bypass != nullptr);
    bypass->setValueNotifyingHost (1.0f);
    for (int resetCount : { 0, 1, 2 })
    {
        Buffer end (2, 127), empty (2, 0), next (2, 4);
        end.clear();
        end.setSample (0, 125, 0.25f);
        end.setSample (1, 126, -0.5f);
        fx->processBlock (end, midi);
        for (int i = 0; i < resetCount; ++i)
            fx->reset();
        fx->processBlock (empty, midi);
        next.clear();
        next.setSample (0, 0, -0.125f);
        next.setSample (1, 1, 0.375f);
        fx->processBlock (next, midi);
        REQUIRE (next.getSample (0, 0) == (resetCount ? 0.f : 0.25f));
        REQUIRE (next.getSample (1, 1) == (resetCount ? 0.f : -0.5f));
        REQUIRE (next.getSample (0, 2) == -0.125f && next.getSample (1, 3) == 0.375f);
    }
    fx->releaseResources();
    std::puts ("PASS two-sample bypass latency across odd blocks and host resets");
}

void checkTail (const std::string& effect, const char* parameter, float value)
{
    auto fx = std::make_unique<Fx>();
    prepare (*fx, 48000);
    const auto& controls = fx->engine().getEngine()->getControls();
    controls.at (effect + "_on")->set (1.f);
    controls.at (parameter)->set (value);
    if (effect == "filter_fx") controls.at ("filter_fx_resonance")->set (0.35f);
    Buffer b (2, 128);
    juce::MidiBuffer midi;
    auto render = [&] (bool tone)
    {
        float peak = 0.f;
        for (int block = 0; block < 144; ++block)
        {
            b.clear();
            if (tone)
                for (int i = 0; i < 128; ++i)
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        const double phase = juce::MathConstants<double>::twoPi * (440 + ch * 220)
                                           * (block * 128 + i) / 48000.0;
                        b.setSample (ch, i, float (0.24 * std::sin (phase)));
                    }
            fx->processBlock (b, midi);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 128; ++i)
                {
                    const float x = b.getSample (ch, i);
                    REQUIRE (std::isfinite (x));
                    peak = juce::jmax (peak, std::abs (x));
                }
        }
        return peak;
    };
    // First prove this configuration has an audible tail without a host reset.
    REQUIRE (render (true) > 1.e-4f);
    const float natural = render (false);
    REQUIRE (render (true) > 1.e-4f);
    fx->reset();
    const float residual = render (false);
    fx->releaseResources();
    std::printf ("%s %g continuous=%g reset=%g\n", parameter, value, natural, residual);
    REQUIRE (natural > 1.e-5f && residual < 1.e-6f);
}

void checkPrepare (double rate)
{
    auto fx = std::make_unique<Fx>();
    prepare (*fx, 48000);
    auto* engine = fx->engine().getEngine();
    engine->getControls().at ("oversampling")->set (1.f);
    engine->checkOversampling();
    auto* bridge = fx->findBridge ("oversampling");
    REQUIRE (bridge && bridge->getParameterIndex() >= 0);
    fx->getParameters()[bridge->getParameterIndex()]->setValueNotifyingHost (2.f / 3.f);
    fx->releaseResources();
    prepare (*fx, rate);
    REQUIRE (engine->getOversamplingAmount() == 2); // index for 4x, before rate scaling
    juce::MemoryBlock state;
    fx->getStateInformation (state);
    REQUIRE (state.getSize() != 0);
    auto impulse = [] (Fx& p)
    {
        Buffer b (2, 128);
        juce::MidiBuffer midi;
        b.clear();
        b.setSample (0, 7, 0.42f);
        b.setSample (1, 39, -0.21f);
        p.processBlock (b, midi);
        REQUIRE (b.getMagnitude (0, 128) > 1.e-5f);
        return b;
    };
    auto a = impulse (*fx);
    auto other = std::make_unique<Fx>();
    prepare (*other, rate);
    other->setStateInformation (state.getData(), int (state.getSize()));
    auto b = impulse (*other);
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < 128; ++i)
            REQUIRE (std::abs (a.getSample (c, i) - b.getSample (c, i)) < 1.e-6f);
    other->releaseResources();
    fx->releaseResources();
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    checkBypass();
    checkPrepare (48000);
    checkPrepare (96000);
    std::puts ("PASS FX oversampling on prepare and project reload");
    checkTail ("reverb", "reverb_delay", 0.197f);
    checkTail ("chorus", "chorus_feedback", 0.6f);
    checkTail ("distortion", "distortion_filter_order", 1.f);
    checkTail ("distortion", "distortion_filter_order", 2.f);
    for (int model = 0; model < 8; ++model)
        checkTail ("filter_fx", "filter_fx_model", float (model));
    std::puts ("PASS FX stream reset and uninterrupted tails");
}
