#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "Menu.h"                  // osui::menu: one way to open a popup
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>
#include "PluginProcessor.h"
#include "ErraSynthTheme.h"
#include "ModDrag.h"        // moddrag::trace — the same one-shot trace the table uses

// ============================================================================
//  The remap curve of one modulation connection.
//
//  A connection's source is not applied raw: it goes through a curve first, and
//  the curve is what lets a modulator do more than scale a parameter linearly -
//  an envelope that only acts in the top third of its travel, an LFO whose two
//  halves are asymmetric, a steppy shape. The engine has always had it (a
//  LineGenerator per connection, saved inside the preset); what was missing was
//  a way in, so until now every connection sat on the identity.
//
//  This is a *disclosure*, not a fixed band. The MATRIX page is 311px and the
//  table can want all of it, so the panel opens under the table when a row is
//  picked and gives the height back when it closes. A matrix nobody is editing
//  is laid out exactly as it was before this class existed, which is the
//  requirement the whole feature is judged against.
//
//  Three conventions, stated once because each is easy to get backwards:
//
//   * **The stored y is the screen height, not the output.** The engine renders
//     `buffer[i] = 1 - y` (line_generator.cpp:189), so the identity is the
//     points (0,1) and (1,0) - top left down to bottom right - and dragging a
//     point *up* lowers the output. Drawing the stored y directly is therefore
//     correct, and it is what vital's own editor does: its pointToPair() is the
//     identity and its y is never flipped (line_editor.cpp:28-34). The curve
//     itself is drawn from the engine's rendered samples, so the line and the
//     handles cannot come apart even if this reasoning is wrong somewhere.
//   * **x is the source's own range.** processControlRate() clamps the source to
//     0..1 before the curve is sampled (modulation_connection_processor.cpp:252)
//     and folds the bipolar offset in *after*, so a bipolar connection's curve
//     still reads left-to-right, low-to-high.
//   * **A point's `power` bends the segment that leaves it**, not the one that
//     arrives - `getValueBetweenPoints()` reads `powers_[index_from]`
//     (line_generator.cpp:232). So the dot drawn at a segment's midpoint is that
//     segment's own power, which is what makes it draggable without a second
//     explanation.
//
//  The gestures are vital's (line_editor.cpp:471-560), because a hand that has
//  used vital already knows them: drag a point to move it, drag a segment's dot
//  to bend it, double-click empty space to add a point, double-click a point to
//  remove it, right-click for the shapes. Only two of vital's items are missing:
//  "Enter Point Phase" and "Enter Point Value" need a modal text entry, and the
//  values are directly draggable here.
// ============================================================================
namespace osui
{
    class RemapCurvePanel : public juce::Component,
                            public juce::SettableTooltipClient
    {
    public:
        explicit RemapCurvePanel (ErraSynthAudioProcessor& proc)
            : proc_ (proc)
        {
            ostheme::skinColour (close_, juce::TextButton::buttonColourId, osui::kHeadingBg);
            ostheme::skinColour (close_, juce::TextButton::textColourOffId, osui::kHeadingText);
            close_.onClick = [this] { if (onClose != nullptr) onClose(); };
            addAndMakeVisible (close_);

            setTooltip ("Drag a point to move it, a segment's dot to bend it, "
                        "double-click to add or remove one, right-click for the shapes");
        }

        // Called by the page. It also owns the height, so it must be told when
        // the panel is showing - see MatrixPage::resized().
        ~RemapCurvePanel() override { finishDrag(); }

        std::function<void()> onClose;

        static constexpr int preferredHeight = 130;

        void setSlot (int slot)
        {
            if (slot == slot_)
                return;
            finishDrag();
            slot_ = slot;
            lastRevision_ = -1;
            hoverPoint_ = -1;
            hoverPower_ = -1;
            dragPoint_ = -1;
            dragPower_ = -1;
            curve_ = {};
            samples_.clear();
            if (slot_ > 0)
                syncFromEngine();
            repaint();
        }

        int slot() const noexcept { return slot_; }

        // False once the connection under the panel has gone - the page uses
        // this to take the panel back down rather than leave it pointing at a
        // slot that is empty.
        bool alive() const noexcept { return curve_.slot != 0; }

        // Re-read the curve when the engine's render count has moved. Polling
        // on the revision rather than on the points is what makes a preset load
        // (which rewrites the curve without going through any setter here) and
        // an identical re-write both visible.
        void syncFromEngine()
        {
            if (slot_ <= 0)
                return;

            const ErraSynthAudioProcessor::ModulationCurve fresh = proc_.modulationCurve (slot_);
            if (fresh.slot == 0)
            {
                finishDrag();
                curve_ = {};
                samples_.clear();
                if (onClose != nullptr)
                    onClose();
                return;
            }

            if (fresh.revision == lastRevision_)
                return;

            lastRevision_ = fresh.revision;
            curve_ = fresh;
            // The modulation processor bypasses its lookup table for identity.
            if (curve_.linear)
                samples_ = { 0.0f, 1.0f };
            else
                samples_ = proc_.modulationCurveSamples (slot_, kSamples);
            clampHover();
            repaint();
            traceState();
        }

        void resized() override
        {
            // Leave the route name and mode beside the curve at narrow widths.
            auto r = getLocalBounds().reduced (12, 11);
            close_.setBounds (r.getRight() - 64, r.getY(), 64, 24);
            plot_ = r.removeFromLeft (juce::jmin (570, r.getWidth() * 11 / 20)).toFloat();
            hint_ = r.withTrimmedLeft (22);
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope scope (*this);
            g.fillAll (osui::kTextBg);
            g.setColour (osui::kBodyText.withAlpha (0.16f));
            g.fillRect (0, 0, getWidth(), 1);
            if (curve_.slot == 0 || plot_.getWidth() < 20.0f || plot_.getHeight() < 20.0f)
                return;

            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (plot_, 3.0f);
            drawGrid (g);
            drawCurve (g);
            drawHandles (g);

            auto info = hint_.toNearestInt().withSizeKeepingCentre (hint_.getWidth(), 44);
            auto title = info.removeFromTop (24).withTrimmedRight (76);
            g.setColour (osui::kHeadingText);
            g.setFont (osui::valueFont (14.0f));
            g.drawText (getName(), title, juce::Justification::centredLeft, true);
            const auto mode = juce::String (curve_.linear ? "LINEAR" : "CURVED")
                            + (curve_.smooth ? "   SMOOTH" : "")
                            + "   /   " + juce::String ((int) curve_.points.size()) + " POINTS";
            g.setColour (osui::kBodyText);
            g.setFont (osui::valueFont (11.5f));
            g.drawText (mode, info.removeFromTop (20), juce::Justification::centredLeft, false);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int point = pointAt (e.position);
            const int power = point < 0 ? powerAt (e.position) : -1;
            if (point != hoverPoint_ || power != hoverPower_)
            {
                hoverPoint_ = point;
                hoverPower_ = power;
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverPoint_ >= 0 || hoverPower_ >= 0)
            {
                hoverPoint_ = -1;
                hoverPower_ = -1;
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (curve_.slot == 0)
                return;

            if (e.mods.isPopupMenu())
            {
                showMenu (e.getPosition());
                return;
            }

            lastMouse_ = e.getPosition();
            hoverPoint_ = pointAt (e.position);
            if (hoverPoint_ >= 0)
            {
                dragPoint_ = hoverPoint_;
                dragPower_ = -1;
            }
            else
            {
                dragPower_ = powerAt (e.position);
                dragPoint_ = -1;
            }
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragPoint_ < 0 && dragPower_ < 0) return;
            if (! dragGesture_)
            {
                proc_.beginUndoGesture();
                dragGesture_ = true;
            }
            if (dragPoint_ >= 0)
            {
                movePoint (dragPoint_, e.position);
            }
            else if (dragPower_ >= 0)
            {
                bendSegment (dragPower_, e.getPosition().y - lastMouse_.y);
                lastMouse_ = e.getPosition();
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            finishDrag();
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (curve_.slot == 0 || e.mods.isPopupMenu())
                return;

            const int point = pointAt (e.position);
            if (point > 0 && point < (int) curve_.points.size() - 1)
            {
                removePoint (point);
                return;
            }
            if (point >= 0)
                return;                        // an endpoint cannot be removed

            if (plot_.contains (e.position))
                addPointAt (e.position.x);
        }

    private:
        static constexpr int kMaxPointPower = 20;      // SynthLfo::kMaxPower
        // Include both endpoints of the 2048-interval LineGenerator table.
        // An even sample count interpolates across the square wave's midpoint.
        static constexpr int kSamples = 2049;
        // How much power one pixel of vertical travel is worth. Vital's number
        // (line_editor.h:44): 9 powers per plot-height of travel, so the full
        // -20..20 range takes a little over four heights of drag - which is the
        // same feel the knob has, where the range is the travel and the ends are
        // hard to reach by accident.
        static constexpr float kPowerMouseMultiplier = 9.0f;
        static constexpr float kPointRadius = 3.4f;
        static constexpr float kHoverRadius = 5.0f;
        static constexpr float kPowerRadius = 3.0f;
        static constexpr float kGrabRadius  = 6.0f;

        enum MenuIds
        {
            kRemovePoint = 1, kPresetLinear, kPresetTriangle, kPresetSquare,
            kPresetSin, kPresetSawUp, kPresetSawDown, kSmooth, kFlipH, kFlipV, kReset
        };

        // ---- the two coordinate systems ----
        //  Stored y is the screen height (0 at the top of the plot, 1 at the
        //  bottom) and the output is its complement, which is the relation the
        //  engine's own render() encodes. Both directions are named rather than
        //  written inline, so a sign cannot be lost in the middle of a formula.
        float xForPhase (float phase) const
        {
            return plot_.getX() + juce::jlimit (0.0f, 1.0f, phase) * plot_.getWidth();
        }

        float phaseForX (float x) const
        {
            return juce::jlimit (0.0f, 1.0f, (x - plot_.getX()) / juce::jmax (1.0f, plot_.getWidth()));
        }

        float yForStored (float y) const
        {
            return plot_.getY() + juce::jlimit (0.0f, 1.0f, y) * plot_.getHeight();
        }

        float storedForY (float y) const
        {
            return juce::jlimit (0.0f, 1.0f,
                                 (y - plot_.getY()) / juce::jmax (1.0f, plot_.getHeight()));
        }

        float yForOutput (float output) const { return yForStored (1.0f - output); }

        // The rendered shape at a phase, read out of the engine's own sample
        // list. Used for the curve, for the segment dots and for the trace.
        float sampleAt (float phase) const
        {
            if (samples_.empty())
                return phase;
            const float t = juce::jlimit (0.0f, 1.0f, phase) * (float) (samples_.size() - 1);
            const int i = (int) t;
            const int j = juce::jmin (i + 1, (int) samples_.size() - 1);
            const float f = t - (float) i;
            return samples_[(size_t) i] + f * (samples_[(size_t) j] - samples_[(size_t) i]);
        }

        int pointAt (juce::Point<float> p) const
        {
            for (int i = 0; i < (int) curve_.points.size(); ++i)
            {
                const float dx = p.x - xForPhase (curve_.points[(size_t) i].x);
                const float dy = p.y - yForStored (curve_.points[(size_t) i].y);
                if (dx * dx + dy * dy <= kGrabRadius * kGrabRadius)
                    return i;
            }
            return -1;
        }

        // A flat segment or vertical step cannot be bent with the power control.
        bool canBend (int segment) const
        {
            const auto& a = curve_.points[(size_t) segment];
            const auto& b = curve_.points[(size_t) segment + 1];
            return a.y != b.y && a.x != b.x;
        }

        int powerAt (juce::Point<float> p) const
        {
            for (int i = 0; i + 1 < (int) curve_.points.size(); ++i)
            {
                if (! canBend (i)) continue;
                const juce::Point<float> d = powerDot (i);
                if (d.getDistanceFrom (p) <= kGrabRadius)
                    return i;
            }
            return -1;
        }

        juce::Point<float> powerDot (int segment) const
        {
            const float x0 = curve_.points[(size_t) segment].x;
            const float x1 = curve_.points[(size_t) segment + 1].x;
            const float mid = 0.5f * (x0 + x1);
            return { xForPhase (mid), yForOutput (sampleAt (mid)) };
        }

        // ---- drawing ----
        void drawGrid (juce::Graphics& g)
        {
            g.setColour (osui::kBody.withAlpha (0.18f));
            for (int i = 1; i < 4; ++i)
            {
                const float x = (float) i / 4.0f;
                g.drawVerticalLine ((int) xForPhase (x), plot_.getY(), plot_.getBottom());
                g.drawHorizontalLine ((int) yForStored (x), plot_.getX(), plot_.getRight());
            }

            // The identity, dashed. Not decoration: it is what "no remap" looks
            // like, so it is the line the curve is read against - and the reason
            // the panel can be understood without reading any numbers.
            //
            //  createDashedStroke() turns a line into an *outline*, so the
            //  result is filled rather than stroked (vital does the same for its
            //  own dashed grid). The destination has to be a second path: passing
            //  the source as its own destination reads and writes the same object.
            juce::Path identity;
            identity.startNewSubPath (xForPhase (0.0f), yForOutput (0.0f));
            identity.lineTo (xForPhase (1.0f), yForOutput (1.0f));
            const float dashes[] = { 3.0f, 3.0f };
            juce::Path dashed;
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, identity, dashes, 2);
            g.setColour (osui::kBodyText.withAlpha (0.22f));
            g.fillPath (dashed);
        }

        void drawCurve (juce::Graphics& g)
        {
            if (samples_.size() < 2)
                return;

            juce::Path line;
            for (int i = 0; i < (int) samples_.size(); ++i)
            {
                const float phase = (float) i / (float) (samples_.size() - 1);
                const float x = xForPhase (phase);
                const float y = yForOutput (samples_[(size_t) i]);
                if (i == 0)
                    line.startNewSubPath (x, y);
                else
                    line.lineTo (x, y);
            }

            juce::Path filled = line;
            filled.lineTo (plot_.getRight(), plot_.getBottom());
            filled.lineTo (plot_.getX(), plot_.getBottom());
            filled.closeSubPath();
            g.setColour (osui::kAccentMatrix.base.withAlpha (0.16f));
            g.fillPath (filled);

            g.setColour (osui::kAccentMatrix.base.withAlpha (curve_.linear ? 0.55f : 0.95f));
            g.strokePath (line, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));
        }

