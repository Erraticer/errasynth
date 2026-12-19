#pragma once
#include "WaveChainEdit.h"
#include "ErraSynthTheme.h"
#include "phase_modifier.h"
#include "frequency_filter_modifier.h"
#include "wave_window_modifier.h"
#include "wave_warp_modifier.h"

namespace osui::wavechain
{
    class ModifierPanel final : public juce::Component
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
            for (int i = 0; i < 2; ++i)
            {
                auto& s = sliders_[i];
                s.setComponentID ("value" + juce::String (i));
                s.setSliderStyle (juce::Slider::LinearHorizontal);
                s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 22);
                s.setScrollWheelEnabled (false);
                s.setColour (juce::Slider::thumbColourId, kAccentOsc.tip);
                s.setColour (juce::Slider::trackColourId, kAccentOsc.base);
                s.setColour (juce::Slider::textBoxOutlineColourId, kWidgetBg);
                s.onDragStart = [this, i] {
                    if (auto* w = creator())
                    {
                        before_ = w->stateToJson();
                        dragging_ = i;
                    }
                };
                s.onDragEnd = [this, i] {
                    if (dragging_ != i) return;
                    dragging_ = -1;
                    auto* w = creator();
                    if (w && w->stateToJson() == before_) change (i);
                    else onEdited();
                    before_ = nullptr;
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
                    s.setRange (f.low, f.high, 0.001);
                    s.setValue (data[f.key].get<double>() * f.scale, juce::dontSendNotification);
                    values_[i] = s.getValue();
                }
                modes_[i].setVisible (false);
            }
            options (*c, -1);
            setVisible (true);
            resized();
            repaint();
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (6, 0).withTrimmedTop (22).withHeight (28);
            for (int i = 1; i >= 0; --i)
                if (modes_[i].isVisible()) modes_[i].setBounds (r.removeFromRight (146).reduced (5, 2));
            if (sliders_[1].isVisible()) sliders_[1].setBounds (r.removeFromRight (r.getWidth() / 2).reduced (9, 0));
            sliders_[0].setBounds (r.reduced (9, 0));
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (kHeadingText);
            g.setFont (labelFont (10.5f));
            for (auto& s : sliders_)
                if (s.isVisible()) g.drawText (s.getName() + "  /  EDIT FRAME " + juce::String (position_ + 1),
                    s.getX() + 6, 4, s.getWidth(), 18, juce::Justification::centredLeft);
            if (modes_[0].isVisible())
                g.drawText ("ALL KEYS", modes_[0].getX(), 4, getWidth() - modes_[0].getX(), 18,
                            juce::Justification::centredLeft);
        }

    private:
        WavetableCreator* creator() { return owner_.engine().getWavetableCreator (osc_); }

        void change (int index)
        {
            auto* w = creator();
            if (! w || ! allowed (*w, target_, presetFirst)) return onEdited();
            auto* c = w->getGroup (target_.group)->getComponent (target_.component);
            if (type_ != c->getType() || c->getFrameAt (target_.key)->position() != position_) return onEdited();
            if (index < 2 && sliders_[index].getValue() == values_[index]) return;
            errasynth_control::editWave (owner_, *w, [&] {
                if (index >= 2) options (*c, index - 2);
                else
                {
                    auto* key = c->getFrameAt (target_.key);
                    auto data = key->stateToJson();
                    auto& f = field (type_, index);
                    float value = float (sliders_[index].getValue() / f.scale);
                    if (type_ == Factory::kWaveWindow)
                        value = index ? std::max (value, data["left_position"].get<float>())
                                      : std::min (value, data["right_position"].get<float>());
                    data[f.key] = value;
                    key->jsonToState (data);
                }
                w->render();
            });
            onEdited();
        }

        void options (WavetableComponent& c, int clicked)
        {
            auto show = [this] (int i, const char* text) {
                modes_[i].setButtonText (text);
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
