#pragma once
#include "NeuKeyboard.h"

namespace osui
{
    // The bottom performance strip alone reserves room beside the playable keys.
    // The sampler keeps NeuKeyboard and its existing note-to-zone coordinates.
    class PerformanceKeyboard final : public juce::Component
    {
        struct Keys final : juce::MidiKeyboardComponent
        {
            explicit Keys (juce::MidiKeyboardState& state)
                : juce::MidiKeyboardComponent (state, horizontalKeyboard)
            {
                dressKeyboard (*this);
            }

            // JUCE owns the two octave buttons and updates their visibility on
            // every scroll. Lay them out in the strip instead of over the keys.
            juce::Button *left = nullptr, *right = nullptr;

            void resized() override
            {
                juce::MidiKeyboardComponent::resized();
                if (left == nullptr || right == nullptr) return;
                left->setBounds (0, 0, getX(), getHeight());
                right->setBounds (getRight(), 0, getX(), getHeight());
            }

            void drawUpDownButton (juce::Graphics& g, int w, int h, bool over,
                                   bool pressed, bool up) override
            {
                ostheme::SectionScope scope (*this);
                auto bg = findColour (upDownButtonBackgroundColourId);
                auto ink = findColour (upDownButtonArrowColourId);
                g.fillAll (bg.interpolatedWith (ink, pressed ? 0.22f : over ? 0.11f : 0.0f));
                const float x = w * 0.5f, y = h * 0.5f, dx = up ? 2.5f : -2.5f;
                juce::Path p;
                p.startNewSubPath (x - dx, y - 5.5f);
                p.lineTo (x + dx, y);
                p.lineTo (x - dx, y + 5.5f);
                g.setColour (ink);
                g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
            }

            void drawWhiteNote (int note, juce::Graphics& g, juce::Rectangle<float> area,
                                bool down, bool over, juce::Colour, juce::Colour label) override
            {
                if (! g.clipRegionIntersects (area.getSmallestIntegerContainer())) return;
                ostheme::SectionScope scope (*this);
                const auto paper = findColour (whiteNoteColourId);
                const auto ink = findColour (blackNoteColourId);
                const auto accent = findColour (keyDownOverlayColourId).withAlpha (1.0f);
                const auto face = paper.interpolatedWith (accent, down ? 0.91f : over ? 0.14f : 0.0f);
                // Paint the separator inside the key, including the front lip.
                g.setColour (paper.interpolatedWith (ink, 0.33f));
                g.fillRect (area);
                auto tile = area.withTrimmedRight (1.2f);
                g.setColour (down ? face : paper.interpolatedWith (ink, 0.17f));
                g.fillRoundedRectangle (tile, 1.8f);
                if (! down) tile.removeFromBottom (3.5f);
                g.setColour (face);
                g.fillRoundedRectangle (tile, 1.6f);
                g.setColour (down ? face.darker (0.25f) : paper.brighter (0.12f));
                g.fillRect (down ? tile.removeFromTop (2.0f) : tile.removeFromBottom (1.0f));

                const auto name = getWhiteNoteText (note);
                if (name.isEmpty()) return;
                g.setColour (down ? ostheme::inkOn (face, juce::Colours::white) : label);
                g.setFont (osui::valueFont (13.0f));
                g.drawText (name, tile.withTrimmedBottom (1.5f), juce::Justification::centredBottom, false);
            }

            void drawBlackNote (int, juce::Graphics& g, juce::Rectangle<float> area,
                                bool down, bool over, juce::Colour ink) override
            {
                if (! g.clipRegionIntersects (area.getSmallestIntegerContainer())) return;
                ostheme::SectionScope scope (*this);
                const auto accent = findColour (keyDownOverlayColourId).withAlpha (1.0f);
                const auto face = down ? ink.interpolatedWith (accent, 0.88f)
                                       : over ? ink.brighter (0.32f) : ink;
                // Keep relief inside JUCE's per-note repaint and hit rectangle.
                if (down) area.removeFromBottom (2.0f);
                else
                {
                    g.setColour (juce::Colours::black.withAlpha (0.18f));
                    g.fillRoundedRectangle (area, 2.4f);
                    area.removeFromBottom (1.0f);
                }
                g.setColour (face.darker (0.62f));
                g.fillRoundedRectangle (area, 2.2f);
                area.removeFromBottom (down ? 2.0f : 4.0f);
                g.setColour (face);
                g.fillRoundedRectangle (area, 1.8f);
                g.setColour (juce::Colours::white.withAlpha (down ? 0.36f : 0.19f));
                g.fillRect (area.reduced (1.0f, 0.0f).removeFromBottom (1.2f));
            }
        };

    public:
        explicit PerformanceKeyboard (juce::MidiKeyboardState& state) : keys (state)
        {
            addAndMakeVisible (keys);
            keys.setSize (300, metrics::kKeyboardHeight);
            for (auto* child : keys.getChildren())
                if (auto* button = dynamic_cast<juce::Button*> (child))
                    (button->getX() == 0 ? keys.left : keys.right) = button;
            jassert (keys.left != nullptr && keys.right != nullptr);
            if (keys.left && keys.right)
            {
                addChildComponent (keys.left);
                addChildComponent (keys.right);
                keys.left->setTooltip ("Previous octave");
                keys.right->setTooltip ("Next octave");
            }
            keys.setLowestVisibleKey (36);
        }

        void resized() override
        {
            const int side = juce::jmin (25, getWidth() / 4);
            const auto bounds = getLocalBounds().reduced (side, 0);
            keys.setBounds (bounds);
            if (bounds.getWidth() > 0)
                keys.setKeyWidth (bounds.getWidth() / 45.0f);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (keys.findColour (juce::KeyboardComponentBase::upDownButtonBackgroundColourId));
        }

    private:
        Keys keys;
    };
}
