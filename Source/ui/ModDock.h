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
                setTooltip (label_ + "   click to edit it, drag onto any control to modulate");
#if ERRA_FX_ONLY
                //  Same fact as the ENV curve's caption, said in full where there
                //  is room for it: in an effect the envelope is driven by notes
                //  the host forwards, so "I dragged it and nothing moved" is the
                //  expected answer until a key is pressed.
                if (moddrag::familyOf (source_) == "ENV")
                    setTooltip (label_ + "   needs MIDI notes from the host - "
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
                const bool neuOn = neu::on();

                // The selected member keeps its family's colour in both skins.
                // What changes in neu is what that colour *is*: a surface stand-
                // ing proud of the block rather than a box painted onto it, with
                // the unselected ones as grooves. Which is also the reading the
                // strip wants, because "which member am I looking at" is the one
                // question it is answering.
                if (neuOn)
                {
                    if (selected_)
                        neu::raised (g, r, 3.0f, accent_.withAlpha (0.92f), 0.45f);
                    else
                        neu::inset (g, r, 3.0f, osui::kTextBg.withAlpha (used ? 0.90f : 0.55f), 0.35f);
                }
                else
                {
                    g.setColour (selected_ ? accent_.withAlpha (0.88f)
                                           : osui::kTextBg.withAlpha (used ? 0.95f : 0.62f));
                    g.fillRoundedRectangle (r, 3.0f);
                }

                // A raised accent wants light text on it and a flat one has
                // always taken dark - but which one *reads* is a fact about the
                // accent, not about the style: a pale family colour under white
                // text is illegible either way. inkOn keeps the preferred end
                // while it still reads (3:1), so on the shipped skin this paints
                // exactly the colour it painted before and only moves when a
                // skin has turned the accent too pale to hold white.
                g.setColour (selected_ ? ostheme::inkOn (accent_,
                                                        neuOn ? juce::Colours::white
                                                              : juce::Colours::black,
                                                        neuOn ? 0.96f : 0.85f)
                                       : (used ? osui::kBodyText : osui::kOffText));
                g.setFont (osui::uifont::font (osui::metrics::kFontCaption, ((int) (selected_ ? juce::Font::bold : juce::Font::plain) != 0)));
                g.drawText (label_, getLocalBounds(), juce::Justification::centred, false);

                // A source that is driving something keeps a hairline of its
                // family's colour whether or not it is the selected one: a tab
                // strip is a list of what is in use, and a count badge does not
                // fit in 39px.
                if (! selected_)
                {
                    g.setColour (accent_.withAlpha (used ? 0.85f : 0.22f));
                    g.fillRoundedRectangle (r.withHeight (2.0f), 1.0f);
                }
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
                if (! withKnob || osui::viewsDisabled())
                    return;

                knob_ = std::make_unique<ControlKnob> (proc, source_, accent_, accent_);
                knob_->setCompact (true);
                addAndMakeVisible (*knob_);
            }

            void syncKnob()
            {
                if (knob_ != nullptr)
                    knob_->syncFromEngine();
            }

            void resized() override
            {
                if (knob_ != nullptr)
                    knob_->setBounds (getLocalBounds().removeFromRight (30).reduced (1, 2));
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                const bool used = count_ > 0;
                const bool neuOn = neu::on();

                if (neuOn)
                {
                    // A chip is draggable, so it is raised - a groove would say
                    // "something goes in here", and what goes in here is a
                    // modulation drag coming *out*.
                    neu::raised (g, r, 3.0f, osui::kTextBg.withAlpha (used ? 0.95f : 0.72f), 0.5f);
                }
                else
                {
                    g.setColour (osui::kTextBg.withAlpha (used ? 0.95f : 0.7f));
                    g.fillRoundedRectangle (r, 3.0f);

                    g.setColour (accent_.withAlpha (used ? 0.9f : 0.3f));
                    g.fillRoundedRectangle (r.withWidth (2.0f), 1.0f);
                }

                // In use is said with a dot in neu and with the flat skin's 2px
                // left stripe before it. The stripe cannot survive here - a
                // stripe along an edge is a border, and this skin has no borders
                // - so the family's colour becomes a mark beside the name, which
                // is also the shape the reference gives a section's identity.
                if (neuOn)
                {
                    g.setColour (accent_.withAlpha (used ? 0.95f : 0.38f));
                    g.fillEllipse (r.getX() + 4.0f, r.getCentreY() - 2.5f, 5.0f, 5.0f);
                }

                g.setColour (used ? osui::kBodyText : osui::kOffText);
                g.setFont (osui::uifont::font (osui::metrics::kFontTiny, true));
                auto text = getLocalBounds().withTrimmedLeft (neuOn ? 12 : 6);
                if (knob_ != nullptr)
                    text = text.withTrimmedRight (32);
                else if (used)
                    text = text.withTrimmedRight (20);
                g.drawText (label_, text, juce::Justification::centredLeft, false);

                if (knob_ == nullptr && used)
                {
                    auto badge = juce::Rectangle<float> ((float) getWidth() - 18.0f, 5.0f,
                                                         13.0f, (float) juce::jmax (1, getHeight() - 10));
                    g.setColour (accent_.withAlpha (0.9f));
                    g.fillRoundedRectangle (badge, 2.0f);
                    g.setColour (juce::Colours::black.withAlpha (0.8f));
                    g.setFont (osui::labelFont (8.5f));
                    g.drawText (juce::String (count_), badge, juce::Justification::centred, false);
                }
            }

        private:
            std::unique_ptr<ControlKnob> knob_;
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
                auto box = getLocalBounds().toFloat().reduced (1.0f, 2.0f);

                g.setColour (on ? accent_.withAlpha (0.20f) : osui::kTextBg);
                g.fillRoundedRectangle (box, 2.5f);
                g.setColour ((on ? accent_ : juce::Colour (osui::kBody))
                                 .withAlpha (on ? 0.95f : (hover_ ? 0.60f : 0.42f)));
                g.drawRoundedRectangle (box, 2.5f, 1.0f);

                const auto curve = box.reduced (4.0f, 2.5f);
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