        void drawHandles (juce::Graphics& g)
        {
            for (int i = 0; i + 1 < (int) curve_.points.size(); ++i)
            {
                if (! canBend (i)) continue;
                const juce::Point<float> d = powerDot (i);
                const bool hot = (i == hoverPower_ || i == dragPower_);
                g.setColour (osui::kBodyText.withAlpha (hot ? 0.85f : 0.30f));
                g.fillEllipse (d.x - kPowerRadius, d.y - kPowerRadius,
                               kPowerRadius * 2.0f, kPowerRadius * 2.0f);
            }

            for (int i = 0; i < (int) curve_.points.size(); ++i)
            {
                const auto& p = curve_.points[(size_t) i];
                const float x = xForPhase (p.x);
                const float y = yForStored (p.y);
                const bool hot = (i == hoverPoint_ || i == dragPoint_);

                g.setColour (osui::kAccentMatrix.base);
                const float r = hot ? kHoverRadius : kPointRadius;
                g.fillEllipse (x - r, y - r, r * 2.0f, r * 2.0f);
                g.setColour (osui::kTextBg.withAlpha (0.9f));
                g.drawEllipse (x - r, y - r, r * 2.0f, r * 2.0f, 1.0f);
            }
        }

        // ---- editing ----
        void clampHover()
        {
            const int n = (int) curve_.points.size();
            if (hoverPoint_ >= n)          hoverPoint_ = -1;
            if (dragPoint_ >= n)           dragPoint_ = -1;
            if (hoverPower_ >= n - 1)      hoverPower_ = -1;
            if (dragPower_ >= n - 1)       dragPower_ = -1;
        }

