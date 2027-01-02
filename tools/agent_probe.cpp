// Temporary in-memory instance for external client smoke tests. No audio device,
// editor, saved standalone state or DAW project. Default lifetime 90s.
#include "PluginProcessor.h"
#include <cstdio>
#include <thread>
#include "sample_source.h"
#include "usermod/wasm_module_chain.h"
#include "ui/PosixAgentPanel.h"
#if JUCE_WINDOWS
#include "ui/AgentPanel.h"
#include "ui/AiPage.h"
#include "ui/WavetableEditorPage.h"
#include "ui/PresetBrowserPage.h"
#include "ui/Visualisers.h"
#include "ui/SampleZoneOverlay.h"
#include "ui/ParamPanel.h"
#include "ui/PanelLayouts.h"
#include "ui/FxPedals.h"
#include "ui/ErraSynthEditor.h"
#endif

#include "CallbackBenchmark.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc == 2 && juce::String (argv[1]) == "--posix-agent")
    {
        using namespace osui::posixagent;
        // No settings, sockets or clipboard. These paths are deliberately not
        // on the filesystem. Shell quoting must never leak into JSON argv.
        Target t { 9768, "0123456789abcdef0123456789abcdef", "/usr/bin/python3",
                   juce::String::fromUTF8 ("/tmp/Piano's 音色 $1/AgentBridge/tools/errasynth_mcp.py"), "/tmp/A B" };
        if (! t.runnable() || ! t.command().contains ("Piano'\\''s ")
            || ! t.command().endsWith ("--session 9768 " + t.id)
            || ! t.command().startsWith ("XDG_CONFIG_HOME='/tmp/A B' ")
            || ! t.prompt (true).contains (t.id) || ! t.prompt (false).contains ("port:9768")) return 101;
       #if JUCE_LINUX
        using osui::agentcheck::Stage;
        if (t.stage() != Stage::posixReady) return 109;
        auto changed = t;
        changed.revision = "another file set";
        if (changed.same (t)) return 110;
        changed = t;
        changed.id = "ffffffffffffffffffffffffffffffff";
        if (changed.same (t)) return 111;
        changed = t;
        changed.interpreter.clear();
        if (changed.stage() != Stage::posixPython || changed.config().isNotEmpty()) return 112;
        changed.script.clear();
        if (changed.stage() != Stage::posixBridge) return 113;
        for (bool zh : { false, true })
        {
            const auto prompt = t.prompt (zh);
            if (! prompt.contains (t.command() + " get_status") || ! prompt.contains ("pluginKind = instrument")
                || ! prompt.contains ("version = " ERRA_VERSION) || ! prompt.contains ("editTarget")) return 114;
            const auto summary = osui::agentcheck::summary (t.stage(), zh);
            if (juce::StringArray::fromLines (summary).size() != 5 || ! summary.contains ("Linux")
                || ! summary.contains (ERRA_VERSION) || ! summary.contains (osui::agentcheck::status (t.stage(), zh))
                || summary.contains (t.id) || summary.contains ("9768") || summary.contains (t.script)
                || summary.contains (t.interpreter) || summary.contains (t.xdg)) return 115;
        }
        std::puts ("PASS Linux Agent prompt identity, stale target and private summary");
       #endif
        const auto obj = juce::JSON::parse (t.config()).getProperty ("mcpServers", {}).getProperty ("errasynth", {});
        const auto args = obj.getProperty ("args", {});
        const auto env = obj.getProperty ("env", {});
        if (obj.getProperty ("command", {}).toString() != t.interpreter
            || ! args.isArray() || args.size() != 5 || args[4].toString() != t.script
            || env.getProperty ("XDG_CONFIG_HOME", {}).toString() != t.xdg
            || env.getProperty ("ERRASYNTH_HEARING", {}).toString() != "0") return 102;
        t.xdg.clear();
        if (t.config().contains ("XDG_CONFIG_HOME") || ! t.command().startsWith ("'/usr/bin/python3'")) return 103;
        t.script += "\n";
        if (t.runnable() || t.config().isNotEmpty() || t.command().isNotEmpty()
            || ! t.prompt (false).contains ("get_status") || t.prompt (false).contains ("--session")) return 104;
        t.script = "relative";
        if (t.runnable()) return 105;
        t.port = 0;
        if (t.valid() || t.prompt (true).isNotEmpty()) return 106;
        t.port = 9765;
        t.id = "wrong";
        if (t.valid() || t.prompt (false).isNotEmpty()) return 107;
        auto base = juce::File::getCurrentWorkingDirectory();
        if (resources (base.getChildFile ("Contents/MacOS/Modules")) != base.getChildFile ("Contents/Resources/AgentBridge")
            || resources (base.getChildFile ("Contents/x86_64-linux/Modules")) != base.getChildFile ("Contents/Resources/AgentBridge")
            || resources (base.getChildFile ("Modules")) != base.getChildFile ("AgentBridge")
            || resources (juce::File()) != juce::File()) return 108;
        std::puts ("PASS POSIX prompt, JSON, target identity and bundle paths");
        return 0;
    }
   #if JUCE_WINDOWS
    if (argc == 2 && juce::String (argv[1]) == "--bridge-location")
    {
        // Test-owned directories only. Never read or modify the real registry.
        const auto base = juce::File::getCurrentWorkingDirectory();
        const auto installed = base.getChildFile ("matching");
        const auto other = base.getChildFile ("other");
        const auto missing = base.getChildFile ("missing");
        const juce::File empty;
        auto pick = [] (const juce::File& sibling, const juce::File& user, const juce::File& machine)
        {
            return osui::locateAgentBridge (sibling, [&] (const char* scope)
            {
                return (juce::String (scope) == "HKEY_CURRENT_USER" ? user : machine).getFullPathName();
            });
        };
        if (pick (empty, other, installed) != installed || pick (empty, installed, other) != installed
            || pick (empty, missing, installed) != installed || pick (empty, missing, missing) != empty
            || pick (other, missing, installed) != other || pick (empty, other, missing) != other)
            return 2;
        std::puts ("PASS matched Bridge across installation scopes and kept portable isolation");
        return 0;
    }
   #endif
    auto p = std::make_unique<ErraSynthAudioProcessor>();
    if (argc == 3 && juce::String (argv[1]) == "--snapshot-start")
    {
        // Model an editor opened before the host supplies an audio device.
        const juce::String mode (argv[2]);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p->createEditor());
        auto prepare = [&] {
            p->setRateAndBufferSizeDetails (48000, 256);
            p->prepareToPlay (48000, 256);
        };
        if (mode == "never") p->setRateAndBufferSizeDetails (48000, 256);
        else if (mode != "late") prepare();
        if (mode == "released") p->releaseResources();
        if (mode == "suspended") p->suspendProcessing (true);
        std::printf ("PORT %d\n", p->getControlPort());
        std::fflush (stdout);
        std::getchar();
        auto* mm = juce::MessageManager::getInstance();
        if (mode == "late")
        {
            mm->runDispatchLoopUntil (120);
            prepare();
        }
        if (mode == "callback" || mode == "held")
        {
            juce::WaitableEvent locked;
            std::thread holder ([&] {
                const juce::ScopedLock guard (p->getCallbackLock());
                locked.signal();
                juce::Thread::sleep (mode == "held" ? 1100 : 120);
            });
            locked.wait();
            mm->runDispatchLoopUntil (mode == "held" ? 1200 : 150);
            holder.join();
        }
        mm->runDispatchLoopUntil (10000);
        if (mode != "never" && mode != "released") p->releaseResources();
        return 0;
    }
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
    if (argc == 2 && juce::String (argv[1]) == "--detail-tip")
    {
        ErraSynthLookAndFeel laf;
        const auto accent = osui::kAccentFilter;
        osui::KnobCell knob (*p, "filter_1_cutoff", accent.base, accent.tip);
        if (knob.getTooltip() != "Filter 1 Cutoff") return 170;
        osui::KnobCell pairs (*p, "chorus_voices", osui::kAccentChorus.base, osui::kAccentChorus.tip);
        if (! pairs.getTooltip().startsWith ("Chorus Voices\n")
            || ! pairs.getTooltip().contains ("4 voices")) return 174;
        for (const auto& side : { juce::String ("low"), juce::String ("high") })
            for (const auto& field : { juce::String ("cutoff"), juce::String ("gain") })
            {
                const auto key = ("reverb_" + side + "_shelf_" + field).toStdString();
                const auto caption = side.toUpperCase() + (field == "cutoff" ? " FREQ" : " GAIN");
                osui::KnobCell shelf (*p, key, osui::kAccentReverb.base, osui::kAccentReverb.tip);
                if (osui::shortParamName (key) != caption || ! shelf.getTooltip().containsIgnoreCase (side + " shelf"))
                    return 175;
            }
        osui::ChoiceCell rate (*p, "lfo_1_tempo", osui::kAccentLfo.base);
        rate.setDockMain();
        const auto help = rate.getTooltip();
        if (! help.startsWith ("LFO 1 Rate\t") || ! help.contains ("\nDrag or scroll")) return 171;
        const auto note = juce::String::repeatedString ("Preset description and performance notes. ", 18);
        for (int width : { 795, 1060, 1590 })
        {
            const juce::Rectangle<int> editor (width, width * 2 / 3);
            for (int x : { 0, width / 2, width - 60 })
                for (int y : { 0, 160, editor.getHeight() - 80 })
                {
                    const juce::Rectangle<int> anchor (x, y, 60, 40);
                    const juce::Rectangle<int> bubble (x, y + 41, 60, 20);
                    laf.setTipAnchor (anchor, bubble);
                    for (const auto& text : { knob.getTooltip(), pairs.getTooltip(), help, note })
                    {
                        auto bounds = laf.getTooltipBounds (text, anchor.getCentre(), editor);
                        if (! editor.contains (bounds) || bounds.intersects (bubble)
                            || bounds.contains (anchor.getCentre())) return 172;
                        juce::Image image (juce::Image::ARGB, bounds.getWidth(), bounds.getHeight(), true);
                        {
                            juce::Graphics g (image);
                            laf.drawTooltip (g, text, bounds.getWidth(), bounds.getHeight());
                        }
                        if (image.getPixelAt (0, 0).getAlpha() > 40
                            || image.getPixelAt (bounds.getWidth()/2, bounds.getHeight()/2).getAlpha() < 200)
                        {
                            std::printf ("tip %dx%d corner %d centre %d\n", image.getWidth(), image.getHeight(),
                                image.getPixelAt (0, 0).getAlpha(),
                                image.getPixelAt (bounds.getWidth()/2, bounds.getHeight()/2).getAlpha());
                            return 173;
                        }
                    }
                }
        }
        std::puts ("PASS detail tips: title, value, long notes, edges and readout avoidance at three sizes");
        return 0;
    }
    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--knob-readout")
    {
        juce::Component host, other;
        host.setBounds (0, 0, 320, 160);
        host.setVisible (true);
        osui::ValueBubble bubble;
        osui::KnobCell cell (*p, "osc_1_level", osui::kAccentOsc.base, osui::kAccentOsc.tip);
        host.addChildComponent (bubble);
        host.addAndMakeVisible (cell);
        host.addAndMakeVisible (other);
        cell.setBounds (0, 0, 72, 60);
        other.setBounds (280, 140, 40, 20);
        cell.setFloatingReadout (true);
        const auto before = cell.knob().getValue();
        const auto now = juce::Time::getCurrentTime();
        const juce::Point<float> pt (30, 24);
        juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), pt,
            juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, &cell, &cell, now, pt, now, 1, false);
        cell.mouseDown (e);
        if (! bubble.isVisible() || ! host.getLocalBounds().contains (bubble.getBounds())
            || bubble.showFor (other, "RATE", "123.45 Hz", osui::kAccentOsc.base)) return 83;
        cell.mouseUp (e);
        if (cell.knob().getValue() != before
            || ! bubble.showFor (other, "CUTOFF", "12,345.67 Hz", osui::kAccentOsc.base)
            || ! host.getLocalBounds().contains (bubble.getBounds())) return 84;
        const int width = bubble.getWidth();
        bubble.showFor (other, "CUTOFF", "1 Hz", osui::kAccentOsc.base);
        if (bubble.getWidth() != width) return 85;
        bubble.hideFor (other);
        cell.setReadoutBar (true);
        cell.mouseDown (e);
        if (bubble.isVisible()) return 86;
        cell.mouseUp (e);
        auto& dial = cell.knob();
        const int normalDistance = dial.getMouseDragSensitivity();
        juce::MouseEvent fine (juce::Desktop::getInstance().getMainMouseSource(), pt,
            juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier,
            0, 0, 0, 0, 0, &cell, &cell, now, pt, now, 1, false);
        auto dialEvent = fine.getEventRelativeTo (&dial);
        dial.mouseDown (dialEvent);
        if (dial.getMouseDragSensitivity() != normalDistance * 10) return 146;
        dial.mouseUp (dialEvent);
        if (dial.getMouseDragSensitivity() != normalDistance) return 147;
        auto drag = [&] (const juce::MouseEvent& press) {
            dial.setValue ((dial.getMinimum() + dial.getMaximum()) * 0.5, juce::sendNotificationSync);
            const auto old = dial.getValue();
            cell.mouseDown (press);
            auto moved = press.withNewPosition (press.position.translated (12.0f, -12.0f));
            cell.mouseDrag (moved);
            cell.mouseUp (moved);
            return dial.getValue() - old;
        };
        const auto coarse = drag (e);
        const auto precise = drag (fine);
        if (coarse <= 0 || std::abs (precise * 10 - coarse) > 0.001) return 148;
        dial.setValue (before, juce::sendNotificationSync);
        if (argc == 3)
        {
            juce::File file (argv[2]);
            if (file.exists()) return 87;
            ErraSynthEditor editor (*p);
            editor.setVisible (true);
            std::function<osui::KnobCell* (juce::Component&)> findDial;
            findDial = [&] (juce::Component& parent) -> osui::KnobCell*
            {
                for (auto* c : parent.getChildren())
                {
                    if (! c->isVisible()) continue;
                    if (auto* dial = dynamic_cast<osui::KnobCell*> (c))
                        if (dial->knob().paramName() == "osc_1_level") return dial;
                    if (auto* dial = findDial (*c)) return dial;
                }
                return nullptr;
            };
            auto* dial = findDial (editor);
            if (! dial) return 88;
            juce::MouseEvent down (juce::Desktop::getInstance().getMainMouseSource(), pt,
                juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, dial, dial, now, pt, now, 1, false);
            dial->mouseDown (down);
            auto* shown = osui::findValueBubble (*dial);
            if (! shown || ! shown->isVisible()) return 89;
            auto image = editor.createComponentSnapshot (editor.getLocalBounds());
            dial->mouseUp (down);
            juce::FileOutputStream stream (file);
            if (! stream.openedOk() || ! juce::PNGImageFormat().writeImageToStream (image, stream)) return 90;
        }
        std::puts ("PASS dial hold, handoff, edge placement, stable width and compact readout");
        return 0;
    }
    if (argc == 3 && juce::String (argv[1]) == "--sample-ux")
    {
        ErraSynthSkinBootstrap skin;
        ErraSynthLookAndFeel style;
        const auto dir = juce::File (argv[2]);
        auto* sample = p->engine().getSample();
        if (! dir.isDirectory() || ! sample) return 100;
        std::vector<float> a (48000), b (48000), silence (48000);
        for (int i = 0; i < 48000; ++i)
        {
            const float t = i / 48000.f;
            a[i] = 0.85f * std::sin (i * 0.08f) * std::exp (-6.0f * std::fmod (t, 0.25f));
            b[i] = t * std::sin (i * 0.12f);
        }
        sample->loadSample (a.data(), 48000, 48000);
        sample->setName ("Studio kit");
        auto captureScope = [&] (const char* label, int width)
        {
            osui::ParamPanel controls (*p, "SAMPLE", osui::samplePageLayout(), osui::kAccentOsc, "sample_on");
            controls.setLookAndFeel (&style);
            controls.setVisible (true);
            auto picture = std::make_unique<osui::SampleView> (*p);
            picture->setZonesDotVisible (true);
            picture->setEditActionsVisible (true);
            controls.setHeaderView (std::move (picture), osui::metrics::kSamplePictureW,
                                    osui::ParamPanel::HeaderSide::Left);
            controls.setSize (width, 297);
            controls.syncFromEngine();
            juce::FileOutputStream out (dir.getChildFile (label));
            return out.openedOk() && juce::PNGImageFormat().writeImageToStream (
                controls.createComponentSnapshot (controls.getLocalBounds()), out);
        };
        p->setControlValue ("sample_on", 1);
        if (! captureScope ("single.png", 1044)) return 150;
        sample->setZoneName (0, "Studio percussion");
        sample->setZoneRange (0, 0, 59);
        sample->setZoneRoot (0, 48);
        const int z = sample->addZone (vital::Sample::Zone {});
        sample->setZoneSample (z, silence.data(), b.data(), 48000, 48000);
        sample->setZoneName (z, "Studio percussion");
        sample->setZoneRange (z, 60, 127);
        sample->setZoneRoot (z, 72);
        sample->selectZone (z);
        if (! captureScope ("two.png", 1044) || ! captureScope ("narrow.png", 660)) return 151;
        sample->selectZone (0);
        osui::SampleView view (*p);
        view.setLookAndFeel (&style);
        view.setVisible (true);
        view.setZonesDotVisible (true);
        view.setEditActionsVisible (true);
        view.setSize (620, 300);
        view.syncFromEngine();
        auto snapshot = [&] {
            juce::Image image (juce::Image::RGB, view.getWidth(), view.getHeight(), true);
            juce::Graphics g (image);
            g.fillAll (osui::kPlotBg);
            view.paintEntireComponent (g, true);
            return image;
        };
        auto save = [&] (const char* name) {
            auto file = dir.getChildFile (name);
            if (file.exists()) return false;
            juce::FileOutputStream out (file);
            return out.openedOk() && juce::PNGImageFormat().writeImageToStream (snapshot(), out);
        };
        if (! save ("wave.png") || ! view.selectZone (z) || ! save ("right.png")) return 101;
        auto graph = [&] {
            auto bounds = view.waveArea().toNearestInt().reduced (20);
            return view.createComponentSnapshot (bounds);
        };
        const auto right = graph();
        sample->setZoneSample (z, b.data(), 48000, 48000);
        view.syncFromEngine();
        const auto mono = graph();
        for (int y = 0; y < right.getHeight(); ++y)
            for (int x = 0; x < right.getWidth(); ++x)
                if (right.getPixelAt (x, y) != mono.getPixelAt (x, y)) return 115;
        std::puts ("PASS right-only waveform drawing matches mono after same-length zone switch");
        if (! view.selectZone (0)) return 102;
        auto w = view.waveArea();
        auto event = [&] (float x, float y) {
            const auto now = juce::Time::getCurrentTime();
            const juce::Point<float> pt (x, y);
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pt,
                juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, &view, &view, now, pt, now, 1, false);
        };
        juce::Component& mouse = view;
        if (! view.zoneScope().contains ("ZONE 1") || ! view.zoneScope().contains ("C-2 - B2")
            || ! view.getTooltip().contains ("trimmed source")) return 154;
        const auto level = event (w.getCentreX(), w.getCentreY());
        const auto lower = event (w.getCentreX(), w.getCentreY() + w.getHeight() * 0.115f);
        mouse.mouseMove (level);
        mouse.mouseDown (level);
        mouse.mouseDrag (lower);
        if (! save ("level.png") || ! view.getTooltip().contains ("played notes")) return 155;
        mouse.mouseUp (lower);
        if (std::abs (sample->zone (0).edit.level_db + 6.0f) > .02f
            || sample->zone (z).edit.level_db != 0.0f) return 156;
        mouse.mouseDoubleClick (lower);
        if (sample->zone (0).edit.level_db != 0.0f) return 157;
        const auto fade = event (w.getX() + 11, w.getCentreY() - w.getHeight() * .3067f);
        const auto longer = event (w.getX() + 145, w.getCentreY() - w.getHeight() * .3067f);
        mouse.mouseMove (fade);
        mouse.mouseDown (fade);
        mouse.mouseDrag (longer);
        if (! save ("fade.png") || ! view.getTooltip().contains ("export only")) return 158;
        mouse.mouseUp (longer);
        mouse.mouseExit (longer);
        if (sample->zone (0).edit.fade_in < .10f || ! save ("export-only.png")) return 159;
        mouse.mouseDown (longer);
        mouse.mouseDrag (event (w.getX(), w.getCentreY()));
        mouse.mouseUp (fade);
        mouse.mouseExit (fade);
        if (sample->zone (0).edit.fade_in != 0) return 160;
        std::puts ("PASS selected clip level -6 dB, neighbour unchanged, double-click reset and export fade");
        auto start = event (w.getX() + 2, w.getCentreY());
        auto end = event (w.getX() + 100, w.getCentreY());
        mouse.mouseMove (start);
        mouse.mouseDown (start);
        mouse.mouseDrag (end);
        if (! save ("trim.png")) return 103;
        mouse.mouseUp (end);
        mouse.mouseExit (end);
        const auto listen = event (w.getCentreX(), w.getCentreY() + 36);
        mouse.mouseDown (listen);
        juce::AudioBuffer<float> audio (2, 256);
        juce::MidiBuffer midi;
        for (int i = 0; i < 75; ++i) { audio.clear(); midi.clear(); p->processBlock (audio, midi); view.syncFromEngine(); }
        if (! save ("play.png")) return 104;
        const auto playing = snapshot();
        const float phase = p->samplePreviewPhase();
        if (phase < 0.5f || phase > 0.65f || p->samplePreviewPeak() <= 0.0f) return 116;
        const int x = juce::roundToInt (w.getX() + phase * w.getWidth());
        const int y = (int) w.getY() + 15;
        if (playing.getPixelAt (x, y) == playing.getPixelAt (x + 6, y)) return 117;
        std::printf ("Preview phase %.3f, peak %.3f\n", p->samplePreviewPhase(), p->samplePreviewPeak());
        mouse.mouseUp (listen);
        p->setControlValue ("sample_loop", 1);
        p->setControlValue ("sample_bounce", 1);
        view.syncFromEngine();
        if (! save ("loop.png")) return 118;
        if (snapshot().getPixelAt (x, y) == playing.getPixelAt (x, y)) return 119;
        for (int i = 0; i < 10; ++i) { audio.clear(); midi.clear(); p->processBlock (audio, midi); }
        if (p->samplePreviewPhase() >= 0) return 120;
        p->setControlValue ("sample_on", 1);
        p->setControlValue ("sample_random_phase", 0);
        auto* keys = p->engine().getKeyboardState();
        keys->noteOn (1, 48, 0.7f);
        float lastPhase = -1;
        int rises = 0, falls = 0;
        for (int i = 0; i < 560; ++i)
        {
            audio.clear(); midi.clear(); p->processBlock (audio, midi);
            if (i % 5 != 0) continue;
            view.syncFromEngine();
            const float current = p->samplePhase();
            if (current > 0 && lastPhase > 0 && std::abs (current - lastPhase) < 0.1f)
            {
                if (current > lastPhase) ++rises;
                if (current < lastPhase && ++falls == 5 && ! save ("bounce.png")) return 121;
            }
            lastPhase = current;
        }
        keys->noteOff (1, 48, 0.0f);
        std::printf ("Bounce forward %d, reverse %d\n", rises, falls);
        if (rises < 5 || falls < 5) return 122;
        for (int i = 0; i < 120; ++i) { audio.clear(); midi.clear(); p->processBlock (audio, midi); view.syncFromEngine(); }
        juce::FileDragAndDropTarget& drop = view;
        juce::TemporaryFile wav (".wav"), text (".txt");
        if (! text.getFile().replaceWithText ("not audio")) return 108;
        {
            juce::WavAudioFormat format;
            auto stream = wav.getFile().createOutputStream();
            if (! stream) return 109;
            std::unique_ptr<juce::AudioFormatWriter> writer (format.createWriterFor (
                stream.get(), 48000, 1, 16, {}, 0));
            if (! writer) return 110;
            stream.release();
            juce::AudioBuffer<float> clip (1, 24000);
            clip.copyFrom (0, 0, b.data(), 24000);
            if (! writer->writeFromAudioSampleBuffer (clip, 0, 24000)) return 111;
        }
        const juce::StringArray files { text.getFile().getFullPathName(), wav.getFile().getFullPathName() };
        if (! drop.isInterestedInFileDrag (files)) return 105;
        drop.fileDragEnter (files, 50, 90);
        if (! save ("drop.png")) return 106;
        drop.fileDragExit (files);
        osui::SampleZoneOverlay zones (*p);
        zones.setCompact (true);
        view.setZoneView (&zones);
        view.setZoneViewOn (true);
        if (! save ("zones.png")) return 107;
        auto offsetEvent = [] (juce::Component* field, int dy = 0, int clicks = 1) {
            const auto now = juce::Time::getCurrentTime();
            const auto point = field->getLocalBounds().getCentre().toFloat();
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                point.translated (0.f, (float) dy), juce::ModifierKeys::leftButtonModifier,
                0, 0, 0, 0, 0, field, field, now, point, now, clicks, dy != 0);
        };
        auto offsetDrag = [&] (juce::Component* field, int dy) {
            field->mouseDown (offsetEvent (field));
            field->mouseDrag (offsetEvent (field, dy / 2));
            field->mouseDrag (offsetEvent (field, dy));
            field->mouseUp (offsetEvent (field, dy));
        };
        auto resetOffset = [&] (juce::Component* field) {
            const auto e = offsetEvent (field, 0, 2);
            field->mouseDown (e);
            field->mouseUp (e);
            field->mouseDoubleClick (e);
        };
        auto pump = [&] { juce::MessageManager::getInstance()->runDispatchLoopUntil (300); view.syncFromEngine(); };
        auto* fine = zones.findChildWithID ("zoneFine");
        auto* pan = zones.findChildWithID ("zonePan");
        if (! fine || ! pan || ! fine->isVisible() || ! pan->isEnabled() || fine->getBounds().intersects (pan->getBounds())
            || zones.getComponentAt (fine->getBounds().getCentre()) != fine
            || zones.getComponentAt (pan->getBounds().getCentre()) != pan || sample->selectedZone() != 0) return 164;
        pump();
        p->commitUndoPoint();
        const int depth = p->undoDepth();
        offsetDrag (fine, -75);
        pump();
        if (sample->zone (0).fine_tune_cents != 75 || sample->zone (1).fine_tune_cents != 0
            || p->undoDepth() != depth + 1 || p->moduleEditBusy()) return 165;
        offsetDrag (pan, 50);
        pump();
        if (sample->zone (0).pan_offset != -.5f || sample->zone (1).pan_offset != 0
            || sample->zone (0).fine_tune_cents != 75 || p->undoDepth() != depth + 2 || ! save ("offsets.png")) return 166;
        if (! p->undo()) return 167;
        pump();
        if (sample->zone (0).pan_offset != 0 || sample->zone (0).fine_tune_cents != 75 || ! save ("undo.png")) return 168;
        if (! p->redo()) return 169;
        pump();
        if (sample->zone (0).pan_offset != -.5f || ! save ("redo.png")) return 170;
        std::puts ("PASS two multi-event drags, one undo each, independent offsets, undo and redo");
        juce::Component& zoneMap = zones;
        fine->mouseDown (offsetEvent (fine));
        zoneMap.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
        fine->mouseDrag (offsetEvent (fine, 65));
        fine->mouseUp (offsetEvent (fine, 65));
        if (sample->selectedZone() != 1 || sample->zone (1).fine_tune_cents != 0 || ! save ("switched.png")) return 171;
        offsetDrag (fine, 210);
        offsetDrag (pan, -210);
        if (sample->zone (1).fine_tune_cents != -100 || sample->zone (1).pan_offset != 1
            || sample->zone (0).pan_offset != -.5f || ! save ("extremes.png")) return 172;
        const auto secondClick = offsetEvent (fine, 0, 2);
        fine->mouseDown (secondClick);
        zoneMap.keyPressed (juce::KeyPress (juce::KeyPress::upKey));
        fine->mouseUp (secondClick);
        fine->mouseDoubleClick (secondClick);
        if (sample->zone (0).fine_tune_cents != 75 || sample->zone (1).fine_tune_cents != -100) return 183;
        zoneMap.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
        resetOffset (fine);
        resetOffset (pan);
        if (sample->zone (1).fine_tune_cents != 0 || sample->zone (1).pan_offset != 0) return 173;
        zoneMap.keyPressed (juce::KeyPress (juce::KeyPress::upKey));
        resetOffset (fine);
        resetOffset (pan);
        if (sample->zone (0).fine_tune_cents != 0 || sample->zone (0).pan_offset != 0) return 174;
        if (! fine->keyPressed (juce::KeyPress (juce::KeyPress::rightKey)) || sample->zone (0).fine_tune_cents != 1
            || ! fine->keyPressed (juce::KeyPress (juce::KeyPress::leftKey)) || sample->zone (0).fine_tune_cents != 0) return 175;
        fine->mouseDown (offsetEvent (fine));
        sample->setZoneName (0, "Studio percussion");
        const int replaced = sample->getBankVersion();
        fine->mouseDrag (offsetEvent (fine, -25));
        fine->mouseUp (offsetEvent (fine, -25));
        if (sample->getBankVersion() != replaced || sample->zone (0).fine_tune_cents != 0) return 176;
        p->beginUndoGesture();
        pump();
        offsetDrag (pan, -45);
        if (pan->isEnabled() || ! p->moduleEditBusy() || sample->zone (0).pan_offset != 0) return 177;
        p->endUndoGesture();
        pump();
        if (! pan->isEnabled()) return 178;
        std::puts ("PASS switching rows, limits, double-click reset, keyboard, stale bank and foreign gesture");
        view.setZoneViewOn (false);
        view.setZoneView (nullptr);
        drop.fileDragEnter (files, 50, 90);
        if (! view.selectZone (z)) return 112;
        drop.filesDropped (files, 50, 90);
        if (sample->zoneSampleLength (z) != 48000) return 123;
        drop.filesDropped (files, 50, 90);
        view.syncFromEngine();
        if (sample->zoneSampleLength (0) != 48000 || sample->zoneSampleLength (z) != 24000) return 113;
        const int empty = sample->addZone (vital::Sample::Zone {});
        if (! view.selectZone (empty) || ! save ("empty.png")) return 114;
        sample->setZoneName (0, "Felt piano - lower register - close microphone");
        sample->setZoneName (z, "Upper harmonics");
        sample->selectZone (0);
        osui::SampleZoneOverlay bank (*p);
        bank.setCompact (true);
        view.setZoneView (&bank);
        view.setZoneViewOn (true);
        auto zoneEvent = [&] (juce::Point<int> pos) {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, &bank, &bank, now, pos.toFloat(), now, 1, false);
        };
        auto action = [&] (juce::Point<int> pos) {
            auto e = zoneEvent (pos);
            bank.mouseMove (e);
            bank.mouseDown (e);
            bank.mouseUp (e);
            bank.mouseExit (e);
            view.syncFromEngine();
        };
        auto table = bank.tableBand();
        action ({table.getX() + 22, table.getY() + 55});
        if (sample->selectedZone() != z || ! save ("select.png")) return 124;
        auto edge = zoneEvent ({table.getX() + 1, table.getY() + 40});
        auto moved = zoneEvent ({table.getX() + 95, table.getY() + 40});
        bank.mouseDown (edge);
        if (sample->selectedZone() != 0) return 130;
        view.syncFromEngine();
        const auto original = snapshot();
        bank.mouseDrag (moved);
        const auto preview = snapshot();
        const auto probePoint = bank.getPosition() + bank.keysPlot().getTopLeft() + juce::Point<int> (45, 1);
        if (sample->zone (0).low_key != 0 || original.getPixelAt (probePoint.x, probePoint.y)
            == preview.getPixelAt (probePoint.x, probePoint.y) || ! save ("drag.png")) return 131;
        bank.mouseUp (moved);
        if (sample->zone (0).low_key < 15 || sample->zone (0).high_key != 59) return 132;
        action (bank.plusRect().getCentre());
        if (sample->zoneCount() != 4 || sample->selectedZone() != 3) return 125;
        action (bank.minusRect().getCentre());
        if (sample->zoneCount() != 3) return 126;
        action (bank.autoMapRect().getCentre());
        if (sample->zone (0).low_key != 0 || sample->zone (2).high_key != 127
            || sample->zone (0).high_key + 1 != sample->zone (1).low_key
            || sample->zone (1).high_key + 1 != sample->zone (2).low_key) return 127;
        if (! save ("auto.png")) return 128;
        view.setSize (1036, 270);
        view.syncFromEngine();
        const auto keyArea = bank.keysPlot();
        table = bank.tableBand();
        if (keyArea.getX() <= table.getCentreX() - 100 || ! save ("wide-three.png")) return 133;
        auto* blank = bank.findChildWithID ("zoneFine");
        auto* blankPan = bank.findChildWithID ("zonePan");
        if (! blank || ! blankPan || blank->isEnabled() || blankPan->isEnabled()) return 179;
        const int emptyVersion = sample->getBankVersion();
        offsetDrag (blank, 32);
        offsetDrag (blankPan, -51);
        if (sample->getBankVersion() != emptyVersion) return 180;
        std::puts ("PASS empty row disables both fields and rejects gestures");
        // The GAIN spinner changes the row's linear gain, not clip or sampler level.
        action ({table.getX() + 364, table.getY() + 23});
        if (std::abs (sample->zone (0).gain - std::pow (10.f, .5f / 20.f)) > .001f
            || sample->zone (1).gain != 1.f || sample->zone (0).edit.level_db != 0) return 161;
        action ({table.getX() + 364, table.getY() + 29});
        if (std::abs (sample->zone (0).gain - 1.f) > .001f) return 162;
        auto startRange = zoneEvent ({keyArea.getX() + 1, table.getY() + 25});
        auto endRange = zoneEvent ({keyArea.getX() + 39, table.getY() + 25});
        bank.mouseDown (startRange);
        bank.mouseDrag (endRange);
        bank.mouseUp (endRange);
        if (sample->zone (0).low_key <= 0) return 134;
        action (bank.plusRect().getCentre());
        if (sample->zoneCount() != 4) return 135;
        action (bank.minusRect().getCentre());
        action (bank.autoMapRect().getCentre());
        if (sample->zoneCount() != 3 || sample->zone (0).low_key != 0) return 136;
        bank.seedZones (16);
        view.syncFromEngine();
        if (sample->zoneCount() != 16 || ! save ("dense.png")) return 129;
        view.setSize (1036, 218);
        view.syncFromEngine();
        if (! save ("wide-controls.png")) return 137;
        if (! blank->isEnabled() || ! blankPan->isEnabled()) return 181;
        offsetDrag (blank, 7);
        offsetDrag (blankPan, -12);
        if (sample->zone (0).fine_tune_cents != -7 || std::abs (sample->zone (0).pan_offset - .12f) > .00001f
            || ! save ("offsets-16.png")) return 182;
        juce::MouseWheelDetails wheel {};
        wheel.deltaY = -1.0f;
        for (int step = 0; step < 18; ++step) bank.mouseWheelMove (startRange, wheel);
        if (! save ("wide-end.png")) return 138;
        action ({bank.tableBand().getX() + 22, bank.tableBand().getY() + 110});
        if (sample->selectedZone() != 15) return 139;
        if (blank->isEnabled() || blankPan->isEnabled()) return 184;
        sample->setZoneSample (15, b.data(), 48000, 48000);
        pump();
        if (! blank->isEnabled() || ! blankPan->isEnabled()) return 185;
        offsetDrag (blank, -112);
        offsetDrag (blankPan, 112);
        if (sample->zone (15).fine_tune_cents != 100 || sample->zone (15).pan_offset != -1
            || sample->zone (0).fine_tune_cents != -7 || ! save ("last-row.png")) return 186;
        std::puts ("PASS zone 16 empty to loaded, +100 cents and full left, first row retained");
        for (auto* child : bank.getChildren())
            if (auto* keyboard = dynamic_cast<osui::NeuKeyboard*> (child))
                keyboard->onKeyTap (121);
        if (sample->zone (15).root != 121) return 140;
        view.setZoneViewOn (false);
        view.setZoneView (nullptr);
        osui::ParamPanel panel (*p, "SAMPLE", osui::samplePageLayout(), osui::kAccentOsc, "sample_on");
        panel.setLookAndFeel (&style);
        panel.setVisible (true);
        // Startup may enter ZONES before the editor receives its first bounds.
        auto picture = std::make_unique<osui::SampleView> (*p);
        auto* face = picture.get();
        face->setZonesDotVisible (true);
        face->setEditActionsVisible (true);
        panel.setHeaderView (std::move (picture), osui::metrics::kSamplePictureW, osui::ParamPanel::HeaderSide::Left);
        face->setZoneView (&bank);
        face->setZoneViewOn (true);
        panel.setSampleMapping (true);
        panel.setSize (1044, 297);
        if (! face->isVisible()) return 149;
        auto capturePanel = [&] (const char* filename) {
            panel.syncFromEngine();
            juce::FileOutputStream out (dir.getChildFile (filename));
            return out.openedOk() && juce::PNGImageFormat().writeImageToStream (
                panel.createComponentSnapshot (panel.getLocalBounds()), out);
        };
        if (! capturePanel ("panel.png")) return 141;
        blank->mouseDown (offsetEvent (blank));
        blank->mouseDrag (offsetEvent (blank, 24));
        if (! p->moduleEditBusy() || sample->zone (15).fine_tune_cents != 76) return 187;
        bank.keyPressed (juce::KeyPress (juce::KeyPress::upKey));
        blank->mouseDrag (offsetEvent (blank, 42));
        blank->mouseUp (offsetEvent (blank, 42));
        if (p->moduleEditBusy() || sample->zone (15).fine_tune_cents != 76 || sample->zone (14).fine_tune_cents != 0)
            return 188;
        bank.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
        offsetDrag (blank, -24);
        if (sample->zone (15).fine_tune_cents != 100) return 189;
        std::puts ("PASS mid-drag row switch ends gesture without retargeting");
        juce::Component& map = bank;
        if (! map.keyPressed (juce::KeyPress (juce::KeyPress::upKey)) || sample->selectedZone() != 14
            || ! map.keyPressed (juce::KeyPress (juce::KeyPress::downKey)) || sample->selectedZone() != 15)
            return 152;
        for (auto* c : panel.getChildren())
            if (auto* btn = dynamic_cast<juce::TextButton*> (c); btn && btn->getButtonText() == "Show controls")
                btn->onClick();
        if (! capturePanel ("expanded.png") || face->getHeight() > 230) return 142;
        action ({bank.tableBand().getX() + 22, bank.tableBand().getY() + 110});
        if (sample->selectedZone() != 15) return 144;
        for (int scale : {75, 100, 125, 150})
        {
            auto img = panel.createComponentSnapshot (panel.getLocalBounds(), true, scale / 100.0f);
            juce::FileOutputStream out (dir.getChildFile ("panel-" + juce::String (scale) + ".png"));
            if (img.getWidth() != panel.getWidth() * scale / 100 || ! out.openedOk()
                || ! juce::PNGImageFormat().writeImageToStream (img, out)) return 145;
        }
        // Fill every row, step through the scrolling table and check each
        // selected row's two offsets without touching the sampler's knobs.
        const auto tuneBefore = osui::engineRawValue (*p, "sample_tune");
        const auto panBefore = osui::engineRawValue (*p, "sample_pan");
        for (int i = 1; i < 15; ++i)
        {
            sample->setZoneSample (i, (i % 2 ? a : b).data(), 24000 + i * 1200, 48000);
            sample->setZoneName (i, "Piano " + std::to_string (i + 1));
        }
        sample->selectZone (15);
        pump();
        if (! capturePanel ("filled-16-end.png")) return 190;
        for (int i = 14; i >= 0; --i)
        {
            if (! map.keyPressed (juce::KeyPress (juce::KeyPress::upKey)) || sample->selectedZone() != i
                || ! blank->isEnabled() || ! blankPan->isEnabled()) return 191;
            if (i > 0)
            {
                offsetDrag (blank, -2 * i);
                offsetDrag (blankPan, 3 * i);
            }
        }
        if (! capturePanel ("filled-16-start.png")) return 192;
        for (int i = 0; i < 16; ++i)
        {
            const float cents = i == 0 ? -7.f : i == 15 ? 100.f : 2.f * i;
            const float balance = i == 0 ? .12f : i == 15 ? -1.f : -.03f * i;
            if (sample->zoneSampleLength (i) <= 0 || sample->zone (i).fine_tune_cents != cents
                || std::abs (sample->zone (i).pan_offset - balance) > .00001f) return 193;
            if (i < 15) map.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
        }
        if (sample->selectedZone() != 15 || osui::engineRawValue (*p, "sample_tune") != tuneBefore
            || osui::engineRawValue (*p, "sample_pan") != panBefore) return 194;
        std::puts ("PASS 16 loaded zones, distinct per-row values and unchanged sampler tune/pan");
        bank.onClose = [&] { face->setZoneViewOn (false); panel.setSampleMapping (false); };
        if (! map.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)) || face->zoneViewOn()) return 163;
        bank.onClose = nullptr;
        face->setZoneView (nullptr);
        if (face->getWidth() != osui::metrics::kSamplePictureW || ! capturePanel ("restored.png")) return 143;
        for (int i = sample->zoneCount() - 1; i > 0; --i) sample->removeZone (i);
        panel.syncFromEngine();
        if (sample->zoneCount() != 1 || ! capturePanel ("back-to-single.png") || face->zoneScope().isNotEmpty()) return 153;
        std::puts ("PASS zone gain step, arrow keys, Esc, and scope reset on return to single zone");
        std::puts ("PASS zone selection, add, remove, auto mapping and dense bank");
        std::puts ("PASS sample view, zone switching, trim, playback, mixed-file drop to selected zone and empty zone");
        return 0;
    }

    if (argc == 3 && juce::String (argv[1]) == "--browser-ux")
    {
        const auto dir = juce::File (argv[2]);
        if (! dir.isDirectory() || osui::UiSettings::folder() != dir.getChildFile ("settings")
            || dir.getChildFile ("settings/preset-favorites.json").exists()) return 180;
        ErraSynthSkinBootstrap skin;
        ErraSynthLookAndFeel style;
        osui::PresetBar bar (*p);
        osui::PresetBrowserPage page (*p, bar.selection());
        page.setLookAndFeel (&style);
        page.setVisible (true);
        page.setSize (1140, 701);
        auto button = [&] (juce::String name) {
            for (auto* child : page.getChildren())
                if (auto* b = dynamic_cast<juce::TextButton*> (child); b && b->getButtonText() == name)
                    return b;
            return (juce::TextButton*) nullptr;
        };
        auto* search = dynamic_cast<juce::TextEditor*> (page.findChildWithID ("presetSearch"));
        for (const auto* id : { "presetSource", "presetStyle", "presetOptions" })
        {
            auto* select = dynamic_cast<juce::TextButton*> (page.findChildWithID (id));
            if (! select || ! select->isVisible() || ! select->onClick
                || page.getComponentAt (select->getBounds().getCentre()) != select) return 233;
        }
        if (! search || ! button ("Refresh library") || ! button ("FAVORITES")) return 181;
        button ("Refresh library")->onClick();
        auto query = [&] (juce::String s) {
            search->setText (s, false);
            search->onTextChange();
        };
        auto save = [&] (const char* name) {
            const auto file = dir.getChildFile (name);
            if (file.exists()) return false;
            juce::FileOutputStream out (file);
            return out.openedOk() && juce::PNGImageFormat().writeImageToStream (
                page.createComponentSnapshot (page.getLocalBounds()), out);
        };
        query ("AuroraLab");
        auto* list = page.getComponentAt (255, 74);
        if (! list || list->getComponentID() != "presetResults" || list->getHeight() < 100) return 182;
        auto click = [&] (int row, int x, int mods = juce::ModifierKeys::leftButtonModifier) {
            const auto now = juce::Time::getCurrentTime();
            const juce::Point<float> pt ((float) x, row * 25.0f + 12);
            list->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pt,
                mods, 0, 0, 0, 0, 0, list, list, now, pt, now, 1, false));
        };
        const auto initial = p->engine().getPresetName();
        for (auto mods : { juce::ModifierKeys::rightButtonModifier, juce::ModifierKeys::middleButtonModifier })
        {
            click (0, 85, mods);
            click (0, 16, mods);
            if (initial != p->engine().getPresetName()
                || dir.getChildFile ("settings/preset-favorites.json").exists()) return 221;
        }
       #if JUCE_MAC
        const int controlClick = juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::leftButtonModifier;
        click (0, 85, controlClick);
        click (0, 16, controlClick);
        if (initial != p->engine().getPresetName()
            || dir.getChildFile ("settings/preset-favorites.json").exists()) return 234;
       #endif
        for (const auto* label : { "FAVORITES", "PLAY", "RESET" })
        {
            const auto* b = button (label);
            if (! b || ostheme::contrastRatio (b->findColour (juce::TextButton::buttonColourId),
                                               b->findColour (juce::TextButton::textColourOffId)) < 4.5f) return 222;
        }
        std::puts ("PASS secondary buttons leave sound and favorites alone, normal labels have contrast");
        click (0, 16); click (2, 16);
        if (initial != p->engine().getPresetName()) return 183;
        search->onReturnKey();
        const auto first = p->engine().getPresetName();
        if (first == initial || ! list->keyPressed (juce::KeyPress (juce::KeyPress::downKey))
            || first == p->engine().getPresetName()) return 184;
        if (! list->keyPressed (juce::KeyPress (juce::KeyPress::upKey)) || first != p->engine().getPresetName()) return 185;
        if (! save ("library.png")) return 186;
        auto* fav = button ("FAVORITES");
        fav->setToggleState (true, juce::dontSendNotification);
        fav->onClick();
        if (list->getHeight() != 50 || ! save ("favorites.png")) return 187;
        click (0, 16);
        if (list->getHeight() != 25 || first != p->engine().getPresetName()) return 188;
        button ("RESET")->onClick();
        query ("AuroraLab Drift");
        if (list->getHeight() != 50) return 189;
        click (1, 85);
        page.syncFromEngine();
        if (! save ("duplicate.png")) return 190;
        page.setSize (800, 701);
        query ("AuroraLab");
        if (! save ("compact.png")) return 191;
        query ("AuroraLab ZzzNothing");
        if (! save ("empty.png")) return 192;
        page.setSize (1140, 701);
        query ("AuroraLab");
        auto toggle = [&] (const char* label) {
            auto* b = button (label);
            if (! b || ! b->onClick) return false;
            b->setToggleState (! b->getToggleState(), juce::dontSendNotification);
            b->onClick();
            return true;
        };
        if (! toggle ("Folders") || ! save ("styles.png")) return 193;
        auto* rail = page.getComponentAt (32, 110);
        if (! rail || rail == &page) return 194;
        const auto now = juce::Time::getCurrentTime();
        auto railClick = [&] (int row) {
            const juce::Point<float> pt (30, row * 25.0f + 12);
            rail->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pt,
                juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, rail, rail, now, pt, now, 1, false));
        };
        railClick (1);
        if (list->getHeight() != 125 || ! save ("category.png")) return 195;
        railClick (0);
        if (! toggle ("Styles")) return 196;
        railClick (1);
        if (list->getHeight() != 125) return 197;
        const auto loaded = p->engine().getPresetName();
        query ("AuroraLab Glass");
        auto* clear = button ("Clear search");
        auto* expand = button ("Search all folders");
        for (auto* b : { clear, expand })
            if (! b || ! b->isVisible() || page.getComponentAt (b->getBounds().getCentre()) != b) return 223;
        search->onReturnKey();
        if (p->engine().getPresetName() != loaded || button ("NEXT")->isEnabled()
            || button ("PREV")->isEnabled() || ! save ("scoped-empty.png")) return 224;
        query ("AuroraLab");
        if (list->getHeight() != 125 || clear->isVisible() || expand->isVisible()) return 225;
        query ("AuroraLab Glass");
        button ("Refresh library")->onClick();
        if (! clear->isVisible()) return 226;
        clear->onClick();
        if (search->getText().isNotEmpty() || list->getHeight() != 125) return 227;
        query ("AuroraLab Glass");
        expand->onClick();
        if (search->getText() != "AuroraLab Glass" || ! button ("NEXT")->isEnabled()
            || expand->isVisible() || list->getHeight() != 25) return 228;
        std::puts ("PASS Bass search 5 -> 0 -> 5, Enter, refresh, clear and explicit scope expansion");
        query ("AuroraLab");
        railClick (0);
        if (! toggle ("Recent") || list->getHeight() != 75 || ! save ("recent.png")) return 198;
        click (0, 85);
        const auto newest = p->engine().getPresetName();
        list->keyPressed (juce::KeyPress (juce::KeyPress::downKey));
        list->keyPressed (juce::KeyPress (juce::KeyPress::downKey));
        if (newest != "Drift" || p->engine().getPresetName() != "Bloom") return 199;
        if (! toggle ("FAVORITES") || list->getHeight() != 25) return 200;
        button ("RESET")->onClick();
        auto* play = button ("PLAY");
        auto* keyboard = p->engine().getKeyboardState();
        if (! play || ! keyboard) return 201;
        play->setState (juce::Button::buttonDown);
        if (! keyboard->isNoteOn (1, 60)) return 202;
        juce::AudioBuffer<float> audio (2, 256);
        juce::MidiBuffer midi;
        auto renderPeak = [&] (int blocks) {
            float peak = 0.0f;
            for (int i = 0; i < blocks; ++i)
            {
                midi.clear();
                audio.clear();
                p->processBlock (audio, midi);
                peak = juce::jmax (peak, audio.getMagnitude (0, 256));
            }
            return peak;
        };
        const float peak = renderPeak (60);
        if (! std::isfinite (peak) || peak < 0.0001f) return 206;
        play->setState (juce::Button::buttonNormal);
        if (keyboard->isNoteOn (1, 60)) return 203;
        renderPeak (480);
        const float tail = renderPeak (12);
        std::printf ("Audition peak %.6f, test preset tail %.6f after release\n", peak, tail);
        if (! std::isfinite (tail) || tail > peak * 0.01f) return 207;
        const auto playBounds = play->getBounds();
        query ("AuroraLab");
        auto* lower = button ("-");
        auto* higher = button ("+");
        auto* resetPitch = button ("C4");
        auto* prev = button ("PREV");
        auto* next = button ("NEXT");
        if (! lower || ! higher || ! resetPitch || ! prev || ! next) return 208;
        click (0, 85);
        if (prev->isEnabled() || ! next->isEnabled() || play->getBounds() != playBounds) return 209;
        next->onClick();
        if (p->engine().getPresetName() != "Bloom" || play->getBounds() != playBounds) return 210;
        prev->onClick();
        if (p->engine().getPresetName() != first) return 211;
        lower->onClick();
        lower->onClick();
        play->setState (juce::Button::buttonDown);
        if (! keyboard->isNoteOn (1, 36) || ! resetPitch->getToggleState() || ! save ("bass.png")) return 212;
        if (renderPeak (60) < 0.0001f) return 213;
        next->onClick();
        if (keyboard->isNoteOn (1, 36) || resetPitch->getToggleState()) return 214;
        play->setState (juce::Button::buttonNormal);
        lower->onClick();
        if (lower->isEnabled() || resetPitch->getButtonText() != "C1") return 215;
        for (int i = 0; i < 5; ++i) higher->onClick();
        if (higher->isEnabled() || resetPitch->getButtonText() != "C6") return 216;
        play->setState (juce::Button::buttonDown);
        if (! keyboard->isNoteOn (1, 84)) return 217;
        play->setState (juce::Button::buttonNormal);
        if (keyboard->isNoteOn (1, 84) || resetPitch->getToggleState()) return 218;
        resetPitch->onClick();
        query ("AuroraLab ZzzNothing");
        if (prev->isEnabled() || next->isEnabled()) return 219;
        std::puts ("PASS stationary controls, filtered steps, C1-C6 bounds, pitch reset and change during audition");
        keyboard->noteOn (1, 60, 0.5f);
        play->setState (juce::Button::buttonDown);
        if (resetPitch->getToggleState()) return 220;
        play->setState (juce::Button::buttonNormal);
        if (! keyboard->isNoteOn (1, 60)) return 204;
        keyboard->noteOff (1, 60, 0.0f);
        play->setState (juce::Button::buttonDown);
        page.setVisible (false);
        if (keyboard->isNoteOn (1, 60)) return 205;
        page.setVisible (true);
        query ("AuroraLab Drift");
        auto arrow = [&] (const char* text) {
            for (auto* child : bar.getChildren())
                if (auto* b = dynamic_cast<juce::TextButton*> (child); b && b->getButtonText() == text)
                {
                    b->onClick();
                    page.syncFromEngine();
                    return true;
                }
            return false;
        };
        click (1, 85);
        const auto lead = p->engine().getActiveFile();
        if (! arrow (">") || p->engine().getPresetName() != "Glass"
            || ! arrow ("<") || p->engine().getActiveFile() != lead || ! prev->isEnabled() || next->isEnabled()) return 229;
        click (0, 85);
        if (! arrow (">") || p->engine().getPresetName() != "Ember"
            || ! arrow ("<") || prev->isEnabled() || ! next->isEnabled()) return 230;
        if (! p->importPreset (lead)) return 231;
        page.syncFromEngine();
        if (! prev->isEnabled() || next->isEnabled() || ! save ("external-lead.png")) return 232;
        std::puts ("PASS both Drift paths, bar in both directions and external same-name import");
        page.setSize (1060, 567);
        query ("AuroraLab");
        auto* viewport = list->findParentComponentOfClass<juce::Viewport>();
        if (! viewport || viewport->getHeight() != 17 * 25 || search->getWidth() < 450) return 235;
        const auto playY = play->getBounds().getCentreY();
        for (auto* b : { prev, next, lower, resetPitch, higher })
            if (b->getBounds().getCentreY() != playY
                || page.getComponentAt (b->getBounds().getCentre()) != b) return 236;
        query ("AuroraLab Glass");
        auto* locate = button ("Show loaded");
        if (! locate || ! locate->isVisible() || page.getComponentAt (locate->getBounds().getCentre()) != locate) return 237;
        const auto seq = p->lastImportSeq.load();
        locate->onClick();
        if (seq != p->lastImportSeq.load() || locate->isVisible() || ! search->getText().isEmpty()
            || p->engine().getActiveFile() != lead) return 238;
        query ("AuroraLab ZzzNothing");
        if (! clear->isVisible() || expand->isVisible() || button ("Refresh library")->isVisible()
            || button ("Import preset")->isVisible() || prev->isEnabled() || next->isEnabled()) return 239;
        std::puts ("PASS menus, 17 rows, audition strip, locate without import and search miss");

        // Simulate JUCE delivering search's pending focus-loss message after
        // a row click. Route keys through the peer, never straight to the list.
        {
            juce::TabbedComponent tabs (juce::TabbedButtonBar::TabsAtTop);
            tabs.setBounds (-30000, -30000, 1060, 600);
            tabs.addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks);
            juce::Component other;
            tabs.addTab ("PRESETS", juce::Colours::black, &page, false);
            tabs.addTab ("OSC", juce::Colours::black, &other, false);
            tabs.setVisible (true);
            auto pump = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (80); };
            auto key = [&] (int code, int mods = 0) {
                tabs.getPeer()->handleKeyPress (juce::KeyPress (code, mods, 0));
                pump();
            };
            auto roundTrip = [&] {
                tabs.setCurrentTabIndex (1);
                pump();
                tabs.setCurrentTabIndex (0);
                pump();
            };
            pump();
            search->grabKeyboardFocus();
            query ("AuroraLab");
            click (0, 85);
            pump();
            roundTrip();
            if (! list->hasKeyboardFocus (false)) return 240;
            key (juce::KeyPress::downKey);
            if (p->engine().getPresetName() != "Bloom") return 241;
            key ('F', juce::ModifierKeys::commandModifier);
            if (! search->hasKeyboardFocus (true) || search->getHighlightedRegion().getLength() != 9) return 242;
            key (juce::KeyPress::returnKey);
            if (! list->hasKeyboardFocus (false) || p->engine().getPresetName() != first) return 243;
            roundTrip();
            key (juce::KeyPress::downKey);
            if (p->engine().getPresetName() != "Bloom") return 244;
            key ('F', juce::ModifierKeys::commandModifier);
            key (juce::KeyPress::escapeKey);
            if (! search->getText().isEmpty() || p->engine().getPresetName() != "Bloom") return 245;
            tabs.clearTabs();
            tabs.removeFromDesktop();
        }
        std::puts ("PASS first tab return, native find shortcut, Enter, arrows after repeat return, Escape");
        std::puts ("PASS style and folder navigation, recent order, favorites intersection, note release, held key and tab exit");
        std::puts ("PASS preset search, result stepping, favorites without loading, reload, reset and duplicate names");
        return 0;
    }

    if (argc == 2 && juce::String (argv[1]) == "--preset-bar")
    {
        osui::PresetBar bar (*p);
        bar.setVisible (true);
        bar.setSize (osui::metrics::kWidth, osui::metrics::kBarHeight);
        bar.refresh();
        bool settings = false, report = false;
        bar.onSetup = [&] { settings = true; };
        bar.onReport = [&] { report = true; };
        int left = -1, right = -1, buttons = 0;
        for (auto* child : bar.getChildren())
        {
            auto* button = dynamic_cast<juce::TextButton*> (child);
            if (! button) continue;
            ++buttons;
            const auto bounds = button->getBounds();
            if (bounds.isEmpty() || ! bar.getLocalBounds().contains (bounds)
                || bar.getComponentAt (bounds.getCentre()) != button) return 81;
            const auto text = button->getButtonText();
            if (text == "<") left = bounds.getRight();
            if (text == ">") right = bounds.getX();
            if (text == "SETTINGS" && bounds.getX() != osui::metrics::kPageEdgeX) return 81;
            if (text == "SETTINGS" || text == "REPORT") button->onClick();
        }
        const int nameWidth = right - left - 8; // 4px gap at each end
        if (! settings || ! report || buttons < 10 || left < 0 || nameWidth < 220
            || left + right != bar.getWidth()) return 82;
        std::printf ("PASS %d toolbar buttons, settings and report callbacks, %dpx preset field\n",
                     buttons, nameWidth);
        return 0;
    }
    if (argc == 2 && juce::String (argv[1]) == "--mod-drop")
    {
        const std::string cutoff = "filter_1_cutoff";
        const auto accent = osui::kAccentFilter;
        osui::KnobCell dial (*p, cutoff, accent.base, accent.tip);
        osui::ParamBarCell bar (*p, cutoff, accent.base, "CUTOFF");
        dial.setSize (80, 52);
        bar.setSize (200, 24);
        p->setControlValue (cutoff, 60);
        auto raw = [&] (const std::string& name) { return osui::engineRawValue (*p, name); };
        auto field = [] (int slot, const char* key) {
            return "modulation_" + std::to_string (slot) + "_" + key;
        };
        const int slot = dial.connect ("lfo_1", -0.375);
        if (slot <= 0 || ! p->undo() || ! p->modulationLinks().empty() || raw (cutoff) != 60) return 155;
        if (! p->redo() || p->modulationLinks().size() != 1
            || raw (field (slot, "amount")) != -0.375f || raw (field (slot, "bipolar")) != 0) return 156;
        p->setControlValue (field (slot, "bipolar"), 1);
        p->setControlValue (field (slot, "bypass"), 1);
        const juce::DragAndDropTarget::SourceDetails drop (osui::moddrag::tagFor ("lfo_1"), &bar, { 40, 16 });
        dial.itemDragEnter (drop);
        if (dial.hasIncoming()) return 166;
        dial.itemDropped (drop);
        if (bar.connect ("lfo_1", 0.9) != slot || p->modulationLinks().size() != 1
            || raw (field (slot, "amount")) != -0.375f || raw (field (slot, "bipolar")) != 1
            || raw (field (slot, "bypass")) != 1) return 157;
        if (! p->disconnectModulation ("lfo_1", cutoff)) return 158;
        const int first = bar.connect ("lfo_1", 0.375);
        if (first != slot || ! p->undo() || ! p->modulationLinks().empty() || ! p->redo()) return 159;
        if (raw (field (first, "amount")) != 0.375f || raw (field (first, "bipolar")) != 0) return 160;
        p->setControlValue (field (first, "bypass"), 0);
        const int second = dial.connect ("env_2", 0.375);
        if (second <= 0 || first == second) return 161;
        auto drag = [] (juce::Component& c, juce::Point<float> origin)
        {
            const auto now = juce::Time::getCurrentTime();
            auto event = [&] (float y) {
                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                    origin.translated (0, y), juce::ModifierKeys::leftButtonModifier,
                    0, 0, 0, 0, 0, &c, &c, now, origin, now, 1, y != 0);
            };
            c.mouseMove (event (0));
            c.mouseDown (event (0));
            c.mouseDrag (event (10));
            c.mouseUp (event (10));
        };
        auto& knob = dial.knob();
        const auto geo = osui::moddrag::collarOf (knob.getLookAndFeel().getSliderLayout (knob).sliderBounds);
        for (int i = 0; i < 4; ++i)
        {
            for (int id : { first, second }) p->setControlValue (field (id, "amount"), 0.375f);
            dial.syncFromEngine();
            bar.syncFromEngine();
            if (i < 2) drag (bar, { 106.0f, i == 0 ? 7.0f : 16.0f });
            else
            {
                const float lo = osui::moddrag::collarGrabInner (geo);
                const float hi = osui::moddrag::collarGrabOuter (geo);
                drag (knob, geo.centre.getPointOnCircumference (lo + (hi - lo) * (i == 2 ? 0.8f : 0.2f), 0.55f));
            }
            if (raw (cutoff) != 60 || std::abs (raw (field (first, "amount")) - (i % 2 ? 0.375 : 0.275)) > 0.001
                || std::abs (raw (field (second, "amount")) - (i % 2 ? 0.275 : 0.375)) > 0.001) return 162 + i;
        }
        const int third = dial.connect ("macro_control_1", 0.375);
        if (third <= 0 || third == first || third == second) return 167;
        p->setControlValue ("macro_control_1", 1.0f);
        const int ids[] = { first, second, third };
        for (int lane = 0; lane < 3; ++lane)
        {
            for (int id : ids) p->setControlValue (field (id, "amount"), 0.375f);
            p->setControlValue (field (first, "bypass"), lane == 2 ? 1.0f : 0.0f);
            dial.syncFromEngine();
            drag (knob, geo.centre.getPointOnCircumference (osui::moddrag::collarLaneRadius (geo, lane, 3), 0.55f).roundToInt().toFloat());
            for (int j = 0; j < 3; ++j)
                if (raw (cutoff) != 60 || std::abs (raw (field (ids[j], "amount")) - (j == lane ? 0.275 : 0.375)) > 0.001)
                    return 168 + lane;
        }
        std::puts ("PASS duplicate drop, single-step undo/redo, reused slots, overlapping rings and bar lanes");
        return 0;
    }
    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--performance-keys")
    {
        std::unique_ptr<ErraSynthEditor> editor;
        if (argc == 3) editor = std::make_unique<ErraSynthEditor> (*p);
        juce::MidiKeyboardState state;
        osui::PerformanceKeyboard strip (state);
        strip.setVisible (true);
        juce::MidiKeyboardComponent* keys = nullptr;
        for (auto* c : strip.getChildren())
            if (auto* k = dynamic_cast<juce::MidiKeyboardComponent*> (c)) keys = k;
        if (! keys) return 187;
        for (const int w : { 1059, 1062, osui::metrics::kWidth })
        {
            strip.setSize (w, osui::metrics::kKeyboardHeight);
            for (const int start : { 36, 48, 0, 36 })
            {
                keys->setLowestVisibleKey (start);
                if (keys->getLowestVisibleKey() != start
                    || ! keys->getRectangleForKey (start).contains (1.0f, 65.0f)
                    || ! keys->getRectangleForKey (start + 76).contains ((float) keys->getWidth() - 2, 65.0f))
                    return 188;
                int arrows = 0;
                for (auto* c : strip.getChildren())
                    if (dynamic_cast<juce::Button*> (c) && c->isVisible())
                    {
                        if (c->getWidth() < 22 || c->getBounds().intersects (keys->getBounds())
                            || ! strip.getLocalBounds().contains (c->getBounds())) return 189;
                        ++arrows;
                    }
                if (arrows != (start == 0 ? 1 : 2)) return 190;
            }
        }
        // Without a desktop peer JUCE's mouse hit test always returns -1.
        // Check the actual key rectangles and MIDI paint states offscreen.
        auto position = [&] (int note)
        {
            auto pos = keys->getRectangleForKey (note).getCentre();
            if (! juce::MidiMessage::isMidiNoteBlack (note)) pos.y = 66;
            return pos;
        };
        auto capture = [&] { return strip.createComponentSnapshot (strip.getLocalBounds(), false, 2.0f); };
        auto idle = capture();
        for (auto n : { 72, 75, 79 }) state.noteOn (1, n, 0.8f);
        auto chord = capture();
        state.allNotesOff (1);
        auto released = capture();
        for (int n : { 72, 74, 75, 79 })
        {
            auto pt = (position (n) + keys->getPosition().toFloat()) * 2.0f;
            const auto pixel = [pt] (const juce::Image& im) { return im.getPixelAt ((int) pt.x, (int) pt.y); };
            if ((pixel (idle) != pixel (chord)) != (n != 74) || pixel (idle) != pixel (released)) return 194;
        }
        if (argc == 3)
        {
            auto save = [&] (const char* name, const juce::Image& image)
            {
                auto file = juce::File (argv[2]).getChildFile (name);
                if (file.exists()) return false;
                juce::FileOutputStream stream (file);
                return stream.openedOk() && juce::PNGImageFormat().writeImageToStream (image, stream);
            };
            if (! save ("idle.png", idle) || ! save ("chord.png", chord)) return 195;
        }
        std::puts ("PASS keyboard: octave edges, button bounds, chord and release");
        return 0;
    }


    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--matrix-ui")
    {
        ErraSynthSkinBootstrap skin;
        const char* sources[] = { "macro_control_1", "macro_control_1", "lfo_1", "velocity", "env_2" };
        const char* targets[] = { "filter_1_cutoff", "osc_1_level", "osc_1_wave_frame",
                                  "osc_1_pan", "filter_1_resonance" };
        const float amounts[] = { 0.806f, -0.528f, 0.35f, 0.0f, -0.0085f };
        for (int i = 0; i < 5; ++i)
        {
            const auto slot = p->connectModulation (sources[i], targets[i]);
            if (slot != i + 1) return 196;
            const auto prefix = "modulation_" + std::to_string (slot) + "_";
            p->setControlValue (prefix + "amount", amounts[i]);
            p->setControlValue (prefix + "bypass", i == 2 ? 1.0f : 0.0f);
            p->setControlValue (prefix + "bipolar", i == 1 ? 1.0f : 0.0f);
            p->setControlValue (prefix + "stereo", i == 3 ? 1.0f : 0.0f);
        }
        ErraSynthLookAndFeel style;
        osui::MatrixPage page (*p);
        page.setLookAndFeel (&style);
        page.setVisible (true);
        page.setSize (osui::metrics::kWidth, osui::metrics::kPageHeight);
        page.syncFromEngine();
        juce::Component* table = nullptr;
        for (auto* c : page.getChildren())
            if (auto* viewport = dynamic_cast<juce::Viewport*> (c)) table = viewport->getViewedComponent();
        if (! table) return 197;
        std::vector<osui::AmountBar*> bars;
        std::vector<osui::ControlSwitch*> gates;
        for (auto* c : table->getChildren())
        {
            if (! c->isVisible()) continue;
            if (auto* bar = dynamic_cast<osui::AmountBar*> (c)) bars.push_back (bar);
            if (auto* sw = dynamic_cast<osui::ControlSwitch*> (c))
                if (juce::String (sw->paramName()).endsWith ("_bypass")) gates.push_back (sw);
        }
        if (bars.size() != 5 || gates.size() != 5) return 198;
        if (bars[2]->getAlpha() > 0.65f || bars[1]->getAlpha() < 0.99f
            || ! bars[2]->isEnabled() || gates[2]->getAlpha() < 0.99f) return 204;
        if (osui::AmountBar::amountText (0.806) != "+0.806"
            || osui::AmountBar::amountText (-0.0085) != "-0.0085"
            || osui::AmountBar::amountText (-0.0) != "0.000") return 205;
        for (int i = 0; i < 5; ++i)
            if (bars[i]->getBounds().getCentreY() != gates[i]->getBounds().getCentreY()
                || gates[i]->getToggleState() != (i == 2)) return 199;
        auto save = [&] (const char* name)
        {
            if (argc != 3) return true;
            auto file = juce::File (argv[2]).getChildFile (name);
            if (file.exists()) return false;
            auto image = page.createComponentSnapshot (page.getLocalBounds(), false, 2.0f);
            juce::FileOutputStream stream (file);
            return stream.openedOk() && juce::PNGImageFormat().writeImageToStream (image, stream);
        };
        if (! save ("matrix.png")) return 200;
        osui::RemapCurvePanel* panel = nullptr;
        for (auto* c : page.getChildren())
            if (auto* curve = dynamic_cast<osui::RemapCurvePanel*> (c)) panel = curve;
        for (auto* c : table->getChildren())
            if (auto* cell = dynamic_cast<osui::MenuCell*> (c))
                if (cell->label().getText() == "#02")
                {
                    auto now = juce::Time::getCurrentTime();
                    juce::Point<float> pt (10, 10);
                    cell->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                        pt, juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, cell, cell, now, pt, now, 1, false));
                    break;
                }
        if (! panel || ! panel->isVisible() || panel->slot() != 2
            || ! panel->getName().contains ("MACRO 1") || ! save ("remap.png")) return 201;
        panel->onClose();
        if (panel->isVisible()) return 206;
        p->setControlValue ("modulation_3_bypass", 0.0f);
        page.syncFromEngine();
        if (gates[2]->getToggleState() || bars[2]->getAlpha() < 0.99f) return 202;
        const auto width = bars[1]->getWidth() - 4 - osui::AmountBar::kReadoutWidth;
        for (const float value : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
        {
            const auto now = juce::Time::getCurrentTime();
            juce::Point<float> pt (2.0f + width * (value + 1.0f) * 0.5f, 12.0f);
            juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), pt,
                juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, bars[1], bars[1], now, pt, now, 1, false);
            // A press in the number is deliberately ignored. Drag from the
            // middle of the rail to reach either exact end.
            bars[1]->mouseDown (e.withNewPosition (juce::Point<float> (2.0f + width * 0.5f, 12.0f)));
            bars[1]->mouseDrag (e);
            bars[1]->mouseUp (e);
            if (std::abs (osui::engineRawValue (*p, "modulation_2_amount") - value) > 0.0001f) return 203;
        }
        std::puts ("PASS matrix route alignment, bypass sync and signed rail range");
        return 0;
    }


    if (argc == 2 && juce::String (argv[1]) == "--macro-strip")
    {
        juce::Component host, other;
        osui::ValueBubble bubble;
        osui::ModSourceDock dock (*p);
        host.setBounds (0, 0, osui::metrics::kWidth, osui::metrics::kDockHeight + 80);
        host.setVisible (true);
        host.addChildComponent (bubble);
        host.addAndMakeVisible (other);
        host.addAndMakeVisible (dock);
        dock.setSize (host.getWidth(), osui::metrics::kDockHeight);
        int macros = 0, perf = 0;
        for (auto* chip : dock.getChildren())
        {
            auto* tip = dynamic_cast<juce::TooltipClient*> (chip);
            if (! tip || chip->getHeight() != osui::metrics::kDockChipH) continue;
            if (tip->getTooltip().containsIgnoreCase ("click to edit")
                || ! tip->getTooltip().contains ("Drag to a parameter")) return 181;
            if (chip->getNumChildComponents() == 0) ++perf;
            for (auto* child : chip->getChildren())
            {
                auto* dial = dynamic_cast<osui::ControlKnob*> (child);
                if (! dial || ! osui::moddrag::isStaticSource (dial->paramName())) return 182;
                if (dial->getHeight() != chip->getHeight() || chip->getWidth() - dial->getRight() < 20)
                    return 183;
                ++macros;
                const auto now = juce::Time::getCurrentTime();
                const juce::Point<float> pt (15, 13);
                juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), pt,
                    juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, dial, dial, now, pt, now, 1, false);
                dial->mouseDown (e);
                if (! bubble.isVisible() || ! host.getLocalBounds().contains (bubble.getBounds())
                    || bubble.showFor (other, "RATE", "1 Hz", osui::kAccentOsc.base)) return 184;
                dial->mouseUp (e);
                dial->mouseExit (e);
                if (bubble.isVisible() || ! bubble.showFor (other, "RATE", "1 Hz", osui::kAccentOsc.base))
                    return 185;
                bubble.hideFor (other);
            }
        }
        if (macros != 4 || perf == 0) return 186;
        std::puts ("PASS macro strip: four dials, badge space, drag hints and readout ownership");
        return 0;
    }

    if (argc == 2 && juce::String (argv[1]) == "--mod-dock")
    {
        osui::ModSourceDock dock (*p);
        dock.setVisible (true);
        osui::ModuleTrainPage train (*p);
        for (int width : { 1059, 1061, 1062, osui::metrics::kWidth })
        {
            train.setSize (width, osui::metrics::kPageHeight);
            dock.setSize (width, osui::metrics::kDockHeight);
            juce::Rectangle<int> filter;
            for (auto* c : train.getChildren())
                if (dynamic_cast<osui::ModuleColumn*> (c) && c->getX() > filter.getX())
                    filter = c->getBounds();
            std::vector<juce::Rectangle<int>> blocks;
            for (auto* block : dock.getChildren())
                for (auto* child : block->getChildren())
                    if (dynamic_cast<osui::EngineView*> (child)) blocks.push_back (block->getBounds());
            if (blocks.size() != 3 || filter.isEmpty() || blocks[2].getX() != filter.getX()
                || blocks[2].getRight() != filter.getRight()
                || std::abs (blocks[0].getWidth() - blocks[1].getWidth()) > 1) return 143;
        }
        const std::string sources[] = { "lfo_1_", "random_1_" };
        for (int sync : { 1, 0, 4, 2, 3, 1 })
        {
            int selectors = 0;
            for (auto* block : dock.getChildren())
                for (auto* panel : block->getChildren())
                    for (auto* cell : panel->getChildren())
                        for (auto* part : cell->getChildren())
                            if (auto* c = dynamic_cast<osui::ControlChoice*> (part))
                                if (c->paramName() == "random_1_sync" || c->paramName() == "lfo_1_sync")
                                {
                                    c->setSelectedItemIndex (sync, juce::sendNotificationSync);
                                    if (osui::engineRawValue (*p, c->paramName()) != sync) return 144;
                                    ++selectors;
                                }
            if (selectors != 2) return 145;
            dock.syncFromEngine();
            std::map<std::string, juce::Component*> controls;
            int curves = 0, top = -1, bottom = -1;
            for (auto* block : dock.getChildren())
                for (auto* child : block->getChildren())
                {
                    if (dynamic_cast<osui::EngineView*> (child))
                    {
                        if (++curves == 1) { top = child->getY(); bottom = child->getBottom(); }
                        if (child->getY() != top || child->getBottom() != bottom) return 130;
                    }
                    if (! dynamic_cast<osui::ParamPanel*> (child)) continue;
                    for (auto* cell : child->getChildren())
                        if (auto* target = dynamic_cast<osui::moddrag::ModDropTarget*> (cell))
                        {
                            if (cell->getBounds().isEmpty() || ! cell->isVisible()
                                || ! controls.emplace (target->destination(), cell).second) return 131;
                        }
                }
            if (curves != 3 || ! controls.count ("env_1_attack") || ! controls.count ("random_1_style")) return 132;
            for (const auto& prefix : sources)
            {
                const std::string active = sync == 0 ? "frequency" : (sync == 4 ? "keytrack_transpose" : "tempo");
                for (const char* tail : { "frequency", "tempo", "keytrack_transpose" })
                    if (controls.count (prefix + tail) != (active == tail ? 1u : 0u)) return 133;
                if (controls.count (prefix + "keytrack_tune") != (sync == 4 ? 1u : 0u)
                    || ! controls.count (prefix + "sync") || ! controls.count (prefix + "sync_type")
                    || ! controls.count (prefix + "stereo")) return 134;
                auto* rate = controls.at (prefix + active);
                if (rate->getX() > 10 || rate->getParentComponent()->getY() < bottom) return 135;
            }
            auto* style = controls.at ("random_1_style");
            if (style->getParentComponent() != controls.at ("random_1_" + std::string (osui::liveRateTail (sync)))->getParentComponent())
                return 136;
            for (const auto& prefix : sources)
            {
                auto* rate = controls.at (prefix + osui::liveRateTail (sync));
                const bool stepped = sync >= 1 && sync <= 3;
                if (stepped != (dynamic_cast<osui::ChoiceCell*> (rate) != nullptr)
                    || (! stepped && ! dynamic_cast<osui::KnobCell*> (rate))) return 146;
            }
            if (controls.at ("lfo_1_sync_type")->getWidth() < 88
                || controls.at ("random_1_sync")->getWidth() < 78) return 147;
            auto childOf = [&] (const char* key, auto* type)
            {
                for (auto* child : controls.at (key)->getChildren())
                    if (auto* match = dynamic_cast<decltype (type)> (child)) return match;
                return type;
            };
            auto* trigger = childOf ("lfo_1_sync_type", (osui::ControlChoice*) nullptr);
            auto* source = childOf ("lfo_1_sync", (osui::ControlChoice*) nullptr);
            auto* smooth = childOf ("lfo_1_smooth_mode", (osui::ControlSwitch*) nullptr);
            if (! trigger || ! source || ! smooth || trigger->getNumItems() != 6
                || source->getNumItems() != 5 || source->getSelectedItemIndex() != sync) return 148;
            const char* names[] = { "Trigger", "Sync", "Envelope", "Sustain Envelope", "Loop Point", "Loop Hold" };
            for (int t = 0; t < 6; ++t)
            {
                trigger->setSelectedItemIndex (t, juce::sendNotificationSync);
                dock.syncFromEngine();
                if (trigger->getText() != names[t] || osui::engineRawValue (*p, "lfo_1_sync_type") != t
                    || source->getSelectedItemIndex() != sync) return 149;
                auto* cell = controls.at ("lfo_1_smooth_mode");
                auto* time = controls.at ("lfo_1_smooth_time");
                p->setControlValue ("lfo_1_smooth_mode", 0);
                dock.syncFromEngine();
                if (smooth->getToggleState()) return 150;
                const float off = time->getAlpha();
                const auto now = juce::Time::getCurrentTime();
                const auto at = cell->getLocalBounds().getCentre().toFloat();
                juce::MouseEvent click (juce::Desktop::getInstance().getMainMouseSource(), at,
                    juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, cell, cell, now, at, now, 1, false);
                cell->mouseDown (click);
                cell->mouseUp (click);
                dock.syncFromEngine();
                if (! smooth->getToggleState() || osui::engineRawValue (*p, "lfo_1_smooth_mode") != 1
                    || time->getAlpha() <= off) return 151;
            }
            for (const char* key : { "env_1_attack_power", "env_1_decay_power", "env_1_release_power",
                                     "lfo_1_stereo", "lfo_1_keytrack_tune" })
            {
                if (sync != 4 && std::string (key) == "lfo_1_keytrack_tune") continue;
                auto* dial = dynamic_cast<osui::KnobCell*> (controls.at (key));
                if (! dial || dial->knob().paramName() != key) return 152;
                auto& knob = dial->knob();
                const auto* d = osui::detailsFor (key);
                juce::String previous;
                for (float f : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
                {
                    const float raw = f * d->max;
                    p->setControlValue (key, raw);
                    dock.syncFromEngine();
                    const auto text = knob.readoutText();
                    if (std::abs (knob.getValue() - raw) > 0.00001 || text.isEmpty() || text == previous)
                        return 153;
                    previous = text;
                    if (sync == 4) std::printf ("%s %g = %s\n", key, raw, text.toRawUTF8());
                    knob.setValue (-raw, juce::sendNotificationSync);
                    if (std::abs (osui::engineRawValue (*p, key) + raw) > 0.00001f) return 154;
                }
            }
            if (sync == 0 || sync == 4) continue;
            for (const char* key : { "lfo_1_tempo", "random_1_tempo", "random_1_style" })
            {
                auto* cell = dynamic_cast<osui::ChoiceCell*> (controls.at (key));
                if (! cell) return 137;
                juce::ComboBox* box = nullptr;
                juce::Label* caption = nullptr;
                for (auto* part : cell->getChildren())
                {
                    if (auto* c = dynamic_cast<juce::ComboBox*> (part)) box = c;
                    if (auto* l = dynamic_cast<juce::Label*> (part)) caption = l;
                }
                if (! box || ! caption || box->getWidth() != box->getHeight()
                    || box->getAlpha() != 0.0f) return 138;
                const auto now = juce::Time::getCurrentTime();
                auto event = [&] (float dy) {
                    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { 20, 20 + dy },
                        juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, cell, cell,
                        now, { 20, 20 }, now, 1, dy != 0);
                };
                p->setControlValue (key, 0);
                cell->syncFromEngine();
                juce::MouseWheelDetails wheel {};
                wheel.deltaY = 1;
                cell->mouseWheelMove (event (0), wheel);
                if (osui::engineRawValue (*p, key) != 1) return 139;
                cell->mouseDown (event (0));
                cell->mouseDrag (event (-12));
                cell->mouseUp (event (-12));
                if (osui::engineRawValue (*p, key) != 2 || box->isPopupActive()) return 140;
                box->setSelectedItemIndex (3, juce::sendNotificationSync);
                if (osui::engineRawValue (*p, key) != 3
                    || (cell == style && caption->getText() != box->getText())) return 141;
                for (int i = 0; i < box->getNumItems(); ++i)
                {
                    p->setControlValue (key, (float) i);
                    cell->syncFromEngine();
                    if (box->getSelectedItemIndex() != i
                        || (cell == style && caption->getText() != box->getText())) return 142;
                }
            }
        }
        std::puts ("PASS ENV/LFO/RND plot alignment, active rate and keytrack controls across 5 sync modes");
        return 0;
    }
    if (argc == 2 && juce::String (argv[1]) == "--osc-readouts")
    {
        osui::ModuleTrainPage page (*p);
        page.setVisible (true);
        page.setSize (osui::metrics::kWidth, osui::metrics::kPageHeight);
        page.syncFromEngine();
        std::map<std::string, osui::KnobCell*> cells;
        for (auto* col : page.getChildren())
            for (auto* child : col->getChildren())
                if (auto* cell = dynamic_cast<osui::KnobCell*> (child))
                    if (cell->isReadoutBar()) cells[cell->knob().paramName()] = cell;
        if (cells.size() != 12) return 115;
        juce::AudioBuffer<float> audio (2, 256);
        juce::MidiBuffer midi;
        auto render = [&] (int blocks)
        {
            for (int i = 0; i < blocks; ++i)
            {
                audio.clear();
                p->processBlock (audio, midi);
                midi.clear();
            }
            page.syncFromEngine();
        };
        const char* suffixes[] = { "transpose", "tune", "phase", "random_phase" };
        auto key = [&] (int osc, int j) { return "osc_" + std::to_string (osc) + "_" + suffixes[j]; };
        int wrong = 0, total = 0;
        for (bool held : { false, true })
        {
            if (held) midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.80f), 0);
            for (float x : { 0.0f, 0.125f, 0.2549f, 0.4325f, 0.4986f, 0.5f, 0.75f, 0.9951f, 1.0f, 0.0f })
            {
                for (const auto& item : cells)
                {
                    auto* bridge = p->findBridge (item.first);
                    if (! bridge || ! bridge->isAutomatable()) return 116;
                    bridge->setValue (x);
                }
                render (1);
                const double expected[] = { std::round (x * 96.0f - 48.0f), (2.0f * x - 1.0f) * 100.0f,
                                            x * 360.0f, x * 100.0f };
                for (int osc = 1; osc <= 3; ++osc)
                    for (int j = 0; j < 4; ++j)
                    {
                        const auto name = key (osc, j);
                        if (! cells.count (name)) return 117;
                        const auto text = cells.at (name)->formattedReadout();
                        const int want = (int) std::round (expected[j]);
                        if (text != juce::String (want))
                        {
                            if (osc == 1) std::printf ("Mismatch %s at %.5f expected %d got %s\n",
                                                       name.c_str(), x, want, text.toRawUTF8());
                            ++wrong;
                        }
                        ++total;
                    }
            }
        }
        std::printf ("Host parameter sweep: %d mismatches in %d readings\n", wrong, total);
        const float init[] = { 0.5f, 0.5f, 0.25f, 0.25f };
        for (int j = 0; j < 4; ++j)
            p->findBridge (key (1, j))->setValue (init[j]);
        render (32);
        auto snapshot = [&] (int j) {
            auto* cell = cells.at (key (1, j));
            return cell->createComponentSnapshot (cell->getLocalBounds());
        };
        juce::Image plain[4];
        int slots[4] = {};
        for (int j = 0; j < 4; ++j)
        {
            const auto name = key (1, j);
            plain[j] = snapshot (j);
            slots[j] = p->connectModulation ("macro_control_1", name);
            if (slots[j] <= 0) return 118;
            p->setControlValue ("modulation_" + std::to_string (slots[j]) + "_amount", 0.25f);
            p->setControlValue ("modulation_" + std::to_string (slots[j]) + "_bipolar", 0.0f);
        }
        auto* macro = p->findBridge ("macro_control_1");
        if (! macro) return 120;
        for (float x : { 0.0f, 0.5f, 1.0f, 0.0f, 1.0f })
        {
            macro->setValue (x);
            render (32);
            const float live[] = { 24 * x, 50 * x, 90 + 90 * x, 25 + 25 * x };
            const float base[] = { 0, 0, 0.25f, 0.25f };
            for (int j = 0; j < 4; ++j)
            {
                auto* cell = cells.at (key (1, j));
                if (cell->formattedReadout() != juce::String ((int) std::round (live[j]))
                    || std::abs (cell->knob().baseValue() - base[j]) > 1.0e-5f) return 121;
            }
        }
        // With the source at zero the only changed pixels belong to the bottom rail.
        macro->setValue (0.0f);
        render (32);
        for (int j = 0; j < 4; ++j)
        {
            const auto routed = snapshot (j);
            bool rail = false;
            for (int y = 0; y < routed.getHeight(); ++y)
                for (int x = 0; x < routed.getWidth(); ++x)
                    if (routed.getPixelAt (x, y) != plain[j].getPixelAt (x, y))
                    {
                        if (y < routed.getHeight() - 4) return 126;
                        rail = true;
                    }
            if (! rail) return 127;
        }
        std::puts ("PASS fixed OSC text positions with modulation on all four readouts");
        macro->setValue (1.0f);
        render (32);
        // Editing a driven value must not add the modulation amount to the base.
        auto* sem = cells.at (key (1, 0));
        juce::Point<float> pt (sem->getWidth() - 8.0f, 4.0f);
        const auto now = juce::Time::getCurrentTime();
        juce::MouseEvent event (juce::Desktop::getInstance().getMainMouseSource(), pt,
            juce::ModifierKeys(), 0, 0, 0, 0, 0, sem, sem, now, pt, now, 1, false);
        juce::MouseWheelDetails wheel {};
        wheel.deltaY = 0.234375f;
        sem->mouseWheelMove (event, wheel);
        render (32);
        if (sem->knob().baseValue() != 1.0f || sem->formattedReadout() != "25") return 122;
        for (int slot : slots) p->setControlValue ("modulation_" + std::to_string (slot) + "_bypass", 1.0f);
        p->findBridge (key (1, 2))->setValue (0.75f);
        render (1);
        if (sem->formattedReadout() != "1" || cells.at (key (1, 2))->formattedReadout() != "270") return 123;
        std::puts ("PASS held macro sweep, wheel edits base only, bypass restores host values");
        return wrong ? 119 : 0;
    }
    if (argc == 2 && juce::String (argv[1]) == "--voice-counts")
    {
        for (const std::string name : { "osc_1_unison_voices", "osc_2_unison_voices",
                                        "osc_3_unison_voices", "chorus_voices" })
        {
            const bool pairs = name == "chorus_voices";
            osui::ControlKnob knob (*p, name, osui::kAccentOsc.base, osui::kAccentOsc.tip);
            knob.setSize (70, 70);
            for (float x : { 1.f, 1.49f, 1.5f, 2.5f, 2.99f, 3.688f, 4.f, 4.5f, 15.5f, 16.f })
            {
                if (pairs && x > 4) continue;
                p->setControlValue (name, x);
                knob.syncFromEngine();
                const float expected = pairs ? std::trunc (x) : std::round (x);
                if (knob.getValue() != expected || knob.baseValue() != expected
                    || knob.entryText().getIntValue() != expected || osui::engineRawValue (*p, name) != x)
                    return 241;
            }
            if (pairs) continue;
            p->setControlValue (name.substr (0, 6) + "on", 1.f);
            p->setControlValue (name, 6.5f);
            const int slot = p->connectModulation ("lfo_1", name);
            if (slot <= 0) return 242;
            p->setControlValue ("modulation_" + std::to_string (slot) + "_amount", 0.25f);
            juce::AudioBuffer<float> audio (2, 256);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
            bool moved = false;
            for (int i = 0; i < 100; ++i)
            {
                audio.clear();
                p->processBlock (audio, midi);
                midi.clear();
                knob.syncFromEngine();
                const float count = std::round (p->drivenControlValue (name, 6.5f));
                if (knob.getValue() != count || knob.baseValue() != 7 || osui::engineRawValue (*p, name) != 6.5f)
                    return 243;
                moved |= count != 7;
            }
            if (! moved || ! p->disconnectModulation ("lfo_1", name)) return 244;
            knob.syncFromEngine (true);
            if (knob.getValue() != 7) return 245;
        }
        std::puts ("PASS voice counts: fractional bases, entry, LFO and base recall");
        return 0;
    }

    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--osc-quantize")
    {
        const std::string param = "osc_1_transpose_quantize";
        p->setControlValue (param, 0);
        osui::QuantizeCallOut keyboard (*p, param, osui::kAccentOsc.base);
        auto mask = [&] { return osui::quantizeMaskFromEngine (osui::engineRawValue (*p, param)); };
        using Point = juce::Point<float>;
        auto stroke = [&] (Point start, Point end)
        {
            const auto now = juce::Time::getCurrentTime();
            auto event = [&] (Point where) {
                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), where,
                    juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, &keyboard, &keyboard,
                    now, start, now, 1, start != where);
            };
            keyboard.mouseDown (event (start));
            if (start != end) keyboard.mouseDrag (event (end));
            keyboard.mouseUp (event (end));
        };
        auto tap = [&] (Point pt) { stroke (pt, pt); };
        // Independent hit positions in white-key widths, including the E/F boundary.
        const float pad = osui::kQuantizeCallOutInset + osui::kQuantizeCallOutPad;
        const float w = (keyboard.getWidth() - 2 * pad) / 7.0f;
        const float x[] = { 0.5f, 1, 1.5f, 2, 2.5f, 3.5f, 4, 4.5f, 5, 5.5f, 6, 6.5f };
        auto at = [&] (int i) {
            return Point (pad + x[i] * w, x[i] == std::floor (x[i]) ? 40.0f : 80.0f);
        };
        for (int i = 0; i < 12; ++i)
        {
            tap (at (i));
            if (mask() != (1 << i)) return 101;
            tap (at (i));
            if (mask() != 0) return 102;
        }
        stroke (at (0), at (1));
        if (mask() != 3) return 103;
        stroke (at (1), at (0));
        if (mask() != 0) return 104;
        tap ({ pad + 2.95f * w, 40 });
        tap ({ pad + 3.05f * w, 40 });
        if (mask() != 48) return 105;
        tap (at (4));
        tap (at (5));
        for (int i : { 0, 3, 5, 7, 10 }) tap (at (i));
        const int steps = mask();
        if (steps != 1193) return 106;
        auto save = [&] (const char* name)
        {
            if (argc != 3) return true;
            const auto file = juce::File (argv[2]).getChildFile (name);
            if (file.exists()) return false;
            ErraSynthEditor editor (*p);
            juce::Component host;
            host.setSize (480, 360);
            host.setLookAndFeel (&editor.getLookAndFeel());
            juce::CallOutBox box (keyboard, { 210, 8, 60, 35 }, &host);
            auto image = box.createComponentSnapshot (box.getLocalBounds(), false, 2.0f);
            juce::FileOutputStream stream (file);
            return stream.openedOk() && juce::PNGImageFormat().writeImageToStream (image, stream);
        };
        if (! save ("steps.png")) return 107;
        const Point toggle (keyboard.getWidth() * 0.5f, keyboard.getHeight() - 12.0f);
        tap (toggle);
        if (mask() != (steps | 4096) || ! save ("notes.png")) return 108;
        tap (toggle);
        if (mask() != steps) return 109;
        std::puts ("PASS OSC QUANT 12 semitones, E/F, drag select/clear and Global Snap bit");
        return 0;
    }
    if (argc == 2 && juce::String (argv[1]) == "--osc-bars")
    {
        osui::ModuleTrainPage page (*p);
        page.setVisible (true);
        page.setSize (osui::metrics::kWidth, osui::metrics::kPageHeight);
        page.syncFromEngine();
        auto drag = [] (juce::Component& c, juce::Point<float> a, juce::Point<float> b)
        {
            const auto now = juce::Time::getCurrentTime();
            auto event = [&] (juce::Point<float> at) {
                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at,
                    juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, &c, &c, now, a, now, 1, at != a);
            };
            c.mouseDown (event (a));
            if (a != b) c.mouseDrag (event (b));
            c.mouseUp (event (b));
        };
        osui::WaveFrameBar* first = nullptr;
        osui::ParamBarCell* cutoff = nullptr;
        int oscillators = 0;
        int columnWidth = 0;
        osui::ModuleColumn* filter = nullptr;
        juce::Rectangle<int> groupRow;
        for (auto* child : page.getChildren())
        {
            auto* col = dynamic_cast<osui::ModuleColumn*> (child);
            if (! col) continue;
            if (! columnWidth) columnWidth = col->getWidth();
            if (std::abs (columnWidth - col->getWidth()) > 1) return 110;
            if (col->nameRowStrip()) filter = col;
            if (auto* group = col->externalGroupStrip()) groupRow = group->getBounds();
            for (auto* part : col->getChildren())
            {
                if (auto* bar = dynamic_cast<osui::ParamBarCell*> (part)) cutoff = bar;
                auto* frame = dynamic_cast<osui::WaveFrameBar*> (part);
                if (! frame) continue;
                if (! first) first = frame;
                if (frame->getY() != first->getY() || frame->getHeight() != first->getHeight()) return 91;
                auto* header = col->nameBar();
                auto* tabs = col->externalGroupStrip();
                if (! header || ! tabs || header->getComponentAt (30, 10) != header
                    || std::abs (header->namePill().getBounds().getCentreX() - header->getWidth() / 2) > 1)
                    return 92;
                const auto key = "osc_" + std::to_string (++oscillators) + "_on";
                const float before = osui::engineRawValue (*p, key);
                for (int i = 0; i < 2; ++i)
                {
                    drag (*header, { 30, 10 }, { 30, 10 });
                    page.syncFromEngine();
                    if (osui::engineRawValue (*p, key) != (i ? before : 1.0f - before)
                        || header->getComponentAt (header->getLocalBounds().getCentre()) != &header->namePill())
                        return 93;
                }
                const auto bounds = frame->getBounds();
                for (float x : { 0.75f, 0.25f })
                {
                    const juce::Point<float> pt (tabs->getWidth() * x, 10.0f);
                    drag (*tabs, pt, pt);
                    if (frame->getBounds() != bounds) return 94;
                }
            }
        }
        if (oscillators != 3 || ! cutoff || ! first || first->getY() != cutoff->getY()
            || first->getHeight() != cutoff->getHeight()) return 95;

        // The same row is a page selector on OSC and four independent routes on FILTER.
        if (! filter || groupRow.isEmpty()) return 111;
        auto* model = filter->nameBar();
        if (! model || model->getComponentAt (model->getLocalBounds().getCentre()) != &model->namePill())
            return 112;
        auto* pair = filter->nameRowStrip();
        const char* sources[] = { "osc_1_destination", "osc_2_destination", "osc_3_destination", "sample_destination" };
        for (int tab : { 2, 1 })
        {
            const juce::Point<float> select (pair->getWidth() * (tab == 2 ? 0.75f : 0.25f), 10.0f);
            drag (*pair, select, select);
            page.syncFromEngine();
            for (int i = 0; i < 4; ++i)
            {
                const int x = cutoff->getX() + (2 * i + 1) * cutoff->getWidth() / 8;
                auto* button = dynamic_cast<osui::train::Chip*> (filter->getComponentAt (x, groupRow.getCentreY()));
                if (! button || button->getY() != groupRow.getY() || button->getHeight() != groupRow.getHeight()
                    || std::abs (button->getWidth() * 4 - cutoff->getWidth()) > 3) return 113;
                auto route = [&] { return juce::roundToInt (osui::engineRawValue (*p, sources[i])); };
                const auto before = route();
                const auto point = button->getLocalBounds().getCentre().toFloat();
                drag (*button, point, point);
                if (osui::destinationUsesFilter (before, tab) == osui::destinationUsesFilter (route(), tab)
                    || osui::destinationUsesFilter (before, 3 - tab) != osui::destinationUsesFilter (route(), 3 - tab))
                    return 114;
                p->setControlValue (sources[i], (float) before);
                page.syncFromEngine();
            }
        }

        const std::string dest = "osc_1_wave_frame";
        const int slot = p->connectModulation ("lfo_1", dest);
        if (slot <= 0) return 96;
        const auto amount = "modulation_" + std::to_string (slot) + "_amount";
        p->setControlValue (amount, 0.5f);
        p->setControlValue (dest, 0.0f);
        first->setState (256, 0);
        first->syncConnections();
        drag (*first, { 36, 10 }, { 36, -5 });
        if (osui::engineRawValue (*p, amount) <= 0.5f || osui::engineRawValue (*p, dest) != 0) return 97;
        drag (*first, { 36, 10 }, { (float) first->getWidth() - 1, 10 });
        if (osui::engineRawValue (*p, dest) != 255) return 98;
        drag (*first, { 160, 10 }, { 0, 10 });
        if (osui::engineRawValue (*p, dest) != 0) return 99;
        drag (*cutoff, { 10, 10 }, { (float) cutoff->getWidth() - 1, 10 });
        const float high = osui::engineRawValue (*p, "filter_1_cutoff");
        drag (*cutoff, { 10, 10 }, { 0, 10 });
        if (osui::engineRawValue (*p, "filter_1_cutoff") >= high) return 100;
        std::puts ("PASS OSC power, browse targets, aligned columns, both filters, eight input routes, frame endpoints, depth and cutoff");
        return 0;
    }
    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--fx-chain")
    {
        ErraSynthSkinBootstrap skin;
        ErraSynthLookAndFeel style;
        osui::PedalStrip strip (*p, [] (int) {});
        strip.setLookAndFeel (&style);
        strip.setVisible (true);
        strip.setSize (1060, 310);
        osui::FxPedal* eq = nullptr;
        for (auto* child : strip.getChildren())
            if (auto* card = dynamic_cast<osui::FxPedal*> (child))
                if (juce::String (card->title()) == "EQ") eq = card;
        if (! eq) return 207;
        const auto now = juce::Time::getCurrentTime();
        auto event = [&] (float x)
        {
            juce::Point<float> start (eq->getWidth() * 0.5f, 10.0f);
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                { x - eq->getX(), start.y }, juce::ModifierKeys::leftButtonModifier,
                0, 0, 0, 0, 0, eq, eq, now, start, now, 1, false);
        };
        auto down = [&] { strip.mouseDown (event (eq->getBounds().getCentreX())); };
        down();
        strip.mouseUp (event (eq->getBounds().getCentreX()));
        const auto order = [&] { return osui::engineRawValue (*p, "effect_chain_order"); };
        auto save = [&] (const char* name)
        {
            if (argc != 3) return true;
            auto file = juce::File (argv[2]).getChildFile (name);
            if (file.exists()) return false;
            auto image = strip.createComponentSnapshot (strip.getLocalBounds(), false, 1.5f);
            juce::FileOutputStream stream (file);
            return stream.openedOk() && juce::PNGImageFormat().writeImageToStream (image, stream);
        };
        auto* pad = dynamic_cast<osui::FxLed*> (eq->getComponentAt (eq->getWidth() / 2, eq->getHeight() - 15));
        if (! pad || pad->getTooltip().isEmpty()) return 231;
        const bool wasOn = pad->isOn();
        for (int clicks : { 1, 2 })
        {
            const auto at = pad->getLocalBounds().getCentre().toFloat();
            juce::MouseEvent click (juce::Desktop::getInstance().getMainMouseSource(), at,
                juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, pad, pad, now, at, now, clicks, false);
            pad->mouseDown (click);
            pad->mouseUp (click);
            if (pad->isOn() == wasOn) return 232;
        }
        const float initial = order();
        auto* view = dynamic_cast<osui::FxSectionStackView*> (eq->viewComponent());
        if (! view) return 208;
        p->setControlValue ("eq_on", 0.0f);
        strip.syncFromEngine();
        if (view->grabCount() != 0 || ! view->getTooltip().contains ("Turn EQ on")) return 209;
        p->setControlValue ("eq_on", 1.0f);
        for (auto prefix : { "eq_low_", "eq_band_", "eq_high_" })
        {
            p->setControlValue (std::string (prefix) + "cutoff", 80.0f);
            p->setControlValue (std::string (prefix) + "gain", 0.0f);
        }
        strip.syncFromEngine();
        if (view->grabCount() != 3 || ! save ("overlap.png")) return 210;
        // Each coincident band needs a reachable area beyond the common point.
        for (int i = 0; i < 3; ++i)
        {
            const auto at = view->grabs()[(size_t) i].at;
            bool found = false;
            for (int dy = -55; dy <= 55 && ! found; dy += 2)
                if (std::abs (dy) > 12 && view->grabAt (at.translated (0, (float) dy)) == i)
                    found = true;
            if (! found) return 211;
        }
        const float gain = osui::engineRawValue (*p, "eq_band_gain");
        if (! view->moveGrab (1, { 36, -18 })
            || osui::engineRawValue (*p, "eq_band_gain") <= gain
            || osui::engineRawValue (*p, "eq_low_gain") != 0) return 212;

        const int history = p->undoPosition();
        down();
        strip.mouseDrag (event (eq->getRight() - 1.0f));
        strip.mouseUp (event (eq->getRight() - 1.0f));
        if (order() != initial || history != p->undoPosition()) return 213;
        down();
        strip.mouseDrag (event (1.0f));
        if (order() != initial || ! save ("drag.png")) return 214;
        strip.mouseUp (event (1.0f));
        strip.syncFromEngine();
        if (eq->getX() != 4 || order() == initial || strip.selectedEffect() != eq->effectIndex()) return 215;
        down();
        strip.mouseDrag (event (1059.0f));
        strip.mouseUp (event (1059.0f));
        strip.syncFromEngine();
        if (eq->getRight() < 1040 || strip.selectedEffect() != eq->effectIndex()) return 216;
        down();
        strip.mouseDrag (event (1.0f));
        p->setControlValue ("effect_chain_order", initial);
        strip.mouseUp (event (1.0f));
        if (order() != initial || ! save ("restored.png")) return 217;
        std::puts ("PASS FX: three overlapping EQ bands, edge moves, selection, no-op and competing chain edit");

        // Repeat immediately after undo, before the processor's restore timer
        // expires. Neither a drop nor a pad click should swallow the prior edit.
        strip.syncFromEngine();
        const float editedGain = osui::engineRawValue (*p, "eq_band_gain");
        for (int i = 0; i < 2; ++i)
        {
            down();
            strip.mouseDrag (event (1.0f));
            strip.mouseUp (event (1.0f));
            if (order() == initial || ! p->undo() || order() != initial
                || osui::engineRawValue (*p, "eq_band_gain") != editedGain) return 238;
            strip.syncFromEngine();
        }
        pad->toggle();
        if (pad->isOn() || ! p->undo()) return 239;
        strip.syncFromEngine();
        if (! pad->isOn() || osui::engineRawValue (*p, "eq_band_gain") != editedGain) return 240;

        osui::FxMixBar* mix = nullptr;
        for (auto* child : eq->getChildren())
            if (auto* bar = dynamic_cast<osui::FxMixBar*> (child)) mix = bar;
        if (! mix) return 241;
        const auto level = [&] { return osui::engineRawValue (*p, mix->paramName()); };
        auto mixEvent = [&] (float x) {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                { x, 24.0f }, juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0,
                mix, mix, now, { 12.0f, 24.0f }, now, 1, x != 12.0f);
        };
        juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
        const float beforeMix = level();
        mix->mouseDown (mixEvent (12));
        const float pausedMix = level();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (250);
        mix->mouseDrag (mixEvent (65));
        mix->mouseUp (mixEvent (65));
        const float finalMix = level();
        if (pausedMix == beforeMix || finalMix <= pausedMix || ! p->undo() || level() != beforeMix
            || ! p->redo() || std::abs (level() - finalMix) > 1.0e-5f) return 242;
        std::puts ("PASS FX: immediate reorder and power after undo, paused MIX drag undo/redo");

        // A removed route must not redirect a held MIX band onto its neighbour.
        p->setControlValue (mix->paramName(), 0.5f);
        const int first = mix->connect ("lfo_1", 0.35);
        const int second = mix->connect ("env_2", -0.27);
        if (first <= 0 || second <= 0 || second == first) return 243;
        strip.syncFromEngine();
        const juce::Point<float> origin (mix->getWidth() * 0.67f, mix->getHeight() - 1.0f);
        auto bandEvent = [&] (float dy) {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                origin.translated (0, dy), juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0,
                mix, mix, now, origin, now, 1, dy != 0);
        };
        const auto amount = [&] (int slot) {
            return osui::engineRawValue (*p, "modulation_" + std::to_string (slot) + "_amount");
        };
        mix->mouseDown (bandEvent (0));
        mix->mouseDrag (bandEvent (-10));
        if (std::abs (amount (first) - 0.45f) > 0.001f) return 244;
        if (! p->disconnectModulation ("lfo_1", mix->paramName())) return 245;
        strip.syncFromEngine();
        mix->mouseDrag (bandEvent (-14));
        mix->mouseUp (bandEvent (-14));
        if (std::abs (amount (second) + 0.27f) > 0.001f || level() != 0.5f) return 246;
        std::puts ("PASS FX: disconnecting a held MIX band preserves the other route and base value");
        return 0;
    }


    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--fx-editor")
    {
        ErraSynthSkinBootstrap skin;
        ErraSynthLookAndFeel style;
        int selected = -1;
        // A fractional automation value must not round up or be written back.
        // Count live delay groups independently of the UI via the audio engine.
        {
            osui::ControlKnob pairs (*p, "chorus_voices", osui::kBody, osui::kHeadingText);
            osui::FxChorusView plot (*p, { osui::kBody, osui::kHeadingText }, "chorus_");
            const auto oldOn = osui::engineRawValue (*p, "chorus_on");
            const auto oldCount = osui::engineRawValue (*p, "chorus_voices");
            p->setControlValue ("chorus_on", 1.0f);
            juce::AudioBuffer<float> audio (2, 256);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
            auto render = [&]
            {
                for (int i = 0; i < 12; ++i)
                {
                    audio.clear();
                    p->processBlock (audio, midi);
                    midi.clear();
                }
                std::array<float, 4> delays {};
                for (int i = 0; i < 4; ++i)
                    if (auto* tap = p->engine().getEngine()->getStatusOutput ("chorus_delays" + std::to_string (i + 1)))
                        delays[i] = tap->value()[0];
                return delays;
            };
            for (float value : { 4.0f, 3.688f, 2.99f, 1.2f, 4.0f })
            {
                p->setControlValue ("chorus_voices", value);
                const auto start = render();
                const auto end = render();
                int moving = 0;
                for (int i = 0; i < 4; ++i)
                    if (start[i] != end[i]) ++moving;
                pairs.syncFromEngine();
                plot.syncFromEngine();
                std::cout << "chorus raw " << value << " DSP " << moving << " plot " << plot.displayedVoicePairs()
                          << " dial " << pairs.getValue() << " entry " << pairs.entryText() << std::endl;
                if (moving != (int) value || plot.displayedVoicePairs() != moving || pairs.getValue() != moving
                    || pairs.entryText() != juce::String (moving) || pairs.readoutText().getIntValue() != moving
                    || std::abs (osui::engineRawValue (*p, "chorus_voices") - value) > 0.00001f) return 223;
            }
            p->setControlValue ("chorus_voices", oldCount);
            p->setControlValue ("chorus_on", oldOn);
            render();
        }
        osui::PedalStrip strip (*p, [&] (int index) { selected = index; });
        strip.setLookAndFeel (&style);
        strip.setVisible (true);
        strip.setSize (1124, 310);
        auto values = [&] {
            std::map<std::string, float> result;
            for (const auto& item : p->engine().getControls())
                result[item.first] = osui::engineRawValue (*p, item.first);
            return result;
        };
        int count = 0;
        for (auto* component : strip.getChildren())
        {
            auto* card = dynamic_cast<osui::FxPedal*> (component);
            if (! card) continue;
            osui::FxLed* power = nullptr;
            for (auto* child : card->getChildren())
                if (auto* led = dynamic_cast<osui::FxLed*> (child)) power = led;
            if (! power || power->getWidth() < 50) return 70;
            // The pad owns power, the rail owns MIX, and the body selects the card.
            osui::FxMixBar* mix = nullptr;
            juce::Label* heading = nullptr;
            for (auto* child : card->getChildren())
            {
                if (auto* bar = dynamic_cast<osui::FxMixBar*> (child)) mix = bar;
                if (auto* label = dynamic_cast<juce::Label*> (child)) heading = label;
            }
            if (! mix || ! heading || heading->isVisible() || power->getButtonText() != card->title()
                || power->getWidth() != 86 || power->getHeight() != 38
                || card->getComponentAt (mix->getBounds().getCentre()) != mix
                || power->getY() < mix->getBottom()) return 218;
            const auto before = values();
            const int history = p->undoPosition();
            const juce::Point<float> pt (card->getWidth() * 0.5f, 3.0f);
            if (card->getComponentAt (pt) != card || card->getComponentAt (power->getBounds().getCentre()) != power) return 71;
            auto now = juce::Time::getCurrentTime();
            juce::MouseEvent event (juce::Desktop::getInstance().getMainMouseSource(), pt,
                juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, card, card, now, pt, now, 1, false);
            strip.mouseDown (event);
            strip.mouseUp (event);
            strip.syncFromEngine();
            if (selected != card->effectIndex() || values() != before || p->undoPosition() != history) return 72;
            std::string param;
            for (const auto& spec : osui::fxpedals::pedalSpecs())
                if (card->vitalName() == spec.vitalName) param = std::string (spec.prefix) + "on";
            if (! before.count (param)) return 76;
            auto expected = before;
            expected[param] = before.at (param) >= 0.5f ? 0.0f : 1.0f;
            selected = -1;
            if (! static_cast<juce::Component*> (power)->keyPressed (juce::KeyPress (juce::KeyPress::returnKey))) return 233;
            juce::MessageManager::getInstance()->runDispatchLoopUntil (180);
            strip.syncFromEngine();
            if (selected != -1 || values() != expected || power->isOn() != (expected[param] > 0)) return 73;
            if (argc == 3)
            {
                const auto file = juce::File (argv[2]).getChildFile (juce::String (card->title()) + ".png");
                if (file.exists()) return 219;
                auto image = strip.createComponentSnapshot (strip.getLocalBounds(), false, 1.5f);
                juce::FileOutputStream stream (file);
                if (! stream.openedOk() || ! juce::PNGImageFormat().writeImageToStream (image, stream)) return 220;
            }
            const juce::String title (card->title());
            if (title == "CHORUS" || title == "DELAY" || title == "PHASER" || title == "FLANGER" || title == "DIST")
            {
                auto* view = card->viewComponent();
                if (! view || ! view->isVisible() || view->getBounds().isEmpty()) return 235;
                auto capture = [&] (juce::Component& c, juce::String suffix)
                {
                    if (argc != 3) return true;
                    const auto target = juce::File (argv[2]).getChildFile (title + suffix + ".png");
                    if (target.exists()) return false;
                    juce::FileOutputStream out (target);
                    return out.openedOk() && juce::PNGImageFormat().writeImageToStream (
                        c.createComponentSnapshot (c.getLocalBounds(), false, 1.5f), out);
                };
                const auto previous = values();
                const juce::Point<float> hit (title == "DIST" ? 62.0f : 23.0f, 10.0f);
                juce::MouseEvent click (juce::Desktop::getInstance().getMainMouseSource(), hit,
                    juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, view, view, now, hit, now, 1, false);
                view->mouseMove (click);
                if (! capture (*view, "-hover")) return 236;
                view->mouseDown (click);
                auto* popup = juce::Component::getCurrentlyModalComponent();
                if (! popup) { std::printf ("Missing popup %s\n", title.toRawUTF8()); return 237; }
                const bool saved = capture (*popup, "-menu");
                popup->exitModalState (0);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (40);
                view->mouseUp (click);
                if (! saved || values() != previous) return 238;
                const auto parameter = param.substr (0, param.size() - 2) + (title == "DIST" ? "type" : "sync");
                const auto old = previous.at (parameter);
                const int next = title == "DIST" ? 1 : 0;
                view->mouseDown (click);
                popup = juce::Component::getCurrentlyModalComponent();
                if (! popup) return 239;
                popup->exitModalState (next + 1);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (40);
                view->mouseUp (click);
                strip.syncFromEngine();
                if (osui::engineRawValue (*p, parameter) != next || ! capture (*view, "-changed")) return 240;
                p->setControlValue (parameter, old);
                strip.syncFromEngine();
                if (title == "DELAY" || title == "DIST")
                {
                    const std::string mode = title == "DELAY" ? "delay_style" : "distortion_filter_order";
                    const float x = title == "DELAY" ? 190.0f : view->getWidth() - 62.0f;
                    const juce::Point<float> point (x, 10.0f);
                    juce::MouseEvent segment (juce::Desktop::getInstance().getMainMouseSource(), point,
                        juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, view, view, now, point, now, 1, false);
                    view->mouseDown (segment);
                    view->mouseUp (segment);
                    strip.syncFromEngine();
                    if (osui::engineRawValue (*p, mode) != 1 || ! capture (*view, "-segment")) return 241;
                    p->setControlValue (mode, previous.at (mode));
                    strip.syncFromEngine();
                }
                if (values() != previous) return 242;
            }
            strip.mouseDoubleClick (event);
            strip.syncFromEngine();
            if (values() != before) return 74;
            ++count;
        }
        if (count != 10) return 75;
        if (argc == 3)
        {
            for (auto name : { "chorus_on", "delay_on", "filter_fx_on", "reverb_on" })
                if (osui::hasEngineControl (*p, name)) p->setControlValue (name, 1.0f);
            strip.syncFromEngine();
            juce::FileOutputStream out (juce::File (argv[2]).getChildFile ("pads.png"));
            if (! out.openedOk() || ! juce::PNGImageFormat().writeImageToStream (
                strip.createComponentSnapshot (strip.getLocalBounds()), out)) return 234;
            for (auto name : { "chorus_on", "delay_on", "filter_fx_on", "reverb_on" })
                if (osui::hasEngineControl (*p, name)) p->setControlValue (name, 0.0f);
            strip.syncFromEngine();
        }
        for (const auto* band : { "eq_low_", "eq_band_", "eq_high_" })
        {
            const std::string prefix (band);
            for (int mode : { 0, 1, 0 })
            {
                p->setControlValue (prefix + "mode", (float) mode);
                if (osui::controlIsDead (*p, prefix + "gain") != (mode != 0)
                    || osui::controlIsDead (*p, prefix + "cutoff")) return 221;
            }
        }
        std::cout << "PASS FX pad, body and MIX targets, EQ band mode feedback\n";
        // Compare two fresh processors running the same deterministic note. Only
        // the second changes the detail pane between audio blocks.
        auto render = [] (bool browse) {
            auto synth = std::make_unique<ErraSynthAudioProcessor>();
            synth->setRateAndBufferSizeDetails (48000, 256);
            synth->prepareToPlay (48000, 256);
            synth->setControlValue ("osc_1_random_phase", 0);
            synth->setControlValue ("osc_1_unison_voices", 1);
            synth->setControlValue ("distortion_on", 1);
            int visits = 0;
            osui::PedalStrip rack (*synth, [&] (int) { ++visits; });
            rack.setSize (1124, 310);
            std::vector<osui::FxPedal*> cards;
            for (auto* component : rack.getChildren())
                if (auto* c = dynamic_cast<osui::FxPedal*> (component)) cards.push_back (c);
            std::vector<float> samples;
            juce::AudioBuffer<float> audio (2, 256);
            juce::MidiBuffer midi;
            for (int i = 0; i < 192; ++i)
            {
                if (browse && i % 16 == 8 && i / 16 < (int) cards.size())
                {
                    auto* card = cards[(size_t) (i / 16)];
                    auto now = juce::Time::getCurrentTime();
                    juce::MouseEvent event (juce::Desktop::getInstance().getMainMouseSource(), { 40, 155 },
                        juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, card, card, now, { 40, 155 }, now, 1, false);
                    rack.mouseDown (event);
                    rack.mouseUp (event);
                    rack.syncFromEngine();
                }
                audio.clear();
                midi.clear();
                if (i == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
                synth->processBlock (audio, midi);
                for (int ch = 0; ch < 2; ++ch)
                    samples.insert (samples.end(), audio.getReadPointer (ch), audio.getReadPointer (ch) + 256);
            }
            synth->releaseResources();
            if (visits != (browse ? 10 : 0)) samples.clear();
            return samples;
        };
        const auto reference = render (false);
        const auto switched = render (true);
        if (reference.empty() || ! std::any_of (reference.begin(), reference.end(),
                [] (float x) { return std::abs (x) > 0.01f; })) return 77;
        if (reference != switched) return 78;
        std::puts ("PASS FX selection during sustained note, 49152 stereo frames identical");
        std::puts ("PASS ten FX cards, selection preserves parameters and undo, dedicated power and double-click agree");
        // Exercise the two lanes at 0.1 Hz before the undo settle timer can fire.
        {
            const std::string prefix = "frequency_shifter_";
            auto raw = [&] (const char* key) { return osui::engineRawValue (*p, prefix + key); };
            p->setControlValue (prefix + "on", 1.0f);
            p->setControlValue (prefix + "direction", 0.0f);
            p->setControlValue (prefix + "range", -3.321928f);
            p->setControlValue (prefix + "shift", 0.09f);
            p->setControlValue (prefix + "width", 0.82f);
            osui::FxShiftView plot (*p, osui::kAccentShift, prefix);
            plot.setEditable (true);
            plot.setSize (672, 131);
            plot.syncFromEngine();
            auto dragLane = [&] (float y)
            {
                const auto time = juce::Time::getCurrentTime();
                const juce::Point<float> start (300.0f, y);
                auto event = [&] (float dx) {
                    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                        start.translated (dx, 0), juce::ModifierKeys::leftButtonModifier,
                        0, 0, 0, 0, 0, &plot, &plot, time, start, time, 1, dx != 0);
                };
                juce::Component& target = plot;
                target.mouseDown (event (0));
                target.mouseDrag (event (16));
                target.mouseUp (event (16));
            };
            dragLane (46.0f);
            const auto shift = raw ("shift");
            if (shift < 0.10f || shift > 0.14f || std::abs (raw ("width") - 0.82f) > 0.001f) return 245;
            dragLane (94.0f);
            const auto width = raw ("width");
            if (width >= 0.82f || width <= 0.5f || raw ("shift") != shift) return 246;
            if (! p->undo() || std::abs (raw ("width") - 0.82f) > 0.001f
                || std::abs (raw ("shift") - shift) > 0.001f) return 247;
            if (! p->redo() || std::abs (raw ("width") - width) > 0.001f) return 248;
            std::puts ("PASS F.SHIFT sub-Hz shift, width and separate undo/redo");
        }
        // A free-rate readout has to follow writes even when depth is
        // zero and the menu layout and DSP status outputs stay unchanged.
        {
            auto different = [] (const juce::Image& a, const juce::Image& b)
            {
                for (int y = 0; y < a.getHeight(); ++y)
                    for (int x = 0; x < a.getWidth(); ++x)
                        if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) return true;
                return false;
            };
            auto header = [] (osui::EngineView& view)
            {
                view.syncFromEngine();
                return view.createComponentSnapshot ({ 0, 0, 230, 20 }, false, 1.0f);
            };
            auto rateChanged = [&] (osui::EngineView& view, const std::string& prefix)
            {
                p->setControlValue (prefix + "on", 1.0f);
                p->setControlValue (prefix + "sync", 0.0f);
                p->setControlValue (prefix + "mod_depth", 0.0f);
                p->setControlValue (prefix + "frequency", -2.0f);
                view.setEditable (true);
                view.setSize (824, 131);
                const auto slow = header (view);
                p->setControlValue (prefix + "frequency", 2.0f);
                const auto fast = header (view);
                p->setControlValue (prefix + "frequency", -2.0f);
                return different (slow, fast) && ! different (slow, header (view));
            };
            osui::FxCombView comb (*p, osui::kAccentFx);
            osui::FxPhaserView phaser (*p, osui::kAccentPhaser);
            if (! rateChanged (comb, "flanger_") || ! rateChanged (phaser, "phaser_")) return 249;

            osui::FxDistortionView dist (*p, osui::kAccentDistort, "distortion_");
            dist.setEditable (true);
            dist.setSize (900, 131);
            p->setControlValue ("distortion_type", 2.0f);
            const auto fold = header (dist);
            p->setControlValue ("distortion_type", 2.75f);
            if (different (fold, header (dist))
                || std::abs (osui::engineRawValue (*p, "distortion_type") - 2.75f) > 0.001f) return 250;
            p->setControlValue ("distortion_type", 3.0f);
            if (! different (fold, header (dist))) return 251;
            std::puts ("PASS PHASER and FLANGER free-rate refresh, DIST fractional type");
        }
        // Both threshold tags remain draggable at the same dB, including
        // before the previous edit has settled into the undo history.
        {
            auto raw = [&] (const char* key) { return osui::engineRawValue (*p, key); };
            const auto upper = "compressor_band_upper_threshold";
            const auto lower = "compressor_band_lower_threshold";
            p->setControlValue ("compressor_on", 1.0f);
            p->setControlValue ("compressor_enabled_bands", 0.0f);
            p->setControlValue (upper, -40.0f);
            p->setControlValue (lower, -40.0f);
            osui::FxCompressorView comp (*p, osui::kAccentComp, "compressor_");
            comp.setEditable (true);
            comp.setSize (742, 131);
            auto drag = [] (juce::Component& view, juce::Point<float> from, float dx, float dy)
            {
                const auto time = juce::Time::getCurrentTime();
                auto event = [&] (bool moved)
                {
                    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                        moved ? from.translated (dx, dy) : from, juce::ModifierKeys::leftButtonModifier,
                        0, 0, 0, 0, 0, &view, &view, time, from, time, 1, moved);
                };
                view.mouseDown (event (false));
                view.mouseDrag (event (true));
                view.mouseUp (event (true));
            };
            drag (comp, { 471, 71 }, 0, -13);
            const float moved = raw (upper);
            if (moved <= -39 || raw (lower) != -40) return 252;
            drag (comp, { 286, 71 }, 0, 13);
            if (raw (lower) >= -41 || raw (upper) != moved) return 253;
            if (! p->undo() || std::abs (raw (upper) - moved) > 0.001f || raw (lower) != -40) return 254;
            if (! p->redo() || raw (lower) >= -41) return 255;
            p->setControlValue ("filter_fx_on", 1.0f);
            p->setControlValue ("filter_fx_cutoff", 8.0f);
            p->setControlValue ("filter_fx_resonance", 1.0f);
            osui::FilterResponseView filter (*p, "filter_fx_", "resonance", true, "blend");
            filter.setEditable (true);
            filter.setSize (736, 131);
            if (filter.grabCount() != 1) return 252;
            const auto at = filter.grabs().front().at;
            if (at.x < 6 || at.y < 6) return 253;
            drag (filter, at, 4, 0);
            const auto note = raw ("filter_fx_cutoff");
            if (note <= 8 || note >= 10 || raw ("filter_fx_resonance") != 1) return 254;
            std::puts ("PASS COMP coincident thresholds and undo, FX FILTER sub-20 Hz drag");

            // The leftmost dot is inset three pixels from the true minimum.
            // A gain-only drag must leave the minimum cutoff untouched.
            p->setControlValue ("reverb_on", 1.0f);
            p->setControlValue ("reverb_low_shelf_cutoff", 0.0f);
            p->setControlValue ("reverb_low_shelf_gain", 0.0f);
            osui::FxReverbView reverb (*p, osui::kAccentReverb);
            reverb.setEditable (true);
            reverb.setSize (492, 131);
            drag (reverb, { 286, 28 }, 0, 10);
            if (raw ("reverb_low_shelf_cutoff") != 0 || raw ("reverb_low_shelf_gain") >= 0) return 247;
            if (! p->undo() || raw ("reverb_low_shelf_gain") != 0) return 248;
            std::puts ("PASS REVERB vertical shelf drag preserves minimum frequency and undoes in one step");
        }
        return 0;
    }
    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--wave-chain")
    {
        ErraSynthSkinBootstrap skin;
        ErraSynthLookAndFeel style;
        namespace chain = osui::wavechain;
        using Factory = WavetableComponentFactory;
        auto creator = [&] { return p->engine().getWavetableCreator (0); };
        auto state = [&] { return creator()->stateToJson(); };
        auto wait = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
        for (int osc = 1; osc <= 3; ++osc)
        {
            int selected = -1;
            auto view = std::make_unique<osui::WaveView> (*p, osc);
            view->onEditRequest = [&] (int index) { selected = index; };
            auto& bar = view->nameBar();
            bar.setWholeBar (true);
            bar.setModuleDotVisible (true);
            bar.setVisible (true);
            bar.setSize (238, 20);
            bar.setWavetableName ("Init");
            const auto shortName = bar.namePill().getBounds();
            bar.setWavetableName ("An unusually long wavetable title for testing");
            const auto longName = bar.namePill().getBounds();
            // Even long titles must stay centred between the switch and arrows.
            if (longName.getWidth() <= shortName.getWidth() || longName.getX() < 38
                || longName.getRight() > bar.getWidth() - 38
                || std::abs (longName.getCentreX() - bar.getWidth() / 2) > 1
                || std::abs (shortName.getCentreX() - bar.getWidth() / 2) > 1) return 62;
            std::string clicks;
            bar.onPrev = [&] { clicks += '<'; };
            bar.onNext = [&] { clicks += '>'; };
            bar.onBrowse = [&] { clicks += 'B'; };
            bar.onToggleModule = [&] { clicks += 'P'; };
            for (int x : { 7, 30, 119, 231 })
            {
                auto* target = bar.getComponentAt (x, 10);
                if (! target) return 124;
                const auto point = target->getLocalPoint (&bar, juce::Point<int> (x, 10)).toFloat();
                const auto now = juce::Time::getCurrentTime();
                juce::MouseEvent click (juce::Desktop::getInstance().getMainMouseSource(), point,
                    juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, target, target, now, point, now, 1, false);
                target->mouseDown (click);
                target->mouseUp (click);
            }
            if (clicks != "<PB>") return 125;
            bar.setWavetableName ("Init");
            if (bar.namePill().getBounds() != shortName) return 63;
            view->setVisible (true);
            view->setSize (240, 128);
            auto* edit = dynamic_cast<juce::TextButton*> (view->findChildWithID ("editWavetable"));
            if (! edit || ! edit->isVisible() || edit->getBounds().isEmpty()
                || view->getComponentAt (edit->getBounds().getCentre()) != edit
                || view->getComponentAt (120, 64) != view.get()) return 60;
            edit->triggerClick();
            wait (180);
            if (selected != osc - 1) return 61;
        }
        std::puts ("PASS long names, arrows, power, browse and Edit routing for three oscillators");
        osui::WavetableEditorPage page (*p, 0);
        page.setLookAndFeel (&style);
        auto snapshot = [&] (int type, const char* suffix) {
            if (argc != 3 || ! juce::File (argv[2]).isDirectory()) return true;
            auto file = juce::File (argv[2]).getChildFile (juce::String (type) + suffix + ".png");
            if (file.exists()) return false;
            juce::FileOutputStream out (file);
            return out.openedOk() && juce::PNGImageFormat().writeImageToStream (
                page.createComponentSnapshot (page.getLocalBounds()), out);
        };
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
                if (! i && ! snapshot (type, "-drag")) return false;
                if (state() != old) return false;
                // Compare the graph, excluding the PREVIEW / OUT legend.
                const juce::Rectangle<int> graph { 10, 24, 144, 34 };
                const auto draftGraph = panel->createComponentSnapshot (graph);
                s->mouseUp (event (end));
                if (state() == old) return false;
                const auto appliedGraph = panel->createComponentSnapshot (graph);
                for (int y = 0; y < graph.getHeight(); ++y)
                    for (int x = 0; x < graph.getWidth(); ++x)
                        if (draftGraph.getPixelAt (x, y) != appliedGraph.getPixelAt (x, y)) return false;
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
            if (! snapshot (type, "-wide")) return false;
            page.setSize (800, 701);
            if (! snapshot (type, "-compact")) return false;
            page.setSize (1140, 701);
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
        if (argc == 3 && ! juce::File (argv[2]).isDirectory())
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
        const auto history = p->undoPosition();
        click (145, 688); click (145, 688); // Previous rows, not a chain reorder.
        click (235, 688); click (145, 688);
        if (state() != both || history != p->undoPosition()) return 59;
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
    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--wave-views")
    {
        ErraSynthSkinBootstrap skin;
        ErraSynthLookAndFeel style;
        osui::WavetableEditorPage page (*p, 0);
        page.setLookAndFeel (&style);
        page.setVisible (true);
        page.setSize (1140, 701);
        auto poll = [&] {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (400);
            page.syncFromEngine();
        };
        auto save = [&] (const char* name) {
            auto image = page.createComponentSnapshot (page.getLocalBounds());
            if (argc != 3) return true;
            auto file = juce::File (argv[2]).getChildFile (name);
            if (file.exists()) return false;
            juce::FileOutputStream out (file);
            return out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out);
        };
        auto canPress = [&] (const char* label) {
            for (auto* child : page.getChildren())
                if (auto* b = dynamic_cast<juce::TextButton*> (child);
                    b && b->isVisible() && b->isEnabled() && b->getButtonText() == label) return true;
            return false;
        };
        juce::Image heldFrame;
        auto drag = [&] (float x, float y, float x2, float y2, const char* held = nullptr) {
            const auto now = juce::Time::getCurrentTime();
            auto event = [&] (float xx, float yy) {
                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                    { xx, yy }, juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0,
                    &page, &page, now, { x, y }, now, 1, false);
            };
            if (held) page.mouseMove (event (x, y));
            const bool scrub = held != nullptr && juce::String (held) == "held.png";
            const bool preview = ! scrub || save ("hover.png");
            page.mouseDown (event (x, y));
            page.mouseDrag (event (x2, y2));
            if (scrub && canPress ("ADD KEY") && canPress ("GO TO KEY") && ! canPress ("REMOVE KEY"))
                heldFrame = page.createComponentSnapshot (page.getLocalBounds());
            const bool captured = ! held || save (held);
            page.mouseUp (event (x2, y2));
            poll();
            return preview && captured;
        };
        auto state = [&] { return p->engine().getWavetableCreator (0)->stateToJson().dump(); };
        auto position = [&] { return osui::engineRawValue (*p, "osc_1_wave_frame"); };
        poll();
        if (! save ("init.png")) return 201;
        for (int j = 0; j < 3; ++j)
        {
            const auto before = state();
            const float x = j == 2 ? 640.0f : 60.0f;
            const float y = j == 0 ? 150.0f : 430.0f;
            if (! drag (x, y, x + 25, y + 48, j == 0 ? "pen.png" : nullptr)) return 222;
            const auto after = state();
            if (after == before || ! p->undo()) return 202 + j;
            poll();
            if (state() != before || ! p->redo()) return 205 + j;
            poll();
            if (state() != after) return 208 + j;
        }
        std::puts ("PASS wave, amplitude and phase strokes with undo/redo");
        p->engine().getWavetableCreator (0)->initPredefinedWaves();
        p->setControlValue ("osc_1_wave_frame", 0);
        poll();
        if (! save ("split.png")) return 211;
        const auto before = state();
        drag (1000, 240, 1000, 108);
        if (state() != before || position() <= 0) return 212;
        drag (1000, 108, 1000, 180);
        if (state() != before || ! save ("browse.png")) return 213;
        auto press = [&] (const char* label) {
            for (auto* child : page.getChildren())
                if (auto* b = dynamic_cast<juce::TextButton*> (child);
                    b && b->isEnabled() && b->isVisible() && b->getButtonText() == label)
                {
                    b->triggerClick();
                    poll();
                    return true;
                }
            return false;
        };
        if (! press ("ADD KEY") || state() == before) return 215;
        if (! press ("UNDO") || state() != before) return 216;
        if (! press ("REDO") || ! press ("REMOVE KEY") || state() != before) return 217;
        if (! press ("GO TO KEY") || state() != before) return 218;
        std::puts ("PASS exact key insert, undo, redo, remove and locate");
        drag (812, 55, 812, 55); // 3D
        if (! save ("stack.png")) return 219;
        const float previous = position();
        if (! drag (350, 110, 350, 240, "held.png")) return 223;
        if (std::abs (position() - 53.0f) > 0.01f) return 224;
        if (! save ("released.png")) return 225;
        const auto settled = page.createComponentSnapshot (page.getLocalBounds());
        // No timer tick between the drag and the first snapshot. Check the trace,
        // key actions and spectra against the same position after the timer runs.
        if (heldFrame.isNull() || ! canPress ("ADD KEY") || ! canPress ("GO TO KEY")) return 226;
        for (int y = 76; y < 542; ++y)
        {
            if (y >= 336 && y < 404) continue; // Check buttons by state above, independent of their animation.
            for (int x = 0; x < settled.getWidth(); ++x)
                if (heldFrame.getPixelAt (x, y) != settled.getPixelAt (x, y)) return 227;
        }
        std::puts ("PASS 3D drag matches settled waveform, key actions and spectra");
        if (position() == previous || state() != before) return 220;
        drag (716, 55, 716, 55); // 2D
        if (! save ("flat.png")) return 221;
        drag (751, 55, 751, 55); // split
        page.setSize (800, 701);
        if (! save ("compact.png")) return 214;
        std::puts ("PASS 3D frame navigation preserves wave source");
        page.setSize (1140, 701);
        auto pointer = [&] (int x, int y, bool right = false) {
            const auto now = juce::Time::getCurrentTime();
            const juce::Point<float> pt ((float) x, (float) y);
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pt,
                right ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys::leftButtonModifier,
                0, 0, 0, 0, 0, &page, &page, now, pt, now, 1, false);
        };
        page.mouseMove (pointer (728, 633));
        if (! page.getTooltip().contains ("129") || ! save ("grid.png")) return 228;
        drag (728, 633, 728, 633);
        if (position() != 128 || ! canPress ("REMOVE KEY")) return 229;
        page.mouseMove (pointer (431, 550));
        if (! save ("ruler.png")) return 230;
        drag (431, 550, 431, 550);
        if (position() != 42 || ! canPress ("REMOVE KEY")) return 231;
        drag (431, 560, 703, 560);
        if (position() != 128 || state() != before) return 232;
        page.mouseMove (pointer (125, 478));
        if (! save ("spectrum.png")) return 233;
        std::puts ("PASS exact marked key, ruler snap, continuous scrub and hover hints");
        auto finishMenu = [&] (int choice) {
            auto* menu = juce::Component::getCurrentlyModalComponent();
            if (! menu) return false;
            menu->exitModalState (choice);
            poll();
            return true;
        };
        // Complete the popup before dispatching timers, as in the chain tests.
        auto* tools = dynamic_cast<juce::TextButton*> (page.getComponentAt (270, 369));
        if (! tools || tools->getButtonText() != "WAVE TOOLS" || ! tools->onClick) return 234;
        tools->onClick();
        if (! finishMenu (2)) return 240;
        if (state() == before || ! p->undo()) return 241;
        poll();
        if (state() != before) return 235;
        page.mouseDown (pointer (125, 478, true));
        page.mouseExit (pointer (125, 478));
        if (! finishMenu (2) || state() == before || ! p->undo()) return 236;
        poll();
        if (state() != before) return 237;
        page.mouseDown (pointer (125, 478, true));
        p->setControlValue ("osc_1_wave_frame", 0);
        page.syncFromEngine();
        if (! finishMenu (1) || state() != before) return 238;
        std::puts ("PASS wave tools, spectrum menu after exit, undo and stale key guard");
        auto sample = [&] (int k) {
            auto* src = static_cast<WaveSource*> (p->engine().getWavetableCreator (0)->getGroup (0)->getComponent (0));
            return src->getKeyframe (k)->wave_frame()->time_domain[0];
        };
        const float last = sample (5);
        page.mouseDown (pointer (52, 140));
        const float start = sample (0);
        p->setControlValue ("osc_1_wave_frame", 214);
        page.syncFromEngine();
        page.mouseDrag (pointer (52, 250));
        const bool locked = sample (0) != start && sample (5) == last;
        page.mouseUp (pointer (52, 250));
        poll();
        if (! locked || position() != 214 || ! canPress ("REMOVE KEY")) return 239;
        std::puts ("PASS vertical stroke stays on its source during frame writes");
        return 0;
    }

    if (argc == 2 && juce::String (argv[1]) == "--wave-preview")
    {
        p->engine().getWavetableCreator (0)->initPredefinedWaves();
        auto* table = p->engine().getWavetable (0);
        osui::WaveView view (*p, 1);
        view.setSize (450, 230);
        view.setVisible (true);
        int failures = 0;
        for (int mode : { 0, 1, 2 })
        {
            p->setControlValue ("osc_1_view_2d", (float) mode);
            auto draw = [&] (float pos, bool blend, int morph = 0)
            {
                p->setControlValue ("osc_1_wave_frame", pos);
                p->setControlValue ("osc_1_frame_blend", blend ? 1.f : 0.f);
                p->setControlValue ("osc_1_spectral_morph_type", (float) morph);
                view.syncFromEngine();
                return view.createComponentSnapshot (view.getLocalBounds(), false, 1.f);
            };
            auto delta = [] (const juce::Image& a, const juce::Image& b)
            {
                int count = 0;
                for (int y = 50; y < 175; ++y)
                    for (int x = 30; x < 420; ++x)
                        count += a.getPixelAt (x, y) != b.getPixelAt (x, y);
                return count;
            };
            // Predefined waves change shape at frame 42 (zero based).
            auto a = draw (41, false), b = draw (41.375f, true);
            if (view.currentFrame() != 41.375f) ++failures;
            auto c = draw (41.375f, false), d = draw (41.375f, true, 9);
            if (view.currentFrame() != 41.f) ++failures;
            const int end = table->getAllData()->num_frames - 1;
            const auto last = draw ((float) end, false);
            const int edge = delta (last, draw ((float) end, true));
            std::printf ("mode %d frames %d blend %d off %d spectral %d edge %d\n",
                         mode, end + 1, delta (a, b), delta (a, c), delta (a, d), edge);
            if (! delta (a, b) || delta (a, c) || delta (a, d) || edge) ++failures;
            if (! mode)
            {
                const auto start = juce::Time::getMillisecondCounterHiRes();
                for (int i = 0; i < 500; ++i)
                {
                    p->setControlValue ("osc_1_wave_frame", (float) (i % (end + 1)));
                    view.syncFromEngine();
                }
                std::printf ("500 syncs %.3f ms\n", juce::Time::getMillisecondCounterHiRes() - start);
            }
        }
        return failures;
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
    if (argc == 3 && juce::String (argv[1]) == "--local-compare")
    {
        using Json = nlohmann::json;
        auto dir = juce::File (argv[2]);
        if (! dir.isDirectory() || osui::UiSettings::folder() != dir.getChildFile ("settings")
            || p->getControlPort() < 42740 || p->getControlPort() > 42749) return 10;
        auto& server = *p->getControlServer();
        auto& ui = osui::UiSettings::get();
        ErraSynthSkinBootstrap skin;
        ErraSynthLookAndFeel style;
        osui::AiPage page (*p, server);
        page.setLookAndFeel (&style);
        page.setBounds (-8000, -8000, 1060, 620);
        page.addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks
                           | juce::ComponentPeer::windowIgnoresKeyPresses);
        page.setVisible (true);
        auto* bar = dynamic_cast<osui::WaveCompare*> (page.findChildWithID ("waveCompare"));
        if (! bar) return 11;
        auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
        auto button = [&] (const juce::String& id)
        {
            auto* b = page.findChildWithID (id);
            return dynamic_cast<juce::Button*> (b ? b : bar->findChildWithID (id));
        };
        auto click = [&] (const juce::String& id)
        {
            auto* b = button (id);
            if (! b || ! b->isShowing() || ! b->isEnabled()) return false;
            b->onClick();
            return true;
        };
        auto save = [&] (const juce::String& name, bool whole = false)
        {
            auto& c = whole ? static_cast<juce::Component&> (page) : *bar;
            auto image = c.createComponentSnapshot (c.getLocalBounds(), true, 1.5f);
            juce::MemoryOutputStream data;
            return juce::PNGImageFormat().writeImageToStream (image, data)
                && dir.getChildFile (name + ".png").replaceWithData (data.getData(), data.getDataSize());
        };
        auto wait = [&] {
            for (int i = 0; i < 300 && ! button ("generate")->isShowing(); ++i) pump (40);
            pump (120);
            return button ("generate")->isShowing();
        };
        auto open = [&] { return click ("waveExample") && wait(); };
        auto* creator = p->engine().getWavetableCreator (0);
        auto state = [&] { return creator->stateToJson(); };
        auto play = [&] (int i, const juce::String& label)
        {
            if (! click ("listen" + juce::String (i))) return false;
            juce::AudioBuffer<float> block (2, 256);
            juce::MidiBuffer midi;
            juce::MemoryOutputStream data;
            for (int j = 0; j < 375; ++j)
            {
                block.clear();
                midi.clear();
                p->processBlock (block, midi);
                data.write (block.getReadPointer (0), 256 * sizeof (float));
                if (j == 80) pump (150);
            }
            pump (120);
            return dir.getChildFile (label + juce::String (i) + ".f32").replaceWithData (data.getData(), data.getDataSize());
        };
        auto send = [&] (const Json& req) { return Json::parse (server.dispatchLocal (req.dump()).toStdString()); };
        pump (120);
        const auto init = state();
        ui.setAiAudition (false);
        if (! open() || ! save ("disabled") || click ("listen2") || click ("apply2")) return 12;
        page.setSize (460, 620);
        if (! save ("narrow-disabled")) return 13;
        ui.setAiAudition (true);
        pump (180);
        if (! save ("narrow") || ! button ("listen3")->isShowing()) return 14;
        page.setSize (1060, 620);
        if (! save ("init") || ! save ("page", true) || click ("apply2") || p->samplePreviewPhase() >= 0) return 15;
        for (int i = 0; i < 4; ++i) if (! play (i, "init")) return 16;
        if (state() != init || ! button ("apply2")->isEnabled()) return 17;
        ui.setAiAudition (false);
        pump (150);
        if (click ("apply2") || click ("listen1")) return 37;
        ui.setAiAudition (true);
        pump (150);
        if (click ("apply2")) return 38;
        if (! click ("generate") || ! wait() || click ("apply2") || state() != init) return 18;
        if (! play (2, "retry") || ! save ("ready") || click ("apply1") || ! click ("apply2") || init == state())
            { save ("apply-failure"); return 19; }
        if (! save ("applied") || ! click ("aiUndo") || init != state()) return 20;
        std::puts ("PASS Init permission, explicit playback, rerender, apply, asset undo");
        creator->initPredefinedWaves();
        if (! send ({{"cmd","mod"},{"action","connect"},{"source","lfo_1"},
                     {"destination","osc_1_wave_frame"},{"amount",0.75}}).value ("ok",false)) return 21;
        p->commitUndoPoint();
        const auto multi = state();
        const int frames = p->engine().getWavetable (0)->numFrames();
        if (frames < 2 || ! open() || ! save ("multi")) return 22;
        for (int i = 0; i < 4; ++i) if (! play (i, "multi")) return 23;
        if (multi != state() || ! click ("apply3")) return 24;
        auto changed = state();
        for (auto& group : changed["groups"])
        {
            auto& items = group["components"];
            if (items.back().at ("type") != "Wave Warp") return 25;
            items.erase (items.end() - 1);
        }
        if (! changed.value ("remove_all_dc", false)) return 36;
        changed["remove_all_dc"] = multi.at ("remove_all_dc");
        if (changed != multi || frames != p->engine().getWavetable (0)->numFrames()
            || std::abs (osui::engineRawValue (*p, "modulation_1_amount") - .75f) > .001f) return 26;
        if (! click ("aiUndo") || state() != multi) return 27;
        std::printf ("PASS dynamic %d frames, existing chain, LFO depth, apply and undo\n", frames);
        const auto priorUndo = p->undoPosition();
        if (! open() || ! play (1, "stale"))
        {
            std::printf ("reopen failed, undo position %d -> %d\n", priorUndo, p->undoPosition());
            save ("reopen-failure");
            return 28;
        }
        p->engine().setPresetName ("Test switched");
        if (! click ("apply1") || state() != multi || ! save ("expired")) return 29;
        if (! open() || ! play (2, "manual")) return 39;
        p->setControlValue ("osc_1_pan", .2f);
        if (! click ("apply2") || state() != multi || ! save ("manual")) return 40;
        p->setControlValue ("osc_1_on", 0.f);
        p->commitUndoPoint();
        if (! open() || button ("listen1")->isShowing() || ! save ("off")) return 30;
        p->setControlValue ("osc_1_on", 1.f);
        p->setControlValue ("osc_1_level", 0.f);
        p->commitUndoPoint();
        if (! open() || button ("apply1")->isShowing() || ! save ("mute")) return 31;
        p->setControlValue ("osc_1_level", .7f);
        if (! click ("cancel") || state() != multi) return 32;
        p->commitUndoPoint();
        const auto model = osui::WaveProposal::parse (Json::parse (R"({"slot":0,"candidates":[
            {"name":"Custom One","change":"Fundamental","listenFor":"Listen","harmonics":[1]},
            {"name":"Custom Two","change":"Second","listenFor":"Listen","harmonics":[1,0.4]}]})"));
        if (! model || model->local) return 33;
        osui::WaveCompareSession session (*p, server);
        auto& view = session.view;
        page.addAndMakeVisible (view);
        view.setBounds (0, 0, 900, 184);
        session.open (*model);
        for (int i = 0; i < 300 && ! view.findChildWithID ("generate")->isVisible(); ++i)
        { pump (40); session.tick(); }
        if (! view.findChildWithID ("listen2")->isVisible() || view.findChildWithID ("listen3")->isVisible()
            || ! view.findChildWithID ("apply2")->getTitle().contains ("B")
            || ! view.findChildWithID ("listen2")->getTitle().contains ("Custom Two")) return 34;
        dynamic_cast<juce::Button*> (view.findChildWithID ("apply2"))->onClick();
        osai::UndoStep undo;
        int revision = -1;
        if (multi == state() || ! p->aiSession().peekUndo (undo) || undo.assets.edits.size() != 1
            || server.restoreAiAsset (undo.assets.edits.front(), revision) != osai::AssetResult::restored
            || multi != state()) return 35;
        std::puts ("PASS preset guard, manual edit, off, mute and original model A/B custom labels and apply/undo");
        session.close();
        if (! open() || ! play (1, "conflict") || ! click ("apply1")) return 41;
        creator->jsonToState (init);
        const auto manual = state();
        if (! click ("aiUndo") || state() != manual || ! save ("conflict")) return 42;
        std::puts ("PASS later manual table preserved on undo");
        page.removeFromDesktop();
        return 0;
    }
    if (argc == 2 && juce::String (argv[1]) == "--patch-review")
    {
        using Json = nlohmann::json;
        auto& server = *p->getControlServer();
        const auto send = [&] (const Json& req)
        { return Json::parse (server.dispatchLocal (req.dump()).toStdString()); };
        p->setControlValue ("osc_1_level", 0.75f);
        if (! send ({{"cmd","mod"},{"action","connect"},{"source","lfo_1"},
                     {"destination","osc_1_wave_frame"},{"amount",0.75}}).value ("ok",false)) return 1;
        p->commitUndoPoint();
        const auto request = Json::parse (R"({
          "cmd":"analyzeIsolated","offerPatch":true,
          "phrase":{"notes":[{"note":36,"velocity":100,"start":0.1,"length":0.55}],"tailSeconds":0.25},
          "patchTrial":{"parameters":[{"name":"osc_1_level","from":0.75,"value":0.5}],
          "routes":[{"slot":1,"source":"lfo_1","destination":"osc_1_wave_frame","fromAmount":0.75,"amount":0.25}]}
        })");
        const auto unchanged = [&] (float level, float depth)
        {
            auto values = send ({{"cmd","get"},{"names",{"osc_1_level","modulation_1_amount"}}});
            return values["values"]["osc_1_level"] == level && values["values"]["modulation_1_amount"] == depth;
        };
        osui::AiPage page (*p, server);
        page.setBounds (0, 0, 1060, 600);
        auto* bar = dynamic_cast<osui::PatchReviewBar*> (page.findChildWithID ("patchReview"));
        if (! bar) return 2;
        const auto click = [bar] (const char* id)
        {
            auto* btn = dynamic_cast<juce::Button*> (bar->findChildWithID (id));
            if (! btn || ! btn->isVisible()) return false;
            btn->onClick();
            return true;
        };
        auto offer = [&]() -> juce::String
        {
            auto result = send (request);
            bar->tick();
            if (result["review"]["state"] != "pending" || bar->getHeight() < 30)
            {
                std::cerr << result.dump().substr (0, 500) << std::endl;
                return {};
            }
            return result["review"]["id"].get<std::string>();
        };
        const auto depth = p->undoPosition();
        const auto id = offer();
        if (id.isEmpty() || ! unchanged (.75f,.75f)) return 3;
        if (send (request).value ("ok",false) || ! click ("A  Original") || ! click ("B  Trial")
            || ! click ("Discard") || p->undoPosition() != depth || ! unchanged (.75f,.75f)) return 4;
        auto next = offer();
        if (next.isEmpty() || server.resolvePatchReview (id, true).isEmpty()) return 5;
        p->setControlValue ("osc_1_level", .6f);
        if (server.resolvePatchReview (next,true).isEmpty() || ! unchanged (.6f,.75f)) return 6;
        p->setControlValue ("osc_1_level", .75f);
        next = offer();
        if (next.isEmpty()) return 7;
        p->setControlValue ("modulation_1_amount", .4f);
        if (server.resolvePatchReview (next,true).isEmpty() || ! unchanged (.75f,.4f)) return 8;
        p->setControlValue ("modulation_1_amount", .75f);
        p->commitUndoPoint();
        const auto start = p->undoPosition();
        next = offer();
        if (next.isEmpty() || ! click ("Review") || bar->getHeight() < 100 || ! unchanged (.75f,.75f)) return 9;
        if (! click ("Review") || ! unchanged (.5f,.25f) || p->undoPosition() != start + 1
            || server.resolvePatchReview (next,true).isEmpty()) return 10;
        if (! p->undo() || ! unchanged (.75f,.75f) || ! p->redo() || ! unchanged (.5f,.25f)) return 11;
        std::cout << "PASS editor comparison, discard, busy, stale id/parameter/route, one undo and redo" << std::endl;
        return 0;
    }
    if (argc == 2 && juce::String (argv[1]) == "--ai-lfo")
    {
        using Json = nlohmann::json;
        auto& server = *p->getControlServer();
        const auto send = [&] (const Json& req)
        { return Json::parse (server.dispatchLocal (req.dump()).toStdString()); };
        const Json get { { "cmd", "mod" }, { "action", "lfo_shape" }, { "lfo", 2 } };
        const auto original = send (get);
        if (! original.value ("ok", false)) return 1;
        auto req = get;
        req["points"] = Json::parse ("[[0,0],[0.4,0],[0.5,1,2],[1,0]]");
        req["smooth"] = true;
        req["op"] = "preview";
        const auto preview = send (req);
        if (! preview.value ("ok", false) || send (get) != original) return 2;
        const auto write = [&] (osai::TurnAssets& edits)
        { return Json::parse (server.editAiAsset (edits, req).toStdString()); };
        osai::TurnAssets turn;
        req["op"] = "set";
        const auto applied = write (turn);
        if (! applied.value ("ok", false) || turn.edits.size() != 1
            || applied.at ("levels") != preview.at ("levels")) return 3;
        req["smooth"] = false;
        if (! write (turn).value ("ok", false) || turn.edits.size() != 1) return 4;
        int revision = 0;
        if (server.restoreAiAsset (turn.edits.front(), revision) != osai::AssetResult::restored
            || send (get) != original) return 5;
        osai::TurnAssets second;
        if (! write (second).value ("ok", false) || second.edits.size() != 1) return 6;
        req["points"][1][0] = 0.2;
        if (! send (req).value ("ok", false)) return 7;
        const auto manual = send (get);
        if (server.restoreAiAsset (second.edits.front(), revision) != osai::AssetResult::conflict
            || send (get) != manual) return 8;
        osai::TurnAssets invalid;
        req["points"][1][0] = 0.5;
        if (write (invalid).value ("ok", false) || ! invalid.edits.empty() || send (get) != manual)
            return 9;
        std::puts ("PASS AI LFO preview, coalesced undo, conflicting hand edit and rejected write");
        return 0;
    }
    if (argc == 2 && (juce::String (argv[1]) == "--handoff" || juce::String (argv[1]) == "--handoff-config"))
    {
        // Exercise the real AI page entry without touching the user's clipboard.
        const bool readConfig = juce::String (argv[1]) == "--handoff-config";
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
                {
                    if (readConfig)
                        for (auto* item : panel->getChildren())
                            if (auto* toggle = dynamic_cast<juce::ToggleButton*> (item))
                                if (toggle->onClick) toggle->onClick(); // show the stdio config without toggling
                    for (auto* item : panel->getChildren())
                        if (auto* t = dynamic_cast<juce::TextEditor*> (item))
                            prompt = t->getText();
                }
        if (! prompt.contains (readConfig ? "mcpServers" : " --session ")) return 3;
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
                    connected |= label->getText().startsWith ("Local port and instance ID verified.")
                              || label->getText().startsWith (juce::String::fromUTF8 ("本机端口和实例 ID 已核验。"));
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
