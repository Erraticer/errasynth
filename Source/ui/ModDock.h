#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "ModDrag.h"
#include "OpenSynthTheme.h"
#include "PanelLayouts.h"
#include "ParamPanel.h"
#include "PluginProcessor.h"
#include "Visualisers.h"

// ============================================================================
//  The standing dock of modulation sources.
//
//  Everything that can drive something else lives here, across the bottom of
//  the window, outside the tabs - because a source is dragged onto a control
//  and the control is on whichever page you happen to be looking at. A source
//  kept on a tab is a source you cannot reach from six of the pages.
//
//  It used to be an 88px column down the left. That shape could hold a name and
//  nothing else: a modulator's two most useful facts are the curve it produces
//  and the numbers that shape it, and neither fits in 88px. So the dock is
//  three bands instead:
//
//    family rail   ENV / LFO / RND / MACRO / PERF, one at a time
//    member tiles  one per source in that family, drawn as its own curve, and
//                  draggable onto any control
//    detail row    the selected source's own parameters, as real knobs
//
//  One source's knobs at a time, not all thirty-two: eight envelopes carry
//  nine parameters each, and a dock that showed seventy-odd knobs beside four
//  pictures worth looking at would be showing them at twenty pixels.
//
//  The list itself comes from the engine rather than from a table here, so a
//  source added to the engine shows up without an edit to this file.
// ============================================================================
namespace osui
{
    // Which parameters a source owns, in the order they should be read. The
    // per-module layouts are the same ones the ENV and MOD tabs used, so moving
    // the sources here moved no grouping with them.
    inline Layout dockLayoutFor (const std::string& source)
    {
        auto indexFromName = [] (const std::string& name)
        {
            const auto lastUnderscore = name.rfind ('_');
            if (lastUnderscore == std::string::npos || lastUnderscore + 1 >= name.size())
                return 0;
            return juce::String (name.substr (lastUnderscore + 1)).getIntValue();
        };

        const int index = indexFromName (source);
        const juce::String family (moddrag::familyOf (source));

        if (family == "ENV" && index > 0)  return envLayout (index);
        if (family == "LFO" && index > 0)  return lfoLayout (index);
        if (family == "RND" && index > 0)  return randomLayout (index);
        // A macro is one value with nothing to shape it, so its own knob is the
        // whole of what it has to show.
        if (family == "MACRO")             return Layout { { "LEVEL", { source }, 1 } };
        return {};
    }

    class ModSourceDock : public juce::Component,
                          private juce::Timer
    {
    public:
        explicit ModSourceDock (OpenSynthAudioProcessor&);
        ~ModSourceDock() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        void syncFromEngine();
        void setDropHintVisible (bool on);
        void setShowInMatrixHandler (std::function<void()> fn);

        // The source being dragged right now, or an empty string between drags.
        // The editor uses it to put the page into "these are the candidates"
        // state for the length of the drag.
        std::function<void (const std::string&)> onDragSource;

    private:
        struct Family
        {
            juce::String title;
            juce::Colour colour;
            std::vector<std::string> members;
        };

        // ---- one family button -------------------------------------------------
        class RailButton : public juce::Button
        {
        public:
            RailButton (juce::String text, juce::Colour accent)
                : juce::Button (text), text_ (std::move (text)), accent_ (accent)
            {
                setClickingTogglesState (false);
            }

            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                const bool on = getToggleState();
                auto r = getLocalBounds().toFloat().reduced (0.5f);

                g.setColour (on ? osui::kWidgetBg : osui::kTextBg.withAlpha (over ? 0.9f : 0.7f));
                g.fillRoundedRectangle (r, 3.0f);

                g.setColour (accent_.withAlpha (on ? 1.0f : 0.45f));
                g.fillRoundedRectangle (r.withWidth (3.0f), 1.0f);

                g.setColour (on ? osui::kHeadingText : osui::kBodyText.withAlpha (0.85f));
                g.setFont (osui::labelFont (10.0f));
                g.drawText (text_, getLocalBounds().withTrimmedLeft (8),
                            juce::Justification::centredLeft, false);

                juce::ignoreUnused (down);
            }

        private:
            juce::String text_;
            juce::Colour accent_;
        };

