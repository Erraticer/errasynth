#pragma once
#include "NeuKeyboard.h"
#include "PluginProcessor.h"
#if ! ERRA_FX_ONLY
 #include "KeyboardWheel.h"
 #include "Menu.h"
 #include "ControlWidgets.h"
 #include <optional>
#endif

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
            int side = 0;

            void resized() override
            {
                juce::MidiKeyboardComponent::resized();
                if (left == nullptr || right == nullptr) return;
                left->setBounds (getX() - side, 0, side, getHeight());
                right->setBounds (getRight(), 0, side, getHeight());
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

       #if ! ERRA_FX_ONLY
        // Track the initiating pointer, including releases JUCE did not forward.
        struct Capture
        {
            std::optional<juce::MouseInputSource> pointer;

            bool owns (const juce::MouseEvent& e) const { return pointer && *pointer == e.source; }

            bool lost (juce::Component& owner) const
            {
                return pointer && (pointer->getComponentUnderMouse() != &owner
                    || ! pointer->getCurrentModifiers().isLeftButtonDown()
                    || (pointer->isMouse() && ! juce::ComponentPeer::getCurrentModifiersRealtime().isLeftButtonDown()));
            }
        };

        struct Wheel final : juce::Component, juce::SettableTooltipClient
        {
            Wheel (ErraSynthAudioProcessor& proc, KeyboardWheel::Kind kind)
                : lane (proc, kind), pitch (kind == KeyboardWheel::Pitch)
            {
                setName (pitch ? "Pitch bend" : "Modulation");
                setComponentID (pitch ? "pitch_wheel" : "mod_wheel");
                sync();
                setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
                setTooltip (juce::String (pitch ? "Pitch bend returns to centre." : "Modulation (CC1) holds on release.")
                            + " Right-click for keyboard layout.");
            }

            KeyboardWheel lane;
            const bool pitch;
            Capture drag;
            float shown = 0.f;
            std::function<void (const juce::MouseEvent&)> layoutMenu;

            void finish()
            {
                if (! drag.pointer) return;
                drag.pointer.reset();
                lane.end();
                sync();
                repaint();
            }

            void sync()
            {
                auto v = lane.raw();
                if (pitch && std::abs (v) < 0.0001f) v = 0.f;
                if (shown != v) { shown = v; repaint(); }
            }

            // The cap centres mark the end stops.
            juce::Rectangle<float> drum() const
            {
                return { getWidth() * 0.5f - 11.f, 4.f, 22.f, float (getHeight() - 20) };
            }

            // Leave a gap between the wheels and exclude the label. Only the
            // initial press is constrained. A captured drag can continue outside.
            bool hitTest (int x, int y) override
            {
                return drum().expanded (4.f, 0.f).contains (float (x), float (y));
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                if (drag.pointer || ! isShowing() || ! hitTest (e.x, e.y)) return;
                if (e.mods.isPopupMenu()) { layoutMenu (e); return; }
                if (! e.mods.isLeftButtonDown()) return;
                drag.pointer = e.source;
                if (! lane.begin()) { drag.pointer.reset(); return; }
                mouseDrag (e);
                repaint();
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (! drag.owns (e)) return;
                const auto travel = drum().reduced (0.f, 5.f);
                const float t = juce::jlimit (0.f, 1.f, (e.position.y - travel.getY()) / travel.getHeight());
                if (! lane.setRaw (1.f - t * (pitch ? 2.f : 1.f))) finish();
                else sync();
            }

            void mouseUp (const juce::MouseEvent& e) override { if (drag.owns (e)) finish(); }
            void mouseEnter (const juce::MouseEvent&) override { repaint(); }
            void mouseExit (const juce::MouseEvent&) override { repaint(); }
            void visibilityChanged() override { if (! isVisible()) finish(); }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope scope (*this);
                const auto well = drum();
                const auto body = well.reduced (2.f, 1.5f);
                const auto track = well.reduced (0.f, 5.f);
                const auto black = juce::Colour (kKeyBlack);
                const auto white = juce::Colour (kKeyWhite);
                const auto colour = juce::Colour (pitch ? kAccentOsc.base : kAccentLfo.base);
                const auto lit = colour.interpolatedWith (white, colour.getPerceivedBrightness() < 0.55f ? 0.42f : 0.1f);
                const float y = track.getBottom() - track.getHeight() * (pitch ? (shown + 1.f) * 0.5f : shown);
                const bool hot = isMouseOver() || drag.pointer.has_value();
                const auto shadow = black.darker (1.25f);
                const auto mid = black.interpolatedWith (white, hot ? 0.28f : 0.18f);

                g.setColour (juce::Colours::white.withAlpha (0.32f));
                g.fillRoundedRectangle (well.translated (0.f, 1.f), 5.f);
                g.setColour (shadow);
                g.fillRoundedRectangle (well, 5.f);
                juce::ColourGradient rim (shadow, 0, body.getY(), shadow, 0, body.getBottom(), false);
                rim.addColour (0.24, black);
                rim.addColour (0.48, mid);
                rim.addColour (0.75, black);
                g.setGradientFill (rim);
                g.fillRoundedRectangle (body, 4.f);
                // Successive ribs wrap around the curved front of the wheel.
                for (int i = -12; i <= 12; ++i)
                {
                    const float angle = (i * 4.4f + y - body.getCentreY()) / (body.getHeight() * 0.5f);
                    if (std::abs (angle) > 1.24f || std::abs (i) < 1) continue;
                    const float h = std::cos (angle);
                    const float top = body.getCentreY() + std::sin (angle) * body.getHeight() * 0.5f;
                    g.setColour (juce::Colours::black.withAlpha (0.52f * h));
                    g.fillRect (body.getX() + 1.f, top, body.getWidth() - 2.f, 1.25f);
                    g.setColour (white.withAlpha (0.25f * h));
                    g.fillRect (body.getX() + 1.f, top - 0.9f, body.getWidth() - 2.f, 0.8f);
                }
                g.setColour (shadow);
                g.fillRoundedRectangle (body.getX(), y - 3.3f, body.getWidth(), 6.6f, 2.f);
                g.setColour (lit);
                g.fillRoundedRectangle (body.getX() + 1.f, y - 1.45f, body.getWidth() - 2.f, 2.9f, 1.4f);

                // Fixed stops at both ends. The pitch middle is a return point.
                for (int i = 0; i <= 4; ++i)
                {
                    const float tickY = track.getY() + i * 0.25f * track.getHeight();
                    const bool major = i == (pitch ? 2 : 4);
                    g.setColour (major ? colour : kOffText.withAlpha (0.55f));
                    g.fillRect (well.getRight() + 2.f, tickY - 0.7f, major ? 4.f : 2.f, major ? 1.8f : 1.3f);
                }
                g.setFont (valueFont (11.f));
                g.setColour (hot ? colour : juce::Colour (kHeadingText));
                g.drawText (pitch ? "PITCH" : "MOD", getLocalBounds().removeFromBottom (16),
                            juce::Justification::centred, false);
            }
        };

        struct Glide final : juce::Component, juce::SettableTooltipClient
        {
            explicit Glide (ErraSynthAudioProcessor& p) : proc (p)
            {
                setName ("Glide");
                setComponentID ("portamento_time");
                setTooltip ("Glide time. Drag the rail or drag the value vertically. Double-click to reset.");
                setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
                bind (legato, "legato", "Legato for overlapping notes. This does not change the voice count.");
                bind (force, "portamento_force", "Glide even when notes do not overlap, including mouse drags.");
                sync();
            }

            void bind (juce::Button& button, const std::string& id, const juce::String& tip)
            {
                button.setComponentID (id);
                button.setTooltip (tip);
                button.setMouseClickGrabsKeyboardFocus (false);
                button.setWantsKeyboardFocus (false);
                button.onClick = [this, id]
                {
                    if (! proc.isSuspended())
                        proc.setControlValue (id, engineRawValue (proc, id) >= 0.5f ? 0.f : 1.f);
                    sync();
                };
                addAndMakeVisible (button);
            }

            struct Switch final : juce::Button
            {
                explicit Switch (const char* label) : juce::Button (label) {}

                void paintButton (juce::Graphics& g, bool hover, bool down) override
                {
                    ostheme::SectionScope scope (*this);
                    const auto on = getToggleState();
                    const auto bg = juce::Colour (kWidgetBg);
                    const auto accent = juce::Colour (kAccentOsc.base);
                    const auto pill = getLocalBounds().toFloat().reduced (0.5f);
                    g.setColour (on ? accent : bg.interpolatedWith (accent, down ? 0.16f : hover ? 0.09f : 0.f));
                    g.fillRoundedRectangle (pill, 5.f);
                    g.setColour (on ? accent : kOffText.withAlpha (0.28f));
                    g.drawRoundedRectangle (pill, 5.f, 1.f);
                    g.setColour (on ? ostheme::inkOn (accent, juce::Colours::white) : juce::Colour (kHeadingText));
                    g.setFont (valueFont (11.f));
                    g.drawText (getButtonText(), pill, juce::Justification::centred, false);
                }
            } legato { "LEGATO" }, force { "FORCE" };
            ErraSynthAudioProcessor& proc;
            const vital::ValueDetails& spec = vital::Parameters::getDetails ("portamento_time");
            float raw = -10.f;
            double dragRaw = 0.0;
            int lastDragY = 0;
            Capture drag;
            bool relative = false;

            void resized() override
            {
                auto row = getLocalBounds().reduced (6, 7).removeFromBottom (24);
                legato.setBounds (row.removeFromLeft (50));
                row.removeFromLeft (4);
                force.setBounds (row);
            }
            void visibilityChanged() override { if (! isVisible()) finish(); }

            void sync()
            {
                const auto v = engineRawValue (proc, "portamento_time");
                if (raw != v) { raw = v; repaint(); }
                legato.setToggleState (engineRawValue (proc, "legato") >= 0.5f, juce::dontSendNotification);
                force.setToggleState (engineRawValue (proc, "portamento_force") >= 0.5f, juce::dontSendNotification);
            }

            void finish()
            {
                if (! drag.pointer) return;
                drag.pointer.reset();
                proc.endUndoGesture();
                sync();
            }

            void mouseMove (const juce::MouseEvent& e) override
            {
                setMouseCursor (e.position.y < 24.f ? juce::MouseCursor::UpDownResizeCursor
                                                    : juce::MouseCursor::LeftRightResizeCursor);
            }
            void mouseDown (const juce::MouseEvent& e) override
            {
                if (! isShowing() || e.mods.isPopupMenu() || ! e.mods.isLeftButtonDown() || drag.pointer
                    || proc.isSuspended() || proc.moduleEditBusy() || e.position.y > 42.f) return;
                relative = e.position.y < 24.f;
                dragRaw = engineRawValue (proc, "portamento_time");
                lastDragY = 0;
                drag.pointer = e.source;
                proc.beginUndoGesture();
                if (! relative && e.getNumberOfClicks() == 1) mouseDrag (e);
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (! drag.owns (e)) return;
                if (proc.isSuspended()) { finish(); return; }
                float value;
                if (relative)
                {
                    // Shift scales only the new displacement, in log2 seconds.
                    const int y = e.getDistanceFromDragStartY();
                    if (y == lastDragY) return;
                    const double step = (spec.max - spec.min) / (e.mods.isShiftDown() ? 1000.0 : 140.0);
                    dragRaw = juce::jlimit (double (spec.min), double (spec.max), dragRaw + (lastDragY - y) * step);
                    lastDragY = y;
                    value = float (dragRaw);
                }
                else
                {
                    const float t = (e.position.x - 13.f) / (getWidth() - 26.f);
                    value = juce::jmap (juce::jlimit (0.f, 1.f, t), spec.min, spec.max);
                }
                proc.setControlValue ("portamento_time", value);
                sync();
            }
            void mouseUp (const juce::MouseEvent& e) override { if (drag.owns (e)) finish(); }
            void mouseDoubleClick (const juce::MouseEvent& e) override
            {
                if (! isShowing() || e.mods.isPopupMenu() || proc.isSuspended()
                    || proc.moduleEditBusy() || e.position.y > 42.f) return;
                proc.setControlValue ("portamento_time", spec.default_value);
                sync();
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope scope (*this);
                auto row = getLocalBounds().reduced (9, 6).removeFromTop (17);
                const auto colour = juce::Colour (kAccentOsc.base);
                g.setColour (kHeadingText);
                g.setFont (valueFont (11.f));
                g.drawText ("GLIDE", row, juce::Justification::centredLeft, false);
                const float s = raw <= spec.min ? 0.f : std::exp2 (raw);
                const auto text = s < 1.f ? juce::String (juce::roundToInt (s * 1000.f)) + " ms"
                                          : juce::String (s, 2) + " s";
                g.setColour (colour);
                g.setFont (valueFont (12.f));
                g.drawText (text, row, juce::Justification::centredRight, false);
                const float t = juce::jlimit (0.f, 1.f, (raw - spec.min) / (spec.max - spec.min));
                const float x = 13.f + t * (getWidth() - 26.f);
                g.setColour (kArcUnselect);
                g.fillRoundedRectangle (13.f, 30.f, getWidth() - 26.f, 4.f, 2.f);
                g.setColour (colour);
                g.fillRoundedRectangle (13.f, 30.f, x - 13.f, 4.f, 2.f);
                g.fillEllipse (x - 5.f, 27.f, 10.f, 10.f);
                g.setColour (kWidgetBg);
                g.fillEllipse (x - 2.f, 30.f, 4.f, 4.f);
            }
        };

        struct Controls final : private juce::Timer
        {
            Controls (PerformanceKeyboard& strip, ErraSynthAudioProcessor& proc)
                : pitch (proc, KeyboardWheel::Pitch), mod (proc, KeyboardWheel::Mod), glide (proc)
            {
                pitch.layoutMenu = mod.layoutMenu = [this, &strip] (const juce::MouseEvent& e)
                {
                    juce::PopupMenu popup;
                    popup.addItem (1, "Wheels and keyboard", true, ! showGlide);
                    popup.addItem (2, "Wheels, keyboard, Glide, Legato and Force", true, showGlide);
                    juce::Component::SafePointer<PerformanceKeyboard> safe (&strip);
                    menu::showAt (popup, strip, e.getScreenPosition(), [safe] (int id)
                    {
                        if (safe && (id == 1 || id == 2)) safe->setGlideVisible (id == 2);
                    });
                };
                strip.addAndMakeVisible (pitch);
                strip.addAndMakeVisible (mod);
                strip.addAndMakeVisible (glide);
                startTimerHz (30);
            }

            ~Controls() override { stopTimer(); finish(); }

            void layout (juce::Rectangle<int>& strip)
            {
                const int width = juce::jmin (38, strip.getWidth() / 6);
                const bool expanded = showGlide && strip.getWidth() >= 900;
                strip.removeFromLeft (4);
                pitch.setBounds (strip.removeFromLeft (width));
                mod.setBounds (strip.removeFromLeft (width));
                glide.setVisible (expanded);
                if (expanded)
                {
                    glide.setBounds (strip.removeFromRight (110));
                    glide.sync();
                }
            }

            void finish()
            {
                pitch.finish();
                mod.finish();
                glide.finish();
            }

            void timerCallback() override
            {
                if (! pitch.getParentComponent()->isShowing()) { finish(); return; }
                for (auto* wheel : { &pitch, &mod })
                {
                    if (wheel->drag.lost (*wheel)) wheel->finish();
                    wheel->sync();
                }
                if (glide.drag.lost (glide)) glide.finish();
                if (glide.isVisible()) glide.sync();
            }

            Wheel pitch, mod;
            Glide glide;
            bool showGlide = true;
        };
       #endif

    public:
        // The editor binds the processor. Geometry-only probes can still use
        // a standalone MIDI state without constructing parameter controls.
        explicit PerformanceKeyboard (ErraSynthAudioProcessor& proc)
            : PerformanceKeyboard (*proc.engine().getKeyboardState())
        {
           #if ! ERRA_FX_ONLY
            controls = std::make_unique<Controls> (*this, proc);
           #endif
        }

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
            auto strip = getLocalBounds();
           #if ! ERRA_FX_ONLY
            if (controls) controls->layout (strip);
           #endif
            keys.side = juce::jmin (25, strip.getWidth() / 4);
            const auto bounds = strip.reduced (keys.side, 0);
            // setBounds may scroll the old key width while the panel folds.
            const auto first = keys.getLowestVisibleKey();
            keys.setBounds (bounds);
            if (bounds.getWidth() > 0)
                keys.setKeyWidth (bounds.getWidth() / 45.0f);
            keys.setLowestVisibleKey (first);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (keys.findColour (juce::KeyboardComponentBase::upDownButtonBackgroundColourId));
        }

       #if ! ERRA_FX_ONLY
        // Editor-local layout only. Never stored in a preset or user settings.
        void setGlideVisible (bool enabled)
        {
            if (! controls || controls->showGlide == enabled) return;
            controls->showGlide = enabled;
            resized();
        }

        void visibilityChanged() override { if (controls && ! isVisible()) controls->finish(); }
       #endif

    private:
        Keys keys;
       #if ! ERRA_FX_ONLY
        std::unique_ptr<Controls> controls;
       #endif
    };
}
