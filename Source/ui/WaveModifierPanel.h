#pragma once
#include "WaveChainEdit.h"
#include "ErraSynthTheme.h"
#include "phase_modifier.h"
#include "frequency_filter_modifier.h"
#include "wave_window_modifier.h"
#include "wave_warp_modifier.h"

namespace osui::wavechain
{
    class ModifierPanel final : public juce::Component, public juce::SettableTooltipClient
    {
        struct Field { const char* name; const char* key; double low, high, scale = 1; };
        static const Field& field (int type, int i)
        {
            static const Field fields[][2] = {
                { {"Phase (deg)", "phase", -360, 360, 180 / juce::MathConstants<double>::pi}, {"Mix", "mix", 0, 1} },
                { {"Left edge", "left_position", 0, 1}, {"Right edge", "right_position", 0, 1} },
                { {"Cutoff (log2 bin)", "cutoff", 0, 10}, {"Shape", "shape", 0, 1} },
                { {"Rise", "up_run_rise", 0, 1}, {"Fall", "down_run_rise", 0, 1} },
                { {"Fold gain", "fold_boost", 1, 32}, {} },
                { {"Horizontal", "horizontal_power", -20, 20}, {"Vertical", "vertical_power", -20, 20} }
            };
            return fields[type - Factory::kBeginModifierTypes][i];
        }

    public:
        ModifierPanel (ErraSynthAudioProcessor& owner, int osc) : owner_ (owner), osc_ (osc)
        {
            setComponentID ("modifier");
            setTooltip ("Gray shows the input to this stage. Color shows its output at the editing key, before group mixing and normalization.");
            for (int i = 0; i < 2; ++i)
            {
                auto& s = sliders_[i];
                s.setComponentID ("value" + juce::String (i));
                s.setSliderStyle (juce::Slider::LinearHorizontal);
                s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 22);
                s.setScrollWheelEnabled (false);
                s.setColour (juce::Slider::backgroundColourId, kBodyText.withAlpha (0.18f));
                s.setColour (juce::Slider::thumbColourId, kAccentOsc.tip);
                s.setColour (juce::Slider::trackColourId, kAccentOsc.base);
                s.setColour (juce::Slider::textBoxOutlineColourId, kWidgetBg);
                s.onValueChange = [this, i] {
                    if (dragging_ == i) updatePreview();
                };
                s.onDragStart = [this, i] {
                    if (auto* w = creator())
                    {
                        before_ = w->stateToJson();
                        dragging_ = i;
                        repaint();
                    }
                };
                s.onDragEnd = [this, i] {
                    if (dragging_ != i) return;
                    dragging_ = -1;
                    auto* w = creator();
                    if (w && w->stateToJson() == before_) change (i);
                    else onEdited();
                    before_ = nullptr;
                    repaint();
                };
                addChildComponent (s);
                auto& b = modes_[i];
                b.setComponentID ("mode" + juce::String (i));
                b.setColour (juce::TextButton::buttonColourId, kWidgetBg);
                b.setColour (juce::TextButton::textColourOffId, kHeadingText);
                b.onClick = [this, i] { if (dragging_ < 0) change (2 + i); };
                addChildComponent (b);
            }
        }

        std::function<void()> onEdited;

        void sync (int group, int component, int frame, bool dirty)
        {
            if (group != target_.group || component != target_.component) dragging_ = -1;
            if (dragging_ >= 0) return; // Hold the original key even if an LFO moves playback.
            Target next { group, component, 0 };
            auto* w = creator();
            if (! w || ! allowed (*w, next, presetFirst)) { setVisible (false); return; }
            auto* c = w->getGroup (group)->getComponent (component);
            int distance = INT_MAX;
            for (int k = 0; k < c->numFrames(); ++k)
            {
                const int d = std::abs (frame - c->getFrameAt (k)->position());
                if (d < distance) { distance = d; next.key = k; }
            }
            if (! dirty && isVisible() && target_.group == group && target_.component == component
                && target_.key == next.key && type_ == c->getType()) return;
            const bool rebuild = dirty || ! isVisible() || target_.group != group
                || target_.component != component || type_ != c->getType();
            target_ = next;
            type_ = c->getType();
            auto* key = c->getFrameAt (next.key);
            position_ = key->position();
            auto data = key->stateToJson();
            for (int i = 0; i < 2; ++i)
            {
                auto& f = field (type_, i);
                auto& s = sliders_[i];
                s.setVisible (f.key != nullptr);
                if (f.key)
                {
                    s.setName (f.name);
                    s.setTooltip (type_ == Factory::kFrequencyFilter && i == 0
                        ? juce::String ("Cutoff in log2 bins. A value of 3 targets harmonic 8. Release to apply.")
                        : juce::String (f.name) + " at frame " + juce::String (position_ + 1)
                            + ". Drag or type a value. Release to apply.");
                    s.setRange (f.low, f.high, 0.001);
                    s.setValue (data[f.key].get<double>() * f.scale, juce::dontSendNotification);
                    values_[i] = s.getValue();
                }
                modes_[i].setVisible (false);
            }
            options (*c, -1);
            if (rebuild) preparePreview (*w->getGroup (group));
            if (stage_)
            {
                input_ = std::make_unique<vital::WaveFrame>();
                upstream_->render (input_.get(), (float) position_);
                updatePreview();
            }
            setVisible (true);
            resized();
            repaint();
        }

