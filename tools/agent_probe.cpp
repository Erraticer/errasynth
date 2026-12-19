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
#include "ui/Visualisers.h"
#include "ui/FxPedals.h"
#include "ui/ErraSynthEditor.h"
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
    if (argc == 2 && juce::String (argv[1]) == "--detail-tip")
    {
        ErraSynthLookAndFeel laf;
        const auto accent = osui::kAccentFilter;
        osui::KnobCell knob (*p, "filter_1_cutoff", accent.base, accent.tip);
        if (knob.getTooltip() != "Filter 1 Cutoff") return 170;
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
                    for (const auto& text : { knob.getTooltip(), help, note })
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
            juce::Point<float> start (eq->getWidth() * 0.5f, eq->getHeight() - 10.0f);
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
        return 0;
    }


    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--fx-editor")
    {
        ErraSynthSkinBootstrap skin;
        ErraSynthLookAndFeel style;
        int selected = -1;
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
            // Both the relocated title and the original footer must select the
            // pedal. Only the rail itself should edit MIX.
            osui::FxMixBar* mix = nullptr;
            juce::Label* heading = nullptr;
            for (auto* child : card->getChildren())
            {
                if (auto* bar = dynamic_cast<osui::FxMixBar*> (child)) mix = bar;
                if (auto* label = dynamic_cast<juce::Label*> (child)) heading = label;
            }
            if (! mix || ! heading || card->getComponentAt (heading->getBounds().getCentre()) != card
                || card->getComponentAt (mix->getBounds().getCentre()) != mix
                || heading->getBottom() > mix->getY()) return 218;
            const auto before = values();
            const int history = p->undoPosition();
            const juce::Point<float> pt (card->getWidth() * 0.5f, card->getHeight() - 10.0f);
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
            power->triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (180);
            strip.syncFromEngine();
            if (values() != expected || power->isOn() != (expected[param] > 0)) return 73;
            if (argc == 3)
            {
                const auto file = juce::File (argv[2]).getChildFile (juce::String (card->title()) + ".png");
                if (file.exists()) return 219;
                auto image = strip.createComponentSnapshot (strip.getLocalBounds(), false, 1.5f);
                juce::FileOutputStream stream (file);
                if (! stream.openedOk() || ! juce::PNGImageFormat().writeImageToStream (image, stream)) return 220;
            }
            strip.mouseDoubleClick (event);
            strip.syncFromEngine();
            if (values() != before) return 74;
            ++count;
        }
        if (count != 10) return 75;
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
        std::cout << "PASS FX title, footer and MIX targets, EQ band mode feedback\n";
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
        return 0;
    }
    if ((argc == 2 || argc == 3) && juce::String (argv[1]) == "--wave-chain")
    {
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
