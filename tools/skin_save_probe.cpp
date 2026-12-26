// Run in a separate process. All preferences and skin files live in a temporary folder.
#include "PluginProcessor.h"
#include "ui/ErraSynthEditor.h"
#include <cstdio>
#include <cstdlib>

int main()
{
    juce::TemporaryFile scratch;
    const auto dir = scratch.getFile();
    if (! dir.createDirectory().wasOk()
        || _putenv_s ("ERRA_SYNTH_SETTINGS_DIR", dir.getFullPathName().toRawUTF8()) != 0)
        return 1;
    for (auto key : { "ERRA_SYNTH_CONTENT_DIR", "ERRA_AI_SESSION_DIR" })
        if (_putenv_s (key, dir.getFullPathName().toRawUTF8()) != 0) return 1;
    juce::ScopedJuceInitialiser_GUI gui;
    using namespace ostheme;
    resetToDefaults();
    osui::SkinDesigner panel (dir);
    panel.setSize (1060, 701);
    panel.setVisible (true);
    juce::TextEditor* input = nullptr;
    for (auto* c : panel.getChildren())
        if (auto* entry = dynamic_cast<juce::TextEditor*> (c))
            input = entry;
    if (input == nullptr) return 2;
    auto click = [&] (const juce::String& label)
    {
        for (auto* c : panel.getChildren())
            if (auto* b = dynamic_cast<juce::TextButton*> (c))
                if (b->getComponentID() == label && b->isVisible())
                {
                    b->onClick();
                    return true;
                }
        return false;
    };
    for (auto factory : { "Classic", "NeuLight", "Mist", "Porcelain", "Graphite" })
    {
        loadedName_() = factory;
        input->clear();
        if (! click ("SAVE AS") || loadedName() != factory) return 3;
        if (! click ("SAVE") || loadedName() != juce::String (factory) + " Copy"
            || dir.getChildFile (skinFileName (factory)).exists()) return 4;
        const auto first = loadedName();
        loadedName_() = factory;
        if (! click ("SAVE") || loadedName() == first) return 5;
    }
    input->setText ("Studio.erratheme");
    if (! click ("SAVE AS") || loadedName() != "Studio") return 6;
    const auto file = dir.getChildFile ("Studio.erratheme");
    const auto original = file.loadFileAsString();
    if (original.isEmpty()) return 7;
    table()[0] = juce::Colour (0xff654321);
    for (auto invalid : { "Classic", "DEFAULT.erratheme", "mist", "Studio", "a/b", ".erratheme" })
    {
        input->setText (invalid);
        if (! click ("SAVE AS") || loadedName() != "Studio" || file.loadFileAsString() != original)
            return 8;
    }
    input->clear();
    if (! click ("SAVE") || file.loadFileAsString() == original) return 9;
    table()[0] = juce::Colours::white;
    if (! click ("REVERT") || table()[0].getARGB() != 0xff654321) return 10;
    if (! file.moveFileTo (dir.getChildFile ("Renamed.erratheme"))) return 11;
    if (! applyByName ("Renamed", dir).ok || loadedName() != "Renamed") return 12;
    std::puts ("PASS designer Save, Save As, factory copies, collisions, revert and renamed file");
    panel.onShown();
    juce::ColourSelector* picker = nullptr;
    for (auto* child : panel.getChildren())
        if (auto* p = dynamic_cast<juce::ColourSelector*> (child)) picker = p;
    if (! picker) return 13;
    const auto page = (std::size_t) ColorId::pageBg;
    const auto originalPage = table()[page];
    const auto pick = [&] (juce::Colour c)
    {
        picker->setCurrentColour (c, juce::dontSendNotification);
        panel.changeListenerCallback (picker);
    };
    const juce::KeyPress undo ('Z', juce::ModifierKeys::commandModifier, 0);
    const juce::KeyPress redo (25, juce::ModifierKeys::commandModifier, 0);
    pick (juce::Colours::blue);
    pick (juce::Colours::red);
    if (table()[page] != juce::Colours::red || ! panel.keyPressed (undo)
        || table()[page] != originalPage) return 14;
    if (! panel.keyPressed (redo) || table()[page] != juce::Colours::red) return 15;
    table()[page] = juce::Colours::green;
    panel.keyPressed (undo);
    if (table()[page] != juce::Colours::green
        || ! panel.keyPressed (juce::KeyPress (26, juce::ModifierKeys::commandModifier, 0))) return 16;
    std::puts ("PASS picker coalescing, undo, redo and external edits");
    // The designer starts with a live table, which may already differ from disk.
    const bool raised = baseStyle().neu;
    auto& exception = sections()[(std::size_t) SectionId::osc];
    exception.hasStyle = true;
    exception.style.neu = ! raised;
    panel.onShown();
    if (! click (raised ? "FLAT" : "RAISED") || baseStyle().neu == raised
        || ! click ("CLOSE") || ! click ("CANCEL")) return 30;
    pick (juce::Colours::blue);
    if (! click ("UNDO") || table()[page] != juce::Colours::green
        || ! click ("UNDO") || baseStyle().neu != raised || exception.style.neu == raised
        || ! click ("REDO") || ! click ("REDO")) return 31;
    if (! click ("CLOSE") || ! click ("KEEP PREVIEW")) return 32;
    panel.onShown();
    if (! click ("CLOSE") || ! click ("DISCARD") || table()[page] != juce::Colours::green
        || baseStyle().neu != raised || exception.style.neu == raised) return 33;
    exception = {};
    std::puts ("PASS style, section exception, mixed history, preview and discard");
    panel.setVisible (false);

    auto a = std::make_unique<ErraSynthAudioProcessor>();
    auto b = std::make_unique<ErraSynthAudioProcessor>();
    auto first = std::make_unique<ErraSynthEditor> (*a);
    if (first->selectSkin ("Classic").isNotEmpty()) return 17;
    table()[page] = juce::Colours::orange;
    auto second = std::make_unique<ErraSynthEditor> (*b);
    if (table()[page] != juce::Colours::orange) return 18;
    juce::Label l1, l2;
    first->addAndMakeVisible (l1);
    second->addAndMakeVisible (l2);
    l1.setFont (osui::uifont::font (13, true));
    l2.setFont (osui::uifont::font (11));
    juce::TextEditor field;
    second->addAndMakeVisible (field);
    field.setFont (osui::uifont::font (12));
    field.setText ("Studio", false);
    field.setHighlightedRegion ({ 1, 4 });
    const auto height = l1.getFont().getHeight();
    for (auto id : { "lato", "misans", "MiSaNs", "user-face", "" })
    {
        baseStyle().font = id;
        first->reapplySkin();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (180);
        if (osui::uifont::currentId() != "lato" || baseStyle().font != id) return 19;
        if (field.getFont().getTypefacePtr() != osui::uifont::font (12).getTypefacePtr()
            || field.getHighlightedText() != "tud") return 23;
        if (l1.getFont().getTypefacePtr() != osui::uifont::font (13, true).getTypefacePtr()) return 20;
        if (l2.getFont().getTypefacePtr() != osui::uifont::font (11).getTypefacePtr()) return 21;
    }
    if (std::abs (height - l1.getFont().getHeight()) > 0.01f) return 22;
    std::puts ("PASS two editors, unsaved preview, live font round trip and label size");
    if (normaliseHex ("#ffgg00").isNotEmpty() || normaliseHex ("#12#3456").isNotEmpty()
        || normaliseHex ("#112233") != "#ff112233") return 24;
    auto pump = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (150); };
    first->showPage ("REC");
    pump();
    std::function<juce::Component* (juce::Component&)> findRecording;
    findRecording = [&] (juce::Component& c) -> juce::Component*
    {
        if (sectionOf (c) == SectionId::rec) return &c;
        for (auto* child : c.getChildren())
            if (auto* pageRoot = findRecording (*child)) return pageRoot;
        return nullptr;
    };
    auto* recording = findRecording (*first);
    if (recording == nullptr) return 25;
    juce::Label sample;
    recording->addChildComponent (sample);
    sample.setFont (osui::uifont::font (12));
    skinColour (sample, juce::Label::textColourId, osui::kBodyText);
    first->showPage ("OSC");
    pump();
    if (first->isParentOf (recording)) return 26;
    auto& local = sections()[(std::size_t) SectionId::rec].colours[(std::size_t) ColorId::bodyText];
    local = 0xff123bad;
    baseStyle().font = "lato";
    first->reapplySkin();
    first->showPage ("REC");
    pump();
    if (sample.findColour (juce::Label::textColourId).getARGB() != local
        || sample.getFont().getTypefacePtr() != osui::uifont::font (12).getTypefacePtr()) return 27;
    local = 0;
    first->reapplySkin();
    if (sample.findColour (juce::Label::textColourId) != colour (ColorId::bodyText)) return 28;
    for (int n = 0; n < 256; ++n)
    {
        const auto bg = juce::Colour::greyLevel ((float) n / 255.0f);
        if (contrastRatio (bg, captionOn (bg, bg)) < 4.5f) return 29;
    }
    std::puts ("PASS detached REC page, section override and inheritance, font, hex and caption contrast");
    return 0;
}
