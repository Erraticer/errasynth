#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <string>
#include <utility>
#include <vector>
#include "ErraSynthTheme.h"
#include "NeuStyle.h"

// ============================================================================
//  A second, smaller row of tabs.
//
//  The top tab bar picks which part of the instrument you are looking at. This
//  picks which module inside that part you are editing, and it exists for one
//  reason: the oscillator page has four pictures worth keeping on screen at
//  once - three wavetables and the sample - and only room for one set of knobs
//  underneath them. Twenty-nine knobs times four modules does not fit, so the
//  pictures stay and the knobs take turns.
//
//  Deliberately not a juce::TabbedComponent. That one wants to own the pages
//  and draws a bar the height of the top one; this is a strip of labels that
//  reports a click and knows nothing about what is below it. The page keeps
//  that, because the page is the thing that has to decide whether the pictures
//  above get a row at all.
// ============================================================================
namespace osui
{
    class SubTabStrip : public juce::Component
    {
    public:
        SubTabStrip() = default;

        void addTab (juce::String label, ostheme::ThemeColour accent)
        {
            tabs_.push_back ({ std::move (label), accent });
            repaint();
        }

        int count() const { return (int) tabs_.size(); }
        int currentIndex() const { return current_; }

        void setCurrentIndex (int index, bool notify)
        {
            const int clamped = juce::jlimit (0, juce::jmax (0, count() - 1), index);
            if (clamped == current_)
                return;
            current_ = clamped;
            repaint();
            if (notify && onChange != nullptr)
                onChange (current_);
        }

        // Called with the new index after a click, and after nothing else - a
        // page that sets the index itself is not asking to be told about it.
        std::function<void (int)> onChange;

        void resized() override { repaint(); }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            if (tabs_.empty())
                return;

            const int w = tabWidth();
            int x = 0;

            // ---- neumorphic path --------------------------------------------
            //  Only the selected tab is an object; the rest are text on the page.
            //  A strip of four raised pills would read as four buttons, and a tab
            //  strip is not four buttons - it is one choice.
            if (neu::on())
            {
                for (int i = 0; i < (int) tabs_.size(); ++i)
                {
                    const auto& tab = tabs_[(size_t) i];
                    juce::Rectangle<int> r (x, 0, w, getHeight());

                    const bool selected = i == current_;
                    const bool hot = i == hover_;

                    if (selected)
                    {
                        auto pill = r.toFloat().reduced (3.0f, 1.5f);
                        const auto underline = pill.removeFromBottom (2.5f);
                        neu::raised (g, pill, 4.0f, osui::kWidgetBg, 0.55f);
                        g.setColour (tab.second);
                        g.fillRoundedRectangle (underline.withWidth (juce::jmax (10.0f, pill.getWidth() * 0.5f))
                                                    .withCentre (underline.getCentre()), 1.0f);
                    }

                    g.setColour (selected ? osui::kHeadingText
                                          : osui::kBodyText.withAlpha (hot ? 0.95f : 0.62f));
                    g.setFont (osui::uifont::font (osui::metrics::kFontCaption, ((int) (selected ? juce::Font::bold : juce::Font::plain) != 0)));
                    g.drawText (tab.first, r.reduced (6, 0), juce::Justification::centred, false);

                    x += w;
                }
                return;
            }

            // ---- flat path: the stock drawing --------------------------------
            for (int i = 0; i < (int) tabs_.size(); ++i)
            {
                const auto& tab = tabs_[(size_t) i];
                juce::Rectangle<int> r (x, 0, w, getHeight());

                const bool selected = i == current_;
                const bool hot = i == hover_;

                if (selected)
                {
                    g.setColour (osui::kWidgetBg);
                    g.fillRoundedRectangle (r.toFloat().reduced (0.5f), 4.0f);
                    g.setColour (tab.second);
                    g.fillRoundedRectangle (r.toFloat().reduced (0.5f).removeFromBottom (2.5f), 1.0f);
                }
                else if (hot)
                {
                    g.setColour (osui::kWidgetBg.withAlpha (0.5f));
                    g.fillRoundedRectangle (r.toFloat().reduced (0.5f), 4.0f);
                }

                g.setColour (selected ? osui::kHeadingText
                                      : osui::kBodyText.withAlpha (hot ? 0.95f : 0.62f));
                g.setFont (osui::uifont::font (osui::metrics::kFontCaption, ((int) (selected ? juce::Font::bold : juce::Font::plain) != 0)));
                g.drawText (tab.first, r.reduced (6, 0), juce::Justification::centred, false);

                x += w;
            }

            // A hairline under the whole strip, so it reads as a divider between
            // the pictures and the knobs rather than as four loose buttons.
            g.setColour (osui::kBody.withAlpha (0.22f));
            g.fillRect (0, getHeight() - 1, getWidth(), 1);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const int index = indexAt (e.x);
            if (index >= 0)
                setCurrentIndex (index, true);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int index = indexAt (e.x);
            if (index != hover_)
            {
                hover_ = index;
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hover_ >= 0)
            {
                hover_ = -1;
                repaint();
            }
        }

    private:
        // A fixed width per tab rather than a share of the strip: a page whose
        // modules are named differently ("OSC 1" against "FILTER FX") should not
        // have its tabs move when one of them is added.
        int tabWidth() const
        {
            const int n = juce::jmax (1, count());
            return juce::jmin (150, juce::jmax (56, getWidth() / n));
        }

        int indexAt (int x) const
        {
            if (tabs_.empty() || x < 0)
                return -1;
            const int w = tabWidth();
            const int index = x / juce::jmax (1, w);
            return index < count() ? index : -1;
        }

        std::vector<std::pair<juce::String, ostheme::ThemeColour>> tabs_;
        int current_ = 0;
        int hover_ = -1;
    };
}