        // ---- one draggable source ---------------------------------------------
        //  Two gestures on one component: a press and release picks the source
        //  for the detail row, a press and move starts a modulation drag. The
        //  threshold is the same five pixels the old strip used, so a slightly
        //  unsteady click still selects rather than tearing off a source.
        class Tile : public juce::Component,
                     public juce::SettableTooltipClient
        {
        public:
            Tile (std::string source, juce::String label, juce::Colour accent,
                  std::unique_ptr<EngineView> view,
                  std::function<void (const std::string&)> onDragChanged)
                : source_ (std::move (source)), label_ (std::move (label)),
                  accent_ (accent), view_ (std::move (view)), onDragChanged_ (std::move (onDragChanged))
            {
                setMouseCursor (juce::MouseCursor::DraggingHandCursor);
                setTooltip (label_ + "   click to edit, drag onto any control to modulate it");

                if (view_ != nullptr)
                {
                    view_->setCaptionVisible (false);
                    addAndMakeVisible (*view_);
                }
            }

            const std::string& source() const { return source_; }
            const juce::String& label() const { return label_; }

            void syncView()
            {
                if (view_ != nullptr)
                    view_->syncFromEngine();
            }

            void setCount (int n)
            {
                if (n == count_)
                    return;
                count_ = n;
                repaint();
            }

            void setSelected (bool on)
            {
                if (on == selected_)
                    return;
                selected_ = on;
                repaint();
            }

            void resized() override
            {
                if (view_ != nullptr)
                    view_->setBounds (getLocalBounds().withTrimmedTop (titleH).reduced (1, 1));
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                const bool used = count_ > 0;

                g.setColour (selected_ ? osui::kWidgetBg.brighter (0.06f) : osui::kWidgetBg);
                g.fillRoundedRectangle (r, 4.0f);

                // The group's colour as a spine along the top, matching the band
                // this source draws across a control once it is connected.
                g.setColour (accent_.withAlpha (selected_ ? 1.0f : 0.55f));
                g.fillRoundedRectangle (r.withHeight (2.0f), 1.0f);

                g.setColour (selected_ ? osui::kHeadingText : osui::kBodyText);
                g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
                auto title = getLocalBounds().withHeight (titleH).withTrimmedLeft (5);
                g.drawText (label_, used ? title.withTrimmedRight (22) : title,
                            juce::Justification::centredLeft, false);

                if (used)
                {
                    auto badge = juce::Rectangle<float> ((float) getWidth() - 19.0f, 3.0f,
                                                         15.0f, (float) juce::jmax (1, titleH - 5));
                    g.setColour (accent_.withAlpha (0.9f));
                    g.fillRoundedRectangle (badge, 2.0f);
                    g.setColour (juce::Colours::black.withAlpha (0.8f));
                    g.setFont (osui::labelFont (9.0f));
                    g.drawText (juce::String (count_), badge, juce::Justification::centred, false);
                }

                g.setColour (selected_ ? accent_.withAlpha (0.75f) : osui::kBody.withAlpha (0.35f));
                g.drawRoundedRectangle (r, 4.0f, selected_ ? 1.4f : 1.0f);
            }

            void mouseEnter (const juce::MouseEvent&) override { hover_ = true; repaint(); }
            void mouseExit (const juce::MouseEvent&) override { hover_ = false; repaint(); }

            void mouseDown (const juce::MouseEvent&) override
            {
                if (moddrag::traceEnabled())
                    moddrag::trace ("mouseDown   " + label_ + "  screen " + getScreenBounds().toString());
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (dragging_)
                    return;

                if (e.getDistanceFromDragStart() < 5)
                    return;

                auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this);
                if (container == nullptr)
                {
                    moddrag::trace ("mouseDrag   " + label_ + "  NO DRAG CONTAINER");
                    return;
                }

                // startDragging does not return until the drag is over, so the
                // page is put into hint state around the call rather than by
                // listening for anything.
                dragging_ = true;
                if (onDragChanged_)
                    onDragChanged_ (source_);

                container->startDragging (moddrag::tagFor (source_), this,
                                          juce::ScaledImage (createComponentSnapshot (getLocalBounds(), true, 1.0f)),
                                          false);

                if (onDragChanged_)
                    onDragChanged_ (std::string());
                dragging_ = false;
            }

            void mouseUp (const juce::MouseEvent&) override
            {
                if (! dragging_ && onPick_ != nullptr)
                    onPick_ (source_);
            }

            std::function<void (const std::string&)> onPick_;

        private:
            static constexpr int titleH = 14;
            std::string source_;
            juce::String label_;
            juce::Colour accent_;
            std::unique_ptr<EngineView> view_;
            std::function<void (const std::string&)> onDragChanged_;
            int count_ = 0;
            bool hover_ = false;
            bool dragging_ = false;
            bool selected_ = false;
        };

        void timerCallback() override;
        void buildFamilies();
        // Opens a family named by OPEN_SYNTH_DOCK, if it names one. A family is
        // reachable by asking so that a test does not have to press a rail
        // button with a posted mouse message to get at the curve behind it.
        void openFamilyFromEnvironment();
        void showFamily (int index);
        void rebuildTiles();
        void rebuildDetail();
        void refreshBadges();
        void layoutTiles (juce::Rectangle<int> area);
        void layoutDetail();
        void selectMember (const Family& family, int index);

        // The selected source's curve, at the size where it can be worked on.
        // Null for a family that has no curve to show - a macro is a number, a
        // performance source is a wheel - and the detail row then starts at the
        // left edge, because an empty band would cost 268px of knob room.
        static std::unique_ptr<EngineView> makeEditor (OpenSynthAudioProcessor& proc,
                                                       const std::string& source);

        OpenSynthAudioProcessor& proc_;
        std::vector<Family> families_;
        int family_ = 0;
        std::string member_;

        juce::OwnedArray<RailButton> rail_;
        juce::OwnedArray<Tile> tiles_;
        // The detail row is the selected source's curve on the left, then one
        // headerless panel per parameter group beside it, so "SHAPE" and "CURVE"
        // sit next to each other instead of costing a row each - the dock has no
        // height to spare for stacking.
        juce::Component detail_;
        std::unique_ptr<EngineView> detailView_;
        int detailViewOffset_ = 0;    // where the knob panels start, after the curve
        juce::OwnedArray<ParamPanel> detailPanels_;
        std::vector<int> detailCols_;
        std::string detailFor_;
        // Kept rather than only forwarded: the detail panels are built when the
        // selected source changes, so a panel created after the handler was
        // installed would otherwise never get one.
        std::function<void()> matrixHandler_;
        std::vector<std::string> builtFrom_;
        bool dumpedLayout_ = false;
        // The curve render the last dump described. The rectangles it published
        // are only valid for that shape, and a power handle sits on the curve.
        int dumpedRenderCount_ = -1;
    };
}
