#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "PluginProcessor.h"
#include "OpenSynthLookAndFeel.h"
#include "OpenSynthTheme.h"
#include "ImportReportPanel.h"
#include "ParamPanel.h"

// ============================================================================
//  The OpenSynth editor.
//
//  Layout: a preset bar, seven tabs, and the engine's own MIDI keyboard along
//  the bottom. Every control on every tab is generated from the engine's
//  parameter table, so the plugin cannot end up with a parameter that has no
//  way to reach it.
//
//  Synchronisation runs one way: a timer polls the engine and pushes values
//  into the controls. Edits travel the other way through
//  OpenSynthAudioProcessor::setControlValue(). Nothing here holds state of its
//  own, which is why a preset load or an edit made by an external AI agent
//  appears in the UI without any notification plumbing.
// ============================================================================
namespace osui
{
    // ---- collect the parameter names belonging to a module ------------------
    inline std::vector<std::string> namesWithPrefix (OpenSynthAudioProcessor& proc,
                                                     const std::string& prefix)
    {
        std::vector<std::string> out;
        for (const auto& kv : proc.engine().getControls())
            if (kv.first.compare (0, prefix.size(), prefix) == 0)
                out.push_back (kv.first);
        return out;                      // getControls() is a std::map, so sorted
    }

    // ---- top bar ------------------------------------------------------------
    class PresetBar : public juce::Component
    {
    public:
        explicit PresetBar (OpenSynthAudioProcessor& proc);
        void paint (juce::Graphics&) override;
        void resized() override;
        void refresh();

        std::function<void()> onImport;
        // Opens the mapping report. The button is always here; the preference
        // only decides whether it flags itself when there is something to say,
        // so switching the flag off never takes the report away.
        std::function<void()> onReport;

        // Enough of the report for the editor to tell that a new one arrived
        // without rebuilding it a second time. See updateReportButton.
        const juce::String& reportStamp() const { return badgeKey_; }
        int reportTotal() const { return reportTotal_; }

    private:
        void updateReportButton();

        OpenSynthAudioProcessor& proc_;
        juce::TextButton import_ { "IMPORT" };
        juce::TextButton report_ { "REPORT" };
        juce::Label preset_, status_, port_;
        juce::String badgeKey_;              // cheap fingerprint, see updateReportButton
        int reportTotal_ = 0;
    };

    // ---- the effect rack, visible from every tab ----------------------------
    //  The nine engine effects live on one page, so switching one on or riding
    //  its dry/wet used to mean leaving whatever you were editing and finding
    //  your way back. This strip sits under the toolbar and stays put: one cell
    //  per effect with its on/off LED and its dry/wet, plus a button to the FX
    //  page for the rest of its controls. It drives the same parameter names the
    //  FX page drives, so the two views cannot disagree.
    class FxRackStrip : public juce::Component
    {
    public:
        explicit FxRackStrip (OpenSynthAudioProcessor& proc);
        void refresh();
        void resized() override;
        void paint (juce::Graphics&) override;

        std::function<void()> onOpenFx;

    private:
        struct Cell
        {
            juce::String title;
            ControlSwitch* on = nullptr;
            ControlKnob* mix = nullptr;       // null for effects that have no dry/wet
            juce::Rectangle<int> area;
        };

        OpenSynthAudioProcessor& proc_;
        // Controls are owned here but parented to this component, so teardown
        // order is explicit rather than relying on child ownership.
        juce::OwnedArray<juce::Component> controls_;
        std::vector<Cell> cells_;
        juce::TextButton open_ { "FX  >" };
    };

    // ---- a tab page: a scrolling column of module panels --------------------
    //  A page no longer divides a fixed height between its panels. Each panel
    //  asks for the height its own contents need (ParamPanel::naturalHeight) and
    //  the page scrolls when they do not all fit.
    //
    //  This is the difference between a page that reads and one that does not:
    //  the OSC page holds four panels and 570px, so dividing that height put 25px
    //  in each cell - and a knob cell spends 12 on its caption and 13 on its
    //  readout before the dial gets anything, which is why that page drew no
    //  knobs at all. Growing downwards removes the trade rather than moving it.
    class ParamPage : public juce::Component
    {
    public:
        explicit ParamPage (OpenSynthAudioProcessor& proc) : proc_ (proc)
        {
            viewport_.setViewedComponent (&content_, false);
            viewport_.setScrollBarsShown (true, false);
            viewport_.setScrollBarThickness (10);
            addAndMakeVisible (viewport_);
        }

