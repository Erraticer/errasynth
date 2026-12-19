#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "ModDrag.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "PanelLayouts.h"
#include "ParamPanel.h"
#include "PluginProcessor.h"
#include "Visualisers.h"

// ============================================================================
//  The standing dock of modulation sources.
//
//  Everything that can drive something else lives here, across the bottom of
//  the window, outside the tabs - because a source is dragged onto a control
//  and the control is on whichever page you happen to be looking at. A source
//  kept on a tab is a source you cannot reach from six of the pages.
//
//  It has been three shapes. An 88px column down the left, which could hold a
//  name and nothing else. Then a family rail, one family's tiles and one
//  source's detail band - better, but still one family at a time, so "is an
//  envelope driving this, or the LFO?" was a question you answered by clicking.
//
//  It is three blocks now, side by side, all of them always up:
//
//    ENV | LFO | RND   one family each, each with its own member tabs, each
//                      showing exactly one member - its curve, then its knobs
//    chips             MACRO and the performance sources, which have no curve
//
//  Three curves and three sets of knobs on screen at once, and the other members
//  one click away inside the block that owns them. Wavetables taught this: the
//  oscillator page keeps all four pictures up rather than paging between them,
//  because the comparison is the useful part. Envelope, LFO and random are three
//  different kinds of movement and they belong to be compared too.
//
//  Inside a block the knobs come in two tiers, and both tiers are real controls
//  that can be dragged onto and modulated. The upper six are full knob cells;
//  the lower band is the same cells with the readout taken out, drawn at half
//  contrast. That is what makes "show everything" affordable: a source has nine
//  to twelve parameters and a block has room for six full ones, so the rest are
//  smaller rather than absent, and the band says which half of a source is the
//  half you work in. Dimming the *other members* instead would be the mistake
//  this file already made once.
//
//  The list itself comes from the engine rather than from a table here, so a
//  source added to the engine shows up without an edit to this file.
// ============================================================================
namespace osui
{
    // "lfo_3" -> 3, "macro_control_2" -> 2, "random" -> 0. The engine names its
    // own sources, so this is how a source finds the module layout that
    // describes it: envLayout(3) is what env_3's knobs come from.
    inline int sourceIndex (const std::string& source)
    {
        const auto lastUnderscore = source.rfind ('_');
        if (lastUnderscore == std::string::npos || lastUnderscore + 1 >= source.size())
            return 0;
        return juce::String (source.substr (lastUnderscore + 1)).getIntValue();
    }

    // Which parameters a source owns, in the order they should be read. The
    // per-module layouts are the same ones the ENV and MOD tabs used, so moving
    // the sources here moved no grouping with them.
    inline Layout dockLayoutFor (const std::string& source)
    {
        const int index = sourceIndex (source);
        const juce::String family (moddrag::familyOf (source));

        if (family == "ENV" && index > 0)  return envLayout (index);
        if (family == "LFO" && index > 0)  return lfoLayout (index);
        if (family == "RND" && index > 0)  return randomLayout (index);
        // A macro is one value with nothing to shape it, so its own knob is the
        // whole of what it has to show.
        if (family == "MACRO")             return Layout { { "LEVEL", { source }, 1 } };
        return {};
    }