        int editingFrame() const { return position_ + 1; }

        void resized() override
        {
            auto r = getLocalBounds().reduced (4, 0);
            graph_ = r.removeFromLeft (stage_ ? (getWidth() < 700 ? 104 : 158) : 0).reduced (1, 6);
            r = r.withTrimmedTop (25).withHeight (30);
            const int width = getWidth() < 700 ? 94 : 132;
            for (int i = 1; i >= 0; --i)
                if (modes_[i].isVisible()) modes_[i].setBounds (r.removeFromRight (width).reduced (3, 1));
            if (sliders_[1].isVisible()) sliders_[1].setBounds (r.removeFromRight (r.getWidth() / 2).reduced (5, 0));
            sliders_[0].setBounds (r.reduced (5, 0));
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (kHeadingText);
            g.setFont (valueFont (11.5f));
            for (auto& s : sliders_)
                if (s.isVisible())
                {
                    auto label = s.getName();
                    if (type_ == Factory::kFrequencyFilter && &s == &sliders_[0])
                        label = "Cutoff (log2)   H" + juce::String (std::exp2 (s.getValue()), 1);
                    g.drawText (label, s.getX() + 5, 5, s.getWidth() - 5, 19, juce::Justification::centredLeft);
                }
            if (modes_[0].isVisible())
            {
                g.setColour (kBodyText);
                g.setFont (labelFont (11.0f));
                g.drawText ("ALL KEYS", modes_[0].getX(), 5, getWidth() - modes_[0].getX(), 19,
                            juce::Justification::centredLeft);
            }
            if (! stage_ || graph_.getWidth() < 12) return;
            g.setColour (kPlotBg);
            g.fillRoundedRectangle (graph_.toFloat(), 3);
            auto area = graph_.reduced (5, 3);
            auto title = area.removeFromTop (14);
            g.setFont (labelFont (10.5f));
            g.setColour (kBodyText);
            g.drawText ("IN", title, juce::Justification::centredLeft);
            g.setColour (kAccentOsc.base);
            g.drawText (dragging_ >= 0 ? "PREVIEW" : "OUT", title, juce::Justification::centredRight);
            const float centre = area.getCentreY();
            g.setColour (kBody.withAlpha (0.32f));
            g.drawHorizontalLine ((int) centre, (float) area.getX(), (float) area.getRight());
            const int n = vital::WaveFrame::kWaveformSize;
            float peak = 0.001f;
            for (int i = 0; i < n; ++i)
                peak = juce::jmax (peak, std::abs (input_->time_domain[i]), std::abs (output_.time_domain[i]));
            auto trace = [&] (const float* samples, juce::Colour colour, float thickness)
            {
                juce::Path path;
                const int steps = area.getWidth() * 2;
                for (int j = 0; j < steps; ++j)
                {
                    const float x = area.getX() + j * 0.5f;
                    const float v = samples[j * (n - 1) / (steps - 1)] / peak;
                    const float y = centre - (std::isfinite (v) ? v : 0.0f) * (area.getHeight() * 0.46f);
                    if (j == 0) path.startNewSubPath (x, y);
                    else path.lineTo (x, y);
                }
                g.setColour (colour);
                g.strokePath (path, juce::PathStrokeType (thickness, juce::PathStrokeType::curved));
            };
            trace (input_->time_domain, kBodyText.withAlpha (0.54f), 1.0f);
            trace (output_.time_domain, kAccentOsc.base, 1.6f);
        }

    private:
        // Keep transient rendering off the live creator. Cache the upstream
        // components across frame changes and render only this stage on drag.
        void preparePreview (WavetableGroup& group)
        {
            stage_.reset();
            upstream_.reset();
            input_.reset();
            const auto source = group.getComponent (0)->getType();
            if (source != Factory::kWaveSource && source != Factory::kLineSource) return;
            upstream_ = std::make_unique<WavetableGroup>();
            for (int i = 0; i <= target_.component; ++i)
            {
                auto* c = group.getComponent (i);
                std::unique_ptr<WavetableComponent> copy (Factory::createComponent (c->getType()));
                if (! copy) return;
                copy->jsonToState (c->stateToJson());
                if (i == target_.component) stage_ = std::move (copy);
                else upstream_->addComponent (copy.release());
            }
            upstream_->prerender();
        }