        void movePoint (int index, juce::Point<float> where)
        {
            const int last = (int) curve_.points.size() - 1;

            // vital's own clamping rule (line_editor.cpp:282-300): an endpoint
            // keeps its x, an interior point is boxed in by its two neighbours.
            // Moving the endpoints sideways would leave the curve undefined at
            // one end, and letting interior points swap would break the
            // non-decreasing x the engine's render() requires.
            float x = curve_.points[(size_t) index].x;
            if (index > 0 && index < last)
                x = juce::jlimit (curve_.points[(size_t) index - 1].x,
                                  curve_.points[(size_t) index + 1].x,
                                  phaseForX (where.x));

            curve_.points[(size_t) index].x = x;
            curve_.points[(size_t) index].y = storedForY (where.y);
            commit();
        }

        void bendSegment (int segment, int deltaY)
        {
            // vital's gesture (line_editor.cpp:235-268): the travel is worth a
            // fixed amount of power, and the sign flips for a segment that
            // descends - in stored y, which is the space the power is written in
            // - so that pulling away from the line always bulges it the same way
            // whatever the segment was doing.
            float direction = 1.0f;
            if (segment + 1 < (int) curve_.points.size()
                && curve_.points[(size_t) segment].y < curve_.points[(size_t) segment + 1].y)
                direction = -1.0f;

            const float worth = direction * (float) deltaY / juce::jmax (1.0f, plot_.getHeight());
            float power = curve_.points[(size_t) segment].power
                        + worth * kPowerMouseMultiplier;
            curve_.points[(size_t) segment].power =
                juce::jlimit (-(float) kMaxPointPower, (float) kMaxPointPower, power);
            commit();
        }

