#pragma once

#include "PluginProcessor.h"
#include "wasm_module_chain.h"
#include "ErraSynthTheme.h"
#include "TideVisualData.h"
#include "TideTelemetry.h"
#include "TidefoldDisplay.h"
#include "TideTeethDisplay.h"

namespace osui
{
    // A native display owns only the readouts. ModuleCard keeps its usual
    // SlotKnobs and ShapeChips, including their gestures and routing.
    class TidePanel final : public juce::Component, private juce::Timer
    {
    public:
        static std::unique_ptr<TidePanel> create (ErraSynthAudioProcessor& proc,
                                                  errasynth::UserModuleHost& host,
                                                  const juce::var& panel)
        {
            if (! panel.isObject() || ! panel["version"].isInt() || (int) panel["version"] != 1)
                return {};
            const auto style = panel["style"].toString();
            const bool dyn = style == "dynamics3" && host.info().name == "Tidefold";
            if (! dyn && ! (style == "combSpectrum" && host.info().name == "tide_teeth"))
                return {};

            auto display = std::unique_ptr<TidePanel> (new TidePanel (proc, host, dyn));
            if (! display->bind (host, panel["canvas"], style))
                return {};
            display->bands_.hasBands = dyn; // Retain the input scale even before the first timer tick.
            display->readControls (host);
            display->setInterceptsMouseClicks (false, false);
            display->startTimerHz (30);
            return display;
        }

        ~TidePanel() override { stopTimer(); }

        juce::String caption (const juce::String& name) const
        {
            if (name == "mix") return "Mix";
            if (name == "spacing") return "Gap (Hz)";
            if (name == "return") return "Feedback";
            if (name == "sweep") return "Sweep";
            return name;
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope section (*this);
            const bool dark = juce::Colour (kPageBg).getPerceivedBrightness() < 0.5f;
            const auto r = getLocalBounds().toFloat();
            if (dynamics_)
                errasynth::moduleviz::paintTidefold (g, r, bands_, dark, kAccentMatrix.base);
            else
                errasynth::moduleviz::paintTideTeeth (g, r, comb_, dark, kAccentMatrix.base);
        }

    private:
        TidePanel (ErraSynthAudioProcessor& proc, errasynth::UserModuleHost& host, bool dyn)
            : proc_ (proc), identity_ (&host), id_ (host.id()), dynamics_ (dyn) {}

