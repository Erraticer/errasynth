#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "PluginProcessor.h"
#include "ControlCells.h"
#include "PanelLayouts.h"
#include "SerumTables.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "Visualisers.h"   // FilterResponseView: the curve the F.FX band draws

// ============================================================================
//  The FX pedalboard.
//
//  One train of ten pedals in the engine's real chain order. Every pedal
//  carries its own controls, all of them inside a recessed face: the picture
//  of what the effect does to the sound, and the one parameter worth reaching
//  without selecting the pedal first - its mix. No pedal opens - the strip
//  gives all ten the same width, so there is nothing to open into, and a board
//  is read across rather than unfolded. Choosing one does not expand it
//  either: selection hands that pedal's *whole* Layout to the band underneath,
//  and the pedal keeps the same two things it showed before. Nothing is hidden
//  behind a second panel: what a pedal does is written on the pedal, and the
//  parameters you tune once it is yours are one glance below it.
//
//  Dragging a pedal onto another slot really reorders the signal chain: the
//  engine already holds the chain order as the single parameter
//  "effect_chain_order" (a Lehmer code over the ten effects, see
//  serum_tables and vital's ReorderableEffectChain), so a drag just writes a
//  new code through setControlValue() like any other control.
//
//  Every pedal is edited here. FILTER FX used to be the exception - a narrow,
//  undraggable signpost whose controls lived on the OSC page - which made the
//  one effect you could not edit on the effects page. It has its layout now
//  and behaves like the other nine: select it, drag it, turn its knobs.
//
//  The order codec below mirrors vital::utils::encodeOrderToFloat /
//  decodeFloatToOrder exactly; the import path (FxpVitalFx) writes codes the
//  engine decodes with those, so this side has to agree to the bit.
// ============================================================================
namespace osui
{
namespace fxpedals
{
    inline int chainEffectIndex (const std::string& vitalName)
    {
        for (int i = 0; i < serum_tables::kNumVitalEffects; ++i)
            if (vitalName == serum_tables::kVitalEffects[i])
                return i;
        return -1;
    }

    inline float encodeChainOrder (const int* order, int size)
    {
        unsigned int code = 0;
        for (int i = 1; i < size; ++i)
        {
            int greater = 0;
            for (int j = 0; j < i; ++j)
                greater += order[i] < order[j] ? 1 : 0;
            code = code * (unsigned int) (i + 1) + (unsigned int) greater;
        }
        return (float) code;
    }

    inline void decodeChainOrder (int* order, float code, int size)
    {
        int c = (int) code;
        for (int i = 0; i < size; ++i)
            order[i] = i;
        for (int i = 0; i < size; ++i)
        {
            int remaining = size - i;
            int index = remaining - 1;
            int inversions = c % remaining;
            c /= remaining;
            int placement = order[index - inversions];
            for (int j = index - inversions; j < index; ++j)
                order[j] = order[j + 1];
            order[index] = placement;
        }
    }

    // Which picture a pedal brings into the detail band, if any. A picture is
    // for a pedal whose subject is a shape rather than a row of numbers: its
    // knobs are the whole of it otherwise. Three kinds are the ways vital draws
    // one under an editor of its own - an idealised filter section, a stack of
    // bands summed into one line, and a shaper's transfer curve; three more are
    // the same curve-of-a-shape idea applied to feedback - the comb a flanger
    // makes, the notches a phaser makes, and the stone circle a chorus makes;
    // the compressor's own editor is three of the same curve down a narrow
    // rectangle; and the frequency shifter's subject is not a curve at all but
    // a *pair* of offsets, which is what it gets.
    enum class PedalView
    {
        none,
        response,   // FilterResponseView: the shape a filter section makes
        sections,   // FxSectionStackView: an EQ's three bands
        // FxDelayView: the timeline - a tap per delay line, a stem per repeat,
        // and the tail they make. It used to borrow the band picture, which
        // drew the one-pole filter inside its feedback path: a picture of the
        // tone on the way into the repeats, with every time and the style
        // invisible.
        delay,
        // FxReverbView: the decay envelope with the network's echoes standing on
        // it. It used to borrow `sections` and draw the two shelf filters, which
        // is a picture of the filter on the way in rather than of the reverb -
        // see the view's own comment for what that cost.
        reverb,
        shape,      // FxDistortionView: what a distortion does to a wave
        compressor, // FxCompressorView: what each of the three bands does to a level
        comb,       // FxCombView: the comb a flanger's feedback makes
        phaser,     // FxPhaserView: the all-pass notches a phaser's feedback makes
        // FxShiftView: the two channels' shift offsets. Not a stereo *spread*:
        // see the comment on the view itself - `width` pulls one channel from
        // +shift through zero to -shift, so at width 0.5 the two channels agree.
        shift,
        // FxChorusView: eight read heads on a ring of floor. It used to borrow
        // the band picture, which drew the one-pole filter inside the chorus's
        // feedback path - and `chorus_spread` is that filter's band *half
        // width* (spread * 8 octaves, delay.h:35-37), neither a stereo quantity
        // nor the width of the chorus. See the view's own comment.
        chorus
    };

    struct PedalSpec
    {
        const char* title;
        const char* vitalName;
        const char* prefix;
        Accent accent;
        Layout (*layout)();
        // The one control an unselected pedal still shows, beside its picture:
        // the mix. A single name rather than a list because the well only has
        // room for one - and because the mix is the only parameter on this page
        // whose value is a question asked *before* the pedal is yours ("do I
        // want to hear this at all"), which is the test for earning a place on
        // the face. The other 3-18 are what the detail band is for.
        //
        // Spelled per effect rather than derived: nine of the ten call it
        // `_mix` or `_dry_wet`. A null here does not mean "no bar" - every pedal
        // has a bar - it means the bar is *fixed*, which is the equalizer's
        // case: it has no such parameter at all, its three gains are its mix,
        // and it gets a bar reading 100% so that its face is cut like the other
        // nine. See FxMixBar's second constructor.
        const char* mix;
        // The pedal whose subject is a shape rather than a row of numbers says
        // which picture to build and the filter suffix it is drawn from, and the
        // detail band gives it a rectangle beside the grid. `none` on the rest:
        // a curve needs something to be a curve *of*.
        PedalView view = PedalView::none;
        const char* viewPrefix = nullptr;
        // The parameter the picture's vertical axis means, as the **suffix** the
        // views append to `viewPrefix` - `"resonance"` under `"filter_fx_"`, a
        // delay's `"spread"` under its `"delay_filter_"`. Named here rather than
        // assumed because the same picture stands behind different pairs. A full
        // parameter name here reads back as a constant and takes no writes: the
        // composed name is one the engine has never heard of.
        //
        // Unused by `sections`, `shape` and `compressor`: a stack names all of
        // its bands itself, a transfer curve's axes are the wave rather than two
        // parameters, and a compressor's are input and output level - so none of
        // the three has a suffix to take.
        const char* viewSuffix = nullptr;
    };

    //  Which pedals put their group names on the detail band.
    //
    //  Nobody, since 2026-11-18. The compressor was the only name on this list,
    //  and it had been paying for the header without ever getting one drawn:
    //  the header is filled in by the grid branch of FxDetail::resized, and the
    //  compressor's grid lives behind the drawer tab, whose branch returns
    //  before that walk. So `header_` was an 11px strip of nothing at the top of
    //  the band, and every drawer cell paid for it - (131 - 11 - 4) / 2 = 58
    //  instead of 63.
    //
    //  Measured on the band, drawer open: cells 58 tall with the header on, 63
    //  with it off, and the compressor's captions are unchanged either way
    //  because shortenCaptions only ever fires on a group whose cells share
    //  their first word - and this pedal's two groups are ENABLED / ATTACK /
    //  RELEASE and LOW GAIN / BAND GAIN / HIGH GAIN, which share none.
    //
    //  The mechanism is left in place (headers_, shortenCaptions, the paint
    //  walk) because it is the answer for a pedal whose captions really do
    //  repeat a group word - the four-band compressor this was written for is
    //  gone, not forgotten. Turning it on again is this one line.
    inline bool bandShowsGroupHeaders (const std::string& vitalName)
    {
        (void) vitalName;
        return false;
    }

    //  How many rows the band's grid uses. Two is the page's default; the
    //  compressor asks for one because its grid is six cells where it used to
    //  be eighteen, and a single row is the only arrangement in which six cells
    //  still buy the picture its 426px instead of letting the grid stretch into
    //  islands. Same table-over-rule as bandShowsGroupHeaders, for the same
    //  reason: the trade is worth making on exactly one pedal.
    inline int bandRows (const std::string& vitalName)
    {
        return vitalName == "compressor" ? 1 : 2;
    }

    //  ...and how wide its cells are allowed to be, for the same reason: a dial
    //  is capped by the row (61px), so 96px cells are air on both sides of it -
    //  air the compressor's picture can use. The other nine keep the page's cap,
    //  which is what stops a four-cell pedal from reading as islands.
    inline int bandCellMaxW (const std::string& vitalName)
    {
        return vitalName == "compressor" ? 80 : 96;
    }

    //  The pilot layout: one row of readout chips along the bottom of the band
    //  and the picture above it at the band's full width, instead of two rows of
    //  dials beside a picture that gets whatever width they leave.
    //
    //  Only the equalizer, for now, and deliberately so: it is the worst case -
    //  twelve parameters, the most of any pedal, and the picture that loses the
    //  most to them today (386 of 729). If the shape holds here it holds on the
    //  nine others, which have 6-11 cells.
    //
    //  Opt out with ERRA_FX_CHIPS=0, which is how the before/after screenshots
    //  are taken from one build rather than two.
    //  Which pedal turns its grid into one row of chips. The pilot's layout is
    //  kept behind a flag rather than deleted: it is the shape to compare the
    //  drawer against, and `ERRA_FX_CHIPS=1` is how a screenshot is taken of it.
    inline bool bandUsesChips (const std::string& vitalName)
    {
        static const bool enabled =
            juce::SystemStats::getEnvironmentVariable ("ERRA_FX_CHIPS", "0") == "1";
        return enabled && vitalName == "eq";
    }

    //  Which pedal hides its grid behind a drawer until asked. All ten, since
    //  2026-11-15.
    //
    //  The pilot was the EQ - twelve parameters, the most of any pedal, and the
    //  picture that lost the most to them (386 of 729) - and it stayed the only
    //  one until the shape had been lived in long enough to answer the two
    //  questions the other nine were waiting on: does a picture at full width
    //  read as an interface rather than as decoration, and does anything get
    //  *lost* by taking the dials off the band. The answers were yes and no.
    //  A picture nobody can reach is the decoration; a picture at 968 with its
    //  handles on it is the thing you came to edit. And no parameter is lost:
    //  the drawer holds every one of them, wider than the two-row grid did,
    //  because it no longer shares its width with the picture.
    //
    //  Two consequences worth stating, because both are what the old layout
    //  was buying:
    //
    //  - The pictures get *wider* shut, not narrower. A delay's timeline went
    //    from 286px to 968, which is 2ms-to-4s across three times the pixels.
    //    The handles stay where the maths puts them, so nothing needs
    //    re-calibrating per pedal - see EngineView::rebuildGrabs.
    //  - The band no longer says which parameters exist. That is the trade the
    //    drawer makes: the picture says what the effect *does*, the tab says
    //    there is more, and opening it costs one click rather than a page.
    //
    //  ERRA_FX_NO_DRAWER=1 puts the grid back on the band for all ten, which is
    //  how the before/after screenshots come from one build.
    inline bool bandUsesDrawer (const std::string& vitalName)
    {
        static const bool off =
            juce::SystemStats::getEnvironmentVariable ("ERRA_FX_NO_DRAWER", "0") == "1";
        return ! off && ! bandUsesChips (vitalName);
    }

    inline const std::vector<PedalSpec>& pedalSpecs()
    {
        static const std::vector<PedalSpec> specs = {
            { "DIST",    "distortion",        "distortion_",        kAccentDistort,  distortionLayout,
              "distortion_mix",
              PedalView::shape },
            { "CHORUS",  "chorus",            "chorus_",            kAccentChorus,   chorusLayout,
              "chorus_dry_wet",
              PedalView::chorus },
            { "FLANGER", "flanger",           "flanger_",           kAccentFx,       flangerLayout,
              "flanger_dry_wet",
              PedalView::comb },
            { "PHASER",  "phaser",            "phaser_",            kAccentPhaser,   phaserLayout,
              "phaser_dry_wet",
              PedalView::phaser },
            { "COMP",    "compressor",        "compressor_",        kAccentComp,     compressorLayout,
              "compressor_mix",
              PedalView::compressor },
            //  The equalizer's mix was fixed at 100% for as long as the engine
            //  had no dry/wet for it - vital's position is that the three band
            //  gains *are* the mix, which leaves parallel EQ unexpressible. It
            //  has one now: patches/vital-errasynth.patch adds eq_mix and
            //  blends the whole three-band chain against the module's input,
            //  so this bar is a control like the other nine rather than a
            //  reading. See FxMixBar's fixed constructor for what "no mix"
            //  looks like if another pedal ever needs it.
            { "EQ",      "eq",                "eq_",                kAccentEq,       equalizerLayout,
              "eq_mix",
              PedalView::sections },
            { "DELAY",   "delay",             "delay_",             kAccentDelay,    delayLayout,
              "delay_dry_wet",
              PedalView::delay },
            { "REVERB",  "reverb",            "reverb_",            kAccentReverb,   reverbLayout,
              "reverb_dry_wet",
              PedalView::reverb },
            { "F.SHIFT", "frequency_shifter", "frequency_shifter_", kAccentShift,    frequencyShifterLayout,
              "frequency_shifter_dry_wet",
              PedalView::shift },
            { "FILTER",  "filter_fx",         "filter_fx_",         kAccentFilter,   filterFxLayout,
              "filter_fx_mix",
              PedalView::response, "filter_fx_", "resonance" },
        };
        return specs;
    }

    // ---- what a pedal calls itself on hover --------------------------------
    //
    //  The ten names on the cards are abbreviations, and until 2026-11-21 one
    //  of them was actively misleading: SHIFT read as pitch shift, while the
    //  engine does frequency shift - which multiplies nothing, adds a constant
    //  Hz, and does not preserve the harmonic series. erra's call was to spell
    //  the six abbreviated names out (CHORUS / FLANGER / PHASER / REVERB /
    //  F.SHIFT / FILTER) and put the full story in the tooltip, so a hand that
    //  has never met a flanger can read what it is before dragging it.
    //
    //  Keyed by the engine name rather than by the label. The label is the
    //  thing this function exists to explain; a second copy of it here would be
    //  one more place to forget when the label changes - which is exactly the
    //  bug this file just had.
    //
    //  English, because every other tooltip on this page is: "click to select,
    //  drag to reorder" on the cards, the parameter's display name on the mix
    //  bar. A Chinese gloss in that row would be the odd one out.
    inline const char* pedalGloss (const char* vitalName)
    {
        const juce::String name (vitalName);

        if (name == "distortion")        return "Distortion: six waveshapers, with an optional filter before or after";
        if (name == "chorus")            return "Chorus: up to four modulated delay pairs";
        if (name == "flanger")           return "Flanger: a very short modulated delay with heavy feedback (comb sweep)";
        if (name == "phaser")            return "Phaser: a swept all-pass chain - swirl, not comb";
        if (name == "compressor")        return "Compressor: three bands, a threshold and ratio each";
        if (name == "eq")                return "Equalizer: three parametric bands";
        if (name == "delay")             return "Delay: two lines, four routings, filtered feedback";
        if (name == "reverb")            return "Reverb: body, internal chorus, pre-filter, two shelves";
        if (name == "frequency_shifter") return "Frequency shifter: shifts Hz, not pitch - harmonics are not preserved";
        //  The one name that needs a disambiguator rather than a definition:
        //  this pedal and the OSC page's merged FILTER column run the same
        //  FilterModule, and both are now labelled FILTER. Saying so here is
        //  cheaper than renaming one of them and having the other look wrong.
        if (name == "filter_fx")         return "Filter FX: a full filter inside the effect chain, the same module as the OSC page's FILTER column";

        return vitalName;
    }

    // Everything this page can reach - for the editor's claim ledger, so the
    // catch-all page does not offer a second copy of any of it. The band's
    // controls are all drawn from the layouts, so listing those again here is
    // not needed; the face's mix bar is the one that is not in a layout.
    inline std::vector<std::string> claimedParams()
    {
        std::vector<std::string> out;
        for (const auto& spec : pedalSpecs())
        {
            if (spec.layout != nullptr)
                for (const auto& group : spec.layout())
                    for (const auto& name : group.params)
                        out.push_back (name);

            // The face's mix bar, which the layouts deliberately do not name
            // (see the effects section in PanelLayouts.h). It is a control like
            // any other - it takes a drag, a double-click and a modulation
            // drop - so it has to be claimed here or it falls out of the
            // ledger and the catch-all page grows a duplicate knob for a
            // parameter that is already on screen.
            if (spec.mix != nullptr)
                out.push_back (spec.mix);

            //  ...and the lists that live on a face rather than in its drawer.
            //  Same argument: `chorus_sync` / `chorus_tempo` are the two chips
            //  at the top-left of the ring (FxChorusView), not Layout entries,
            //  so nothing above claims them. A chip is a control - it opens the
            //  parameter's own list and writes it - which is exactly what makes
            //  it a duplicate if the catch-all offers a dial for it too.
            //
            //  DELAY has five of these (two taps' sync and tempo, and the
            //  style) and they have been unclaimed since they moved onto the
            //  timeline. Not repaired here: each pedal's chip set is its own
            //  list, and guessing it from the prefix would claim parameters
            //  that pedal does not have. The general fix is a chip list on
            //  PedalSpec; until then this is written out where it is true.
            if (juce::String (spec.vitalName) == "chorus")
            {
                out.push_back (std::string (spec.prefix) + "sync");
                out.push_back (std::string (spec.prefix) + "tempo");
            }

            out.push_back (std::string (spec.prefix) + "on");
        }
        return out;
    }
}

    //  One cell of the detail band: the control itself, and which Layout group
    //  it came from (used only to draw the seams between groups).
    struct DetailCell
    {
        juce::Component* comp = nullptr;
        int group = 0;
        //  The parameter's own name, and a way to say its caption differently.
        //  The band needs both to drop a group's word from every caption once
        //  the group carries a header: "LOW LOWER THRESHOLD" is nineteen
        //  characters in a 78px cell, which is a 10px caption squeezed to 7.4 -
        //  and it was saying LOW five times under one heading.
        std::string param;
        std::function<void (const juce::String&)> setCaption;
        //  Switches this cell between the band's two forms: a dial with a
        //  caption under it, and the flat chip the row along the bottom uses.
        //  Empty on a cell that has no second form - a dropdown is a chip
        //  already, and a switch has nowhere to put a number.
        std::function<void (bool)> chipMode;
        //  Empty on every cell that is always in the band. Set on the cells of
        //  a gated Layout group (GroupSpec::gateParam), and then the band asks
        //  it on every tick and takes the cell out while it answers false. A
        //  predicate rather than a value because the answer is the *engine's*
        //  at the moment of asking: a preset load, an import or the control
        //  port can change the model with no click on the chip at all.
        std::function<bool()> visible;
        //  One cell per column, both rows tall, instead of the drawer's usual
        //  two-deep packing. Only the compressor's mode list asks for it (see
        //  ModeCell): four 24px rows need 96 of the 130 a full-height cell has,
        //  where half a drawer gives it 63 and squeezes the rows to 15 - which
        //  is the height at which the fourth label fell 2px out of its cell.
        //  Making the list full-height is also what lets its neighbours pair up:
        //  ATTACK over RELEASE in one column instead of one knob over a hole.
        bool fullRows = false;
        //  Whether the engine is reading this cell's parameter right now, as of
        //  the last alpha pass (see FxDetail::applyDeadAlpha). Kept so the tick
        //  can tell a cell that *went* dead from one that was already dimmed -
        //  flipping a chip changes no value and no gate, only which dial the
        //  engine reads.
        bool dead = false;
    };