        void addPointAt (float x)
        {
            if ((int) curve_.points.size() >= 100)      // LineGenerator::kMaxPoints
                return;

            const float phase = phaseForX (x);
            if (phase <= 0.0f || phase >= 1.0f)
                return;

            // Place the new point on the rendered curve.
            const float output = sampleAt (phase);

            ErraSynthAudioProcessor::ModulationCurvePoint p;
            p.x = phase;
            p.y = 1.0f - output;
            p.power = 0.0f;

            int index = 0;
            while (index < (int) curve_.points.size()
                   && curve_.points[(size_t) index].x <= phase)
                ++index;
            curve_.points.insert (curve_.points.begin() + index, p);
            commit();
        }

        void removePoint (int index)
        {
            if ((int) curve_.points.size() <= 2 || index <= 0
                || index + 1 >= (int) curve_.points.size())
                return;
            curve_.points.erase (curve_.points.begin() + index);
            hoverPoint_ = -1;
            dragPoint_ = -1;
            commit();
        }

        // Push the whole shape back and re-read what the engine made of it.
        // Whole-list writes rather than a partial mutation protocol: the engine
        // renders once at the end of the write, so there is exactly one place
        // that can be wrong, and a refusal leaves the previous curve in place
        // rather than half of the new one.
        void finishDrag()
        {
            dragPoint_ = dragPower_ = -1;
            if (dragGesture_)
            {
                dragGesture_ = false;
                proc_.endUndoGesture();
            }
        }