        // The caller passes a Layout (see PanelLayouts.h) and records which
        // parameters it placed; anything left over gets a home on the last tab.
        ParamPanel& addPanel (const juce::String& title,
                              const Layout& layout,
                              Accent accent,
                              const std::string& onParam = std::string());

        // Panels sit in a grid this many across. 1 stacks them vertically, which
        // only makes sense for a page holding a single panel.
        void setGridColumns (int n) { gridCols_ = juce::jmax (1, n); }

        void syncFromEngine();
        void resized() override;
        void paint (juce::Graphics&) override;

    private:
        OpenSynthAudioProcessor& proc_;
        // Declared in this order on purpose. Members are destroyed in reverse, so
        // panels_ goes first (detaching from content_), then viewport_ (clearing
        // the component it views), and only then content_ itself.
        juce::Component content_;
        juce::Viewport viewport_;
        juce::OwnedArray<ParamPanel> panels_;
        std::vector<ParamPanel*> entries_;
        int gridCols_ = 1;
    };

    // ---- the modulation matrix ---------------------------------------------
    //  64 slots, one row each: which source drives which destination, and the
    //  five parameters that shape it. The source/destination pair is not itself
    //  a parameter - it lives in the engine's connection list - so it is shown
    //  read-only here and edited with the `mod connect` command or in the second
    //  pass of the editor work.
    class MatrixPage : public juce::Component,
                       private juce::Timer
    {
    public:
        explicit MatrixPage (OpenSynthAudioProcessor& proc);
        ~MatrixPage() override;

        void syncFromEngine();
        void resized() override;
        void paint (juce::Graphics&) override;

    private:
        struct Row
        {
            juce::Label cap;
            ControlKnob* amount = nullptr;
            ControlKnob* power = nullptr;
            ControlSwitch* bipolar = nullptr;
            ControlSwitch* stereo = nullptr;
            ControlSwitch* bypass = nullptr;
        };

        void timerCallback() override;
        void refreshCaptions();

        OpenSynthAudioProcessor& proc_;
        juce::Viewport viewport_;
        juce::Component content_;
        // Controls are put into content_ for display but owned here, so the
        // teardown order is explicit instead of relying on parent ownership.
        // Rows are held by pointer because juce::Label cannot be copied.
        juce::OwnedArray<juce::Component> controls_;
        std::vector<std::unique_ptr<Row>> rows_;
        juce::String lastCaptionText_;
    };
}

// ============================================================================
class OpenSynthEditor : public juce::AudioProcessorEditor,
                        private juce::Timer,
                        public juce::FileDragAndDropTarget
{
public:
    explicit OpenSynthEditor (OpenSynthAudioProcessor&);
    ~OpenSynthEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // dropping a preset anywhere on the window loads it
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray& files, int x, int y) override;
    void fileDragExit (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

private:
    void timerCallback() override;
    void buildPages();
    void chooseAndImport();
    void showStatus();
    void openReport();
    void closeReport();

    OpenSynthAudioProcessor& proc_;
    OpenSynthLookAndFeel laf_;
    juce::TooltipWindow tooltips_ { this, 700 };
    osui::PresetBar bar_;
    osui::FxRackStrip rack_;
    juce::TabbedComponent tabs_ { juce::TabbedButtonBar::TabsAtTop };
    juce::MidiKeyboardComponent keyboard_;
    std::vector<osui::ParamPage*> pages_;      // owned by the tabs
    osui::MatrixPage* matrixPage_ = nullptr;   // owned by the tabs
    // The mapping report is an overlay inside the editor's own bounds rather
    // than a window of its own - see the note in ImportReportPanel.h.
    std::unique_ptr<osui::ImportReportPanel> reportPanel_;
    std::unique_ptr<juce::FileChooser> chooser_;
    bool draggingOver_ = false;
    // OPEN_SYNTH_REPORT=1 shows the report as soon as an import has written one.
    // It exists because the report is opened by clicking a button, and a
    // button cannot be clicked from a test: PostMessage does not reach JUCE
    // components, which is the same reason OPEN_SYNTH_TAB is a launch flag.
    bool autoReport_ = false;
    juce::String lastReportStamp_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OpenSynthEditor)
};