    class ModSourceDock : public juce::Component,
                          private juce::Timer
    {
    public:
        explicit ModSourceDock (ErraSynthAudioProcessor&);
        ~ModSourceDock() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        void syncFromEngine();
        void setDropHintVisible (bool on);
        void setShowInMatrixHandler (std::function<void()> fn);

        // The source being dragged right now, or an empty string between drags.
        // The editor uses it to put the page into "these are the candidates"
        // state for the length of the drag.
        std::function<void (const std::string&)> onDragSource;

    private:
        struct Family
        {
            juce::String title;
            ostheme::ThemeColour colour;
            std::vector<std::string> members;
        };

        // ---- one source, as something you can pick and something you can drag --
        //  Two gestures on one component: a press and release picks the source,
        //  a press and move starts a modulation drag. The threshold is the same
        //  five pixels the old strip used, so a slightly unsteady click still
        //  selects rather than tearing off a source.
        class SourceChip : public juce::Component,
                           public juce::SettableTooltipClient
        {
        public:
            SourceChip (std::string source, juce::String label, ostheme::ThemeColour accent)
                : source_ (std::move (source)), label_ (std::move (label)), accent_ (accent)
            {
                setMouseCursor (juce::MouseCursor::DraggingHandCursor);
                setTooltip (moddrag::sourceLabel (source_) + " - Click to edit, drag to a parameter to modulate");
#if ERRA_FX_ONLY
                //  Same fact as the ENV curve's caption, said in full where there
                //  is room for it: in an effect the envelope is driven by notes
                //  the host forwards, so "I dragged it and nothing moved" is the
                //  expected answer until a key is pressed.
                if (moddrag::familyOf (source_) == "ENV")
                    setTooltip (moddrag::sourceLabel (source_) + "   needs MIDI notes from the host - "
                                         "drag it onto a control, then play a note");
#endif
            }

            const std::string& source() const { return source_; }
            const juce::String& labelText() const { return label_; }
            bool isSelected() const { return selected_; }
            int count() const { return count_; }

            void setCount (int n)
            {
                if (n == count_)
                    return;
                count_ = n;
                repaint();
            }

            void setSelected (bool on)
            {
                if (on == selected_)
                    return;
                selected_ = on;
                repaint();
            }

            // Set by whoever owns the chip. The drag callback is not a member of
            // this class because the owner is also the thing that turns the pages
            // into "these are the candidates" for its duration.
            std::function<void (const std::string&)> onPick;
            std::function<void (const std::string&)> onDragChanged;

            void mouseEnter (const juce::MouseEvent&) override { repaint(); }
            void mouseExit (const juce::MouseEvent&) override { repaint(); }

            void mouseDown (const juce::MouseEvent&) override
            {
                if (moddrag::traceEnabled())
                    moddrag::trace ("mouseDown   " + label_ + "  screen " + getScreenBounds().toString());
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (dragging_)
                    return;

                if (e.getDistanceFromDragStart() < 5)
                    return;

                auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this);
                if (container == nullptr)
                {
                    moddrag::trace ("mouseDrag   " + label_ + "  NO DRAG CONTAINER");
                    return;
                }

                // startDragging does not return until the drag is over, so the
                // page is put into hint state around the call rather than by
                // listening for anything.
                dragging_ = true;
                if (onDragChanged != nullptr)
                    onDragChanged (source_);

                container->startDragging (moddrag::tagFor (source_), this,
                                          juce::ScaledImage (createComponentSnapshot (getLocalBounds(), true, 1.0f)),
                                          false);

                if (onDragChanged != nullptr)
                    onDragChanged (std::string());
                dragging_ = false;
            }

            void mouseUp (const juce::MouseEvent&) override
            {
                if (! dragging_ && onPick != nullptr)
                    onPick (source_);
            }

        protected:
            std::string source_;
            juce::String label_;
            ostheme::ThemeColour accent_;
            int count_ = 0;
            bool selected_ = false;

        private:
            bool dragging_ = false;
        };

