#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <set>
#include <vector>
#include <string>
#include "ControlCells.h"
#include "OpenSynthTheme.h"
#include "PanelLayouts.h"
#include "Visualisers.h"

// ============================================================================
//  ParamPanel - a titled module box whose contents are generated.
//
//  A panel is handed a Layout: a list of functional groups, each naming its
//  parameters. The panel builds a knob, a dropdown or a switch for every one of
//  them from its ValueDetails, captions the group, and lays the groups out top
//  to bottom with each group keeping its own column count.
//
//  This is what makes "every parameter has a control" affordable, while still
//  reading like a designed panel rather than an alphabetical dump: the order on
//  screen is the order the signal flows, and a parameter the engine exposes but
//  the layout forgets still gets a control in the trailing MORE group.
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
                    const Layout& layout,
                    Accent accent,
                    const std::string& onParam = std::string(),
                    int maxColumnsPerGroup = 8)
            : proc_ (proc), title_ (std::move (title)), accent_ (accent),
              maxColumns_ (juce::jmax (1, maxColumnsPerGroup))
        {
            if (! onParam.empty() && hasEngineControl (proc, onParam))
            {
                onSwitch_ = std::make_unique<ControlSwitch> (proc, onParam, accent.base);
                addAndMakeVisible (*onSwitch_);
            }

            for (const auto& group : layout)
            {
                Row row;
                row.title = group.title;
                row.columns = group.columns;

                for (const auto& name : group.params)
                {
                    if (name == onParam || ! hasEngineControl (proc, name))
                        continue;
                    if (! claimed_.insert (name).second)      // no duplicates across groups
                        continue;

                    const auto* d = detailsFor (name);
                    if (d == nullptr)
                        continue;

                    // Build in the concrete type so the SyncCell* is a real
                    // upcast. From a Component* it would not be a static_cast at
                    // all: Component and SyncCell are unrelated bases.
                    juce::Component* comp = nullptr;
                    SyncCell* sync = nullptr;

                    if (isSwitch (*d))
                    {
                        auto* c = new SwitchCell (proc, name, accent.base);
                        comp = c;
                        sync = c;
                    }
                    else if (isChoice (*d))
                    {
                        auto* c = new ChoiceCell (proc, name, accent.base);
                        comp = c;
                        sync = c;
                    }
                    else
                    {
                        auto* c = new KnobCell (proc, name, accent.base, accent.tip);
                        comp = c;
                        sync = c;
                    }

                    addAndMakeVisible (*comp);
                    cells_.add (comp);
                    row.comps.push_back (comp);
                    row.syncs.push_back (sync);
                }

                if (row.comps.empty())
                    continue;

                if (! row.title.isEmpty())
                {
                    row.label = new juce::Label();
                    row.label->setText (row.title, juce::dontSendNotification);
                    row.label->setFont (osui::labelFont (10.0f));
                    row.label->setColour (juce::Label::textColourId, accent.base.withAlpha (0.88f));
                    row.label->setJustificationType (juce::Justification::centredLeft);
                    row.label->setInterceptsMouseClicks (false, false);
                    addAndMakeVisible (*row.label);
                    labels_.add (row.label);
                }

                rows_.push_back (std::move (row));
            }

            moduleOn_ = onSwitch_ == nullptr || onSwitch_->getToggleState();
        }

        // A panel can carry one picture above its controls - the wavetable
        // waveform, an envelope curve, an LFO's shape. It takes the top of the
        // content area but is never allowed to squeeze the controls out, and if
        // what is left is too thin to read it is hidden rather than drawn as a
        // sliver.
        void setHeaderView (std::unique_ptr<EngineView> view, int height)
        {
            headerView_ = std::move (view);
            headerHeight_ = height;

            if (headerView_ != nullptr)
                addAndMakeVisible (*headerView_);

            resized();
        }

        // Re-reads every control from the engine. Driven by the editor's timer,
        // which is also how a preset load or an external edit reaches the UI.
        void syncFromEngine()
        {
            if (headerView_ != nullptr)
                headerView_->syncFromEngine();

            // The module switch is a plain ControlSwitch rather than a SyncCell,
            // so it is not in rows_. It needs polling here because its state is
            // set during construction, before the component is on screen, and a
            // repaint at that point does nothing - which would leave an
            // already-enabled module looking switched off.
            if (onSwitch_ != nullptr)
                onSwitch_->syncFromEngine();

            for (auto& row : rows_)
                for (auto* s : row.syncs)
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

            if (headerView_ != nullptr)
            {
                // Leave the controls at least 48px; a thinner picture than that
                // is not worth reading, so hide it instead.
                const int room = juce::jmax (0, content.getHeight() - 48);
                const int h = juce::jmin (headerHeight_, room);
                headerView_->setVisible (h > 12);
                if (h > 12)
                {
                    headerView_->setBounds (content.removeFromTop (h));
                    content.removeFromTop (3);
                }
            }

            if (rows_.empty() || content.getWidth() <= 0 || content.getHeight() <= 0)
                return;

            // A group costs as many "row units" as it has grid rows, plus a
            // fraction for its caption. Dividing the height by the total keeps
            // every group proportional to what it holds.
            constexpr double captionUnits = 0.40;
            double totalUnits = 0.0;
            for (const auto& row : rows_)
            {
                totalUnits += groupRows (row);
                if (row.label != nullptr)
                    totalUnits += captionUnits;
            }
            if (totalUnits <= 0.0)
                return;

            const double unitH = content.getHeight() / totalUnits;

            dividers_.clear();
            int y = content.getY();
            for (auto& row : rows_)
            {
                const int gridRows = groupRows (row);
                const int captionH = row.label != nullptr
                                   ? juce::roundToInt (unitH * captionUnits) : 0;
                const int blockH = juce::roundToInt (unitH * gridRows) + captionH;

                auto block = juce::Rectangle<int> (content.getX(), y, content.getWidth(), blockH);

                if (row.label != nullptr)
                {
                    row.label->setVisible (true);
                    row.label->setBounds (block.removeFromTop (captionH).reduced (6, 0));
                }

                const int cols = columnsFor (row, block.getWidth());
                const int cellW = block.getWidth() / cols;
                const int cellH = juce::jmax (1, block.getHeight() / gridRows);

                for (size_t i = 0; i < row.comps.size(); ++i)
                    row.comps[i]->setBounds (block.getX() + (int) (i % (size_t) cols) * cellW,
                                             block.getY() + (int) (i / (size_t) cols) * cellH,
                                             cellW, cellH);

                y += blockH;
                dividers_.push_back (y - 1);
            }
        }

        void paint (juce::Graphics& g) override
        {
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            auto header = full.removeFromTop ((float) osui::metrics::kPanelHeader);

            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 5.0f);

            g.setColour (osui::kHeadingBg.withAlpha (moduleOn_ ? 1.0f : 0.6f));
            g.fillRoundedRectangle (header, 5.0f);
            g.setColour (osui::kWidgetBg);
            g.fillRect (header.withTop (header.getBottom() - 5.0f));

            g.setColour (accent_.base.withAlpha (moduleOn_ ? 1.0f : 0.4f));
            g.fillRoundedRectangle (header.withWidth (3.0f), 1.5f);

            g.setColour (moduleOn_ ? osui::kHeadingText : osui::kOffText);
            g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
            g.drawText (title_, header.withTrimmedLeft (8).withTrimmedRight (22),
                        juce::Justification::centredLeft, false);

            g.setColour (accent_.base.withAlpha (moduleOn_ ? 0.35f : 0.12f));
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 5.0f, 1.0f);

            // A hairline under each group reads faster than the captions alone
            // once a panel holds five of them. Positions come from resized().
            g.setColour (osui::kBody.withAlpha (0.22f));
            for (int dividerY : dividers_)
                g.fillRect (7.0f, (float) dividerY, (float) getWidth() - 14.0f, 1.0f);
        }

        const juce::String& title() const { return title_; }

    private:
        struct Row
        {
            juce::String title;
            juce::Label* label = nullptr;             // owned by labels_
            std::vector<juce::Component*> comps;      // owned by cells_
            std::vector<SyncCell*> syncs;
            int columns = 0;
        };

        int groupRows (const Row& row) const
        {
            const int cols = columnsFor (row, 100000);   // column count does not depend on width here
            return juce::jmax (1, ((int) row.comps.size() + cols - 1) / cols);
        }

        // The layout's column count wins when it has one; otherwise pick the one
        // that leaves the biggest knob, with a floor on the cell size so the
        // readout and dropdowns do not collapse into ellipses.
        int columnsFor (const Row& row, int availableWidth) const
        {
            const int n = (int) row.comps.size();
            if (n <= 0)
                return 1;

            const int cap = juce::jmin (n, juce::jmax (row.columns, maxColumns_));
            if (row.columns > 0)
                return juce::jmin (n, row.columns);

            constexpr double minCellW = 46.0;
            int best = juce::jmin (n, maxColumns_);
            double bestScore = -1.0e9;
            for (int c = 1; c <= cap; ++c)
            {
                const int rows = (n + c - 1) / c;
                const double cellW = availableWidth / (double) c;
                const double cellH = 64.0;             // the panel divides the height later
                const double knob = juce::jmin (cellW, cellH - 28.0);
                double score = knob;
                if (cellW < minCellW)
                    score -= (minCellW - cellW) * 1.2;
                if (score > bestScore)
                {
                    bestScore = score;
                    best = c;
                }
            }
            return juce::jmax (1, best);
        }

        OpenSynthAudioProcessor& proc_;
        juce::String title_;
        Accent accent_;
        int maxColumns_;
        std::vector<Row> rows_;
        std::vector<int> dividers_;               // y of each group's bottom edge
        juce::OwnedArray<juce::Component> cells_;
        juce::OwnedArray<juce::Label> labels_;
        std::set<std::string> claimed_;
        std::unique_ptr<ControlSwitch> onSwitch_;
        std::unique_ptr<EngineView> headerView_;
        int headerHeight_ = 0;
        bool moduleOn_ = true;
    };
}
