// Temporary in-memory instance for external client smoke tests. No audio device,
// editor, saved standalone state or DAW project. Default lifetime 90s.
#include "PluginProcessor.h"
#include <cstdio>
#include "sample_source.h"
#include "usermod/wasm_module_chain.h"
#if JUCE_WINDOWS
#include "ui/AgentPanel.h"
#include "ui/AiPage.h"
#endif

#include "CallbackBenchmark.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto p = std::make_unique<ErraSynthAudioProcessor>();
    p->setRateAndBufferSizeDetails (48000, 256);
    p->prepareToPlay (48000, 256);
    if (! p->getControlPort()) return 1;
    if (argc == 2 && juce::String (argv[1]) == "--benchmark")
    {
        const int result = erra_probe::benchmark (*p);
        p->releaseResources();
        return result;
    }
   #if JUCE_WINDOWS
    if (argc == 2 && juce::String (argv[1]) == "--trace-peaks")
    {
        const int result = erra_probe::tracePeaks (*p);
        p->releaseResources();
        return result;
    }
   #endif
    if (argc == 2 && juce::String (argv[1]) == "--complex")
    {
        std::vector<float> l (48000 * 8), r (l.size());
        for (size_t i = 0; i < l.size(); ++i)
        {
            l[i] = 0.3f * std::sin (float (i) * 0.04f);
            r[i] = 0.3f * std::sin (float (i) * 0.05f);
        }
        p->engine().getSample()->loadSample (l.data(), r.data(), (int) l.size(), 48000);
        p->setControlValue ("sample_on", 1);
        const auto wasm = juce::File (__FILE__).getParentDirectory().getParentDirectory()
                          .getChildFile ("faust/out/lofi_tape/lofi_tape.wasm");
        auto host = std::make_unique<errasynth::UserModuleHost>();
        if (! host->loadFromFile (wasm.getFullPathName().toStdString(),
                                  wasm.withFileExtension ("json").getFullPathName().toStdString())
            || ! p->getUserModuleChain()
            || p->getUserModuleChain()->addModule (std::move (host)) < 0) return 5;
    }
   #if JUCE_WINDOWS
    if (argc == 2 && juce::String (argv[1]) == "--handoff")
    {
        // Exercise the real AI page entry without touching the user's clipboard.
        osui::AiPage page (*p, *p->getControlServer());
        page.setSize (1220, 660);
        for (auto* child : page.getChildren())
            if (auto* b = dynamic_cast<juce::TextButton*> (child))
                if (b->getButtonText().startsWith ("EXTERNAL AGENT")) b->triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (180);
        juce::String prompt;
        for (auto* child : page.getChildren())
            if (auto* panel = dynamic_cast<osui::AgentPanel*> (child))
                if (panel->isVisible())
                    for (auto* item : panel->getChildren())
                        if (auto* t = dynamic_cast<juce::TextEditor*> (item))
                            prompt = t->getText();
        if (! prompt.contains (" --session ")) return 3;
        std::printf ("%s\n", nlohmann::json (prompt.toStdString()).dump().c_str());
    }
    if (argc == 3 && juce::String (argv[1]) == "--panel")
    {
        osui::AgentPanel panel (p->getControlServer());
        panel.setSize (1016, 648);
        for (auto* child : panel.getChildren())
            if (auto* b = dynamic_cast<juce::TextButton*> (child))
                if (b->getButtonText() == "TEST CONNECTION" && b->isEnabled()) b->triggerClick();
        bool connected = false;
        for (int i = 0; i < 130 && ! connected; ++i)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
            for (auto* child : panel.getChildren())
                if (auto* label = dynamic_cast<juce::Label*> (child))
                    connected |= label->getText().startsWith ("Bridge reached");
        }
        auto img = panel.createComponentSnapshot (panel.getLocalBounds());
        juce::FileOutputStream stream (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]));
        stream.setPosition (0);
        stream.truncate();
        bool wrote = juce::PNGImageFormat().writeImageToStream (img, stream);
        p->releaseResources();
        return wrote && connected ? 0 : 2;
    }
   #endif
    struct Clock final : juce::AudioPlayHead
    {
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo pos;
            pos.setBpm (137.0);
            pos.setIsPlaying (true);
            return pos;
        }
    } host;
    std::unique_ptr<ErraSynthAudioProcessor> sibling;
    if (argc == 2 && juce::String (argv[1]) == "--pair")
    {
        sibling = std::make_unique<ErraSynthAudioProcessor>();
        sibling->setRateAndBufferSizeDetails (44100, 256);
        sibling->prepareToPlay (44100, 256);
        p->setPlayHead (&host);
        std::printf ("PAIR %d %d\n", p->getControlPort(), sibling->getControlPort());
    }
    else std::printf ("PORT %d\n", p->getControlPort());
    std::fflush (stdout);
    if (argc == 2 && juce::String (argv[1]) == "--shutdown")
    {
        // Simulate a host unloading on a stalled message thread.
        std::getchar();
        auto began = juce::Time::getMillisecondCounterHiRes();
        p.reset();
        const double elapsed = juce::Time::getMillisecondCounterHiRes() - began;
        juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
        std::printf ("shutdown %.1f ms\n", elapsed);
        return elapsed < 1500.0 ? 0 : 4;
    }
    // Drive the processor locally so listen can distinguish idle and MIDI.
    juce::AudioBuffer<float> audio (2, 256);
    juce::MidiBuffer midi;
    const auto start = juce::Time::getMillisecondCounterHiRes();
    bool changeFormat = argc == 2 && juce::String (argv[1]) == "--change-format";
    int blocks = 0;
    // Allow a real agent to inspect, edit and verify an in-memory patch.
    const int lifetimeMs = argc == 2 && juce::String (argv[1]) == "--workflow" ? 1800000 : 90000;
    while (juce::Time::getMillisecondCounterHiRes() - start < lifetimeMs)
    {
        if (! juce::MessageManager::getInstance()->runDispatchLoopUntil (4)) break;
        const double elapsed = juce::Time::getMillisecondCounterHiRes() - start;
        while (blocks * 256.0 < elapsed * 48.0)
        {
            ++blocks;
            if (changeFormat && p->audioTap().written() >= 8192)
            {
                p->audioTap().prepare (44100, 1);
                changeFormat = false;
            }
            audio.clear();
            midi.clear();
            const juce::ScopedLock lock (p->getCallbackLock());
            if (! p->isSuspended()) p->processBlock (audio, midi);
        }
    }
    if (sibling) { p->setPlayHead (nullptr); sibling->releaseResources(); }
    p->releaseResources();
}