        void writeField (WavetableComponent& c, int index)
        {
            auto* key = c.getFrameAt (target_.key);
            auto data = key->stateToJson();
            auto& f = field (type_, index);
            float value = float (sliders_[index].getValue() / f.scale);
            if (type_ == Factory::kWaveWindow)
                value = index ? std::max (value, data["left_position"].get<float>())
                              : std::min (value, data["right_position"].get<float>());
            data[f.key] = value;
            key->jsonToState (data);
        }

        void updatePreview()
        {
            if (stage_)
            {
                if (dragging_ >= 0) writeField (*stage_, dragging_);
                output_.copy (input_.get());
                output_.index = position_;
                stage_->render (&output_, (float) position_);
            }
            repaint();
        }

        juce::Rectangle<int> graph_;
        std::unique_ptr<WavetableGroup> upstream_;
        std::unique_ptr<WavetableComponent> stage_;
        std::unique_ptr<vital::WaveFrame> input_;
        vital::WaveFrame output_;

        WavetableCreator* creator() { return owner_.engine().getWavetableCreator (osc_); }

        void change (int index)
        {
            auto* w = creator();
            if (! w || ! allowed (*w, target_, presetFirst)) return onEdited();
            auto* c = w->getGroup (target_.group)->getComponent (target_.component);
            if (type_ != c->getType() || c->getFrameAt (target_.key)->position() != position_) return onEdited();
            if (index < 2 && sliders_[index].getValue() == values_[index])
            {
                if (stage_) writeField (*stage_, index);
                updatePreview();
                return;
            }
            errasynth_control::editWave (owner_, *w, [&] {
                if (index >= 2) options (*c, index - 2);
                else writeField (*c, index);
                w->render();
            });
            onEdited();
        }

        void options (WavetableComponent& c, int clicked)
        {
            auto show = [this] (int i, const char* text) {
                modes_[i].setButtonText (text);
                modes_[i].setTooltip (juce::String (text) + ". Click to cycle this setting for all keys in this modifier.");
                modes_[i].setVisible (true);
            };
            if (type_ == Factory::kPhaseModifier)
            {
                auto& m = static_cast<PhaseModifier&> (c);
                const char* names[] = { "Normal", "Even / Odd", "Harmonic", "Harmonic E/O", "Clear" };
                if (clicked == 0) m.setPhaseStyle (PhaseModifier::PhaseStyle ((m.getPhaseStyle() + 1) % 5));
                show (0, names[juce::jlimit (0, 4, int (m.getPhaseStyle()))]);
            }
            if (type_ == Factory::kWaveWindow)
            {
                auto& m = static_cast<WaveWindowModifier&> (c);
                const char* names[] = { "Cosine", "Half sine", "Linear", "Square", "Wiggle" };
                if (clicked == 0) m.setWindowShape (WaveWindowModifier::WindowShape ((m.getWindowShape() + 1) % 5));
                show (0, names[juce::jlimit (0, 4, int (m.getWindowShape()))]);
            }
            if (type_ == Factory::kFrequencyFilter)
            {
                auto& m = static_cast<FrequencyFilterModifier&> (c);
                const char* names[] = { "Low pass", "Band pass", "High pass", "Comb" };
                if (clicked == 0) m.setStyle (FrequencyFilterModifier::FilterStyle ((m.getStyle() + 1) % 4));
                if (clicked == 1) m.setNormalize (! m.getNormalize());
                show (0, names[juce::jlimit (0, 3, int (m.getStyle()))]);
                show (1, m.getNormalize() ? "Normalize on" : "Normalize off");
            }
            if (type_ == Factory::kWaveWarp)
            {
                auto& m = static_cast<WaveWarpModifier&> (c);
                if (clicked == 0) m.setHorizontalAsymmetric (! m.getHorizontalAsymmetric());
                if (clicked == 1) m.setVerticalAsymmetric (! m.getVerticalAsymmetric());
                show (0, m.getHorizontalAsymmetric() ? "H asymmetric" : "H symmetric");
                show (1, m.getVerticalAsymmetric() ? "V asymmetric" : "V symmetric");
            }
        }

        ErraSynthAudioProcessor& owner_;
        int osc_;
        Target target_ {-1, -1, -1};
        int type_ = -1, position_ = 0, dragging_ = -1;
        double values_[2] {};
        json before_;
        juce::Slider sliders_[2];
        juce::TextButton modes_[2];
    };
}