    // ---- the LED ------------------------------------------------------------
    //  A pedal's power light is the effect's on/off control: click it and the
    //  effect leaves the sound, exactly like the switch the module panel used
    //  to carry. Drawn as a lamp because a full toggle switch does not fit a
    //  12px circle and reads wrong there anyway.
    class FxLed : public juce::Component,
                  public juce::SettableTooltipClient
    {
    public:
        FxLed (ErraSynthAudioProcessor& p, const std::string& onParam, ostheme::ThemeColour accent)
            : proc_ (p), name_ (onParam), accent_ (accent)
        {
            if (const auto* d = detailsFor (name_))
                setTooltip (juce::String (d->display_name));

            //  The lamp is the pedal's accent in its purest form, and it is the
            //  one place on the card a click lands on the lamp and nothing else.
            //  Without this the LED's own rectangle answered `pageBg` too.
            ostheme::skinSlot (*this, accent_, 0);
        }

        bool isOn() const { return on_; }

        // How big the lamp is *drawn*. The component it lives in is wider than
        // this on purpose - see FxPedal::kLedHitW - because drawing size and
        // target size are answers to different questions, and only one of them
        // is about how a lamp looks.
        static constexpr int kLampSize = 16;

        void syncFromEngine()
        {
            const bool on = engineRawValue (proc_, name_) >= 0.5f;
            if (on == on_)
                return;
            on_ = on;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)

            // Centred rather than filling the component: the bounds are the hit
            // shape, which is wider than the lamp (see kLampSize). Painting the
            // whole rectangle would make the widening visible - a lamp the width
            // of the target is a lamp that changed size.
            auto socket = juce::Rectangle<float> ((float) kLampSize, (float) kLampSize)
                              .withCentre (getLocalBounds().toFloat().getCentre())
                              .reduced (0.5f);

            // A socket first, then the lamp inside it. The socket is what keeps
            // a bypassed pedal reading as a pedal whose light is out rather
            // than as one with a hole where a light should be - and a chain
            // with the last few effects off is mostly this case, so it has to
            // still look like hardware.
            if (neu::on())
            {
                // The same two objects, lit the other way: the socket is pressed
                // into the card and the lamp stands up out of it. That is what
                // makes a row of these read as hardware rather than as discs
                // printed on a surface. `insetDisc` and not `inset`: the lamp is
                // round, so a rounded-square socket would let its light run out
                // of the corners.
                neu::insetDisc (g, socket, osui::kPageBg, 0.45f);

                const auto lamp = socket.reduced (2.5f);
                if (on_)
                    neu::raisedDisc (g, lamp, accent_, 0.5f);
                else
                {
                    g.setColour (osui::kWidgetBg);
                    g.fillEllipse (lamp);
                }
                return;
            }

            g.setColour (osui::kPageBg.darker (0.45f));
            g.fillEllipse (socket);
            g.setColour (osui::kBody.withAlpha (0.40f));
            g.drawEllipse (socket, 1.0f);

            const auto lamp = socket.reduced (2.0f);
            g.setColour (on_ ? accent_ : osui::kWidgetBg.brighter (0.18f));
            g.fillEllipse (lamp);

            if (on_)
            {
                // One highlight in the top left. It is the whole difference
                // between a lit lamp and a flat coloured disc.
                g.setColour (juce::Colours::white.withAlpha (0.38f));
                g.fillEllipse (lamp.getX() + lamp.getWidth() * 0.20f,
                               lamp.getY() + lamp.getHeight() * 0.16f,
                               lamp.getWidth() * 0.32f,
                               lamp.getHeight() * 0.32f);
            }

            g.setColour (on_ ? accent_.brighter (0.20f) : accent_.withAlpha (0.30f));
            g.drawEllipse (lamp, 1.0f);
        }

        // Elliptical, because the component is wider than the lamp it draws:
        // the four corners the widening added stay with the card. A press aimed
        // at a pedal's upper corner is a press meant for the pedal, not for its
        // lamp, and the card is where "select this" lives.
        bool hitTest (int x, int y) override
        {
            const float rx = getWidth() * 0.5f;
            const float ry = getHeight() * 0.5f;
            const float dx = ((float) x + 0.5f - rx) / rx;
            const float dy = ((float) y + 0.5f - ry) / ry;
            return dx * dx + dy * dy <= 1.0f;
        }

        // One act with two callers: this component, and a double-click anywhere
        // on the card (FxPedal::togglePower, from PedalStrip). It lives here
        // rather than in FxPedal because `on_` is this component's own copy of
        // the switch, and a second place that wrote the parameter would be a
        // second thing that could get out of step with it.
        void toggle()
        {
            on_ = ! on_;
            proc_.setControlValue (name_, on_ ? 1.0f : 0.0f);
            repaint();
        }

        void mouseDown (const juce::MouseEvent&) override { toggle(); }

