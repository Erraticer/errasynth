#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <set>
#include <vector>
#include <string>
#include "ControlCells.h"
#include "OpenSynthTheme.h"

// ============================================================================
//  ParamPanel - a titled module box whose contents are generated from a list of
//  parameter names.
//
//  This is what makes "every parameter has a control" affordable: the caller
//  passes names and a column count, and the panel picks a knob, a dropdown or a
//  switch for each one from its ValueDetails. A parameter that the engine does
//  not actually expose is skipped rather than drawn dead.
// ============================================================================
namespace osui
{
    inline bool hasEngineControl (OpenSynthAudioProcessor& p, const std::string& name)
    {
        return p.engine().getControls().count (name) > 0;
    }

    class ParamPanel : public juce::Component
    {
    public:
        ParamPanel (OpenSynthAudioProcessor& proc,
                    juce::String title,
                    const std::vector<std::string>& names,
                    Accent accent,
                    int columns = 4,
                    const std::string& onParam = std::string())
            : proc_ (proc), title_ (std::move (title)), accent_ (accent),
              columns_ (juce::jmax (1, columns))
        {
            if (! onParam.empty() && hasEngineControl (proc, onParam))
            {
                onSwitch_ = std::make_unique<ControlSwitch> (proc, onParam, accent.base);
                addAndMakeVisible (*onSwitch_);
            }

            for (const auto& name : names)
            {
                if (name == onParam || ! hasEngineControl (proc, name))
                    continue;

                const auto* d = detailsFor (name);
                if (d == nullptr)
                    continue;

                if (! filled_.insert (name).second)      // ignore duplicates
                    continue;

                auto adopt = [this] (juce::Component& comp, SyncCell* sync)
                {
                    addAndMakeVisible (comp);
                    cells_.add (&comp);
                    syncers_.push_back (sync);
                };

                if (isSwitch (*d))       { auto* c = new SwitchCell (proc, name, accent.base);                 adopt (*c, c); }
                else if (isChoice (*d))  { auto* c = new ChoiceCell (proc, name, accent.base);                 adopt (*c, c); }
                else                     { auto* c = new KnobCell   (proc, name, accent.base, accent.tip);      adopt (*c, c); }
            }

            moduleOn_ = onSwitch_ == nullptr || onSwitch_->getToggleState();
        }

        // Every control on this panel re-reads the engine. Called on a timer by
        // the editor, which is also how a preset load or an external AI edit
        // shows up in the UI.
        void syncFromEngine()
        {
            // The module switch is a plain ControlSwitch rather than a SyncCell,
            // so it is not in syncers_. It needs polling here because its state
            // is set during construction, before the component is on screen,
            // and a repaint at that point does nothing - which leaves an
            // already-enabled module looking switched off until something
            // else happens to touch it.
            if (onSwitch_ != nullptr)
                onSwitch_->syncFromEngine();

            for (auto* s : syncers_)
                s->syncFromEngine();

            const bool on = onSwitch_ == nullptr || onSwitch_->getToggleState();
            if (on != moduleOn_)
            {
                moduleOn_ = on;
                for (auto* c : cells_)
                    c->setAlpha (moduleOn_ ? 1.0f : 0.42f);
                repaint();
            }
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto header = r.removeFromTop (osui::metrics::kPanelHeader);

            if (onSwitch_ != nullptr)
            {
                const int d = juce::jmin (header.getHeight() - 6, 15);
                onSwitch_->setBounds (juce::Rectangle<int> (d, d)
                                        .withCentre ({ header.getRight() - 4 - d / 2,
                                                       header.getCentreY() }));
            }

            auto content = r.reduced (osui::metrics::kCellPad, 2);
            const int n = cells_.size();
            if (n == 0 || content.getWidth() <= 0 || content.getHeight() <= 0)
                return;

            // Choose the column count that leaves the largest usable knob. The
            // caller's value is an upper bound rather than a decision: a panel
            // that is wider than it is tall wants more columns than it asked
            // for, and a tall narrow one wants fewer. Without this a panel gets
            // knobs a dozen pixels across whenever the window shrinks.
            // A cell has to hold a knob, a caption under it and an editable
            // readout, so a layout that squeezes cells below these minimums is
            // penalised even when it would make the knobs themselves bigger -
            // otherwise the readouts and dropdowns turn into ellipses.
            constexpr double minCellW = 46.0;
            constexpr double minCellH = 58.0;
            const int chrome = osui::metrics::kKnobLabel + osui::metrics::kKnobValue;
            int cols = juce::jmin (columns_, n);
            double bestScore = -1.0e9;
            const int maxCols = juce::jmin (n, columns_ * 3);
            for (int c = 1; c <= maxCols; ++c)
            {
                const int rows = (n + c - 1) / c;
                const double cellW = content.getWidth() / (double) c;
                const double cellH = content.getHeight() / (double) rows;
                const double knob = juce::jmin (cellW, cellH - chrome);

                double score = knob;
                if (cellW < minCellW) score -= (minCellW - cellW) * 1.2;
                if (cellH < minCellH) score -= (minCellH - cellH) * 1.2;

                if (score > bestScore)
                {
                    bestScore = score;
                    cols = c;
                }
            }

            const int rows = (n + cols - 1) / cols;
            const int cw = content.getWidth() / cols;
            const int ch = content.getHeight() / rows;

            for (int i = 0; i < n; ++i)
                cells_[i]->setBounds (content.getX() + (i % cols) * cw,
                                      content.getY() + (i / cols) * ch,
                                      cw, ch);
        }

        void paint (juce::Graphics& g) override
        {
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            auto header = full.removeFromTop ((float) osui::metrics::kPanelHeader);

            // body
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 5.0f);

            // title strip
            g.setColour (osui::kHeadingBg.withAlpha (moduleOn_ ? 1.0f : 0.6f));
            g.fillRoundedRectangle (header, 5.0f);
            g.setColour (osui::kWidgetBg);
            g.fillRect (header.withTop (header.getBottom() - 5.0f));

            // accent bar on the left of the strip
            g.setColour (accent_.base.withAlpha (moduleOn_ ? 1.0f : 0.4f));
            g.fillRoundedRectangle (header.withWidth (3.0f), 1.5f);

            // title
            g.setColour ((moduleOn_ ? osui::kHeadingText : osui::kOffText));
            g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
            g.drawText (title_, header.withTrimmedLeft (8).withTrimmedRight (22),
                        juce::Justification::centredLeft, false);

            // border
            g.setColour (accent_.base.withAlpha (moduleOn_ ? 0.35f : 0.12f));
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 5.0f, 1.0f);
        }

        const juce::String& title() const { return title_; }

    private:
        OpenSynthAudioProcessor& proc_;
        juce::String title_;
        Accent accent_;
        int columns_;
        juce::OwnedArray<juce::Component> cells_;
        std::vector<SyncCell*> syncers_;
        std::set<std::string> filled_;
        std::unique_ptr<ControlSwitch> onSwitch_;
        bool moduleOn_ = true;
    };
}
