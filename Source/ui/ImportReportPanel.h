#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <functional>
#include <vector>

#include "ImportReport.h"
#include "ErraSynthTheme.h"
#include "UiSettings.h"

// ============================================================================
//  ImportReportPanel - what an import could not map faithfully.
//
//  A Serum 2 preset usually is not quite the preset that was written: some of it
//  Vital cannot do, some of it Vital does differently, and one effect module it
//  does not have at all. The converter has always recorded every one of those -
//  this is the first place a user can see them without reading a log file or
//  talking to the control port.
//
//  It is drawn as a full-window overlay rather than a dialog window on purpose.
//  A plugin's window belongs to the host, and a second top-level window from a
//  plugin is a long-standing source of trouble: it outlives the editor, it
//  fights the host's focus handling, and it is a separate HWND the host does not
//  know to close. Everything here lives inside the editor's own bounds, and the
//  dim behind the card is painted by this component.
//
//  Reading order is by severity - everything that is GONE first and open,
//  everything that is merely DIFFERENT folded away - and that split is
//  ImportReport.h's, not this file's.

namespace osui
{
    namespace reportui
    {
        // Amber rather than red: "mapped, but not the same" is not a failure.
        // The value lives in the theme (osui::kMinor) so a skin can move it; the
        // name stays here because this panel is the only thing that shows the
        // verdict, and its callers read better for it.
        inline const juce::Colour kMinor { osui::kMinor };

        inline juce::AttributedString attributed (const juce::String& text,
                                                  const juce::Font& font,
                                                  juce::Colour colour)
        {
            juce::AttributedString as (text);
            as.setFont (font);
            as.setColour (colour);
            as.setWordWrap (juce::AttributedString::byWord);
            return as;
        }

        // Measured, not estimated. A note runs from "Bode BPM sync dropped" to a
        // 200-character sentence about phaser stages, so one fixed row height
        // would either clip the long ones or spend the panel on the short ones.
        inline int wrappedHeight (const juce::String& text, const juce::Font& font, int width)
        {
            if (width <= 0)
                return 0;
            juce::TextLayout layout;
            layout.createLayout (attributed (text, font, juce::Colours::white), (float) width);
            return (int) std::ceil (layout.getHeight());
        }

        constexpr int kHeadRow   = 34;
        constexpr int kFootRow   = 30;
        constexpr int kGroupRow  = 22;
        constexpr int kItemGap   = 7;
        constexpr int kPad       = 6;

        // Everything in the card that is not the list: both pads, the two
        // header lines (the rows are painted, see ImportReportPanel::paint),
        // the gap above the footer, and the footer itself.
        constexpr int kCardChrome = 2 * osui::metrics::kPageEdgeY
                                  + kHeadRow + 12 + kPad + kFootRow;
    }

    // ---- the scrolling list of groups and their lines ----------------------
    class ImportReportList : public juce::Component
    {
    public:
        void setReport (const importreport::Report& report)
        {
            report_ = report;
            open_.assign (report.groups.size(), false);
            for (size_t i = 0; i < report.groups.size(); ++i)
                open_[i] = report.groups[i].openByDefault;
            rebuild();
        }

        // The panel sizes this component, so the height has to be readable before
        // it is applied - hence a measurement rather than a setter.
        int contentHeight() const { return height_; }

        void resized() override { rebuild(); }