    private:
        ErraSynthAudioProcessor& proc_;
        std::string name_;
        ostheme::ThemeColour accent_;
        bool on_ = true;
    };

    // ---- the mix bar --------------------------------------------------------
    //  The one control an unselected pedal keeps, under its picture - and all
    //  ten pedals have one now: nine live, and the equalizer's fixed at 100%
    //  (second constructor below) so that its face is cut the same way as the
    //  other nine. Without that, the equalizer's picture was the only one on
    //  the page that ran the full 124px of the well, which read as a different
    //  kind of card rather than as a card with more picture.
    //
    //  A dial is not an option here, and the arithmetic is what rules it out: a
    //  knob cell spends kKnobLabel 11 on its caption and kKnobValue 12 on its
    //  readout before the dial gets a pixel, so a 34px strip leaves an 11px
    //  dial - under the 30 the theme calls the smallest that can still be aimed
    //  at, and under the collar threshold besides. A bar spends nothing on a
    //  dial's height, and mix is the one parameter on this page whose shape *is*
    //  a bar: wet to dry along a single axis, with no zero in the middle to be
    //  read from. (AmountBar, the other bar on this page, is the opposite case -
    //  it is a modulation amount, so its zero is the centre and the fill grows
    //  both ways; this one never leaves its left edge.)
    class FxMixBar : public juce::Component,
                     public SyncCell,
                     public moddrag::ModDropTarget,
                     public juce::SettableTooltipClient
    {
    public:
        FxMixBar (ErraSynthAudioProcessor& p, const std::string& name, ostheme::ThemeColour accent)
            : moddrag::ModDropTarget (p, *this, name, accent),
              proc_ (p), name_ (name), accent_ (accent)
        {
            details_ = detailsFor (name);
            if (details_ != nullptr)
            {
                min_     = (double) details_->min;
                max_     = (double) details_->max;
                default_ = (double) details_->default_value;
            }
            setTooltip (details_ != nullptr ? juce::String (details_->display_name)
                                            : juce::String (name));

            // A drop target like every dial on this page, and for the same two
            // reasons: a source dragged onto it takes the travel it has left
            // (the base position is the answer to "how much is left"), and the
            // menu that retunes or removes a connection opens on a right-click.
            // The cell states the position and nothing else - what a drop does
            // with it lives in ModDropTarget, where a dial's drop is decided.
            setAnchor ([this] { return base_; });
            setChangeHandler ([this] { syncFromEngine(); repaint(); });
            syncFromEngine();
        }

        // The fixed bar: for a face whose effect has no mix parameter at all.
        // No pedal needs it any more - the equalizer's eq_mix arrived with the
        // engine's dry/wet - but PedalSpec::mix stays nullable on purpose, and
        // the cut this bar produces is what keeps the ten faces lining up: an
        // effect without a bar runs its picture the full 124px of the well and
        // reads as a different kind of card.
        //
        // A fixed bar is a reading, not a control, and says so three ways. The
        // number is true - 100% wet is what the effect is, since there is
        // nothing to blend against. Only its *editability* would be the lie,
        // and that is answered by taking the gesture away rather than by
        // asking the reader to try it: interception off, so no press reaches
        // the bar and the pedal's own click-to-select passes through it,
        // exactly as it does through the picture above. The tooltip states the
        // difference. Drawn at full strength rather than muted, also on
        // purpose: the only faint bar on the page reads as *disabled*, and
        // this one is not disabled - it is simply not an input.
        //
        // The tooltip text below is the equalizer's because that was the only
        // caller; a second user should take the string as a parameter.
        FxMixBar (ErraSynthAudioProcessor& p, ostheme::ThemeColour accent)
            : moddrag::ModDropTarget (p, *this, std::string(), accent),
              proc_ (p), accent_ (accent)
        {
            fixed_ = true;
            min_ = 0.0;
            max_ = 1.0;
            value_ = 1.0;
            default_ = 1.0;
            setInterceptsMouseClicks (false, false);
            setTooltip ("EQ has no mix - its three band gains are the mix");
        }

        const std::string& paramName() const { return name_; }

        void syncFromEngine() override
        {
            // The fixed bar has no parameter to poll. It also has no name, so
            // asking the engine about it would be asking about "".
            if (fixed_)
                return;

            const double raw = (double) engineRawValue (proc_, name_);
            base_ = raw;

            // The live position, not the engine's: a modulator sweeping this
            // mix is exactly the case the readout is for. The bar keeps drawing
            // from what the engine says until the hand takes it over, at which
            // point the hand is the truth and the poll is not.
            double shown = raw;
            if (! dragging_)
                shown = (double) engineDrivenValue (proc_, name_, (float) raw);

            // The connections are read whether or not the value moved. An LFO
            // holding still at the top of its sweep is exactly the case where
            // the bands are the only thing on this bar that changes, and the
            // early return below would swallow them.
            syncConnections();

            if (std::abs (shown - value_) < 1.0e-5)
                return;
            value_ = shown;
            repaint();

            // The line carries the reading, so a value that moved has to say so.
            // Publishing only when the connection set changed left the trace
            // showing a snapshot from the first pass: a control-port write or a
            // modulator sweeping the mix was invisible there while the face drew
            // it perfectly well, and a judge reading the trace would have been
            // reading the past.
            if (publishRings())
                dumpedRings_ = true;
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            // Unreachable while fixed_ (interception is off), and guarded anyway
            // so that turning interception back on for some other reason cannot
            // quietly turn the equalizer's reading into a control.
            if (fixed_)
                return;

            if (e.mods.isPopupMenu())
            {
                showMenu (this);
                return;
            }

            // A press on a band takes hold of that connection: the collar's
            // gesture, on a control that has no ring to draw it in. Which band
            // is decided by where the press falls along the travel rather than
            // by which lane it is - see bandAt.
            const int band = bandAt (e.position);
            if (band >= 0)
            {
                grabbing_   = true;
                grabIndex_  = band;
                grabStart_  = connections_[(size_t) band].amount;
                grabAmount_ = grabStart_;
                updateCursor();

                moddrag::trace ("  grab       " + juce::String (name_)
                                + "  band " + juce::String (band)
                                + "  slot " + juce::String (connections_[(size_t) band].slot)
                                + "  amount " + juce::String (grabStart_, 3));
                return;
            }

            dragging_ = true;
            setFromX (e.position.x);
            updateCursor();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (grabbing_)
            {
                // Up is deeper, and 100px is one whole unit of amount: the
                // collar's own sensitivity (ControlKnob::kCollarPixelsPerUnit),
                // because one gesture on two controls must not ask the hand to
                // learn two numbers. Not the 40 of a drop - that one spends its
                // travel inside half a cell and has to go faster.
                const double amount = juce::jlimit (-1.0, 1.0, grabStart_
                        + (double) (-e.getDistanceFromDragStartY()) / kAmountDragPixelsPerUnit);

                if (std::abs (amount - grabAmount_) > 1.0e-4)
                {
                    grabAmount_ = amount;
                    connections_[(size_t) grabIndex_].amount = amount;

                    // Silent, so the band follows the hand. A notify would run
                    // the change handler, which rebuilds this list from the
                    // engine's last poll and pulls the band back out from under
                    // the finger; the release settles the two.
                    setAmount (connections_[(size_t) grabIndex_].slot, amount, false);
                    repaint();
                }
                return;
            }

            if (dragging_)
                setFromX (e.position.x);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (grabbing_)
            {
                grabbing_ = false;

                // The commit: the one call that tells the host the state moved.
                // It writes the amount this list already holds, so the band does
                // not move - by which time the engine holds it too.
                setAmount (connections_[(size_t) grabIndex_].slot, grabAmount_, true);
                grabIndex_ = -1;
                syncFromEngine();
                const int band = bandAt (e.position);
                if (band != hover_)
                    hover_ = band;
                updateCursor();
                repaint();
                publishRings();
                return;
            }

            if (! dragging_)
                return;
            dragging_ = false;
            syncFromEngine();
            updateCursor();
            repaint();
        }

        //  The two gestures this bar carries, said the same way by the cursor
        //  and by the hover face: off a band a press anywhere on the bar moves
        //  the mix along its single axis (mouseDown -> setFromX), and a band
        //  under the pointer is taken vertically for its amount (mouseDrag).
        //  A held band keeps the vertical arrow until it is let go.
        void updateCursor()
        {
            if (fixed_)
                return;
            setMouseCursor ((grabbing_ || hover_ >= 0) ? juce::MouseCursor::UpDownResizeCursor
                                                       : juce::MouseCursor::LeftRightResizeCursor);
        }

        void mouseEnter (const juce::MouseEvent& e) override
        {
            if (! hot_)
            {
                hot_ = true;
                updateCursor();
                repaint();
            }
            juce::Component::mouseEnter (e);
        }

        void mouseExit (const juce::MouseEvent& e) override
        {
            if (hot_)
            {
                hot_ = false;
                setMouseCursor (juce::MouseCursor::NormalCursor);
                repaint();
            }
            if (hover_ >= 0)
            {
                hover_ = -1;
                repaint();
                publishRings();
            }
            juce::Component::mouseExit (e);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int band = bandAt (e.position);
            if (band != hover_)
            {
                hover_ = band;
                repaint();

                // Published, because "which band would this press take hold of"
                // is not a question a screenshot can be asked: hovered and not
                // differ by a few pixels of brightness on a one-pixel lane.
                publishRings();
            }
            updateCursor();
            juce::Component::mouseMove (e);
        }

        // The dial gesture for "put it back": a double-click on a knob returns
        // it to the engine's default, and a bar that ignored the same gesture
        // would be the one control on the page that could not be undone.
        //
        // Except on a band, where it would reset the mix - a value nobody was
        // aiming at, because they were aiming at the modulation. The collar
        // swallows the same gesture for the same reason.
        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (bandAt (e.position) >= 0)
                return;

            apply (default_);
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            auto r = getLocalBounds().reduced (kSidePad, 1);
            if (r.getHeight() < 8)
                return;

            // The name and the number on one line above the track, rather than
            // the number inside it: a readout drawn on the fill is unreadable
            // for exactly the half of the travel where the fill is under it.
            //
            // Both ends step in by kSidePad because the well behind this bar is
            // a rounded rect with a hairline on it: at a 1px inset the M's stem
            // and the % sat *on* that line, and at the 75% interface scale the
            // line is under a pixel wide, so the two read as one smudge. The
            // inset is the same one xFor uses, so the text, the fill and the
            // groove all stop at the same two columns.
            auto head = r.removeFromTop (kHeadH);
            g.setColour (osui::kBodyText);
            g.setFont (osui::labelFont (9.5f));
            g.drawText ("MIX", head.removeFromLeft (24),
                        juce::Justification::centredLeft, false);

            g.setColour (osui::kHeadingText);
            g.setFont (osui::valueFont (10.5f));
            g.drawText (readout(), head, juce::Justification::centredRight, false);

            const auto track = trackFor (r);
            const float h = track.getHeight();
            //  Over the bar and not over a band: the rail's own hover. A band
            //  has its brighter lane already, so the rim and the lift are for
            //  the press that moves the mix, the one the pointer has no other
            //  way of hearing.
            const bool railHot = hot_ && hover_ < 0 && ! grabbing_;

            // The fill starts at the left edge and only ever grows to the
            // right: 0 is dry, the whole track is wet. No centre line, because
            // there is nothing on this control that zero means.
            const float at = xFor ((float) value_);

            if (neu::on())
            {
                // A groove with the accent lying in it. The recess is what makes
                // "how much" readable here without putting a border round the
                // bar, which is the one thing this style cannot use.
                //
                // Corner::Pill: same reason as the amount bar in ControlWidgets.h
                // - the 0.3 cap would otherwise square the recess off while the
                // accent band inside it stayed a capsule.
                neu::inset (g, track, h * 0.5f, osui::kArcUnselect, 0.4f, neu::Corner::Pill);
                if (at > track.getX() + 0.5f)
                {
                    g.setColour (accent_.withAlpha (railHot ? 1.0f : 0.85f));
                    g.fillRoundedRectangle (track.withRight (at).reduced (1.2f, 1.2f),
                                            (h - 2.4f) * 0.5f);
                }
            }
            else
            {
                g.setColour (osui::kArcUnselect);
                g.fillRoundedRectangle (track, h * 0.5f);

                if (at > track.getX() + 0.5f)
                {
                    g.setColour (accent_.withAlpha (railHot ? 0.95f : 0.80f));
                    g.fillRoundedRectangle (track.withRight (at), h * 0.5f);
                }
            }

            if (railHot)
            {
                g.setColour (accent_.withAlpha (0.55f));
                g.drawRoundedRectangle (track.reduced (0.5f),
                                        juce::jmax (0.0f, h * 0.5f - 0.5f), 1.0f);
            }

            // What is driving this bar, drawn in the strip under the track.
            //
            // Under it rather than across it: the groove is the value, and a
            // range drawn over a value makes the reader choose which of the two
            // they are looking at. A dial answers the same question with a band
            // inside its collar - a lane the value does not use - and the strip
            // below the track is that lane, straightened out. Nothing is drawn
            // at all while nothing drives the bar, so an unmodulated mix reads
            // exactly as it did.
            // The pictures are made here rather than kept as state: what a
            // control holds is the connections themselves, because a band can be
            // taken hold of and a picture cannot be written back.
            std::vector<moddrag::ModRing> rings;
            rings.reserve (connections_.size() + 1);
            for (int i = 0; i < (int) connections_.size(); ++i)
                rings.push_back (ringFor (i));

            if (hasIncoming())
            {
                auto preview = moddrag::makeModRing (moddrag::colourForSource (incomingSource()),
                                                     anchor01(), incomingAmount(), false, false);
                preview.preview = true;
                rings.push_back (preview);
            }

            // The lane geometry is asked for once and read by the paint and the
            // hit test both - see bandsFor, and the three-lane case it was fixed
            // for.
            const auto layout = bandsFor (r, (int) rings.size());

            for (int i = 0; i < (int) rings.size() && i < layout.lanes; ++i)
            {
                const auto& ring = rings[(size_t) i];
                const float x0 = xFor01 (ring.from), x1 = xFor01 (ring.to);
                if (std::abs (x1 - x0) < 0.5f)
                    continue;

                const auto band = juce::Rectangle<float> (
                    juce::jmin (x0, x1),
                    layout.top + (float) i * (layout.laneH + layout.gap),
                    std::abs (x1 - x0), layout.laneH);

                // The same three states a dial's collar carries, in the same
                // words: a bypassed connection is drained rather than hidden,
                // and a preview is quieter still because it is not a connection
                // yet.
                const juce::Colour ink = ring.bypassed
                                       ? ring.colour.withMultipliedSaturation (0.35f)
                                                    .withMultipliedBrightness (0.85f)
                                       : ring.colour.withMultipliedBrightness (1.12f);
                float alpha = ring.preview ? 0.40f : (ring.bypassed ? 0.42f : 0.95f);

                // The band under the pointer: brighter, and outlined - a
                // one-pixel lane has no other way of saying "this is the one a
                // press would take hold of".
                if (ring.hot)
                {
                    alpha = juce::jmin (1.0f, alpha + 0.35f);
                    g.setColour (ink.withAlpha (0.85f));
                    g.drawRoundedRectangle (band.expanded (0.5f, 0.4f),
                                            layout.laneH * 0.5f, 0.7f);
                }

                g.setColour (ink.withAlpha (alpha));
                g.fillRoundedRectangle (band, layout.laneH * 0.5f);
            }

            // A source is in the air. Same two marks the dials carry, so "a
            // drop lands here" reads identically on a bar and on a knob: the
            // accent outline on the one under the pointer, a quiet one on all
            // the others that would take it.
            if (dropHot())
            {
                g.setColour (dropAccent().withAlpha (0.9f));
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 3.0f, 1.0f);
            }
            else if (dropHint())
            {
                g.setColour (dropAccent().withAlpha (0.30f));
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 3.0f, 1.0f);
            }
        }

    private:
        static constexpr int kHeadH = 13;

        //  How far the bar's own ink stops from the cell's edge. It used to be
        //  1, which is inside the well's hairline rather than inside the well:
        //  the caption's first stem and the readout's last glyph were drawn over
        //  the border of the rounded rect they sit in. 3 leaves a clear gap at
        //  every interface scale, and the groove and the caption share it so the
        //  three stop on the same column.
        static constexpr int kSidePad = 3;

        // One whole unit of amount per this many pixels of vertical drag: the
        // collar's own sensitivity (ControlKnob::kCollarPixelsPerUnit), because
        // one gesture on two controls must not ask the hand to learn two
        // numbers. Deliberately not the 40 of a drop - that gesture spends its
        // travel inside half a cell and has to go faster.
        static constexpr float kAmountDragPixelsPerUnit = 100.0f;

        // How far past a band's own span a press still counts as being on it.
        // A connection at amount zero has no span at all and has to stay
        // reachable: its band is the only way back up from zero without a trip
        // to the matrix page. The collar carries the same note.
        static constexpr float kBandGrabSlop = 2.0f;

        // The strip under the track, divided between the connections that drive
        // this bar. One place resolves it, because the paint and the hit test
        // both need it - and they disagreed once already: a lane of 1.4px with a
        // 0.8px gap between them comes to 5.8px of band in a 3.5px strip, so
        // with three connections the last band was drawn outside the bar and
        // clipped away, a connection that could be neither seen nor taken hold
        // of.
        struct BandLayout
        {
            float top = 0.0f;           // top of the strip (the track's bottom + 0.5)
            float laneH = 0.0f;
            float gap = 0.0f;
            int lanes = 0;              // 0 = nothing is drawn
        };

        // What the track and the strip are both measured in: the bar less its
        // kSidePad inset and the readout line on top. Empty when the bar is too
        // short to draw any of it.
        juce::Rectangle<int> belowHead() const
        {
            auto r = getLocalBounds().reduced (kSidePad, 1);
            if (r.getHeight() < 8)
                return {};

            r.removeFromTop (kHeadH);
            return r;
        }

        // The groove: centred in what is left, at most 11 thick.
        static juce::Rectangle<float> trackFor (juce::Rectangle<int> below)
        {
            const float h = juce::jmin (11.0f, (float) below.getHeight());
            return juce::Rectangle<float> ((float) below.getX(),
                                           (float) below.getCentreY() - h * 0.5f,
                                           (float) below.getWidth(), h);
        }

        BandLayout bandsFor (juce::Rectangle<int> below, int ringCount) const
        {
            BandLayout layout;
            if (below.isEmpty() || ringCount <= 0)
                return layout;

            const auto track = trackFor (below);
            const float room = (float) below.getBottom() - track.getBottom() - 0.5f;
            if (room < 1.0f)
                return layout;

            const int lanes = juce::jlimit (1, 3, ringCount);

            // The bands are made to fit the room rather than the room made to
            // fit them: a lane never goes below 1px, and the gaps give up their
            // 0.8 when three of them will not otherwise fit. Three connections
            // get 1.0 + 0.25 and fill the strip exactly.
            const float gap = lanes > 1
                            ? juce::jlimit (0.0f, 0.8f,
                                            (room - (float) lanes) / (float) (lanes - 1))
                            : 0.0f;

            layout.top   = track.getBottom() + 0.5f;
            layout.laneH = juce::jlimit (1.0f, 3.0f,
                                         (room - gap * (float) (lanes - 1)) / (float) lanes);
            layout.gap   = gap;
            layout.lanes = lanes;
            return layout;
        }

        // The picture of one connection on this bar. The same call the dials
        // make, so a band on a bar and a band on a knob cannot come to mean
        // different things. The anchor is the *base* value, not the live one: a
        // band drawn from the moving value would chase the modulator along the
        // travel.
        moddrag::ModRing ringFor (int index) const
        {
            const auto& c = connections_[(size_t) index];
            auto ring = moddrag::makeModRing (c.colour, anchor01(), c.amount, c.bipolar, c.bypassed);
            ring.hot = (index == hover_);
            return ring;
        }

        // Which connection a press at this point takes hold of, or -1 for none.
        //
        // By where it falls along the travel, not by which lane it is: the strip
        // is 3.5px tall, so with three connections a lane is one pixel and
        // aiming at one is not something a hand can do - while a band's
        // [from,to] *is* its position on this bar, which is the axis a press can
        // be aimed along. A collar asks the same question by angle, for the same
        // reason.
        int bandAt (juce::Point<float> p) const
        {
            if (connections_.empty())
                return -1;

            const auto layout = bandsFor (belowHead(), (int) connections_.size());
            if (layout.lanes == 0)
                return -1;

            // The track and everything above it is the value's own ground: a
            // press there is a press on the mix, exactly as it was before any of
            // this existed.
            if (p.y < layout.top)
                return -1;

            int best = -1;
            float bestSpan = 0.0f;
            for (int i = 0; i < (int) connections_.size(); ++i)
            {
                const auto ring = ringFor (i);
                const float x0 = xFor01 (ring.from), x1 = xFor01 (ring.to);
                const float lo = juce::jmin (x0, x1) - kBandGrabSlop;
                const float hi = juce::jmax (x0, x1) + kBandGrabSlop;
                if (p.x < lo || p.x > hi)
                    continue;

                // Overlapping bands: the narrowest wins, because it is the one
                // this press is exactly on - the wide one is only passing
                // through.
                if (best < 0 || hi - lo < bestSpan)
                {
                    best = i;
                    bestSpan = hi - lo;
                }
            }
            return best;
        }

        // Insets the travel kSidePad at each end - the same inset the caption and
        // the groove use - so a value sitting on either stop does not paint over
        // the track's rounded edge and read as an overshoot.
        float xFor (float v) const
        {
            if (max_ - min_ < 1.0e-9)
                return (float) getWidth() * 0.5f;
            const double t = ((double) v - min_) / (max_ - min_);
            const float x0 = (float) kSidePad, x1 = (float) getWidth() - (float) kSidePad;
            return x0 + (float) juce::jlimit (0.0, 1.0, t) * (x1 - x0);
        }

        // Where a position along the travel lands, for the bands: they arrive as
        // 0..1 because that is the form a dial's collar can draw, and a bar is a
        // different mapping from the same number.
        float xFor01 (float t) const
        {
            return xFor ((float) (min_ + (double) t * (max_ - min_)));
        }

        // Where this bar sits in its own travel, 0..1 - the anchor a ring is
        // built around. The *base* value, not the live one: a band drawn from
        // the moving value would chase the modulator around the track instead of
        // saying what it reaches.
        double anchor01() const
        {
            if (max_ - min_ < 1.0e-9)
                return 0.0;
            return juce::jlimit (0.0, 1.0, (base_ - min_) / (max_ - min_));
        }

        // The connections pointing at this bar, as the connections themselves
        // rather than as their pictures - read from the engine's own link table
        // so a bar and a dial cannot disagree about what a connection is, and
        // cached because this runs on the same poll as every cell in the editor.
        //
        // The connections and not the pictures because a band can now be taken
        // hold of: retuning one writes to its slot, and a ModRing does not know
        // which slot it came from.
        void syncConnections()
        {
            std::vector<moddrag::ModConnection> now;
            for (const auto& link : proc_.modulationLinks())
            {
                if (link.destination != name_)
                    continue;
                now.push_back ({ link.slot, link.source,
                                 moddrag::colourForSource (link.source), link.amount,
                                 link.bipolar, link.bypassed });
            }

            // The first pass publishes even when the answer is "nothing drives
            // this", so that a reader has the rectangle to aim at before there
            // is anything to see in it.
            if (now == connections_ && dumpedRings_)
                return;

            connections_ = std::move (now);

            // A connection taken off while the pointer was resting on its band
            // leaves the hover pointing at an index that is no longer there.
            if (hover_ >= (int) connections_.size())
            {
                hover_ = -1;
                updateCursor();
            }

            repaint();

            // Only a bar that actually said something may record that it has.
            // The first pass runs from the constructor, where the page is not
            // up yet and publishRings() returns early - and if that attempt had
            // consumed the one dump, a bar whose connections never changed
            // would stay silent for the whole session, leaving the trace saying
            // nothing until a modulation was connected.
            if (publishRings())
                dumpedRings_ = true;
        }

        // What this bar is drawing, for the traces: the rectangle a reader has
        // to aim at, and the range and lane of every connection on it. `ring`
        // lines elsewhere say the same thing about a dial, and a test that can
        // only read one of the two ends up measuring the picture instead.
        //
        // The band fields start with the two ends, in the order they have always
        // been published, because a reader parses this line positionally. What a
        // press needs is appended: the slot it would write, and the bar-local
        // and screen coordinates of the band to press.
        //
        // Returns whether the line was written, so the caller can tell "said it"
        // from "had nothing to say yet".
        bool publishRings()
        {
            if (! moddrag::traceEnabled() || ! isShowing())
                return false;

            const auto layout = bandsFor (belowHead(), (int) connections_.size());

            // The rect is published in screen coordinates and so are the band
            // fields after it, because a probe aims a press at them. The bar's
            // local pixels are scaled on the way to the screen (the editor's UI
            // scale), so a local x/y has to pass through the same factor as the
            // bounds - adding the unscaled local offset to getScreenX() put
            // every band 30% too far right at a 75% UI size.
            const auto sb = getScreenBounds();
            const float kx = (float) sb.getWidth() / (float) juce::jmax (1, getWidth());
            const float ky = (float) sb.getHeight() / (float) juce::jmax (1, getHeight());
            const auto toSX = [&] (float lx) { return (float) sb.getX() + lx * kx; };
            const auto toSY = [&] (float ly) { return (float) sb.getY() + ly * ky; };

            juce::String line ("mixbar     " + juce::String (name_)
                               + "  screen " + sb.toString()
                               + "  value " + juce::String (value_, 4)
                               + "  base " + juce::String (base_, 4)
                               + "  mods " + juce::String ((int) connections_.size())
                               + "  lanes " + juce::String (layout.lanes)
                               + "  laneH " + juce::String (layout.laneH, 3)
                               + "  laneStep " + juce::String (layout.laneH + layout.gap, 3)
                               + "  laneTop " + juce::String (toSY (layout.top), 2)
                               + "  trackTop " + juce::String (
                                       toSY (trackFor (belowHead()).getY()), 2)
                               + "  hover " + juce::String (hover_)
                               + "  grab " + juce::String (grabbing_ ? grabIndex_ : -1)
                               + "  readout \"" + readout() + "\"");

            for (int i = 0; i < (int) connections_.size(); ++i)
            {
                const auto ring = ringFor (i);
                const auto& c = connections_[(size_t) i];
                line << "  band " << juce::String (ring.from, 4) << " " << juce::String (ring.to, 4)
                     << " " << c.colour.toDisplayString (false)
                     << (c.bypassed ? " bypassed" : "")
                     << " slot " << c.slot
                     << " amount " << juce::String (c.amount, 4)
                     << " x0 " << juce::String (toSX (xFor01 (ring.from)), 1)
                     << " x1 " << juce::String (toSX (xFor01 (ring.to)), 1)
                     << " laneY " << juce::String (toSY (layout.top
                                                         + (float) i * (layout.laneH + layout.gap)
                                                         + layout.laneH * 0.5f), 1);
            }
            moddrag::trace (line);
            return true;
        }

        void setFromX (float px)
        {
            //  The inverse of xFor, and the same two columns: a press on the very
            //  edge of the ink maps to the stop, not to a value the paint would
            //  then draw outside the groove.
            const float x0 = (float) kSidePad, x1 = (float) getWidth() - (float) kSidePad;
            const double span = (double) juce::jmax (1.0f, x1 - x0);
            const double t = juce::jlimit (0.0, 1.0, ((double) px - x0) / span);
            apply (min_ + t * (max_ - min_));
        }

        void apply (double v)
        {
            // The single choke point every gesture goes through, so the fixed
            // bar is guarded here rather than at each of its callers.
            if (fixed_)
                return;

            value_ = juce::jlimit (min_, max_, v);
            proc_.setControlValue (name_, (vital::mono_float) value_);
            repaint();
        }

        // One spelling for every bar: a whole-number percentage. The engine's
        // own table does not agree with itself about what a mix is - the eight
        // `*_dry_wet` and `filter_fx_mix` carry display_multiply 100 and "%",
        // while `distortion_mix` and `compressor_mix` carry neither and used to
        // spell themselves "0.7" - so the bar finishes the job itself: where
        // the table spells a bare number the parameter is a 0-1 linear mix,
        // and the bar scales and units it like the rest. Whole numbers
        // throughout: a decimal was precision the strip could not show anyway.
        juce::String readout() const
        {
            // The fixed bar reads 100%. Spelled with the unit and not through
            // formatNumber(1.0), because that is the 0.00-1.00 spelling the two
            // *_mix parameters use and a lone "1.00" under a full bar would be
            // read as a position on a scale rather than as a state.
            if (fixed_)
                return "100%";

            //  This bar draws its own number instead of going through a
            //  juce::Slider, so the parameter's range does not clip the text for
            //  it the way it clips every dial's readout. Clamped here as well as
            //  in drivenControlValue() rather than instead of it: that one stops
            //  a modulation sum from printing past the end, this one stops any
            //  other path - a host write, a preset landing mid-load, the
            //  parameter's own value arriving before the engine has one - from
            //  drawing "122%" over a track that already stopped at the edge.
            const double within = juce::jlimit (min_, max_, (double) value_);

            if (details_ == nullptr)
                return formatNumber (within);

            double shown = toDisplayed (within, *details_);
            const juce::String units (details_->display_units);
            if (units.isEmpty())
                return juce::String (juce::roundToInt (shown * 100.0)) + "%";

            return juce::String (juce::roundToInt (shown)) + shortenUnits (units);
        }

        ErraSynthAudioProcessor& proc_;
        std::string name_;
        ostheme::ThemeColour accent_;
        const vital::ValueDetails* details_ = nullptr;
        double min_ = 0.0, max_ = 1.0, default_ = 1.0;
        double value_ = 0.0, base_ = 0.0;
        bool dragging_ = false;
        // Set by the second constructor only: the bar is drawn, not driven.
        bool fixed_ = false;
        // What is driving it, as the connections themselves. Empty on an
        // unmodulated bar, which is what keeps its picture identical to what it
        // was before any of this existed.
        std::vector<moddrag::ModConnection> connections_;
        bool dumpedRings_ = false;

        // The band a press would take hold of, and the drag that takes it. The
        // amount is held here for the duration, because the band has to follow
        // the hand: a write through the change handler would rebuild this list
        // from the engine's last poll and pull it back out from under the
        // finger. The same arrangement as the collar.
        int hover_ = -1;
        // True while the pointer is over the bar. The hover face reads it only
        // off a band (hot_ && hover_ < 0): a band draws its own brighter lane.
        bool hot_ = false;
        bool grabbing_ = false;
        int grabIndex_ = -1;
        double grabStart_ = 0.0;        // the amount when the band was taken hold of
        double grabAmount_ = 0.0;       // ...and where the hand has taken it since
    };

    // ---- the compressor's mode, as four rows --------------------------------
    //
    //  A ChoiceCell caps its box at 22px (ControlCells.h:951). That is the right
    //  cap on a 60px row and the wrong thing in a full-height cell: the box
    //  would sit at the top with a hundred empty pixels under it. The whole
    //  reason the cell is tall is that the four modes are worth four rows.
    //
    //  Four rows also say something a dropdown cannot: the four modes are
    //  exactly the two bits LOW and HIGH, so a list reads off which bands are
    //  live at a glance - and the picture beside it is already columned by band,
    //  which makes the list and the three columns agree.
    //
    //  The cell is DetailCell::fullRows - one drawer column, both rows - so it
    //  is 130 tall rather than 63, and that is exactly what the list needs:
    //  four rows of 24 come to 96 with 17 above and below.
    class ModeCell : public juce::Component,
                     public SyncCell,
                     public moddrag::ModDropTarget
    {
    public:
        ModeCell (ErraSynthAudioProcessor& proc, const std::string& name,
                  ostheme::ThemeColour accent)
            : moddrag::ModDropTarget (proc, *this, name, accent),
              proc_ (proc), name_ (name), accent_ (accent)
        {
            setChangeHandler ([this] { syncFromEngine(); repaint(); });
            syncFromEngine();
        }

        void syncFromEngine() override
        {
            const int v = juce::jlimit (0, 3, juce::roundToInt (engineRawValue (proc_, name_)));
            if (v == value_)
                return;
            value_ = v;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const int rh = rowH();
            for (int i = 0; i < 4; ++i)
            {
                const auto row = juce::Rectangle<int> (2, rowsTop() + i * rh,
                                                       getWidth() - 4, rh);
                const bool on = i == value_;

                if (i == hover_ && ! on)
                {
                    g.setColour (osui::kBody.withAlpha (0.07f));
                    g.fillRoundedRectangle (row.toFloat(), 3.0f);
                }

                // The mark: filled for the chosen mode, an outline for the rest.
                // Same shape language as the pedal's LED, at a quarter the size.
                const auto dot = juce::Rectangle<float> (row.getX() + 3.0f,
                                                         row.getCentreY() - 3.5f, 7.0f, 7.0f);
                if (on)
                {
                    g.setColour (accent_);
                    g.fillEllipse (dot);
                }
                else
                {
                    g.setColour (osui::kBody.withAlpha (0.45f));
                    g.drawEllipse (dot, 1.0f);
                }

                g.setColour (on ? accent_ : osui::kBodyText.withAlpha (0.75f));
                g.setFont (osui::labelFont (on ? 9.5f : 9.0f));
                g.drawText (labels[i], row.withTrimmedLeft (14),
                            juce::Justification::centredLeft, false);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int h = rowAt (e.position.y);
            if (h == hover_)
                return;
            hover_ = h;
            setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor
                                   : juce::MouseCursor::NormalCursor);
            repaint();
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hover_ < 0)
                return;
            hover_ = -1;
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                showMenu (this);
                return;
            }

            const int row = rowAt (e.position.y);
            if (row < 0)
                return;

            // The one write. A control's value is what the engine holds, and the
            // 30Hz tick reads it back - so a click that the engine ignores (a
            // mode the effect cannot take) shows up as the dot not moving.
            proc_.setControlValue (name_, (vital::mono_float) row);
            syncFromEngine();
        }

    private:
        // Rows shrink to fit rather than overflow. A full-height cell is 130
        // tall, so four rows of 24 come to 96 and fit with 17 to spare; the
        // floor is only reached if the band itself gets shorter than the page
        // hands it, which is why the clamp stays rather than being dropped.
        int rowH() const { return juce::jlimit (15, 24, getHeight() / 4); }

        int rowsTop() const
        {
            const int total = rowH() * 4;
            return juce::jmax (0, (getHeight() - total) / 2);
        }

        int rowAt (int y) const
        {
            const int top = rowsTop(), rh = rowH();
            if (y < top || y >= top + rh * 4)
                return -1;
            return juce::jlimit (0, 3, (y - top) / rh);
        }

        static constexpr const char* labels[4] = { "MULTIBAND", "LOW", "HIGH", "SINGLE" };

        ErraSynthAudioProcessor& proc_;
        std::string name_;
        ostheme::ThemeColour accent_;
        int value_ = 0;
        int hover_ = -1;
    };

    // ---- one pedal ----------------------------------------------------------
    //  Every pedal shows two things at all times, both inside one recessed well:
    //  the picture of what the effect does to the sound, and its mix. Selection
    //  is a highlight plus the detail band under the strip (see FxDetail) - the
    //  strip gives all pedals the same width, so the well itself still has no
    //  room to expand into. What the pedal has is the full Layout: those cells
    //  are built here too and handed to the detail band whenever this pedal is
    //  the selected one. Until then they stay hidden, which costs nothing at
    //  sync time because hidden cells are never laid out. No mouse handling of
    //  its own: the strip listens on every pedal and decides between a click
    //  (select) and a drag (reorder) from the gesture, which keeps the state
    //  machine in one place. The LED and the mix bar keep their own clicks.
    class FxPedal : public juce::Component,
                    public juce::SettableTooltipClient,
                    public ostheme::SkinAware
    {
    public:
        // SkinAware. The name plate is this pedal's one computed colour: it is a
        // ternary on the pedal's own on/off state, which no slot can describe.
        // One assignment, called when that state flips (see syncFromEngine) and
        // from here when the table changes - the same shape as
        // ErraSynthLookAndFeel::refresh(), so the two cannot disagree.
        void refreshSkinColours() override { applyNameColour(); }

        void applyNameColour()
        {
            //  The name is the largest type on the page and the thing a chain is
            //  read across, so it has to be legible in *both* states - and the
            //  default preset has all ten effects off, which makes the off state
            //  the one the page is actually seen in.
            //
            //  It was 0.45 of kBodyText, which lands on #a2aab6 over the plate's
            //  #e2e7ef: 1.89:1, measured off the shipped build. That is under
            //  even the 3:1 a *large* text is allowed, so the ten names read as
            //  grey smudges - and since the plate is also what says "off", the
            //  page's headline information was the least legible thing on it.
            //  0.75 lands on 3.2:1: still clearly quieter than an effect that is
            //  on (kHeadingText, 7.4:1), but a name you can read.
            name_.setColour (juce::Label::textColourId,
                             on_ ? osui::kHeadingText : osui::kBodyText.withAlpha (0.75f));
        }

        FxPedal (ErraSynthAudioProcessor& p, const fxpedals::PedalSpec& spec)
            : proc_ (p), spec_ (spec)
        {
            const std::string onParam = std::string (spec.prefix) + "on";
            if (hasEngineControl (p, onParam))
                led_ = std::make_unique<FxLed> (p, onParam, spec.accent.base);
            if (led_ != nullptr)
                addAndMakeVisible (*led_);

            name_.setText (spec.title, juce::dontSendNotification);
            name_.setJustificationType (juce::Justification::centred);
            ostheme::skinColour (name_, juce::Label::textColourId, osui::kHeadingText);
            // The largest type on the page, and deliberately so: a pedal's name
            // is a heading, and "DIST" set at the same 10-11px as the "MIX" and
            // "DRIVE" captions underneath it is what made the strip read as ten
            // columns of small print rather than ten named pedals.
            name_.setFont (osui::labelFont (16.0f));
            name_.setMinimumHorizontalScale (0.5f);
            name_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (name_);

            if (spec.layout != nullptr)
            {
                // All ten pedals get a mix bar, including the equalizer, which
                // has no mix parameter and gets a fixed one - see FxMixBar's
                // second constructor. A null spec.mix therefore means "fixed",
                // not "none".
                buildMixCell (spec.mix);

                // The group index travels with the cell: the detail band draws a
                // seam between groups and must not re-derive the boundaries from
                // the Layout, because a parameter the engine does not have is
                // skipped by buildCell and the count would drift.
                const auto layout = spec.layout();
                for (int gi = 0; gi < (int) layout.size(); ++gi)
                    for (const auto& name : layout[(size_t) gi].params)
                        buildCell (name, fullCells_, gi, layout[(size_t) gi]);
            }

            // The picture, on the pedals that have one, built twice: once for
            // the card, once for the band. Two instances rather than one shared
            // between them - which is what this used to do - because the band
            // borrows the pedal's copy and that left a hole where the picture
            // had been on the selected pedal.
            //
            // The card's copy is a mini map, not an editor. It is 89x84, and a
            // drag inside it would be a parameter edit *and* a reorder of the
            // chain at the same time; worse, it would swallow the pedal's own
            // click, because PedalStrip listens with
            // wantsEventsForAllNestedChildComponents false, so anything the
            // picture intercepts never reaches the strip - and the well is 70%
            // of the card. Interception therefore stays off (EngineView starts
            // with it off, and only setEditable turns it on) and the caption
            // comes off with it: at 89px wide a 9px caption is an ellipsis
            // sitting on top of the curve.
            view_ = buildView (false);
            if (view_ != nullptr)
            {
                view_->setCaptionVisible (false);
                addAndMakeVisible (*view_);
            }

            // The band's copy. Never parented here - an unparented Component is
            // never drawn, which is what makes it free until the band takes it -
            // and the only copy that is editable, because the band is the one
            // place with room to drag a curve. The gesture is the one vital puts
            // on its own filter pictures - drag across for the corner, up and
            // down for the other axis - so a hand that has used vital already
            // knows it.
            detailView_ = buildView (true);

            //  The label is an abbreviation; the gloss is what it stands for.
            //  See pedalGloss for why it is keyed by the engine name.
            setTooltip (juce::String (fxpedals::pedalGloss (spec.vitalName))
                        + " - click to select, drag to reorder");

            // The full grid starts hidden; the detail band turns on the cells of
            // whichever pedal is selected. Hidden cells are cheap - they are
            // never laid out - so building all of them up front costs nothing.
            for (auto& cell : fullCells_)
                cell.comp->setVisible (false);

            //  What this card is made of, said out loud for the designer.
            //
            //  Everything above paints from `spec_.accent` and from the palette
            //  straight into paint(), so none of it passed through `skinColour`
            //  and none of it reached the hit table. The designer therefore saw
            //  ten 99x168 gaps and answered `pageBg` for every one of them -
            //  which is both why this page felt like it had almost no colours
            //  and why clicking a pedal recoloured the whole page behind it.
            //
            //  Order is the designer's priority: the first slot is the one the
            //  picker opens on, and a pedal's accent is what "change this
            //  pedal's colour" means. The two surfaces it is built from follow,
            //  so the card's face and its well are still reachable from the
            //  same click rather than only from the gaps between pedals.
            ostheme::skinSlot (*this, spec_.accent.base, 0);
            ostheme::skinSlot (*this, spec_.accent.tip,  1);
            ostheme::skinSlot (*this, osui::kWidgetBg,   2);
            ostheme::skinSlot (*this, osui::kPageBg,     3);
        }

        int effectIndex() const { return fxpedals::chainEffectIndex (spec_.vitalName); }
        juce::String vitalName() const { return juce::String (spec_.vitalName); }
        ostheme::ThemeColour accent() const { return spec_.accent.base; }

        // The detail band is handed the Layout (for the group seams) and the
        // cells that belong to it. Only the controls travel - the sync side
        // stays here, because the pedal is what polls the engine for this
        // module, and a cell that is off screen must still follow a preset.
        Layout layoutSpec() const
        {
            return spec_.layout != nullptr ? spec_.layout() : Layout {};
        }

        std::vector<DetailCell> detailCells() const
        {
            std::vector<DetailCell> out;
            out.reserve (fullCells_.size());
            for (const auto& c : fullCells_)
                out.push_back ({ c.comp, c.group, c.param, c.setCaption, c.chipMode,
                                 c.visible, c.fullRows });
            return out;
        }

        // The band hosts this pedal's picture the way it hosts its knobs:
        // borrowed, not owned - and it is the pedal's *second* copy of it, the
        // editable one, not the mini map the card draws. `view_.get()` here
        // would take the picture off the selected pedal's card and leave a hole.
        juce::Component* viewComponent() const { return detailView_.get(); }

        // Every pedal on this page is draggable: the one exception used to be
        // FILTER FX, which was edited on the OSC train and drew a signpost
        // here instead of knobs. That column is gone, FILTER FX is a pedal
        // like the rest, and PedalSpec::onOscPage went with the column.
        bool draggable() const { return true; }
        const char* title() const { return spec_.title; }

        // For the strip's test trace: where the LED sits on screen, asked of
        // the LED itself rather than re-derived, or (-1, -1) on a pedal whose
        // module has no "*_on" control in the engine and therefore no LED.
        juce::Point<int> ledScreenPoint() const
        {
            return led_ != nullptr ? led_->getScreenBounds().getCentre()
                                   : juce::Point<int> (-1, -1);
        }

        void setSelected (bool s)
        {
            if (s == selected_)
                return;
            selected_ = s;

            // The band has just been handed this pedal's picture, and the tick
            // that fills it in is up to 50ms away. A curve that arrives blank
            // reads as a broken band, not as a band that is one frame behind,
            // so the pedal it now belongs to polls it once on the way in.
            if (selected_ && detailView_ != nullptr)
                detailView_->syncFromEngine();

            repaint();
        }

        void syncFromEngine()
        {
            if (led_ != nullptr)
                led_->syncFromEngine();
            const bool on = led_ == nullptr || led_->isOn();
            if (on != on_)
            {
                on_ = on;

                // "Off" used to be setAlpha (0.55f) on the whole card. That is
                // gone: it dimmed the picture and the mix bar along with the
                // name, so a chain with several effects off read as a page that
                // was grey rather than as effects that were off - and the whole
                // point of a picture is that you can see which effect it is at a
                // glance, dimmed or not. The state is said by the name plate
                // now, which is where a pedal reads its own name anyway.
                applyNameColour();
                repaint();
            }
            for (auto& cell : cardCells_)
                cell.sync->syncFromEngine();

            // The detail band shows the full grid, so those cells have to be
            // polled too. They were left out while the grid was permanently
            // hidden and it cost nothing; now whichever pedal is selected has
            // them on screen, and a cell that is on screen but not polled shows
            // whatever the engine happened to be at when the pedal was last
            // built - which reads as "the band is broken", not as "this one
            // pedal is stale".
            for (auto& cell : fullCells_)
                cell.sync->syncFromEngine();

            // The card's picture is always on screen, so it is always polled.
            // The band's copy is a second instance of the same view - a whole
            // curve's worth of work per tick - so it is polled only while this
            // pedal is the selected one, which is exactly when the band is
            // drawing it.
            if (view_ != nullptr)
                view_->syncFromEngine();
            if (detailView_ != nullptr && selected_)
                detailView_->syncFromEngine();
        }

        void setDropHintVisible (bool on)
        {
            for (auto* cells : { &cardCells_, &fullCells_ })
                for (auto& cell : *cells)
                    if (cell.modulatable)
                        hint (cell.comp, on);
        }

        void setShowInMatrixHandler (const std::function<void()>& fn)
        {
            for (auto* cells : { &cardCells_, &fullCells_ })
                for (auto& cell : *cells)
                    if (cell.modulatable)
                        matrix (cell.comp, fn);
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            // ---- neumorphic path --------------------------------------------
            if (neu::on())
            {
                const auto card = getLocalBounds().toFloat().reduced (2.0f);
                //  Ten cards at 0.8 shade with six layers while the selected
                //  one gets seven - a difference of one layer is not a
                //  difference you can see. At 1.0/1.15 the strip has one
                //  consistent depth and selection is a step above it, which is
                //  what the neu language uses instead of a border.
                neu::raised (g, card, 6.0f, osui::kWidgetBg, selected_ ? 1.15f : 1.0f);

                // The well the picture and the mix bar sit in. The recess is the
                // whole reason ten boxes read as a board of pedals rather than as
                // a table, so it is the one part of this card that has to stay a
                // recess - pressed into the face rather than drawn on it.
                if (! body_.isEmpty())
                    neu::inset (g, body_.toFloat(), 4.0f, osui::kPageBg, 0.85f);

                // The name plate, which is also the pedal's state readout.
                if (! plate_.isEmpty())
                {
                    g.setColour (on_ ? spec_.accent.base.withAlpha (selected_ ? 0.34f : 0.24f)
                                     : osui::kPageBg.withAlpha (0.85f));
                    g.fillRoundedRectangle (plate_.toFloat(), 3.0f);

                    // Selection is carried by the card standing *higher* and by
                    // the accent on the name. A 2px ring was the first thing
                    // tried here and it was the one mark in the whole skin that
                    // read as a border - this style has no borders, and selection
                    // is not the exception. A hairline *under a name* is the one
                    // rule still allowed, because it reads as an underline rather
                    // than as a box around something.
                    if (selected_)
                    {
                        const auto plate = plate_.toFloat();
                        g.setColour (spec_.accent.base.withAlpha (0.85f));
                        g.fillRoundedRectangle (plate.reduced (plate.getWidth() * 0.28f, 0.0f)
                                                     .withHeight (2.0f)
                                                     .withY (plate.getBottom() - 2.0f), 1.0f);
                    }
                }
                return;
            }

            //  A card has to sit *above* the page. Measured off the shipped
            //  build: kWidgetBg is #e8ecf4 and the page behind it is #e0e6ef,
            //  which is 1.06:1 - ten cards at that step read as one field of
            //  colour rather than as ten objects on a board. Lifting the face
            //  toward white is the cheapest separator there is, and it is the
            //  only one this style allows: flat draws no borders it did not
            //  already draw, so depth has to come from value.
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (osui::kWidgetBg.brighter (0.80f));
            g.fillRoundedRectangle (full, 6.0f);

            if (selected_)
            {
                g.setColour (spec_.accent.base.withAlpha (0.10f));
                g.fillRoundedRectangle (full, 6.0f);
            }

            // The well the picture and the mix bar sit in. Ten equal cards in a
            // row read as a table; ten boxes with a recessed face in them read
            // as a board of pedals, and this recess is the whole of the
            // difference. Drawn from the same rectangle resized() laid its two
            // children into, so the face and the frame around it cannot drift
            // apart.
            if (! body_.isEmpty())
            {
                const auto well = body_.toFloat();
                g.setColour (osui::kPageBg.darker (0.30f));
                g.fillRoundedRectangle (well, 4.0f);
                g.setColour (osui::kBody.withAlpha (0.28f));
                g.drawRoundedRectangle (well, 4.0f, 1.0f);

                //  The pressed edge has to be *drawn*, not left to the fill.
                //  Most of this rectangle is covered by the picture and the mix
                //  bar, both of which paint their own backgrounds - so the
                //  darker fill above survives only as a 6px sliver between
                //  them, and the face reads flush with the card. A ring just
                //  outside the boundary is the one part no child can cover,
                //  and it is what makes the well a recess at a glance.
                g.setColour (osui::kPageBg.darker (0.18f));
                g.drawRoundedRectangle (well.expanded (1.0f), 5.0f, 1.5f);
            }

            // The name plate, which is now also the pedal's state readout -
            // the card itself is no longer dimmed (see syncFromEngine). An
            // effect that is on gets its own accent behind the name, one that
            // is off gets the page showing through and a quieter name; the LED
            // says the same thing a second time, in the one place a chain is
            // read across. Painted here rather than by the label so the plate
            // and the frame around it come from one rectangle.
            if (! plate_.isEmpty())
            {
                g.setColour (on_ ? spec_.accent.base.withAlpha (0.22f)
                                 : osui::kPageBg.darker (0.12f));
                g.fillRoundedRectangle (plate_.toFloat(), 3.0f);
            }

            // An effect that is off is a quieter outline than one that is on,
            // and one that is selected is loudest of all - the three states
            // have to be told apart on a card whose only other mark is a 16px
            // lamp.
            g.setColour (spec_.accent.base.withAlpha (selected_ ? 0.95f
                                                               : (on_ ? 0.35f : 0.14f)));
            g.drawRoundedRectangle (full, 6.0f, selected_ ? 1.5f : 1.0f);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            if (led_ != nullptr)
                led_->setBounds (juce::Rectangle<int> (kLedHitW, kLedSize)
                                     .withX (r.getCentreX() - kLedHitW / 2)
                                     .withY (kLedTop));

            // The name plate, 24 of the card's 168. It carries the largest type
            // on the page: "DRIVE" and "MIX" are 9-10px captions and this is the
            // heading they sit under, so it has to out-weigh them - which it did
            // not while both were 11px. 16px in a 20px plate leaves a pixel of
            // slack; 17 is where the descenders start to clip.
            plate_ = r.removeFromBottom (kNameH).reduced (3, 2);
            name_.setBounds (plate_);

            // The largest type on the page, so it is also the one whose fit is
            // worth measuring rather than eyeballing. See moddrag::traceFit.
            moddrag::traceFit (name_, juce::String (spec_.title));

            // The inset face both children sit in - the picture and the mix bar.
            // It is the same rectangle paint() draws the well from, not a second
            // guess at it, so the face and the frame around it cannot drift
            // apart after a resize.
            body_ = r.withTrimmedTop (kWellTop).reduced (kWellPad, 0);

            // The well, cut in two: the picture above, the mix below. 124 = 84
            // + 6 + 34. The bar takes the bottom because it is the one control
            // that has to be reachable without selecting the pedal first, and a
            // hand aiming at a bar does not care how tall it is - while the
            // picture is happy at whatever height is left over.
            //
            // All ten pedals are cut this way, the equalizer included. Its bar
            // is a fixed 100% reading rather than a control, but the face is the
            // same face - which is the point: a card that is cut differently is
            // a card that looks like a different kind of thing.
            auto well = body_;
            if (! cardCells_.empty() && well.getHeight() > kMixH + kMixGap)
            {
                cardCells_[0].comp->setBounds (well.removeFromBottom (kMixH));
                well.removeFromBottom (kMixGap);
            }
            if (view_ != nullptr)
                view_->setBounds (well);
        }

        // Switch this pedal out, from a double-click anywhere on the card.
        //
        // The card takes no presses of its own - PedalStrip listens in on it
        // (addMouseListener, below) to do the selecting and the reordering - so
        // this is the one gesture handed back, and it is handed back because
        // the alternative is aiming at a 16px lamp in the top band. Forwards to
        // the lamp rather than writing the parameter, so the double-click and
        // the lamp cannot disagree about what is on.
        void togglePower()
        {
            if (led_ != nullptr)
                led_->toggle();
        }

    private:
        struct Cell
        {
            juce::Component* comp = nullptr;
            SyncCell* sync = nullptr;
            int group = 0;      // which Layout group it came from
            // False for a cell that has no parameter behind it - the equalizer's
            // fixed mix bar. Such a cell must not be offered as a modulation
            // destination by the two walks below.
            bool modulatable = true;
            // See DetailCell: the band needs the name and a caption setter to
            // drop a group's repeating word once the group has a header.
            std::string param;
            std::function<void (const juce::String&)> setCaption;
            // ...and the gate of the Layout group it came from, if that group
            // has one. See DetailCell::visible.
            std::function<bool()> visible;
            // See DetailCell::chipMode.
            std::function<void (bool)> chipMode;
            // See DetailCell::fullRows.
            bool fullRows = false;
        };

        // ---- the pedal's own vertical budget ---------------------------------
        //  Stated once so resized() and paint() agree: the LED band on top,
        //  the control well in the middle, the name plate at the bottom.
        //  16 rather than 14 because the lamp is the only mark a powered pedal
        //  carries besides its plate, and at 14 it read as a dot. The top band
        //  is kWellTop 20, so 3 + 16 = 19 still fits with a pixel to spare -
        //  this is the ceiling, not a step on the way to a bigger one.
        static constexpr int kLedSize   = 16;

        //  ...and the lamp's own component is wider than the lamp. The band has
        //  no height to give (above), so the extra target area is spent
        //  sideways, where the card is empty: 28x16 is an ellipse ~1.75x the
        //  area of the 16px circle a hand was aiming at before, with the lamp
        //  itself unchanged. FxLed::hitTest cuts the corners off so a press
        //  that overshoots upwards still belongs to the card.
        static constexpr int kLedHitW   = 28;
        static constexpr int kLedTop    = 3;    // LED centre sits in the top band
        static constexpr int kWellTop   = 20;   // top of the inset face
        static constexpr int kWellPad   = 5;    // horizontal inset of the face
        static constexpr int kNameH     = 24;   // the name plate
        //  The well is 89x124 and holds the picture above the mix bar. The bar's
        //  34 is not a preference: FxMixBar needs 13 for its caption and number
        //  and leaves the track 11, which is the thinnest a bar can be drawn and
        //  still be a target; the 6 between them is what keeps the accent fill
        //  from touching the curve above it.
        static constexpr int kMixH      = 34;
        static constexpr int kMixGap    = 6;

        // The pedal's one always-on control, built by hand rather than through
        // buildCell: the mix is a bar, not a dial, and a dial in a 34px strip
        // would be 11px across - see FxMixBar.
        //
        // A null name builds the fixed bar. It is not cell-like - it has no
        // parameter, so it is not modulatable and the two walks below must skip
        // it, or a source dragged in the air would light up the equalizer's bar
        // with a promise it cannot keep.
        void buildMixCell (const char* name)
        {
            FxMixBar* c = nullptr;
            if (name == nullptr)
            {
                c = new FxMixBar (proc_, spec_.accent.base);
            }
            else
            {
                if (! hasEngineControl (proc_, name) || detailsFor (name) == nullptr)
                    return;
                c = new FxMixBar (proc_, name, spec_.accent.base);
            }
            cardCells_.push_back ({ c, c, -1, name != nullptr });
            addAndMakeVisible (c);
        }

        void buildCell (const std::string& name, std::vector<Cell>& into, int group,
                        const GroupSpec& groupSpec)
        {
            if (! hasEngineControl (proc_, name))
                return;
            const auto* d = detailsFor (name);
            if (d == nullptr)
                return;

            Cell cell;
            cell.group = group;
            cell.param = name;

            //  The group's gate, if it has one, becomes this cell's gate: a
            //  group is shown or hidden whole (GroupSpec::gateParam), and the
            //  band cannot ask the Layout - it holds cells, not specs. Captured
            //  by pointer to the processor rather than by reference to proc_ so
            //  the copy the band keeps stays valid to read; the pedal outlives
            //  every copy of this cell, and the processor outlives the pedal.
            if (! groupSpec.gateParam.empty())
            {
                auto* proc = &proc_;
                const std::string gateName = groupSpec.gateParam;
                const std::vector<int> gateValues = groupSpec.gateValues;
                cell.visible = [proc, gateName, gateValues]
                {
                    const int v = juce::roundToInt (engineRawValue (*proc, gateName));
                    return std::find (gateValues.begin(), gateValues.end(), v)
                           != gateValues.end();
                };
            }

            //  And the per-cell gates, one level down (CellGate): the flanger's
            //  free-rate dial is drawn only while the source is Seconds, and
            //  taken away under Tempo, where nothing reads it. Suffix-matched,
            //  like every other name comparison in this file, so a gate never
            //  has to know the pedal's prefix.
            for (const auto& gate : groupSpec.cellGates)
            {
                if (! juce::String (name).endsWith (juce::String ("_") + gate.param))
                    continue;

                auto* proc = &proc_;
                const std::string gateName = gate.gateParam;
                const std::vector<int> gateValues = gate.gateValues;
                auto asks = [proc, gateName, gateValues]
                {
                    const int v = juce::roundToInt (engineRawValue (*proc, gateName));
                    return std::find (gateValues.begin(), gateValues.end(), v)
                           != gateValues.end();
                };

                //  Both a group gate and a cell gate on one cell is not used
                //  today, but "one of the two says no" is the only answer that
                //  cannot offer a dead knob, so they are ANDed rather than the
                //  second quietly overwriting the first.
                if (cell.visible)
                {
                    auto groupGate = cell.visible;
                    cell.visible = [groupGate, asks] { return groupGate() && asks(); };
                }
                else
                {
                    cell.visible = asks;
                }

                break;
            }

            //  The one enum that gets a list instead of a dropdown. Four rows
            //  need room, so the cell also takes the drawer's full height - see
            //  DetailCell::fullRows, which is what buys the rows their 24px.
            if (name == "compressor_enabled_bands")
            {
                auto* c = new ModeCell (proc_, name, spec_.accent.base);
                cell.comp = c;
                cell.sync = c;
                cell.fullRows = true;
                cells_.add (c);
            }
            else if (isSwitch (*d))
            {
                auto* c = new SwitchCell (proc_, name, spec_.accent.base);
                cell.comp = c;
                cell.sync = c;
                //  A switch's chip form says its state in words; see SwitchCell.
                cell.chipMode = [c] (bool on) { c->setChipMode (on); };
                cells_.add (c);
            }
            else if (isChoice (*d))
            {
                auto* c = new ChoiceCell (proc_, name, spec_.accent.base);
                //  A dropdown's caption sits above its box on a page, where a
                //  tall row reads the line as a header - but the band is a
                //  *row* of peers, and its neighbours are knobs, whose caption
                //  is under the dial. Two directions in one row read as a
                //  mistake: "ENABLED BANDS" floats over its box while "ATTACK"
                //  sits under its dial, so the one cell that is a header looks
                //  like it belongs to a different grid. Compact puts this
                //  caption on the same edge as everybody else's, and it costs
                //  nothing else - a choice cell has no dial to lose, which is
                //  the only thing compact changes on a knob.
                c->setCompact (true);
                cell.comp = c;
                cell.sync = c;
                cell.setCaption = [c] (const juce::String& t) { c->setCaptionText (t); };
                //  A dropdown's chip form: the cell draws the name and the chosen
                //  word, the combo keeps only its hit area. See ChoiceCell.
                cell.chipMode = [c] (bool on) { c->setChipMode (on); };
                cells_.add (c);
            }
            else
            {
                auto* c = new KnobCell (proc_, name, spec_.accent.base, spec_.accent.tip);

                // The band is the last place the number was still resident. The
                // train gave its box up for height a 34px row could not spare,
                // and the dock and the pages gave theirs up so that every
                // parameter with a control carries a reading (see
                // ParamPanel::setFloatingReadouts). Here it is neither: the row
                // has the room, and the box was spending it on a second copy of
                // what the dial's own position already says. Dropping it hands
                // the whole cell to the dial - NoTextBox and "the dial gets the
                // height" are one act, see ControlKnob::setCompact - so the dial
                // goes from 37 to 49, which is exactly the 12 the box held.
                //
                // ⚠ And it has to stop there. 49px *is* the whole knob area of a
                // 60px row, and the band has no vertical inset to fall back on
                // (FxDetail::resized: `reduced (2, 0)`), so a dial that takes all
                // of it puts its value arc on the panel's top border. That is
                // what the band looked like between this call and the one below
                // - the top row's arcs sat on the frame. Four pixels a side is
                // what is left between the arc and the border, and the dial is
                // still 4px larger than the 37 it was before the number moved.
                c->setFloatingReadout (true);
                c->setDialInset (4);

                //  The chip form, for the pilot layout. The dial hides and the
                //  cell draws its name above its number instead; the value keeps
                //  the engine's own text (decimals -1) rather than the bar's
                //  whole-number rounding, because a cutoff printed as "1" is a
                //  number with its unit quietly deleted.
                cell.chipMode = [c] (bool on)
                {
                    c->setReadoutBar (on);
                    c->setStackedReadout (on);
                    c->setFloatingReadout (! on);
                    c->setDialInset (on ? 0 : 4);
                    if (on)
                        c->setReadoutDecimals (-1);
                };

                cell.comp = c;
                cell.sync = c;
                cell.setCaption = [c] (const juce::String& t) { c->setCaptionText (t); };
                cells_.add (c);
            }

            //  FILTER FX's formant five are the only cells on this page whose
            //  captions cannot be read off their own names. Two of them collide
            //  with TONE's: the shared table pins RESONANCE to RESO (it is 96px
            //  of cell, so the word fits, but the dial is not what the cell is
            //  short of) and ControlCells pins the formant one to RESO as well -
            //  correctly, because in the FILTER column a chip above the row
            //  already says FORMANT. The band has no chip, and under the Formant
            //  model it shows both, so it would draw two cells called RESO and a
            //  TRANS beside a BLEND TRANS. F.'s what the plate under the pedal
            //  is already called, so it costs two letters to say which family
            //  the cell belongs to.
            if (cell.setCaption != nullptr
                && juce::String (name).startsWith ("filter_fx_formant_"))
            {
                static const std::pair<const char*, const char*> kFormantCaptions[] = {
                    { "filter_fx_formant_x",         "F.X"     },
                    { "filter_fx_formant_y",         "F.Y"     },
                    { "filter_fx_formant_transpose", "F.TRANS" },
                    { "filter_fx_formant_resonance", "F.RESO"  },
                    { "filter_fx_formant_spread",    "F.SPREAD" },
                };
                for (const auto& entry : kFormantCaptions)
                    if (name == entry.first)
                        cell.setCaption (entry.second);
            }

            addAndMakeVisible (cell.comp);
            into.push_back (cell);
        }

        // The pedal's picture, built on demand because each pedal needs two of
        // them - see the constructor. `editable` is the whole difference: the
        // band's copy takes the mouse (ModDropTarget-style parameter drags),
        // the card's copy leaves it alone so a press lands on the pedal and
        // selects it.
        //
        // The three names are composed here rather than at each use, but only
        // the first and third are ever null-safe by construction: `viewPrefix`
        // and `viewSuffix` are set on the two kinds drawn from a filter section
        // and are null on the stack and the shaper, which name their own
        // parameters. A std::string built from a null pointer is **not** an
        // empty string - it is undefined, and reading these two straight is what
        // segfaulted the editor the moment a pedal with no view prefix was
        // given a picture.
        std::unique_ptr<EngineView> buildView (bool editable) const
        {
            if (spec_.view == fxpedals::PedalView::none)
                return nullptr;

            const std::string prefix (spec_.viewPrefix != nullptr ? spec_.viewPrefix : "");
            const std::string second (spec_.viewSuffix != nullptr ? spec_.viewSuffix : "");
            const std::string gate (spec_.prefix);

            std::unique_ptr<EngineView> v;
            switch (spec_.view)
            {
                case fxpedals::PedalView::response:
                    //  F.FX is the only pedal with this picture (pedalSpecs,
                    //  the single PedalView::response), and the only one that
                    //  gets the master bus drawn behind it - a resonance peak
                    //  can be landed on a harmonic instead of guessed at, which
                    //  is the one thing this curve alone cannot show. Keyed on
                    //  the prefix rather than on the view type so a second
                    //  filter picture added later does not silently inherit it.
                    //
                    //  The same prefix decides the wheel (2026-11-21): on this
                    //  pedal the dot had two drag axes and a notch that turned
                    //  the resonance - a number the corner rail already shows -
                    //  while `blend`, the morph axis that changes the shape of
                    //  the curve, was reachable only from the drawer one row
                    //  away. The notch goes to the blend here; the merged FILTER
                    //  column has no blend and keeps its resonance.
                    {
                        const bool isFxFilter =
                            std::string (spec_.prefix != nullptr ? spec_.prefix : "") == "filter_fx_";
                        v = std::make_unique<FilterResponseView> (
                                proc_, prefix, second, isFxFilter,
                                isFxFilter ? std::string ("blend") : std::string());
                    }
                    break;
                case fxpedals::PedalView::chorus:
                    //  Takes the gate, not a view prefix: the chorus view names
                    //  its own parameters (`delay_1`, `voices`, `delays1..4`) and
                    //  only needs to know which effect has to be running for
                    //  `on` to mean anything.
                    v = std::make_unique<FxChorusView> (proc_, spec_.accent, gate);
                    break;
                case fxpedals::PedalView::sections:
                    // The gate is the pedal's own prefix here, not a view
                    // prefix: a stack names all of its bands and the only
                    // thing it needs from the spec is which effect has to be
                    // running for the readouts to mean anything.
                    v = std::make_unique<FxSectionStackView> (proc_, spec_.accent, gate);
                    break;
                case fxpedals::PedalView::delay:
                    // Takes the gate, unlike the reverb: a switched-out delay
                    // publishes nothing, and the picture has to say "these are
                    // the times you set, nothing is running" rather than dim a
                    // tail that does not exist.
                    v = std::make_unique<FxDelayView> (proc_, spec_.accent, gate);
                    break;
                case fxpedals::PedalView::reverb:
                    // Same shape as the two above - the view knows which
                    // parameters a reverb is made of, and takes only the accent
                    // and the gate.
                    v = std::make_unique<FxReverbView> (proc_, spec_.accent);
                    break;
                case fxpedals::PedalView::shape:
                    v = std::make_unique<FxDistortionView> (proc_, spec_.accent, gate);
                    break;
                case fxpedals::PedalView::compressor:
                    // Same as `sections`: the compressor names all three of
                    // its bands itself and takes nothing from the spec but
                    // which effect has to be running.
                    v = std::make_unique<FxCompressorView> (proc_, spec_.accent, gate);
                    break;
                case fxpedals::PedalView::comb:
                    v = std::make_unique<FxCombView> (proc_, spec_.accent);
                    break;
                case fxpedals::PedalView::phaser:
                    v = std::make_unique<FxPhaserView> (proc_, spec_.accent);
                    break;
                case fxpedals::PedalView::shift:
                    // Takes the gate, unlike the comb and the phaser: those
                    // two draw a shape the engine's own readouts are already
                    // in, but a shifter's picture is a *value* per channel,
                    // and an unlit shifter must read as "the offsets are
                    // these, but nothing is running" rather than as a lie.
                    v = std::make_unique<FxShiftView> (proc_, spec_.accent, gate);
                    break;
                case fxpedals::PedalView::none:
                default:
                    break;
            }

            if (v != nullptr)
                v->setEditable (editable);
            return v;
        }

        static void hint (juce::Component* comp, bool on)
        {
            if (auto* t = dynamic_cast<moddrag::ModDropTarget*> (comp))
                on ? t->beginDragHint() : t->endDragHint();
        }

        static void matrix (juce::Component* comp, const std::function<void()>& fn)
        {
            if (auto* t = dynamic_cast<moddrag::ModDropTarget*> (comp))
                t->setShowInMatrixHandler (fn);
        }

        ErraSynthAudioProcessor& proc_;
        const fxpedals::PedalSpec& spec_;
        std::unique_ptr<FxLed> led_;
        // The pedal's picture, twice over: the one the card draws, and the one
        // the detail band borrows while this pedal is selected. EngineView
        // rather than a concrete type because there are eight kinds of picture
        // on this page.
        std::unique_ptr<EngineView> view_;         // the card's mini map
        std::unique_ptr<EngineView> detailView_;   // the band's, draggable
        juce::Label name_;
        juce::Rectangle<int> body_;    // the well, set in resized(), read in paint()
        juce::Rectangle<int> plate_;   // the name plate, same
        // What the card shows besides the picture: the mix bar, on all ten -
        // live on the nine that have a mix parameter, fixed on the equalizer. A
        // vector rather than a single pointer so the two walks that fan out over
        // a pedal's controls (drop hint, show-in-matrix) cover it without a
        // special case; the fixed bar carries modulatable=false and is skipped
        // by both.
        std::vector<Cell> cardCells_;
        std::vector<Cell> fullCells_;
        juce::OwnedArray<juce::Component> cells_;
        bool selected_ = false;
        bool on_ = true;
    };

    // ---- the detail band ----------------------------------------------------
    //  The other half of the trade the faces made. Ten faces of four knobs used
    //  to spend the whole 299px band and put 40 of this page's 116 effect
    //  parameters on screen, with the other 76 built but never shown. Cutting
    //  the faces down to a picture and a mix frees 131px, and this is what it
    //  buys: the selected pedal's *whole* Layout, two rows deep and as many
    //  columns as its groups need, at the same 37px dial the faces used to use.
    //
    //  The count that goes on the faces is now 9 rather than 40, and that is the
    //  honest number rather than a loss: the four knobs a face used to carry
    //  were the same four the band drew, a shortcut to the band and not a second
    //  set of parameters. What a face is *for* is telling one pedal from another
    //  - and a picture does that better than four dials whose names are cut to
    //  "F.CUT" at 10px.
    //
    //  Two rows is not a style choice - it is what 125px affords at dial 37.
    //  Eleven columns is what the widest pedal needs: the compressor's 19
    //  parameters are four groups of 4/5/5/5, and two rows turn those into
    //  2+3+3+3 = 11 columns. The band has exactly that many, with three cells
    //  to spare, so no effect needs a segment selector to reach its own
    //  parameters and none is built; the Layout's own `columns` field stays a
    //  hint for the train.
    //
    //  Groups are separated by a seam, and - on the pedals that list themselves
    //  in bandShowsGroupHeaders - also named across the top. Naming them was
    //  rejected once on cost: a header is 11px out of the 125, which takes the
    //  dial from 41 to 36. That is the right answer for most of this page, and
    //  the wrong one for the compressor, whose captions then fit: eleven columns
    //  of 78px holding nineteen characters of which the first one is the group's
    //  own name repeated five times. There it buys 10px captions for 5px of
    //  dial, and the seam alone was never enough to say where LOW ends.
    //  The drawer's handle. It rides on the drawer's own edge rather than the
    //  band's, so it is always the thing that just moved; and it is 20px of a
    //  1036px band, which is cheap enough to keep on screen when the drawer is
    //  shut - the only way a closed drawer can say that it exists.
    //
    //  Twenty pixels is thin enough to be missed, and since every pedal now
    //  keeps its dials behind one, "missed" means the parameters are invisible.
    //  So it lights up under the pointer, in the selected pedal's own accent,
    //  and it carries a tooltip that counts what is behind it - the tab is the
    //  whole of what a shut drawer says, and one caret alone was not saying
    //  enough.
    class DrawerTab : public juce::Component,
                      public juce::SettableTooltipClient
    {
    public:
        std::function<void()> onClick;

        void setOpen (bool open)
        {
            if (open == open_)
                return;
            open_ = open;
            repaint();
        }

        //  The slot, not the colour it resolves to: the tab has to follow a
        //  skin change like every other widget, and a juce::Colour copied in
        //  here would be a copy of the table as it was when the pedal was
        //  selected. See ostheme::ThemeColour.
        void setAccent (ostheme::ThemeColour c)
        {
            if (c.id == accent_.id)
                return;
            accent_ = c;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            if (r.getWidth() < 4.0f || r.getHeight() < 12.0f)
                return;

            const auto body = r.reduced (2.0f, 3.0f);
            g.setColour (osui::kBody.withAlpha (hover_ ? 0.80f : (open_ ? 0.55f : 0.30f)));
            g.fillRoundedRectangle (body, 4.0f);

            //  The accent is what separates "a tab I have not noticed" from "a
            //  tab under my pointer" - at 20px there is no room to enlarge a
            //  hit target, so the colour is the affordance.
            if (hover_)
            {
                g.setColour (accent_.withAlpha (0.30f));
                g.fillRoundedRectangle (body, 4.0f);
            }

            //  One caret, not a chevron pair: closed it points at the drawer,
            //  open it points back at the picture.
            const float cx = r.getCentreX();
            const float cy = r.getCentreY();
            const float d  = 4.0f;

            juce::Path p;
            if (open_)
            {
                p.startNewSubPath (cx + 1.5f, cy - d);
                p.lineTo (cx - d + 1.5f, cy);
                p.lineTo (cx + 1.5f, cy + d);
            }
            else
            {
                p.startNewSubPath (cx - 1.5f, cy - d);
                p.lineTo (cx + d - 1.5f, cy);
                p.lineTo (cx - 1.5f, cy + d);
            }

            g.setColour (osui::kBodyText.withAlpha (hover_ ? 1.0f : 0.8f));
            g.strokePath (p, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved,
                                                         juce::PathStrokeType::rounded));
        }

        //  Deliberately *not* `mouseWasDraggedSinceMouseDown`, which the pedal
        //  faces use to tell a click from a drag onto another slot. There is no
        //  drag to tell apart here - the tab opens or shuts and does nothing
        //  else - and the test is measured against a 5px threshold on a 20px
        //  target, so a hand that moves a few pixels while pressing a tab it
        //  can barely see gets nothing at all. The press is taken on mouseDown
        //  and only honoured if the pointer is still on the tab, which is the
        //  gesture a person means.
        void mouseDown (const juce::MouseEvent& e) override
        {
            pressed_ = ! e.mods.isPopupMenu();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const bool open = pressed_ && ! e.mods.isPopupMenu()
                              && getLocalBounds().contains (e.getPosition());
            pressed_ = false;

            if (open && onClick != nullptr)
                onClick();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            //  Off the tab with the button down is a gesture that has chosen
            //  not to be this one.
            if (! getLocalBounds().contains (e.getPosition()))
                pressed_ = false;
        }

        void mouseEnter (const juce::MouseEvent&) override
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            if (! hover_)
            {
                hover_ = true;
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hover_)
            {
                hover_ = false;
                repaint();
            }
        }

    private:
        bool open_ = false;
        bool hover_ = false;
        bool pressed_ = false;
        ostheme::ThemeColour accent_;   // the selected pedal's, per show()
    };

    class FxDetail : public juce::Component
    {
    public:
        FxDetail (ErraSynthAudioProcessor& proc) : proc_ (proc)
        {
            // The band itself never reacts to the mouse, but the controls it
            // hosts must: the second argument is "children still get clicks".
            // Passing false for both leaves a plausible-looking band whose
            // knobs are all dead.
            setInterceptsMouseClicks (false, true);

            tab_.onClick = [this] { setDrawerOpen (! drawerOpen_); };
            addAndMakeVisible (tab_);

            //  A drawer is a state, and a state a screenshot cannot reach is a
            //  state nobody has looked at. Mouse injection on this machine has
            //  been broken since October, so the band can be told to start open -
            //  and, with "2", to start shut and open itself once, which is the
            //  path a click takes and the one that was empty when it was first
            //  wired up: cells hidden by the shut layout were never shown again.
            const auto mode = juce::SystemStats::getEnvironmentVariable ("ERRA_FX_DRAWER", "0");
            drawerOpen_ = mode == "1";
            tab_.setOpen (drawerOpen_);

            if (mode == "2")
                juce::Timer::callAfterDelay (2500,
                    [safe = juce::Component::SafePointer<FxDetail> (this)]
                    {
                        if (safe != nullptr)
                            safe->setDrawerOpen (true);
                    });
        }

        // Two rows is what 131px affords at dial 40, and it is the default. A
        // pedal may ask for one: the compressor's grid drops to six cells when
        // its twelve geometric parameters move onto the picture, and six cells
        // that each keep a row to themselves buy the picture its 426px.
        static constexpr int kRows   = 2;
        // ...but a single row that filled the band would draw a 95px dial,
        // which is not more readable, only louder. One row stops here and is
        // centred in what is left.
        static constexpr int kRowMaxH = 80;
        static constexpr int kHeaderH = 11;  // the group names, on a 4+ group band
        static constexpr int kPlateW = 44;   // the selected pedal's name plate
        static constexpr int kCellGap = 4;
        //  The chip row's own height, and it is the same 34 the train gives a
        //  readout bar (ModuleTrain.h) - one shape for "a parameter with its
        //  number on one line" wherever it appears.
        static constexpr int kChipH = 34;

        //  ---- the drawer -----------------------------------------------------
        //  Every pedal keeps its parameter grid off the band until asked. Shut,
        //  the picture has all 968px; open, a column of cells slides in on the
        //  right and the picture gives up that width, but *not* its height: the
        //  drawer is a column beside the picture, never a strip under it, so
        //  the vertical scale is the same number of pixels per dB either way
        //  and the picture does not jump when the drawer moves.
        //
        //  The width is measured from the grid the pedal actually has rather
        //  than fixed at what the widest one needs. kDrawerCellW is the one
        //  number taken from the EQ, where it was derived: 50px a cell is what
        //  puts a 40px dial in a 63px row - the largest that row affords - and
        //  the EQ's twelve parameters are six columns of it, three groups of
        //  two. Held still, that came to 332 of the band's 968.
        //
        //  Six columns is not what the other nine have. The delay's 4/3/3/1
        //  wants seven and the distortion's 2/4 wants three, and a fixed width
        //  would make the narrow pedals pay 200px of picture for air the cells
        //  do not use. So the width follows the grid: 164 for DIST, 392 for
        //  DELAY, 332 for the EQ. See measureDrawer() for the arithmetic and
        //  its floor, which is the picture's own minimum.
        //  The drawer's cell width, and it is set by the *caption* rather than by
        //  the dial. A 40px dial needs 50px of cell; "HIGH SHELF G" at the
        //  caption's 10px needs 66. At 50 the captions of adjacent cells overlap
        //  into one unreadable line - measured 2026-11-15, "DELAY 2" and
        //  "FEEDBACK" printed on top of each other as "DEEBACK", and the reverb's
        //  five groups ran together across the whole drawer. 72 is the widest
        //  caption in the ten layouts plus its margins, so no cell has to
        //  squeeze and none has to clip.
        static constexpr int kDrawerCellW  = 72;
        static constexpr int kDrawerTabW   = 20;
        static constexpr int kDrawerGroupGap = 10;

        // A cell wider than this is not a bigger knob, just a roomier cell: the
        // widest pedal needs 11 columns of the 988 and the sparsest four, so
        // without a cap the four would stretch to 244 apiece and read as islands
        // in a field. The cap is only ever applied to a pedal that brought a
        // picture, because the width it frees is what the picture is for - the
        // other nine keep the whole width, and so does F.FX itself if what is
        // left over would be too narrow to draw a curve in.
        static constexpr int kCellMaxW = 96;
        // The widest a cell may be. A dial here is stopped by the row height
        // (kRowMaxH 80 - caption - inset = 61), so a cell wider than this is
        // nothing but air between two knobs - and on the one pedal that brought
        // a picture, that air is the picture's. See fxpedals::bandCellMaxW.
        int cellMaxW_ = kCellMaxW;

        // Where narrowing a cell stops being free. A dial is
        // min (cell width, row height - 11 - 12) and the row is 63, so a cell
        // down to 37 still draws the same dial it did at 96 - which is why the
        // compressor's eleven columns can give up 8px each to buy its picture
        // without losing a pixel of any knob. Below the floor the cells would
        // start shrinking the dials, and the answer is to draw no picture.
        static constexpr int kCellMinW = 37;
        static constexpr int kViewGap  = 6;
        static constexpr int kViewMinW = 80;

        //  Whether this band has a drawer at all - decided by show(), from the
        //  pedal. Every pedal asks for one now (fxpedals::bandUsesDrawer); the
        //  flag stays because the tab, the layout and paint all branch on it,
        //  and ERRA_FX_NO_DRAWER=1 is a real state they have to render.
        bool drawerOpen() const { return drawerOpen_; }

        //  Refused while a picture is being dragged: the drawer changes the
        //  picture's width, every handle is re-derived from it, and a handle
        //  that moves out from under a held button is a drag that silently
        //  becomes a different parameter's drag. JUCE already routes a whole
        //  gesture to the component it started on, so the guard is here rather
        //  than in the view - the tab simply does not open mid-gesture.
        void setDrawerOpen (bool open)
        {
            if (! usesDrawer_ || open == drawerOpen_)
                return;

            drawerOpen_ = open;
            tab_.setOpen (open);
            updateTabHint();
            resized();

            //  The drawer is a state the band's own line (`detail screen ...`)
            //  does not report, because that line is published by the strip's
            //  layout and opening a drawer is not a relayout of the strip. A
            //  probe that presses the tab and then reads the old line concludes
            //  the press did nothing - measured 2026-11-15, twice, on a drawer
            //  that had in fact opened. So the state says itself here, and it
            //  says where the handle now is: the handle moves with every press,
            //  and it is the thing a reader has to aim at to press it again.
            //  Screen coordinates, so it is the same frame as `detail screen`.
            if (moddrag::traceEnabled() && isShowing())
                moddrag::trace ("detail      drawer " + juce::String (open ? 1 : 0)
                                + "  pedal " + title_
                                + "  cells " + juce::String ((int) cells_.size())
                                + "  tab " + tab_.getScreenBounds().toString());
        }

        // Published for the layout trace. Page-level assertions ("this pedal
        // reaches all 19 of its parameters") want the counts the band actually
        // laid out, not the ones the Layout asked for.
        int cellCount() const { return (int) cells_.size(); }

        int columnCount() const
        {
            //  The drawer's packing, not the grid's: it is the drawer's columns
            //  the trace is asked about, and the two disagree as soon as a cell
            //  spans both rows.
            int cols = 0;
            for (int g = 0; g < (int) groups_.size(); ++g)
                cols += columnsInGroup (g);
            return cols;
        }

        // Where the picture ended up, in the band's own coordinates, or 0 0 0 0
        // on a pedal that brought none. Published for the trace: "F.FX is
        // selected" and "F.FX is selected and its curve has no room" are two
        // different states that cells/cols alone cannot tell apart.
        juce::Rectangle<int> viewBounds() const
        {
            return view_ != nullptr ? view_->getBounds() : juce::Rectangle<int>();
        }

        void show (const juce::String& title, ostheme::ThemeColour accent,
                   const Layout& layout,
                   std::vector<DetailCell> cells,
                   juce::Component* view,
                   bool groupHeaders = false,
                   int rows = kRows,
                   int cellMaxW = 96,
                   bool chips = false,
                   bool drawer = false)
        {
            rows_ = juce::jlimit (1, kRows, rows);
            chips_ = chips;
            usesDrawer_ = drawer;
            tab_.setVisible (drawer);
            tab_.setOpen (drawerOpen_);
            tab_.setAccent (accent);
            //  A chip row is one row by definition: the chips are 34 tall and the
            //  picture takes everything above them, so a two-row grid would have
            //  nowhere to go.
            if (chips_)
                rows_ = 1;
            cellMaxW_ = juce::jmax (kCellMinW, cellMaxW);
            for (auto& c : cells_)
                c.comp->setVisible (false);

            //  The form each cell takes. Done before the layout so the widths the
            //  layout measures are the widths the cells will draw in.
            for (const auto& c : cells)
                if (c.chipMode)
                    c.chipMode (chips_);

            // addChildComponent takes each control away from the pedal it was
            // built in without touching ownership: the pedal's OwnedArray still
            // owns it, which is what keeps it syncing to the engine while it is
            // off screen on some other pedal.
            //
            // Visibility is not set here any more: a gated group's cells have to
            // be asked first, and applyGates is the only place that decides what
            // the band is showing. `all_` is that whole list - the pedal's cells
            // as handed over - and `cells_` stays the subset on screen, which is
            // what resized and the seam walk read.
            for (const auto& c : cells)
                addChildComponent (*c.comp);

            all_ = std::move (cells);
            title_ = title;
            accent_ = accent;

            //  The band is the selected pedal's panel, and the two things it is
            //  made of are its accent (the name plate down the left) and the
            //  palette's widget surface. Neither went through `skinColour`, so
            //  the whole 1036x131 rectangle used to answer `pageBg` - the same
            //  bug as the cards, one level down, and worse here: the band is
            //  where a selected pedal's identity is spelled out.
            //
            //  Re-recorded on every show(), because the accent follows the
            //  selection. A stale record would offer the previous pedal's colour
            //  on the new pedal's band, which is a wrong answer rather than a
            //  missing one.
            ostheme::skinSlot (*this, accent_, 0);
            ostheme::skinSlot (*this, osui::kWidgetBg, 1);

            // The picture changes hands the way the knobs do: the pedal keeps
            // the ownership and the polling, the band only gives it a rectangle.
            // The old one is hidden rather than removed, so walking along the
            // chain costs a visibility flag instead of a reparent.
            if (view_ != nullptr && view_ != view)
                view_->setVisible (false);
            view_ = view;
            if (view_ != nullptr)
            {
                addChildComponent (*view_);
                view_->setVisible (true);
            }

            // The group count is not known until the gates have been asked, so
            // it is counted in applyGates - which also lays the band out.
            groups_.assign (layout.size(), 0);
            titles_.clear();
            for (const auto& g : layout)
                titles_.push_back (g.title);

            //  A band that has its group names drawn also drops the word the
            //  header now says from every caption under it - see
            //  fxpedals::bandShowsGroupHeaders for which pedals and why, and
            //  shortenCaptions for how the word is found.
            headers_ = groupHeaders;

            applyGates();
        }

        //  Which cells the band is showing, and where. One walk over `all_`,
        //  asking each cell's gate, then the count resized() and the seam walk
        //  read. Cheap enough to run whenever a gate changes, which is why the
        //  band does not try to keep the two lists in step any other way.
        void applyGates()
        {
            cells_.clear();
            cells_.reserve (all_.size());

            for (auto& c : all_)
            {
                const bool on = ! c.visible || c.visible();
                if (c.comp != nullptr)
                    c.comp->setVisible (on);
                if (on)
                    cells_.push_back (c);
            }

            groups_.assign (titles_.size(), 0);
            for (const auto& c : cells_)
                if (c.group >= 0 && c.group < (int) groups_.size())
                    ++groups_[(size_t) c.group];

            // After the counts, because a header only exists for a group that
            // has cells left.
            if (headers_)
                shortenCaptions();

            applyDeadAlpha();
            updateTabHint();
            resized();
            repaint();
        }

        //  A dial whose parameter nothing is reading right now gets half alpha
        //  - the same language ParamPanel::applyAlpha uses for the same fact,
        //  and the reason both call osui::controlIsDead rather than each
        //  carrying a list. On this page the case that matters is the chorus's
        //  FREQ: `createTempoSyncSwitch` reads `chorus_frequency` only while
        //  `chorus_sync` is 0 (Seconds), and the chip at the top-left of the
        //  ring sits one row above the dial it retires. Measured 2026-11-21:
        //  the shipped default is sync = 1, so FREQ is dead until that chip is
        //  switched - which is why it looked like a knob that did nothing.
        //
        //  Dimmed, not disabled: the dial still turns, still takes a modulation
        //  drop, still writes its value, and switching the chip back makes the
        //  number mean something again. Only the claim that it *is* meaningful
        //  is withdrawn.
        //
        //  Walks `all_`, not `cells_`. `cells_` is a *copy* of the cells that
        //  passed their gate (applyGates pushes it), so a flag written there is
        //  invisible to syncGates - which reads the cell it kept in `all_` and
        //  would compare against a flag that never moves. Measured: with the
        //  copy updated, TEMPO (dead) was detected but switching back to
        //  Seconds was not, and the dial stayed dim until something else
        //  relaid the band.
        void applyDeadAlpha()
        {
            for (auto& c : all_)
            {
                if (c.comp == nullptr)
                    continue;

                const bool dead = controlIsDead (proc_, c.param);
                if (dead == c.dead)
                    continue;

                c.dead = dead;
                c.comp->setAlpha (dead ? 0.5f : 1.0f);
            }

            //  Which cells were retired, and for which parameter. The alpha is
            //  the only visible trace of this and a screenshot cannot say
            //  *why* a dial is dimmer, so the reason is published where a probe
            //  can read it - the same argument as `detail drawer` above. The
            //  driver and its value are printed too: "dead" without the number
            //  the rule read is a claim with nothing behind it.
            if (moddrag::traceEnabled() && isShowing())
            {
                juce::String line ("detaildead  ");
                line << title_ << "  cells " << juce::String ((int) cells_.size());
                for (const auto& c : all_)
                {
                    if (c.comp == nullptr || ! c.comp->isVisible())
                        continue;

                    line << "  " << c.param << "=" << (c.dead ? "DEAD" : "live");
                    if (const auto* rule = deadRuleFor (c.param))
                    {
                        const juce::String suffix (rule->cellSuffix);
                        const auto drv = c.param.substr (0, c.param.size()
                                                            - (size_t) suffix.length())
                                       + rule->driverSuffix;
                        line << "(" << drv << " " << juce::String (engineRawValue (proc_, drv), 2)
                             << " mask " << juce::String ((int) rule->deadWhen) << ")";
                    }
                }

                moddrag::trace (line);
            }
        }

        //  What the tab says about itself. Counted from `cells_` rather than
        //  from the Layout, because the number a player wants is how many knobs
        //  the pedal is actually offering - the compressor's gated FORMANT group
        //  is not behind the tab unless the model has formants, and a tooltip
        //  claiming thirteen when there are eight is worse than no tooltip.
        void updateTabHint()
        {
            if (! usesDrawer_)
                return;

            tab_.setTooltip ((drawerOpen_ ? "Hide the " : "Show the ")
                             + juce::String ((int) cells_.size()) + " parameters");
        }

        //  Called from the page's tick. The engine can change the model behind
        //  the band's back - a preset load, an import, the control port - and
        //  the gate has to be re-asked rather than trusted, or a band left on
        //  screen would keep drawing a FORMANT group the model no longer reads.
        //  Returns whether anything moved, so the caller can re-trace.
        bool syncGates()
        {
            bool changed = false;
            for (const auto& c : all_)
            {
                if (! c.visible)
                    continue;
                const bool on = c.visible();
                if (c.comp == nullptr || on != c.comp->isVisible())
                {
                    changed = true;
                    break;
                }
            }

            //  The other way the engine can change a cell behind the band's
            //  back without moving a gate: switching a chip makes a dial stop
            //  being read. Same re-ask, same cheapness - one control read per
            //  visible cell, and only until the first one disagrees.
            if (! changed)
                for (const auto& c : all_)
                {
                    if (c.comp == nullptr || ! c.comp->isVisible())
                        continue;
                    if (controlIsDead (proc_, c.param) != c.dead)
                    {
                        changed = true;
                        break;
                    }
                }

            if (changed)
                applyGates();
            return changed;
        }

        //  Takes each group's own word off its captions, leaving the header to
        //  say it once. The word is discovered rather than tabled: it is the
        //  first word every cell in the group agrees on, so COMP's low_* group
        //  yields LOW and its band_* group yields BAND (the compressor calls its
        //  middle band "band", not "mid") without either being written down
        //  here. A group whose cells agree on nothing - GLOBAL's enabled_bands /
        //  attack / release - keeps its captions untouched.
        void shortenCaptions()
        {
            for (int gi = 0; gi < (int) groups_.size(); ++gi)
            {
                juce::String lead;
                bool agree = true, first = true;
                for (const auto& c : cells_)
                {
                    if (c.group != gi || ! c.setCaption)
                        continue;
                    const auto words = juce::StringArray::fromTokens (
                        shortParamName (c.param), " ", "");
                    if (words.isEmpty()) { agree = false; break; }
                    if (first) { lead = words[0]; first = false; }
                    else if (words[0] != lead) { agree = false; break; }
                }

                if (! agree || lead.isEmpty())
                    continue;

                for (auto& c : cells_)
                {
                    if (c.group != gi || ! c.setCaption)
                        continue;
                    const juce::String caption (shortParamName (c.param));
                    if (caption.startsWith (lead + " ") && caption.length() > lead.length() + 1)
                        c.setCaption (caption.fromFirstOccurrenceOf (" ", false, false));
                }
            }
        }

        void resized() override
        {
            seams_.clear();
            groupRects_.clear();
            header_ = juce::Rectangle<int>();
            // No vertical inset. Two rows need 2 * 63 + 4 = 130 of the 131, so
            // an inset of even 1px drops the row to 62 and the dial to 39 -
            // and the point of the band is that its knobs near enough match the
            // faces' (dial 37). Horizontally there is room to inset; vertically
            // there is not.
            auto r = getLocalBounds();
            plate_ = r.removeFromLeft (kPlateW);
            auto area = r.reduced (2, 0);

            int cols = 0;
            for (int n : groups_)
                cols += columnsFor (n);
            if (cols <= 0 || cells_.empty() || area.getWidth() <= 0)
                return;

            //  The header row is paid for out of the two rows, which is the only
            //  place it can come from: 11 + 2 * 58 + 4 = 131 exactly, and 58 - 11
            //  (caption) - 8 (the dial's inset) leaves a 39px dial where it was
            //  41. That is the trade, stated: eleven pixels of group names for
            //  five pixels off every dial on the four-group pedals.
            header_ = headers_ ? area.removeFromTop (kHeaderH) : juce::Rectangle<int>();

            //  ---- the drawer ----------------------------------------------------
            //  On every pedal, the grid is what moves. Shut, the band is one
            //  picture at its full 968. Open, the picture keeps every pixel of
            //  its height and gives up the drawer plus the tab on the right to a
            //  column of cells - so the vertical scale never changes, 131px is
            //  the same pixels-per-dB either way, and the picture does not jump
            //  when the drawer moves. That is the whole reason this is a drawer
            //  and not a strip under the picture.
            if (usesDrawer_)
            {
                if (! drawerOpen_)
                {
                    //  Gated cells were made visible by applyGates; shut, they
                    //  are off screen rather than out of the band.
                    for (auto& c : cells_)
                        c.comp->setVisible (false);

                    tab_.setBounds (area.removeFromRight (kDrawerTabW));

                    if (view_ != nullptr)
                        view_->setBounds (area);

                    return;
                }

                auto drawer = area.removeFromRight (measureDrawer (area.getWidth()));
                tab_.setBounds (area.removeFromRight (kDrawerTabW));

                if (view_ != nullptr)
                    view_->setBounds (area);

                //  ...and back on screen. The shut branch above turns them off
                //  rather than taking them out, and nothing else turns them back
                //  on: applyGates does, but it only runs when a gate changes.
                //  Without this line a drawer opened by hand is an empty panel -
                //  it looked filled only when it started open, because the cells
                //  had never been hidden.
                for (auto& c : cells_)
                    c.comp->setVisible (true);

                const int groupsOn = countGroupsOn();
                const int totalCols = drawerColumns();
                if (totalCols <= 0 || groupsOn <= 0)
                    return;

                //  Every cell is kDrawerCellW unless the drawer had to be
                //  narrowed to keep the picture's floor, in which case they
                //  share what there is rather than overrun it.
                const int slack = drawer.getWidth()
                                  - kCellGap * (totalCols - groupsOn)
                                  - kDrawerGroupGap * (groupsOn - 1);
                const int cellW = juce::jmin (kDrawerCellW, slack / totalCols);
                const int cellH = (drawer.getHeight() - kCellGap) / 2;
                if (cellW <= 0 || cellH <= 0)
                    return;

                //  Two rows, filled **down each column first**. A group of n
                //  needs ceil(n / 2) columns and keeps them together, so a group
                //  of three comes out as two columns with the third cell under
                //  the first - the same rule the band used before the drawer,
                //  scaled to a 50px cell.
                //
                //  ★ The two axes are not interchangeable, which is the whole
                //  bug this loop had: `gcols` is ceil(n/2) *because* each column
                //  holds two cells, so the column index has to be i/2 and the
                //  row i%2. Written the other way round the positions only
                //  coincide for odd n (three cells: column 0 gets i=0 and i=2
                //  under it, both ways). For an even group of 2 - DIST's TYPE /
                //  TONE, REV's CHORUS pair, six pedals in all - it put both
                //  cells in *one row*, two columns wide, while still advancing
                //  the next group by one column: so the second cell landed
                //  exactly on top of the next group's first one. On screen that
                //  is a dial with two arcs and two captions printed over each
                //  other, plus an empty cell one column to the left, which is
                //  how it was found.
                size_t idx = 0;
                int x = drawer.getX();
                int gi = 0;
                for (int g = 0; g < (int) groups_.size(); ++g)
                {
                    const int n = groups_[(size_t) g];
                    if (n <= 0)
                        continue;

                    //  The column is the quotient and the row the remainder -
                    //  and a cell that spans both rows takes a column on its own
                    //  without using either counter. See columnsInGroup, which
                    //  counts the same way so the width and the placement cannot
                    //  disagree.
                    const int gcols = columnsInGroup (g);
                    int col = 0, row = 0;
                    for (int i = 0; i < n && idx < cells_.size(); ++i)
                    {
                        auto& c = cells_[idx++];

                        if (c.fullRows)
                        {
                            if (row != 0) { ++col; row = 0; }
                            c.comp->setBounds (x + col * (cellW + kCellGap),
                                               drawer.getY(),
                                               cellW, cellH * 2 + kCellGap);
                            ++col;
                            continue;
                        }

                        if (row == 2) { ++col; row = 0; }
                        c.comp->setBounds (x + col * (cellW + kCellGap),
                                           drawer.getY() + row * (cellH + kCellGap),
                                           cellW, cellH);
                        ++row;
                    }

                    x += gcols * cellW + (gcols - 1) * kCellGap + kDrawerGroupGap;

                    if (++gi < groupsOn)
                        seams_.push_back (x - kDrawerGroupGap / 2);
                }

                //  Every cell's rect, one line, so a test can ask the question
                //  the screen asked: do any two of them land on the same pixels?
                //  Two cells in one place is invisible from the source - both
                //  setBounds calls look right on their own - and from a
                //  screenshot it reads as "a dial with two arcs", which looks
                //  like a drawing bug rather than a layout one. See the column /
                //  row note above for the instance that produced it.
                if (moddrag::traceEnabled())
                {
                    juce::String line ("drawercells placed " + juce::String ((int) idx)
                                       + " of " + juce::String ((int) cells_.size())
                                       + " drawer " + drawer.toString());
                    for (size_t i = 0; i < idx; ++i)
                        line += "  [" + juce::String ((int) i) + "]"
                                + cells_[i].comp->getBounds().toString();
                    moddrag::trace (line);
                }
                return;
            }

            //  ---- the chip row --------------------------------------------------
            //  Every parameter on one 34px line along the bottom, the picture
            //  above it at the band's full width. This is the shape the audit
            //  argued for: the picture stops being paid for out of whatever the
            //  grid leaves, and the numbers stop being invisible.
            //
            //  131 = 34 (chips) + 6 (gap) + 91 (picture). The 6 is kViewGap, the
            //  same one the grid uses between itself and the picture, so the two
            //  layouts keep one spacing.
            if (chips_)
            {
                const int rowTop = area.getBottom() - kChipH;
                const int chipW = (area.getWidth() - kCellGap * (cols - 1)) / cols;
                if (chipW <= 0 || rowTop <= area.getY() + 8)
                    return;

                if (view_ != nullptr)
                    view_->setBounds (area.withBottom (rowTop - kViewGap));

                size_t idx = 0;
                int col = 0;
                groupRects_.clear();
                for (int n : groups_)
                {
                    const int gc = columnsFor (n);
                    if (gc <= 0)
                        continue;

                    for (int i = 0; i < n && idx < cells_.size(); ++i)
                        cells_[idx++].comp->setBounds (area.getX() + (col + i) * (chipW + kCellGap),
                                                       rowTop, chipW, kChipH);

                    col += gc;
                    if (col < cols)
                        seams_.push_back (area.getX() + col * (chipW + kCellGap) - kCellGap / 2);
                }
                return;
            }

            int cw = (area.getWidth() - kCellGap * (cols - 1)) / cols;
            int rh = (area.getHeight() - kCellGap * (rows_ - 1)) / rows_;
            if (rows_ == 1)
                rh = juce::jmin (rh, kRowMaxH);
            if (cw <= 0 || rh <= 0)
                return;

            // One row is centred in what the band has left; two rows start at
            // the top, because two rows already fill it.
            const int gridH = rh * rows_ + kCellGap * (rows_ - 1);
            const int rowTop = area.getY() + (rows_ == 1 ? (area.getHeight() - gridH) / 2 : 0);

            // The picture takes whatever the cap leaves. Capping the cells first
            // and handing the remainder over is what keeps the two from arguing
            // about the width: the grid below is laid out from `cw` either way,
            // and narrowing it is exactly how the picture gets its room.
            if (view_ != nullptr)
            {
                // The cap is a ceiling, so a pedal whose columns are already
                // narrower than it gets no room that way and has to buy the
                // picture by going *under* the cap. Walking down to the narrowest
                // cell that still draws the same dial is what lets the
                // compressor - eleven columns, the most of any pedal here, and
                // the reason it had no picture - reach the 80px a curve needs.
                // Every other pedal stops at the cap on the first test, so none
                // of their widths move.
                int capped = juce::jmin (cw, cellMaxW_);
                while (capped > kCellMinW
                       && area.getWidth() - (capped * cols + kCellGap * (cols - 1)) - kViewGap
                              < kViewMinW)
                    --capped;

                const int gridW = capped * cols + kCellGap * (cols - 1);
                const int viewW = area.getWidth() - gridW - kViewGap;
                if (viewW >= kViewMinW)
                {
                    cw = capped;
                    view_->setBounds (area.getRight() - viewW, area.getY(),
                                      viewW, area.getHeight());
                }
                else
                {
                    // Too little to be a picture: the grid keeps the whole width
                    // and the view is laid out at zero. It stays owned and it
                    // stays synced - it simply has no pixels.
                    view_->setBounds (area.getRight(), area.getY(), 0, area.getHeight());
                }
            }

            size_t idx = 0;
            int col = 0;
            groupRects_.clear();
            for (int n : groups_)
            {
                const int gc = columnsFor (n);
                if (gc <= 0)
                    continue;

                // Where this group's header goes: the strip above its own
                // columns, in the same x the first cell of the group starts at.
                groupRects_.push_back (juce::Rectangle<int> (
                    area.getX() + col * (cw + kCellGap), header_.getY(),
                    gc * cw + (gc - 1) * kCellGap, header_.getHeight()));

                for (int i = 0; i < n && idx < cells_.size(); ++i)
                {
                    const int row = i / gc;
                    const int c = i % gc;
                    cells_[idx].comp->setBounds (area.getX() + (col + c) * (cw + kCellGap),
                                                 rowTop + row * (rh + kCellGap),
                                                 cw, rh);
                    ++idx;
                }
                col += gc;

                // The seam sits in the gutter the next group starts after, so it
                // never eats into a cell.
                if (col < cols)
                    seams_.push_back (area.getX() + col * (cw + kCellGap) - kCellGap / 2);
            }
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            auto full = getLocalBounds().toFloat().reduced (0.5f);

            if (neu::on())
                neu::raised (g, getLocalBounds().toFloat().reduced (2.0f), 6.0f,
                             osui::kWidgetBg, 0.85f);
            else
            {
                g.setColour (osui::kWidgetBg);
                g.fillRoundedRectangle (full, 6.0f);
            }

            // The same accent bar the pedal draws, so the band reads as that
            // pedal's panel rather than as a page-level thing. The wash behind
            // it is what makes the plate an identity column rather than an
            // empty gutter: at 10% the accent cannot be mistaken for a control,
            // but the band's owner is legible from the far end of the page.
            g.setColour (accent_.withAlpha (0.10f));
            g.fillRoundedRectangle (plate_.toFloat(), 3.0f);
            g.setColour (accent_.withAlpha (0.9f));
            g.fillRoundedRectangle (plate_.toFloat().withWidth (3.0f), 1.5f);

            g.setColour (osui::kHeadingText);

            //  The name reads *down* the plate, one capital per line.
            //
            //  This column is 44 wide and 125 tall, so the two forms are not
            //  equally served by it: five capitals at 11px need 40px of width
            //  (no margin left for the accent bar) but only 75px of height. Set
            //  across, the word crowds the bar and leaves the lower two thirds
            //  of the plate empty; set down, it fills the column it is named
            //  after. The pitch is fitted rather than fixed so a four-letter
            //  pedal (DIST, F.FX) does not float at the top of a five-letter
            //  column's spacing.
            const int lines = juce::jmax (1, title_.length());
            const int pitch = juce::jlimit (9, 15, (plate_.getHeight() - 6) / lines);
            g.setFont (osui::labelFont ((float) juce::jmin (12, pitch - 2)));

            int nameY = plate_.getCentreY() - (pitch * lines) / 2;
            for (int i = 0; i < lines; ++i)
            {
                g.drawText (juce::String::charToString (title_[i]),
                            plate_.withTrimmedLeft (3).withY (nameY).withHeight (pitch),
                            juce::Justification::centred, false);
                nameY += pitch;
            }

            //  The group names, where the band is deep enough to have them. Ten
            //  pixels, centred over the group's own columns, in the same grey an
            //  off caption uses - a header is a label, not a control, and the
            //  only thing it must not do is look clickable.
            if (headers_ && ! header_.isEmpty())
            {
                g.setFont (osui::labelFont (10.0f));
                g.setColour (osui::kBodyText.withAlpha (0.80f));
                for (size_t i = 0; i < groupRects_.size() && i < titles_.size(); ++i)
                    if (titles_[i].isNotEmpty())
                        g.drawText (titles_[i], groupRects_[i],
                                    juce::Justification::centred, false);
            }

            //  Two pixels, not one. A group seam at 1px and 0.28 alpha is a
            //  suggestion; the eleven-column pedals (COMP is 2 + 3 + 3 + 3)
            //  need the eye to see where LOW ends and MID begins without
            //  reading "LOW" off every caption. The band has no vertical room
            //  for a group title - 2 x 60 + 4 = 124 of its 125 - so the seam is
            //  the only structure it can afford, and it has to carry it.
            g.setColour (osui::kBody.withAlpha (0.34f));
            for (int x : seams_)
                g.fillRect ((float) x, (float) plate_.getY() + 14.0f,
                            2.0f, (float) getHeight() - 22.0f);

            //  The drawer's own surface: one step darker than the band and
            //  bounded by the tab's edge, so it reads as something that slid in
            //  rather than as cells that happen to sit over there. Drawn after
            //  the seams, because a seam under a wash is a seam nobody sees.
            if (usesDrawer_ && drawerOpen_)
            {
                auto drawer = getLocalBounds().toFloat().reduced (2.0f);
                drawer.setLeft ((float) tab_.getRight());
                g.setColour (osui::kBody.withAlpha (0.06f));
                g.fillRoundedRectangle (drawer, 5.0f);
            }

            // neu has no borders: the band is raised off the page instead.
            if (! neu::on())
                g.drawRoundedRectangle (full, 6.0f, 1.0f);
        }

    private:
        // Two rows deep, so a group of n needs ceil (n / 2) columns. This is
        // deliberately not GroupSpec::columns - that number is the train's
        // business (how many knobs to put side by side in a 132px column) and
        // has nothing to say about a band this wide.
        int columnsFor (int n) const { return n <= 0 ? 0 : (n + rows_ - 1) / rows_; }

        //  The same question, answered from the cells rather than from the
        //  count, because one cell may take a column to itself on both rows
        //  (DetailCell::fullRows). Packing is the drawer's, not the grid's:
        //  two rows, filled down each column.
        //
        //  The two are not interchangeable once a full-height cell exists -
        //  a group of 1 normal + 1 full is two columns, where ceil (2/2) says
        //  one - so every caller that sizes or places the drawer asks this one,
        //  and only the paths that need a plain count keep columnsFor.
        int columnsInGroup (int gi) const
        {
            int cols = 0, row = 0;
            for (const auto& c : cells_)
            {
                if (c.group != gi)
                    continue;
                if (c.fullRows)
                {
                    if (row != 0) { ++cols; row = 0; }
                    ++cols;
                }
                else
                {
                    if (row == 2) { ++cols; row = 0; }
                    ++row;
                }
            }
            if (row != 0)
                ++cols;
            return cols;
        }

        //  ---- the drawer's arithmetic ----------------------------------------
        //  Every one of the three is asked of the *same* two numbers (how many
        //  columns the grid needs, how many groups own them), because the width,
        //  the cell width and the seams have to agree to the pixel or the last
        //  group hangs over the band's edge. They are functions rather than
        //  locals in resized() so paint and any test can ask the same question
        //  the layout answered.
        int countGroupsOn() const
        {
            int n = 0;
            for (int g : groups_)
                n += g > 0 ? 1 : 0;
            return n;
        }

        //  Two rows, always: 131px is two 63px rows and a 4px gutter, which is
        //  the same budget the band's grid had. The drawer does not get to be
        //  one row deep - that would halve the cells and double the width.
        int drawerColumns() const
        {
            int n = 0;
            for (int g = 0; g < (int) groups_.size(); ++g)
                n += groups_[(size_t) g] > 0 ? columnsInGroup (g) : 0;
            return n;
        }

        //  How wide the drawer wants to be in a band this wide. Measured, not
        //  chosen: every cell is kDrawerCellW and every group keeps
        //  kDrawerGroupGap, so the sum is whatever the pedal's own grid asks
        //  for - 164 for the distortion's three columns, 392 for the delay's
        //  seven. The cap is the picture's floor: opening a drawer must not be a
        //  way to lose the thing the drawer was opened to edit.
        int measureDrawer (int bandWidth) const
        {
            int want = 0;
            for (int g = 0; g < (int) groups_.size(); ++g)
            {
                if (groups_[(size_t) g] <= 0)
                    continue;
                const int gcols = columnsInGroup (g);
                want += gcols * kDrawerCellW + (gcols - 1) * kCellGap;
            }
            if (const int groupsOn = countGroupsOn(); groupsOn > 1)
                want += kDrawerGroupGap * (groupsOn - 1);

            return juce::jmin (want, juce::jmax (0, bandWidth - kDrawerTabW - kViewMinW));
        }

        juce::Rectangle<int> plate_;
        juce::String title_;
        ostheme::ThemeColour accent_;
        ErraSynthAudioProcessor& proc_;     // for controlIsDead: which dials are read
        int rows_ = kRows;                  // 1 for the pedal whose grid shrank
        bool chips_ = false;                // the pilot's one-row chip layout
        bool usesDrawer_ = false;           // the grid lives behind a tab
        bool drawerOpen_ = false;           // ...and is currently out
        DrawerTab tab_;
        std::vector<DetailCell> cells_;     // the ones on screen, after the gates
        std::vector<DetailCell> all_;       // every cell the pedal handed over
        std::vector<int> groups_;
        std::vector<juce::String> titles_;
        std::vector<juce::Rectangle<int>> groupRects_;
        juce::Rectangle<int> header_;      // empty unless headers_ is on
        bool headers_ = false;
        std::vector<int> seams_;
        juce::Component* view_ = nullptr;   // borrowed from the selected pedal
    };

    // ---- the pedal chain strip ----------------------------------------------
    //  Ten pedals in the engine's chain order, all at one equal width - the
    //  chain reads as a row of peers and nothing gets squeezed when a pedal
    //  is selected. Selection is a highlight plus the detail band below, which
    //  is handed that pedal's whole Layout. One drag state machine lives here
    //  and listens on every pedal; the marker it draws while a pedal is in
    //  flight is the gap the pedal will land in.
    class PedalStrip : public juce::Component
    {
    public:
        PedalStrip (ErraSynthAudioProcessor& p,
                    std::function<void (int)> onSelect)
            : proc_ (p), onSelect_ (std::move (onSelect))
        {
            setInterceptsMouseClicks (false, true);
            for (const auto& spec : fxpedals::pedalSpecs())
            {
                auto ped = std::make_unique<FxPedal> (p, spec);
                ped->addMouseListener (this, false);
                addAndMakeVisible (*ped);
                pedals_.push_back (std::move (ped));
            }
            detail_ = std::make_unique<FxDetail> (proc_);
            addAndMakeVisible (*detail_);
            syncFromEngine();
            refreshSelection();
        }

        int selectedEffect() const { return selected_; }

        void setDropHintVisible (bool on)
        {
            for (auto& ped : pedals_)
                ped->setDropHintVisible (on);
        }

        void setShowInMatrixHandler (const std::function<void()>& fn)
        {
            for (auto& ped : pedals_)
                ped->setShowInMatrixHandler (fn);
        }

        void syncFromEngine()
        {
            std::vector<int> chain ((size_t) serum_tables::kNumVitalEffects, 0);
            fxpedals::decodeChainOrder (chain.data(),
                                        engineRawValue (proc_, "effect_chain_order"),
                                        (int) chain.size());
            if (chain != chain_)
            {
                chain_ = chain;
                layoutPedals();
            }
            for (auto& ped : pedals_)
                ped->syncFromEngine();

            // The band's gates read the engine, and the engine's model can move
            // without a click on the band (preset load, import, control port).
            // Re-asking here rather than in a listener is what makes the band
            // follow it; syncGates costs nothing when nothing changed.
            if (detail_ != nullptr && detail_->syncGates())
                traceDetail();

            publishSlots();
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            if (chain_.size() < 2)
                return;

            // The cable runs behind the pedals; the gaps show it. Everything
            // else about the chain order is said by the order itself.
            g.setColour (osui::kBodyText.withAlpha (0.18f));
            auto full = getLocalBounds().toFloat();
            g.fillRect (full.getX() + 2.0f, 10.0f, full.getWidth() - 4.0f, 2.0f);

            if (dragging_ && dragTo_ >= 0)
            {
                const auto* spec = &fxpedals::pedalSpecs()[(size_t) chain_[(size_t) dragFrom_]];
                g.setColour (spec->accent.base);
                const float mx = markerX ((float) dragTo_);
                // The marker belongs to the face band: it says where in the
                // chain the pedal lands, and the detail band is not the chain.
                const int band = pedalBandH_ > 0 ? pedalBandH_ : getHeight();
                g.fillRect (mx - 1.0f, 4.0f, 2.0f, (float) band - 8.0f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            auto* ped = dynamic_cast<FxPedal*> (e.eventComponent);

            // Published because this returns early - a press that lands on a
            // knob or the LED is swallowed here by design, and seen from outside
            // that is indistinguishable from a press that never arrived at all:
            // in both cases the band simply does not refill. The dynamic type of
            // whatever took the press is the one fact a reader cannot re-derive
            // from the published rectangles.
            if (moddrag::traceEnabled())
                moddrag::trace ("pedal down   at " + e.getScreenPosition().toString()
                                + "  on " + juce::String (typeid (*e.eventComponent).name())
                                + (ped != nullptr ? juce::String ("  ") + ped->title()
                                                  : juce::String ("  <not a pedal>")));

            if (ped == nullptr)
                return;
            dragFrom_ = positionOf (ped->effectIndex());
            dragTo_ = -1;
            dragging_ = false;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragFrom_ < 0)
                return;
            if (! dragging_ && e.getDistanceFromDragStart() >= 4
                // dragFrom_ is a *slot* index (it came from positionOf), and
                // pedalAt wants an effect index. They coincide only while
                // chain_ is the identity, which every fresh session is - so
                // passing the slot straight through was invisible until the
                // first reorder, after which it asked about the wrong pedal.
                && pedalAt (chain_[(size_t) dragFrom_]).draggable())
            {
                dragging_ = true;
            }
            if (! dragging_)
                return;
            const int m = markerFor ((float) e.getEventRelativeTo (this).getPosition().x);
            if (m != dragTo_)
            {
                dragTo_ = m;
                repaint();
            }
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (moddrag::traceEnabled())
                moddrag::trace ("pedal up     at " + e.getScreenPosition().toString()
                                + "  from " + juce::String (dragFrom_)
                                + " to " + juce::String (dragTo_)
                                + " dragging " + juce::String (dragging_ ? 1 : 0));
            if (dragFrom_ < 0)
                return;

            // dragFrom_ is a slot index; chain_ turns it into the effect that
            // slot actually holds. Handing the slot to pedalAt (which wants an
            // effect index) selected the wrong pedal the moment the chain had
            // been reordered - the reported "click a pedal, another one opens".
            FxPedal& ped = pedalAt (chain_[(size_t) dragFrom_]);
            if (dragging_ && dragTo_ >= 0 && dragTo_ != dragFrom_)
            {
                movePedal (dragFrom_, dragTo_);
            }
            else if (! dragging_)
            {
                selected_ = ped.effectIndex();
                refreshSelection();
                if (moddrag::traceEnabled())
                    moddrag::trace ("pedal up     -> selected " + juce::String (selected_));
                if (onSelect_ != nullptr)
                    onSelect_ (selected_);
            }

            dragFrom_ = dragTo_ = -1;
            dragging_ = false;
            repaint();
        }

        // A double-click on a pedal switches it out - the same act as pressing
        // its lamp, without having to find the lamp.
        //
        // The press that reaches here is the one that landed on the card and
        // not on a knob or the lamp, which is exactly the press this wants:
        // those two swallow their own events (addMouseListener is registered
        // with wantsEventsForAllNestedChildComponents = false).
        //
        // The selecting still happens first, and that is worth stating rather
        // than working around: JUCE delivers a double-click as
        // down / up / down / doubleClick / up, so the first up has already run
        // the "not dragging, so select it" branch. Worked around - by undoing
        // the selection here - the gesture would be "switch a pedal you cannot
        // see the controls of"; left alone it is "show me this one and switch
        // it", and on the pedal already selected, which is the common case, it
        // is a plain bypass.
        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            auto* ped = dynamic_cast<FxPedal*> (e.eventComponent);
            if (moddrag::traceEnabled())
                moddrag::trace ("pedal dbl    at " + e.getScreenPosition().toString()
                                + "  on " + juce::String (ped != nullptr ? ped->title()
                                                                        : "<not a pedal>"));
            if (ped != nullptr)
                ped->togglePower();
        }

        void resized() override
        {
            //  Published because a probe cannot otherwise tell "the strip never
            //  re-laid out" from "it did and the trace is stale", and the two
            //  send you to opposite ends of the code (2026-11-15).
            if (moddrag::traceEnabled())
                moddrag::trace ("strip resize  local " + getLocalBounds().toString()
                                + "  screen " + getScreenBounds().toString());
            layoutPedals();
        }

    private:
        FxPedal& pedalAt (int effectIndex)
        {
            for (auto& ped : pedals_)
                if (ped->effectIndex() == effectIndex)
                    return *ped;
            return *pedals_[0];
        }

        int positionOf (int effectIndex) const
        {
            for (size_t i = 0; i < chain_.size(); ++i)
                if (chain_[i] == effectIndex)
                    return (int) i;
            return 0;
        }

        // The band is cut in three: pedals, a gutter, the detail band. The two
        // live bands come from fixed constants and the pedals take what is left,
        // so a shorter strip shrinks the faces rather than pushing the detail
        // band off the page - and the faces keep their 168px until the strip is
        // genuinely too small for both.
        void layoutPedals()
        {
            dumpedSlots_ = false;   // whatever was published no longer holds
            const int n = (int) chain_.size();
            if (n == 0)
                return;
            const int gap = 5;
            const int pad = 4;
            const int taken = pad * 2 + gap * (n - 1);
            const int pedalW = juce::jmax (kPedalW, (getWidth() - taken) / n);

            const int detailH = juce::jlimit (0, kDetailBandH,
                                              getHeight() - kPedalBandH - kDetailGapH);
            const int pedalH = getHeight() - detailH - (detailH > 0 ? kDetailGapH : 0);
            pedalBandH_ = pedalH;

            int x = pad;
            slots_.clear();
            for (int i = 0; i < n; ++i)
            {
                auto& ped = pedalAt (chain_[(size_t) i]);
                ped.setBounds (x, 0, pedalW, pedalH);
                slots_.push_back ({ (float) x, (float) pedalW });
                x += pedalW + gap;
            }

            if (detail_ != nullptr && detailH > 0)
                detail_->setBounds (pad, pedalH + kDetailGapH,
                                    getWidth() - pad * 2, detailH);

            //  Publish here, not only on the next syncFromEngine. The tick does
            //  publish after a relayout (it clears dumpedSlots_), but its timing
            //  is the editor's, not the layout's - and a probe that reads the
            //  trace between the resize and the tick aims at slots from the old
            //  window. Measured 2026-11-15: a window resized to 1062 logical
            //  still published 783-wide slots eight seconds later, and a press
            //  aimed at DIST's centre landed on DELAY. Idempotent per layout
            //  (dumpedSlots_), so every other resize costs one flag check.
            publishSlots();
        }

        // Publishes the slot rectangles for the drag tests: a reader aims at
        // rectangles the app wrote, never at ones it re-derived. One dump per
        // layout; any relayout republishes on the next sync.
        void publishSlots()
        {
            if (dumpedSlots_ || chain_.empty()
                || ! moddrag::traceEnabled() || ! isShowing())
                return;
            dumpedSlots_ = true;
            moddrag::trace ("strip       screen " + getScreenBounds().toString());
            traceDetail();
            for (int i = 0; i < (int) chain_.size(); ++i)
            {
                const int idx = chain_[(size_t) i];
                FxPedal& ped = pedalAt (idx);
                juce::String line ("pedal slot  " + juce::String (i)
                                   + " " + juce::String (idx)
                                   + " " + ped.title()
                                   + "  screen " + ped.getScreenBounds().toString());
                const auto led = ped.ledScreenPoint();
                if (led.x >= 0)
                    line << "  led " << led.x << " " << led.y;
                if (idx == selected_)
                    line << "  SELECTED";
                moddrag::trace (line);
            }
        }

        // The marker index m means "the dragged pedal lands before whatever
        // sits at chain position m now" (m == size means after the last).
        int markerFor (float x) const
        {
            const int n = (int) chain_.size();
            for (int i = 0; i < n; ++i)
                if (x < slots_[(size_t) i].x + slots_[(size_t) i].w * 0.5f)
                    return i;
            return n;
        }

        float markerX (float m) const
        {
            if (m >= (int) chain_.size())
                return slots_.back().x + slots_.back().w + 2.5f;
            return slots_[(size_t) m].x - 2.5f;
        }

        void movePedal (int from, int marker)
        {
            std::vector<int> order = chain_;
            const int moving = order[(size_t) from];
            order.erase (order.begin() + from);
            const int insertAt = marker - (marker > from ? 1 : 0);
            order.insert (order.begin() + insertAt, moving);
            chain_ = order;
            layoutPedals();

            // The engine reorders its own chain from this one number - the
            // same write the import path makes when a Serum rack order comes in.
            proc_.setControlValue ("effect_chain_order",
                                   fxpedals::encodeChainOrder (chain_.data(),
                                                               (int) chain_.size()));
        }

        void refreshSelection()
        {
            for (auto& ped : pedals_)
                ped->setSelected (ped->effectIndex() == selected_);
            refreshDetail();
        }

        void refreshDetail()
        {
            if (detail_ == nullptr)
                return;
            FxPedal& ped = pedalAt (selected_);
            detail_->show (ped.title(), ped.accent(), ped.layoutSpec(),
                           ped.detailCells(), ped.viewComponent(),
                           fxpedals::bandShowsGroupHeaders (ped.vitalName().toStdString()),
                           fxpedals::bandRows (ped.vitalName().toStdString()),
                           fxpedals::bandCellMaxW (ped.vitalName().toStdString()),
                           fxpedals::bandUsesChips (ped.vitalName().toStdString()),
                           fxpedals::bandUsesDrawer (ped.vitalName().toStdString()));
            traceDetail();
        }

        // The band's own rectangle and what it is currently showing. Published
        // twice for two different reasons: once with the slot dump, so a reader
        // has the rectangle to aim at, and again on every selection change -
        // "the band refilled" is only observable as the *previous* line
        // changing, and a trace that fires once cannot be seen to change.
        void traceDetail()
        {
            if (detail_ == nullptr || ! moddrag::traceEnabled() || ! isShowing())
                return;
            moddrag::trace ("detail      screen " + detail_->getScreenBounds().toString()
                            + "  pedal " + juce::String (selected_)
                            + "  cells " + juce::String (detail_->cellCount())
                            + "  cols " + juce::String (detail_->columnCount())
                            + "  drawer " + juce::String (detail_->drawerOpen() ? 1 : 0)
                            + "  view " + detail_->viewBounds().toString());
        }

        struct Slot { float x; float w; };

        static constexpr int kPedalW      = 80;   // the equal-width face

        // The strip's vertical budget. The page hands it 305px (kPageHeight 311
        // less its own 6px *top* inset only - see FxPage::resized for why the
        // bottom one is gone) and it is cut in three:
        //
        //      +---------------------------------+
        //      |  pedals        168              |  picture + mix, 124px well
        //      +---------------------------------+
        //      |  gutter          6              |
        //      +---------------------------------+
        //      |  detail        131              |  selected pedal's Layout, 2x11
        //      +---------------------------------+
        //
        //  168 + 6 + 131 = 305, so the pedal band does not move and the six
        //  pixels the page gave back went to the detail band, not to the faces.
        //  Two rows of 63 leave a 40px dial where the faces draw 37 - three
        //  pixels louder than the pedal above it, which is the whole price of
        //  closing the band under the cards. The strip is 20 (LED) + 124 (well)
        //  + 24 (name plate); the well is 84 (picture) + 6 + 34 (mix bar).
        static constexpr int kPedalBandH  = 168;
        static constexpr int kDetailGapH  = 6;
        static constexpr int kDetailBandH = 131;

        ErraSynthAudioProcessor& proc_;
        std::function<void (int)> onSelect_;
        std::vector<std::unique_ptr<FxPedal>> pedals_;
        std::unique_ptr<FxDetail> detail_;
        std::vector<int> chain_;
        std::vector<Slot> slots_;
        int pedalBandH_ = 0;
        bool dumpedSlots_ = false;
        //  Which pedal the page opens on. The default is the first one in the
        //  chain, and ERRA_SYNTH_FX_PEDAL names another by its vital name -
        //  "reverb", "delay", "eq". Same purpose as ERRA_SYNTH_TAB: the pedal
        //  strip cannot be clicked on this machine (the injection has been dead
        //  since 2026-10-17), so a shot of a specific detail band has to be
        //  arranged before the window exists rather than after.
        int selected_ = []
        {
            const auto wanted = juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_FX_PEDAL", "");
            if (wanted.isNotEmpty())
                for (const auto& spec : fxpedals::pedalSpecs())
                    if (wanted == juce::String (spec.vitalName))
                        return fxpedals::chainEffectIndex (spec.vitalName);

            return fxpedals::chainEffectIndex ("distortion");
        }();
        int dragFrom_ = -1;
        int dragTo_ = -1;
        bool dragging_ = false;
    };

    // ---- the page -----------------------------------------------------------
    class FxPedalsPage : public juce::Component
    {
    public:
        FxPedalsPage (ErraSynthAudioProcessor& p, std::function<void()> jumpToOsc)
        {
            juce::ignoreUnused (jumpToOsc);
            strip_ = std::make_unique<PedalStrip> (p,
                                                   [this] (int idx) { selectionChanged (idx); });
            addAndMakeVisible (*strip_);
        }

        void syncFromEngine()
        {
            strip_->syncFromEngine();
        }

        void setDropHintVisible (bool on)
        {
            strip_->setDropHintVisible (on);
        }

        void setShowInMatrixHandler (const std::function<void()>& fn)
        {
            strip_->setShowInMatrixHandler (fn);
        }

        void resized() override
        {
            // Bottom inset dropped to zero on this page. The strip already ends
            // on the last pixel of the detail band, so the page's 6px bottom
            // inset was the whole of the light band between the band's card and
            // the dock's card - 12px of gap where the oscillator page reads as
            // continuous. Nothing is clipped by taking it: the dock starts at
            // the page's bottom edge and keeps 4px of its own padding, so the
            // cards still do not touch. See kDetailBandH for where the six
            // pixels went - they did not go on the pedals.
            auto r = getLocalBounds().reduced (osui::metrics::kPageEdgeX,
                                               osui::metrics::kPageEdgeY);
            r.setBottom (getLocalBounds().getBottom());
            strip_->setBounds (r);
        }

        void paint (juce::Graphics& g) override { g.fillAll (osui::kPageBg); }

    private:
        // Selecting a pedal used to toggle a note and a jump button when the
        // selection was the FILTER FX signpost. Every pedal carries its own
        // controls now, so there is nothing left to toggle - the hook stays
        // because PedalStrip wants a callback.
        void selectionChanged (int) {}

        std::unique_ptr<PedalStrip> strip_;
    };
}