        void commit()
        {
            if (slot_ <= 0)
                return;

            if (! dragGesture_) proc_.beginUndoGesture();
            const bool ok = proc_.setModulationCurve (slot_, curve_.points, curve_.smooth);
            if (! dragGesture_) proc_.endUndoGesture();
            if (! ok && moddrag::traceEnabled())
                moddrag::trace ("remap      refused  slot " + juce::String (slot_)
                                + "  n " + juce::String ((int) curve_.points.size()));

            // syncFromEngine() only acts when the revision moved, and a refused
            // write does not move it - so the panel is re-read from the engine
            // either way and a bad local shape cannot survive a frame.
            lastRevision_ = -1;
            syncFromEngine();
            repaint();
        }

        void showMenu (juce::Point<int> where)
        {
            const int point = hoverPoint_;
            const bool smooth = curve_.smooth;
            const bool canRemove = point > 0 && point < (int) curve_.points.size() - 1;

            juce::PopupMenu menu;
            if (canRemove)
            {
                menu.addItem (kRemovePoint, "Remove Point");
                menu.addSeparator();
            }
            menu.addItem (kPresetLinear, "Linear");
            menu.addItem (kPresetTriangle, "Triangle");
            menu.addItem (kPresetSquare, "Square");
            menu.addItem (kPresetSin, "Sin");
            menu.addItem (kPresetSawUp, "Saw Up");
            menu.addItem (kPresetSawDown, "Saw Down");
            menu.addSeparator();
            menu.addItem (kSmooth, "Smooth", true, smooth);
            menu.addItem (kFlipH, "Flip Horizontal");
            menu.addItem (kFlipV, "Flip Vertical");
            menu.addSeparator();
            menu.addItem (kReset, "Reset to Linear");

            juce::Component::SafePointer<RemapCurvePanel> safe (this);
            const int slot = slot_;
            osui::menu::showAt (menu, *this,
                                localAreaToGlobal (juce::Rectangle<int> (where.x, where.y, 1, 1))
                                    .getPosition(),
                                [safe, slot, point] (int result)
                                {
                                    if (result == 0 || safe == nullptr || safe->slot_ != slot)
                                        return;
                                    safe->applyMenuChoice (result, point);
                                });
        }