        void paint (juce::Graphics& g) override
        {
            for (const auto& row : rows_)
            {
                if (row.header)
                    paintGroupHeader (g, row);
                else
                    paintItem (g, row);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            for (const auto& row : rows_)
            {
                if (! row.header || ! row.area.contains (e.getPosition()))
                    continue;

                open_[row.group] = ! open_[row.group];
                rebuild();
                return;
            }
        }

    private:
        struct Row
        {
            int group = 0;
            bool header = false;
            juce::String text;
            juce::Rectangle<int> area;
        };

        static juce::Font itemFont()   { return osui::labelFont (11.0f); }
        static juce::Font headerFont() { return osui::valueFont (11.0f); }

        void paintGroupHeader (juce::Graphics& g, const Row& row)
        {
            const auto& group = report_.groups[row.group];
            const bool loses = group.severity == importreport::Severity::major;
            auto area = row.area;

            // caret, so a folded group reads as folded and not as empty
            const float cx = (float) area.getX() + 6.0f;
            const float cy = (float) area.getCentreY();
            juce::Path caret;
            if (open_[row.group])
                caret.addTriangle (cx - 4.5f, cy - 2.5f, cx + 4.5f, cy - 2.5f, cx, cy + 3.5f);
            else
                caret.addTriangle (cx - 2.5f, cy - 4.5f, cx - 2.5f, cy + 4.5f, cx + 4.0f, cy);
            g.setColour (osui::kBodyText.withAlpha (0.55f));
            g.fillPath (caret);

            auto text = area.withTrimmedLeft (18).withTrimmedRight (40);
            g.setFont (headerFont());
            g.setColour (loses ? osui::kHeadingText : osui::kHeadingText.withAlpha (0.72f));
            g.drawText (group.title, text, juce::Justification::centredLeft, false);

            g.setColour (loses ? osui::kDanger : reportui::kMinor);
            g.drawText (juce::String ((int) group.items.size()),
                        area.removeFromRight (36), juce::Justification::centredRight, false);
        }

        void paintItem (juce::Graphics& g, const Row& row)
        {
            juce::TextLayout layout;
            layout.createLayout (reportui::attributed (row.text, itemFont(),
                                                       osui::kBodyText.withAlpha (0.86f)),
                                 (float) row.area.getWidth());
            layout.draw (g, row.area.toFloat());
        }

        void rebuild()
        {
            if (rebuilding_)
                return;
            rebuilding_ = true;

            const int left = kIndent;
            const int textWidth = juce::jmax (40, getWidth() - left - reportui::kPad);
            int y = reportui::kPad;
            rows_.clear();

            for (int gi = 0; gi < (int) report_.groups.size(); ++gi)
            {
                const auto& group = report_.groups[gi];
                if (group.items.empty())
                    continue;

                rows_.push_back ({ gi, true, {}, { 0, y, getWidth(), reportui::kGroupRow } });
                y += reportui::kGroupRow;

                if (! open_[gi])
                    continue;

                for (const auto& item : group.items)
                {
                    const int h = reportui::wrappedHeight (item, itemFont(), textWidth);
                    rows_.push_back ({ gi, false, item, { left, y, textWidth, h } });
                    y += h + reportui::kItemGap;
                }
            }

            height_ = y + reportui::kPad;
            rebuilding_ = false;
        }

        static constexpr int kIndent = 18;

        importreport::Report report_;
        std::vector<bool> open_;
        std::vector<Row> rows_;
        int height_ = 0;
        bool rebuilding_ = false;
    };

    // ---- the overlay ---------------------------------------------------------
    class ImportReportPanel : public juce::Component
    {
    public:
        ImportReportPanel()
        {
            viewport_.setViewedComponent (&list_, false);
            viewport_.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport_);

            ostheme::skinColour (close_, juce::TextButton::buttonColourId, osui::kHeadingBg);
            ostheme::skinColour (close_, juce::TextButton::textColourOffId, osui::kHeadingText);
            close_.onClick = [this] { if (onClose != nullptr) onClose(); };
            addAndMakeVisible (close_);

            flag_.setButtonText ("Flag mapping gaps when a preset is imported");
            ostheme::skinColour (flag_, juce::ToggleButton::textColourId, osui::kBodyText, 0.85f);
            ostheme::skinColour (flag_, juce::ToggleButton::tickColourId, osui::kAccentVoice.base);
            ostheme::skinColour (flag_, juce::ToggleButton::tickDisabledColourId, osui::kBodyText, 0.35f);
            flag_.setToggleState (UiSettings::get().flagImportGaps(), juce::dontSendNotification);
            flag_.onClick = [this]
            {
                UiSettings::get().setFlagImportGaps (flag_.getToggleState());
                if (onSettingsChanged != nullptr)
                    onSettingsChanged();
            };
            addAndMakeVisible (flag_);
        }

        std::function<void()> onClose;
        std::function<void()> onSettingsChanged;

        void refreshSettings()
        {
            flag_.setToggleState (UiSettings::get().flagImportGaps(), juce::dontSendNotification);
        }

        void setReport (const importreport::Report& report, const juce::String& presetName)
        {
            report_ = report;
            preset_ = presetName.isNotEmpty() ? presetName : juce::String ("Init");
            list_.setReport (report);
            resized();
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colours::black.withAlpha (0.58f));

            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (card_.toFloat(), 5.0f);
            g.setColour (osui::kBorder.withAlpha (0.9f));
            g.drawRoundedRectangle (card_.toFloat(), 5.0f, 1.0f);