        // ---- one member of a family, in that family's tab strip ----------------
        //  Brief. The strip exists to switch which member the block is showing, so
        //  it says which one it is and nothing else - LFO 8 gets 39px across eight
        //  tabs, which is a number and not the word "LFO" as well. The family is
        //  named once by the block's own title, and the full source name is in
        //  the tooltip for a reader who wants it.
        class MemberTab : public SourceChip
        {
        public:
            using SourceChip::SourceChip;

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                const bool used = count_ > 0;
                const bool hot = isMouseOver();
                const auto colour = juce::Colour (accent_);
                g.setColour (selected_ ? colour : (hot || used ? colour.withAlpha (hot ? 0.16f : 0.10f)
                                                               : osui::kTextBg.withAlpha (0.55f)));
                g.fillRoundedRectangle (r, 3.0f);
                // A short underline means this source already has a destination.
                if (used && ! selected_)
                {
                    g.setColour (colour);
                    g.fillRoundedRectangle (r.withSizeKeepingCentre (r.getWidth() * 0.56f, 2.0f)
                                             .withY (r.getBottom() - 2.0f), 1.0f);
                }
                g.setColour (selected_ ? ostheme::inkOn (colour, juce::Colours::white)
                                       : (used || hot ? osui::kHeadingText : osui::kBodyText));
                g.setFont (selected_ || used ? osui::valueFont (10.0f) : osui::labelFont (10.0f));
                g.drawText (label_, getLocalBounds(), juce::Justification::centred, false);
            }
        };

        // ---- MACRO and the performance sources, in the strip under the blocks --
        //  These have no curve, so they get one row of names rather than a block's
        //  worth of height. A macro carries the knob that is its whole parameter
        //  set: it is one value with nothing to shape it, and a chip that named a
        //  macro without letting you set it would be a worse deal than the dock
        //  had before.
        class FamilyChip : public SourceChip
        {
        public:
            FamilyChip (ErraSynthAudioProcessor& proc, std::string source, juce::String label,
                        ostheme::ThemeColour accent, bool withKnob)
                : SourceChip (std::move (source), std::move (label), accent)
            {
                const auto title = fullName();
                setTooltip (title + "\nDrag to a parameter to modulate.");
                if (withKnob && ! osui::viewsDisabled())
                {
                    knob_ = std::make_unique<MacroKnob> (proc, source_, accent_, accent_);
                    knob_->setCompact (true);
                    knob_->setTooltip (title + "\nDrag or scroll to adjust.");
                    addAndMakeVisible (*knob_);
                }
            }

            void syncKnob()
            {
                if (knob_ != nullptr)
                {
                    knob_->syncFromEngine();
                    knob_->refreshReading();
                }
            }

            void resized() override
            {
                if (knob_ != nullptr)
                {
                    // Keep the dial beside its label even when the count changes.
                    const int x = juce::jmin (61, getWidth() - 50);
                    knob_->setBounds (x, 0, 30, getHeight());
                }
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                const bool used = count_ > 0;
                const bool hot = isMouseOver (true);
                const auto fill = kTextBg.withAlpha (0.72f);
                if (neu::on())
                    neu::raised (g, r, 3.0f, fill, 0.5f);
                else
                {
                    g.setColour (fill);
                    g.fillRoundedRectangle (r, 3.0f);
                }
                if (used || hot)
                {
                    g.setColour (accent_.withAlpha (hot ? 0.18f : 0.11f));
                    g.fillRoundedRectangle (r, 3.0f);
                }

                auto text = getLocalBounds().reduced (3, 0);
                if (used)
                {
                    auto badge = text.removeFromRight (17).withSizeKeepingCentre (17, 16);
                    g.setColour (accent_);
                    g.fillRoundedRectangle (badge.toFloat(), 3.0f);
                    g.setColour (ostheme::inkOn (accent_, juce::Colours::white));
                    g.setFont (valueFont (10.0f));
                    g.drawText (juce::String (count_), badge, juce::Justification::centred, false);
                }

                if (knob_ != nullptr) text.setRight (knob_->getX());
                g.setColour (used || hot ? kHeadingText : kBodyText);
                g.setFont (valueFont (knob_ != nullptr ? 11.5f : 10.5f));
                g.drawText (knob_ != nullptr && text.getWidth() >= 52 ? fullName() : label_,
                            text, juce::Justification::centred, false);
            }

        private:
            juce::String fullName() const
            {
                if (source_ == "mod_wheel") return "Mod Wheel";
                if (source_ == "pitch_wheel") return "Pitch Wheel";
                if (source_ == "aftertouch") return "Aftertouch";
                if (source_ == "velocity") return "Velocity";
                if (source_ == "note_in_octave") return "Note in Octave";
                return moddrag::sourceLabel (source_);
            }

            // A macro is a bare slider, so it has no KnobCell to own the readout.
            struct MacroKnob final : ControlKnob
            {
                using ControlKnob::ControlKnob;

                void refreshReading()
                {
                    if (held || (hover && isShowing()))
                        if (auto* bubble = findValueBubble (*this))
                            bubble->showFor (*this, moddrag::sourceLabel (paramName()), readoutTextFor (100), accent());
                }

                void mouseEnter (const juce::MouseEvent& e) override
                {
                    ControlKnob::mouseEnter (e);
                    hover = true;
                    refreshReading();
                }

                void mouseExit (const juce::MouseEvent& e) override
                {
                    ControlKnob::mouseExit (e);
                    hover = false;
                    if (! held)
                        if (auto* bubble = findValueBubble (*this)) bubble->hideFor (*this);
                }

                void mouseDown (const juce::MouseEvent& e) override
                {
                    ControlKnob::mouseDown (e);
                    if (! e.mods.isLeftButtonDown()) return;
                    held = true;
                    if (auto* bubble = findValueBubble (*this)) bubble->beginHold (*this);
                    refreshReading();
                }

                void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
                {
                    ControlKnob::mouseWheelMove (e, wheel);
                    refreshReading();
                }

                void mouseDrag (const juce::MouseEvent& e) override
                {
                    ControlKnob::mouseDrag (e);
                    refreshReading();
                }

                void mouseUp (const juce::MouseEvent& e) override
                {
                    ControlKnob::mouseUp (e);
                    if (! held) return;
                    held = false;
                    hover = getLocalBounds().contains (e.getPosition());
                    if (auto* bubble = findValueBubble (*this))
                    {
                        bubble->endHold();
                        if (! hover) bubble->hideFor (*this);
                    }
                    refreshReading();
                }

                bool hover = false, held = false;
            };

            std::unique_ptr<MacroKnob> knob_;
        };

        // ---- the LFO's interpolation switch ------------------------------------
        //  A shape property rather than a parameter: it selects the interpolation
        //  LineGenerator renders with, and it travels in the preset's "smooth"
        //  field. It used to live in an 11px caption row inside the LFO curve -
        //  which cost the plot exactly that height, on the one block whose plot
        //  was already the shortest of the three (61 against the envelope's 72),
        //  and left the three curves starting at three different heights. Vital
        //  puts it on a button in the panel's own title bar; this is that
        //  position, in the row the family's name and tabs already share.
        //
        //  The glyph is the interpolation it selects: straight segments when off,
        //  the raised cosine the engine applies when on. Eleven pixels is all a
        //  label can be here, so the shape is the label.
        class SmoothButton : public juce::Component,
                             public juce::SettableTooltipClient
        {
        public:
            explicit SmoothButton (juce::Colour accent) : accent_ (accent)
            {
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
                setTooltip ("Interpolation: straight segments, or the engine's smooth curve");
            }

            std::function<bool()> isOn;
            std::function<void (bool)> setOn;
            std::function<void()> onChanged;

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
                const bool on = isOn != nullptr && isOn();
                const auto box = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (on || hover_ ? accent_.withAlpha (on ? 0.18f : 0.10f)
                                          : osui::kTextBg.withAlpha (0.55f));
                g.fillRoundedRectangle (box, 3.0f);
                g.setColour (on || hover_ ? accent_ : juce::Colour (osui::kBodyText));
                const auto curve = box.reduced (5.0f, 4.0f);
                constexpr int kSteps = 18;
                juce::Path p;
                for (int i = 0; i <= kSteps; ++i)
                {
                    const float t = (float) i / (float) kSteps;
                    const float y = on ? 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * t)
                                       : t;
                    const juce::Point<float> at (curve.getX() + curve.getWidth() * t,
                                                 curve.getBottom() - curve.getHeight() * y);
                    if (i == 0) p.startNewSubPath (at);
                    else        p.lineTo (at);
                }
                g.strokePath (p, juce::PathStrokeType (1.2f));
            }

            void mouseEnter (const juce::MouseEvent&) override { hover_ = true;  repaint(); }
            void mouseExit  (const juce::MouseEvent&) override { hover_ = false; repaint(); }

            void mouseUp (const juce::MouseEvent& e) override
            {
                if (setOn == nullptr || ! contains (e.getPosition()))
                    return;

                setOn (! (isOn != nullptr && isOn()));
                if (onChanged != nullptr)
                    onChanged();
                repaint();
            }

        private:
            juce::Colour accent_;
            bool hover_ = false;
        };

        // ---- one family, with one of its members on screen ---------------------
        //  A block owns its own tab strip, so clicking a tab is a local affair:
        //  the dock is told afterwards, for the trace dump and for nothing else.
        class Block : public juce::Component
        {
        public:
            Block (ErraSynthAudioProcessor&, const Family&);

            void setSelected (int index);
            int selectedIndex() const { return selected_; }
            juce::String familyTitle() const { return family_.title; }
            std::string selectedSource() const;
            const juce::OwnedArray<MemberTab>& tabs() const { return tabs_; }
            EngineView* curve() const { return curve_.get(); }
            // Where the title strip is on screen. What the trace publishes instead
            // of the rail button a family used to have: it is the place a family is
            // named now, so it is what a reader aims at to say "the envelopes".
            juce::Rectangle<int> titleScreenBounds() const;
            int panelCount() const { return panels_.size(); }
            juce::Rectangle<int> panelScreenBounds (int index) const;
            // The LFO's interpolation switch, empty on the other two blocks. It is
            // a component of the header row, so the dock publishes it here rather
            // than from inside the curve editor it used to belong to.
            juce::Rectangle<int> smoothScreenBounds() const;
            bool smoothIsOn() const;

            void syncFromEngine();
            void setDropHintVisible (bool on);
            void setShowInMatrixHandler (std::function<void()> fn);

            void resized() override;
            void paint (juce::Graphics&) override;

            std::function<void (const std::string&)> onDragChanged;
            std::function<void()> onSelectionChanged;

        private:
            void buildTabs();
            void buildDetail();
            //  The two bands under the curve, built from one source's layout.
            //  Separate from buildDetail because they are also rebuilt on their
            //  own: the rate cell is bound to whichever of the three rate
            //  parameters `sync` selects, and that can change while the block is
            //  on screen.
            void buildTiers (const std::string& source, const juce::String& kind,
                             const Accent& accent);

            ErraSynthAudioProcessor& proc_;
            Family family_;
            int selected_ = 0;

            juce::OwnedArray<MemberTab> tabs_;
            std::unique_ptr<SmoothButton> smoothBtn_;
            std::unique_ptr<EngineView> curve_;
            juce::OwnedArray<ParamPanel> panels_;
            // Kept as well as forwarded, because the panels are rebuilt every time
            // the selected member changes and a panel built after the handler was
            // installed would otherwise never get one.
            std::function<void()> matrixHandler_;
            bool mainTier_ = false;
            int mainRows_ = 1;
            int dimRows_ = 0;
            //  The `sync` value the bands were last built for, or -1 for a family
            //  that has no rate cell. When the engine's value stops matching, the
            //  cell beside it is bound to a different parameter and the bands are
            //  rebuilt - see syncFromEngine.
            int rateSeen_ = -1;

            juce::Rectangle<int> titleArea_, tabArea_, curveArea_, mainArea_, dimArea_;
        };

        void timerCallback() override;
        void buildFamilies();
        // Which member each block has showing, as one string. Only ever compared
        // with the previous value - the point is to notice that the layout the
        // dump describes has changed, and a member switch is such a change even
        // when nothing else about the dock moves.
        juce::String selectedMembers() const;
        // The one curve in the dock that can be reshaped. It is also the only one
        // that publishes grab handles, and the only one whose render count is
        // worth watching: a power handle sits on the rendered shape, so the
        // rectangles the dump published for it go stale as soon as it changes.
        LfoCurveEditor* lfoCurve();
        // Opens a member named by ERRA_SYNTH_DOCK, if it names one. A member is
        // reachable by asking so that a test does not have to press a tab with a
        // posted mouse message to get at the curve behind it. "LFO" takes the
        // family's first member, "LFO 3" takes its third.
        void openMemberFromEnvironment();
        void layoutBlocks (juce::Rectangle<int> area);
        void layoutChips (juce::Rectangle<int> area);
        void refreshBadges();

        ErraSynthAudioProcessor& proc_;
        std::vector<Family> families_;
        juce::OwnedArray<Block> blocks_;
        juce::OwnedArray<FamilyChip> chips_;
        // Kept rather than only forwarded: a block's panels are built when its
        // selected member changes, so a panel created after the handler was
        // installed would otherwise never get one.
        std::function<void()> matrixHandler_;
        std::vector<std::string> builtFrom_;
        bool dumpedLayout_ = false;
        // Which family ERRA_SYNTH_DOCK named, so the dump can still say which one
        // a test asked for. All three blocks are up at once now, which is why this
        // is a fact about the trace rather than about the layout.
        int showing_ = 0;
        // The curve render the last dump described. The rectangles it published
        // are only valid for that shape, and a power handle sits on the curve.
        int dumpedRenderCount_ = -1;
        // Where the dock was when it published. Every rectangle in the dump is
        // in the frame the dump named, and a reader converts through that frame
        // rather than through where the window is now - so a window that moved
        // after the dump makes all of them stale at once. Measured, this is not
        // theoretical: ignoring it put a click 34 logical pixels to the right of
        // the control it aimed at, which is the neighbouring tab.
        juce::Point<int> dumpedPos_;
        // The members the last dump described, so a switch can be told from a
        // repaint.
        juce::String dumpedMembers_;
    };
}
