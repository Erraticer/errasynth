// Temporary in-memory instance for external client smoke tests. No audio device,
// editor, saved standalone state or DAW project. Default lifetime 90s.
#include "PluginProcessor.h"
#include <cstdio>
#include "sample_source.h"
#include "usermod/wasm_module_chain.h"
#if JUCE_WINDOWS
#include "ui/AgentPanel.h"
#include "ui/AiPage.h"
#include "ui/WavetableEditorPage.h"
#endif

#include "CallbackBenchmark.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto p = std::make_unique<ErraSynthAudioProcessor>();
    const bool highRate = argc == 2 && juce::String (argv[1]) == "--pair-high";
    const int rate = highRate ? 96000 : 48000;
    p->setRateAndBufferSizeDetails (rate, 256);
    p->prepareToPlay (rate, 256);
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
    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--wave-chain")
    {
        namespace chain = osui::wavechain;
        using Factory = WavetableComponentFactory;
        auto creator = [&] { return p->engine().getWavetableCreator (0); };
        auto state = [&] { return creator()->stateToJson(); };
        auto wait = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
        osui::WavetableEditorPage page (*p, 0);
        page.setSize (1140, 701);
        page.syncFromEngine();
        auto click = [&] (float x, float y, bool right = false) {
            const juce::Point<float> pt (x, y);
            auto now = juce::Time::getCurrentTime();
            juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), pt,
                right ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys::leftButtonModifier,
                0, 0, 0, 0, 0, &page, &page, now, pt, now, 1, false);
            page.mouseDown (e);
        };
        auto choose = [&] (int action) {
            auto* popup = juce::Component::getCurrentlyModalComponent();
            if (! popup) return false;
            popup->exitModalState (action);
            wait (400);
            page.syncFromEngine();
            return true;
        };
        auto spectrum = [&] {
            auto image = page.createComponentSnapshot ({ 10, 404, 1120, 138 });
            juce::MemoryOutputStream bytes;
            juce::PNGImageFormat().writeImageToStream (image, bytes);
            return bytes.getMemoryBlock();
        };
        const auto originalSpectrum = spectrum();
        const auto initial = state();
        const auto sibling = p->engine().getWavetableCreator (1)->stateToJson();
        if (chain::allowed (*creator(), {0, 0, 0}, chain::remove)) return 20;
        click (70, 688);
        if (! choose (chain::addFirst) || creator()->getGroup (0)->numComponents() != 2) return 21;
        auto first = state();
        if (! p->undo()) return 22;
        wait (400);
        page.syncFromEngine();
        if (state() != initial || ! p->redo()) return 23;
        wait (400);
        page.syncFromEngine();
        if (state() != first) return 24;
        click (80, 600, true);
        if (! choose (chain::presetFirst + 2) || state() == first) return 25;
        auto adjust = [&] (int type) {
            auto* panel = page.findChildWithID ("modifier");
            if (! panel || ! panel->isVisible()) return false;
            for (int i = 0; i < 2; ++i)
            {
                auto* s = dynamic_cast<juce::Slider*> (panel->findChildWithID ("value" + juce::String (i)));
                if (! s || s->isVisible() != (i == 0 || type != 4)) return false;
                if (! s->isVisible()) continue;
                auto old = state();
                auto now = juce::Time::getCurrentTime();
                auto event = [&] (float x) {
                    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { x, 14 },
                        juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, s, s, now, { 15, 14 }, now, 1, true);
                };
                s->mouseDown (event (15));
                const float end = (s->getWidth() - 62) * (i ? 0.72f : 0.32f);
                s->mouseDrag (event (end));
                page.syncFromEngine();
                if (state() != old) return false;
                s->mouseUp (event (end));
                if (state() == old) return false;
                if (! type && ! i)
                {
                    if (! p->undo()) return false;
                    wait (400);
                    page.syncFromEngine();
                    if (state() != old || ! p->redo()) return false;
                    wait (400);
                    page.syncFromEngine();
                    if (state() == old) return false;
                }
            }
            for (int i = 0; i < 2; ++i)
            {
                auto* button = dynamic_cast<juce::TextButton*> (panel->findChildWithID ("mode" + juce::String (i)));
                const bool expected = type == 2 || type == 5 || (! i && type < 2);
                if (! button || button->isVisible() != expected) return false;
                if (! expected) continue;
                auto old = state();
                button->onClick();
                if (state() == old) return false;
            }
            return true;
        };
        if (! adjust (0)) return 50;
        // A competing edit must win over the unfinished slider gesture.
        auto* panel = page.findChildWithID ("modifier");
        auto* draft = dynamic_cast<juce::Slider*> (panel->findChildWithID ("value0"));
        if (! draft) return 56;
        draft->onDragStart();
        draft->setValue (12.5, juce::dontSendNotification);
        chain::Target competing {0, 1, 0};
        if (! chain::apply (*p, *creator(), competing, chain::presetFirst)) return 57;
        const auto external = state();
        page.syncFromEngine();
        draft->onDragEnd();
        if (state() != external || std::abs (draft->getValue() - 45.0) > 0.001) return 58;
        auto modifiedSpectrum = spectrum();
        click (80, 578);
        if (spectrum() != originalSpectrum || modifiedSpectrum == originalSpectrum) return 40;
        click (236, 600);
        if (! choose (chain::duplicate) || creator()->getGroup (0)->numComponents() != 3) return 26;
        click (236, 622);
        if (! choose (chain::remove) || creator()->getGroup (0)->numComponents() != 2) return 27;
        for (int i = 1; i < Factory::numModifierTypes(); ++i)
        {
            click (70, 688);
            if (! choose (chain::addFirst + i)) return 28;
            auto* g = creator()->getGroup (0);
            if (g->numComponents() != i + 2 || g->getComponent (i + 1)->getType() != Factory::getModifierType (i)) return 29;
            if (! adjust (i)) return 50 + i;
        }
        if (chain::allowed (*creator(), {0, 1, 0}, chain::moveUp)) return 30;
        click (80, 644, true);
        if (! choose (chain::moveUp) || creator()->getGroup (0)->getComponent (5)->getType() != Factory::kWaveWarp) return 31;
        click (80, 622, true);
        if (! choose (chain::moveDown) || creator()->getGroup (0)->getComponent (6)->getType() != Factory::kWaveWarp) return 32;
        click (70, 688);
        if (! choose (chain::newSource) || creator()->numGroups() != 2) return 33;
        click (70, 688);
        if (! choose (chain::addFirst + 4) || creator()->getGroup (1)->numComponents() != 2) return 34;
        if (argc == 3)
        {
            click (80, 600); // Show both Warp axes and global switches.
            juce::File file (argv[2]);
            if (file.exists()) return 35;
            juce::FileOutputStream stream (file);
            if (! stream.openedOk() || ! juce::PNGImageFormat().writeImageToStream (
                page.createComponentSnapshot (page.getLocalBounds()), stream)) return 36;
        }
        std::puts ("PASS 11 slider drags, 6 mode controls, gesture undo and conflicting edit");
        auto both = state();
        auto rendered = [&] {
            auto* table = p->engine().getWavetable (0);
            std::vector<float> samples;
            for (int i = 0; i < table->numFrames(); ++i)
            {
                const auto* start = table->getBuffer (i);
                samples.insert (samples.end(), start, start + vital::Wavetable::kWaveformSize);
            }
            return samples;
        };
        const auto output = rendered();
        if (output.empty() || ! std::all_of (output.begin(), output.end(), [] (float x) { return std::isfinite (x); })
            || ! std::any_of (output.begin(), output.end(), [] (float x) { return std::abs (x) > 0.01f; })) return 42;
        juce::TemporaryFile preset (".errasynth");
        if (! p->savePreset (preset.getFile())) return 43;
        juce::MemoryBlock project;
        p->getStateInformation (project);
        click (80, 622, true);
        if (! choose (chain::remove) || creator()->numGroups() != 1) return 37;
        click (70, 688);
        p->setStateInformation (project.getData(), (int) project.getSize());
        if (! choose (chain::newSource) || state() != both) return 38;
        if (p->engine().getWavetableCreator (1)->stateToJson() != sibling) return 39;
        click (191, 688); click (191, 688); // Page back to the first group.
        click (80, 578, true);
        if (! choose (chain::duplicate) || creator()->numGroups() != 3 ||
            creator()->getGroup (0)->stateToJson() != creator()->getGroup (2)->stateToJson()) return 41;
        std::string loadError;
        if (! p->engine().loadPresetFile (preset.getFile(), loadError)) return 44;
        if (state() != both) return 45;
        if (rendered() != output) return 46;
        std::puts ("PASS native preset reload, identical component data and rendered samples");
        std::puts ("PASS component menus, six modifiers, reorder, undo, redo, source guard, stale popup and project reload");
        return 0;
    }
    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--frame-editor")
    {
        osui::WavetableEditorPage page (*p, 0);
        page.setSize (1140, 760);
        auto poll = [&] {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (450);
            page.syncFromEngine();
        };
        auto snapshot = [&] (const char* name) {
            if (argc != 3) return true;
            auto file = juce::File (argv[2]).getChildFile (name);
            if (file.exists()) return false;
            juce::FileOutputStream out (file);
            return out.openedOk() && juce::PNGImageFormat().writeImageToStream (
                page.createComponentSnapshot ({ 0, 0, page.getWidth(), 70 }), out);
        };
        poll();
        juce::TextButton* button = nullptr;
        for (auto* child : page.getChildren())
            if (child->getName() == "Frame Blend")
                button = dynamic_cast<juce::TextButton*> (child);
        if (! button || ! button->isVisible() || button->getToggleState()) return 10;
        auto source = [&] { return p->engine().getWavetableCreator (0)->stateToJson().dump(); };
        const auto before = source();
        button->triggerClick();
        poll();
        if (! button->getToggleState() || osui::engineRawValue (*p, "osc_1_frame_blend") != 1
            || osui::engineRawValue (*p, "osc_2_frame_blend") != 0 || source() != before) return 11;
        if (! p->undo()) return 12;
        poll();
        if (button->getToggleState() || ! p->redo()) return 13;
        poll();
        if (! button->getToggleState() || ! button->getButtonText().contains ("SINGLE")
            || ! snapshot ("single.png")) return 14;
        p->engine().getWavetableCreator (0)->initPredefinedWaves();
        p->setControlValue ("osc_1_wave_frame", 1.25f);
        poll();
        if (! button->getButtonText().endsWith ("ON") || ! snapshot ("active.png")) return 15;
        page.setSize (800, 760);
        p->setControlValue ("osc_1_spectral_morph_type", 9);
        poll();
        if (! button->getButtonText().contains ("PAUSED") || ! snapshot ("paused.png")) return 16;
        p->setControlValue ("osc_1_frame_blend", 0);
        poll();
        if (button->getToggleState() || ! snapshot ("off.png")) return 17;
        std::puts ("PASS editor Frame Blend click, isolation, undo/redo and spectral fallback");
        return 0;
    }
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
    if (highRate || (argc == 2 && juce::String (argv[1]) == "--pair"))
    {
        sibling = std::make_unique<ErraSynthAudioProcessor>();
        sibling->setRateAndBufferSizeDetails (highRate ? 88200 : 44100, 256);
        sibling->prepareToPlay (highRate ? 88200 : 44100, 256);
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
        while (blocks * 256.0 < elapsed * rate / 1000.0)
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