        void applyMenuChoice (int choice, int point)
        {
            if (! alive()) return;
            if (choice == kRemovePoint) { removePoint (point); return; }
            proc_.beginUndoGesture();
            switch (choice)
            {
                case kFlipH:            proc_.flipModulationCurve (slot_, true); break;
                case kFlipV:            proc_.flipModulationCurve (slot_, false); break;
                case kReset:            proc_.resetModulationCurve (slot_); break;
                case kSmooth:
                    curve_.smooth = ! curve_.smooth;
                    proc_.setModulationCurve (slot_, curve_.points, curve_.smooth);
                    break;
                default: break;
            }

            if (choice >= kPresetLinear && choice <= kPresetSawDown)
            {
                static const char* names[] = { "linear", "triangle", "square", "sin",
                                               "saw_up", "saw_down" };
                proc_.setModulationCurvePreset (slot_, names[choice - kPresetLinear]);
            }

            // The engine owns the shape after a shape operation, so the points
            // are re-read rather than kept: a flip or a preset rewrites every
            // point and a local copy would be a second, wrong answer.
            proc_.endUndoGesture();
            lastRevision_ = -1;
            syncFromEngine();
            repaint();
        }

        // One line per revision, so a screenshot can be checked against what the
        // engine holds without a second probe. The sample values are printed at
        // the points' own x, which is the check that matters: the handle drawn
        // at (x, 1 - y) and the engine's rendered curve at x have to agree.
        void traceState()
        {
            if (! moddrag::traceEnabled() || ! isShowing())
                return;

            juce::String line = "remap      slot " + juce::String (slot_)
                              + "  linear " + juce::String (curve_.linear ? 1 : 0)
                              + "  smooth " + juce::String (curve_.smooth ? 1 : 0)
                              + "  rev " + juce::String (curve_.revision)
                              + "  n " + juce::String ((int) curve_.points.size())
                              + "  plot " + juce::String ((int) plot_.getX()) + " "
                              + juce::String ((int) plot_.getY()) + " "
                              + juce::String ((int) plot_.getWidth()) + " "
                              + juce::String ((int) plot_.getHeight());

            for (const auto& p : curve_.points)
                line += "  pt " + juce::String (p.x, 3) + ":" + juce::String (p.y, 3)
                      + ":" + juce::String (p.power, 2)
                      + "@" + juce::String (yForStored (p.y), 1);

            for (int i = 0; i < 5; ++i)
            {
                const float phase = (float) i / 4.0f;
                line += "  s" + juce::String (phase, 2) + "=" + juce::String (sampleAt (phase), 4);
            }

            if (auto* top = getTopLevelComponent())
                line += "  panel " + getScreenBounds().toString()
                      + "  screen " + top->getScreenBounds().toString();

            moddrag::trace (line);
        }

        ErraSynthAudioProcessor& proc_;
        int slot_ = 0;
        ErraSynthAudioProcessor::ModulationCurve curve_;
        std::vector<float> samples_;
        int lastRevision_ = -1;
        int hoverPoint_ = -1;
        int hoverPower_ = -1;
        bool dragGesture_ = false;
        int dragPoint_ = -1;
        int dragPower_ = -1;
        juce::Point<int> lastMouse_;
        juce::TextButton close_ { "CLOSE" };
        juce::Rectangle<float> plot_;
        juce::Rectangle<int> hint_;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RemapCurvePanel)
    };
}