            // The two header lines are painted rather than built from labels,
            // so they are placed here in the same coordinates resized() leaves
            // free above the viewport: 12..32 and 34..50 out of the 46 it
            // reserves. Keeping them from overlapping is the whole reason the
            // offsets are written down instead of centred on the same row.
            auto head = card_.reduced (osui::metrics::kPageEdgeX, 0)
                            .withHeight (20).translated (0, 14);

            g.setFont (osui::valueFont (12.5f));
            g.setColour (osui::kHeadingText);
            g.drawText ("IMPORT REPORT", head.removeFromLeft (140),
                        juce::Justification::centredLeft, false);

            // The verdict, in the words of the two outcomes rather than the five
            // kinds: how much of it is gone and how much is merely different.
            const int gone = report_.majorCount;
            const int different = report_.total - report_.majorCount;
            juce::String verdict;
            if (report_.empty())
                verdict = "everything mapped exactly";
            else
            {
                if (gone > 0)
                    verdict << gone << " not carried over";
                if (gone > 0 && different > 0)
                    verdict << ", ";
                if (different > 0)
                    verdict << different << (different > 0 && gone == 0 ? " mapped differently" : " differ");
            }

            g.setFont (osui::labelFont (11.0f));
            g.setColour (report_.worst == importreport::Severity::major ? osui::kDanger
                                                                       : reportui::kMinor);
            if (report_.empty())
                g.setColour (osui::kBodyText.withAlpha (0.7f));
            g.drawText (verdict, head, juce::Justification::centredRight, false);

            auto sub = card_.reduced (osui::metrics::kPageEdgeX, 0)
                           .withHeight (16).translated (0, 34);
            g.setFont (osui::labelFont (10.5f));
            //  Which preset this report is about - the one fact a report cannot
            //  be understood without, and it was drawn at 0.6 of kBodyText
            //  (3.0:1) under a heading that names the file.
            g.setColour (osui::kOffText);
            g.drawText (preset_, sub, juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            const int cardW = juce::jmin (760, getWidth() - 60);

            // Measured before the card is placed, so a report with six open
            // lines opens a six-line panel instead of a screen of empty space -
            // and a long one still stops at the window rather than pushing the
            // CLOSE button off the bottom. The list has to be given its width
            // first, because the row count depends on where the lines wrap.
            const int innerW = cardW - 2 * osui::metrics::kPageEdgeX;
            const int listW = juce::jmax (40, innerW - viewport_.getScrollBarThickness());
            list_.setSize (listW, list_.getHeight());

            const int cardH = juce::jmin (getHeight() - 40,
                                          list_.contentHeight() + reportui::kCardChrome);
            card_ = juce::Rectangle<int> (cardW, cardH)
                        .withCentre (getLocalBounds().getCentre());

            auto r = card_.reduced (osui::metrics::kPageEdgeX,
                                    osui::metrics::kPageEdgeY);
            r.removeFromTop (reportui::kHeadRow + 12);      // header is painted
            auto foot = r.removeFromBottom (reportui::kFootRow);
            r.removeFromBottom (reportui::kPad);

            viewport_.setBounds (r);

            // Second pass on purpose: the viewport has now decided how much
            // width it really has to offer, which is the measure the list needs
            // to wrap against. The first pass was only close enough to size the
            // card by.
            list_.setSize (juce::jmax (40, viewport_.getMaximumVisibleWidth()),
                           list_.contentHeight());

            close_.setBounds (foot.removeFromRight (78).reduced (0, 4));
            foot.removeFromRight (osui::metrics::kGapField);
            flag_.setBounds (foot.reduced (0, 4));
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            // Clicking the dim closes; clicking the card must not, or every
            // attempt to scroll would dismiss the report.
            if (! card_.contains (e.getPosition()) && onClose != nullptr)
                onClose();
        }

    private:
        ImportReportList list_;
        juce::Viewport viewport_;
        juce::TextButton close_ { "CLOSE" };
        juce::ToggleButton flag_;
        importreport::Report report_;
        juce::String preset_;
        juce::Rectangle<int> card_;
    };
}