        // Reject the entire extension before reserving a single slot. Never
        // hide a working legacy control in response to a partial sidecar.
        bool bind (errasynth::UserModuleHost& host, const juce::var& canvas,
                   const juce::String& style)
        {
            const auto& items = canvas["items"];
            const auto& hidden = canvas["hidden"];
            if (! canvas["rows"].isInt() || (int) canvas["rows"] != 4
                || ! items.isArray() || items.size() != (dynamics_ ? 9 : 7))
                return false;

            juce::StringArray params = dynamics_
                ? juce::StringArray { "Depth", "Time", "Input", "Output", "Up", "Down", "mix" }
                : juce::StringArray { "spacing", "sweep", "return", "mix" };
            juce::StringArray chips = dynamics_ ? juce::StringArray { "bypass" }
                                               : juce::StringArray { "beat", "curve" };
            if (host.numParameters() != (dynamics_ ? 8 : 7)
                || (dynamics_ ? ! hidden.isVoid() && (! hidden.isArray() || hidden.size() != 0)
                              : ! hidden.isArray() || hidden.size() != 1
                                 || hidden[0].toString() != "tempo" || host.findParameter ("tempo") < 0))
                return false;

            const juce::StringArray meters = dynamics_
                ? juce::StringArray { "High Up", "High Dn", "Mid Up", "Mid Dn", "Low Up", "Low Dn" }
                : juce::StringArray { "sweep_pos" };
            if (host.meters().size() != (size_t) meters.size())
                return false;
            for (int i = 0; i < meters.size(); ++i)
                if ((meters_[(size_t) i] = host.findMeter (meters[i].toStdString())) < 0)
                    return false;

            bool hasPlot = false;
            std::vector<juce::Rectangle<float>> placed;
            for (const auto& item : *items.getArray())
            {
                const auto& rect = item["rect"];
                if (! rect.isArray() || rect.size() != 4)
                    return false;
                for (const auto& n : *rect.getArray())
                    if ((! n.isInt() && ! n.isDouble()) || ! std::isfinite ((double) n))
                        return false;
                const juce::Rectangle<float> r ((float) (double) rect[0], (float) (double) rect[1],
                                                 (float) (double) rect[2], (float) (double) rect[3]);
                if (r.getX() < 0 || r.getY() < 0 || r.getRight() > 1.0001f || r.getBottom() > 1.0001f
                    || r.getWidth() < 0.1f || r.getHeight() < 0.1f)
                    return false;
                for (auto other : placed)
                    if (other.intersects (r.reduced (0.0001f)))
                        return false;
                placed.push_back (r);

                if ((int) item.hasProperty ("viz") + (int) item.hasProperty ("param")
                     + (int) item.hasProperty ("chips") != 1)
                    return false;
                for (const auto* key : { "keys", "range", "eq", "knobs", "image", "owns", "icons" })
                    if (item.hasProperty (key)) return false;
                if (item.hasProperty ("viz"))
                {
                    if (hasPlot || item["viz"].toString() != (dynamics_ ? "Depth" : "spacing")
                        || item["style"].toString() != style || r.getHeight() < 0.45f || r.getWidth() < 0.55f)
                        return false;
                    hasPlot = true;
                    continue;
                }

                const bool chip = item.hasProperty ("chips");
                auto& names = chip ? chips : params;
                const auto name = item[chip ? "chips" : "param"].toString();
                const int index = host.findParameter (name.toStdString());
                if (index < 0 || ! names.contains (name))
                    return false;
                names.removeString (name);
                if (chip)
                {
                    const int count = dynamics_ ? 2 : (name == "beat" ? 5 : 3);
                    const auto& p = host.parameterInfo (index);
                    const auto& labels = item["labels"];
                    if (p.min != 0 || p.step != 1 || p.max != count - 1
                        || ! labels.isArray() || labels.size() != count)
                        return false;
                    for (const auto& label : *labels.getArray())
                        if (! label.isString() || label.toString().trim().isEmpty())
                            return false;
                }
                else if (r.getHeight() < 0.22f)
                    return false;
            }

            mix_ = host.findParameter ("mix");
            if (dynamics_)
                bypass_ = host.findParameter ("bypass");
            else
            {
                spacing_ = host.findParameter ("spacing");
                sweep_ = host.findParameter ("sweep");
                feedback_ = host.findParameter ("return");
            }
            return hasPlot && params.isEmpty() && chips.isEmpty();
        }

        void readControls (const errasynth::UserModuleHost& host)
        {
            if (dynamics_)
            {
                bands_.mix = host.pendingValue (mix_);
                bands_.bypass = host.pendingValue (bypass_) >= 0.5f;
                for (size_t i = 0; i < 3; ++i)
                {
                    // meterValue is normalised. The renderer expects native dB.
                    bands_.upDb[i] = host.meterReadout (meters_[2 * i]);
                    bands_.downDb[i] = host.meterReadout (meters_[2 * i + 1]);
                }
            }
            else
            {
                comb_.mix = host.pendingValue (mix_);
                comb_.spacingHz = host.pendingValue (spacing_);
                comb_.sweep = host.pendingValue (sweep_);
                comb_.feedback = host.pendingValue (feedback_);
                comb_.sweepPos = host.meterReadout (meters_[0]);
            }
        }

        void timerCallback() override
        {
            if (! isShowing() || ! isEnabled() || getLocalBounds().isEmpty())
                return;
            if (auto* view = findParentComponentOfClass<juce::Viewport>())
                if (! view->getLocalBounds().intersects (view->getLocalArea (this, getLocalBounds())))
                    return;

            bool live = false;
            if (auto* chain = proc_.getUserModuleChain())
                chain->visitOwnedModules ([&] (errasynth::UserModuleHost& host)
                {
                    if (&host != identity_ || host.id() != id_ || host.isRemoveRequested())
                        return;
                    readControls (host);
                    if (dynamics_)
                        telemetry_.update (host, bands_);
                    else
                        telemetry_.update (host, comb_);
                    live = true;
                });
            if (live)
                repaint();
        }

        ErraSynthAudioProcessor& proc_;
        const errasynth::UserModuleHost* const identity_; // compare only, never dereference
        const int id_;
        const bool dynamics_;
        int mix_ = -1, bypass_ = -1, spacing_ = -1, sweep_ = -1, feedback_ = -1;
        std::array<int, 6> meters_ {};
        errasynth::moduleviz::TideTelemetry telemetry_;
        errasynth::moduleviz::DynamicsFrame bands_;
        errasynth::moduleviz::CombFrame comb_;
    };
}
