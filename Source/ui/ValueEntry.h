#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "Theme.h"

// ============================================================================
//  The typed value entry.
//
//  Double-clicking a control opens this: a small plate floating over the cell
//  with the parameter's name, its number as an editable field, and one hint
//  line underneath that also *is* the reset button ("20 Hz - 20 kHz - default
//  1 kHz", the default half clickable).
//
//  Three decisions worth stating, because each replaced an alternative:
//
//    - It is a child of body_, like ValueBubble and for the same three
//      reasons (see ValueBubble.h): a cell is 34px and cannot hold it, body_
//      is where the UI-scale transform lives, and body_ is the tree a skin
//      change walks. It differs from the bubble in one way only - this one
//      *takes* the mouse and the keyboard, so it is not
//      setInterceptsMouseClicks(false, false).
//    - It parses in *displayed* units and hands a displayed number back. The
//      caller converts with fromDisplayed() and clamps, because only the
//      control knows its ValueDetails and its engine. Keeping that split is
//      what lets one plate serve a cutoff in Hz, a level in %, and an integer
//      in semitones without a branch here.
//    - Typing does not apply as you type - "1" on the way to "1200" would take
//      the filter to 1 Hz and make the field unusable. Arrow keys do apply
//      immediately, because a step you cannot hear is not a step.
//
//  Reset moved here from the double-click (2026-11-09): the gesture is now
//  "double-click anywhere on a value = type it", and the way back to the
//  parameter's default is this plate's bottom line or the modulation menu's
//  Reset. Nothing else claims a double-click on a number.
// ============================================================================
namespace osui
{
    //  ERRA_SYNTH_TRACE_ENTRY=1 writes every step of "double-click -> plate" to
    //  a file. There is no other way to see this path: a plate that fails to open
    //  looks exactly like a double-click that never arrived, and a probe can only
    //  photograph the result. Off unless the variable is set, and it names the
    //  window rather than a value, so two instances cannot interleave.
    inline void traceEntry (const char* what, long long a = 0, long long b = 0)
    {
        if (std::getenv ("ERRA_SYNTH_TRACE_ENTRY") == nullptr)
            return;

        static std::mutex mu;
        const std::lock_guard<std::mutex> lock (mu);
        const auto path = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("erra_entry_trace.txt");
        if (auto* f = std::fopen (path.getFullPathName().toRawUTF8(), "a"))
        {
            std::fprintf (f, "%s %lld %lld\n", what, a, b);
            std::fclose (f);
        }
    }

    class ValueEntry : public juce::Component,
                       public ostheme::SkinAware
    {
    public:
        // Local ids, outside the 0x1000xxx range JUCE's own widgets use - same
        // rule as ValueBubble's.
        enum ColourIds { plateColourId = 0x6511, nameColourId, hintColourId, edgeColourId };

        // What the plate needs to draw itself. Assembled by the control, which
        // is the only thing that knows its ValueDetails; nothing here reads the
        // engine.
        struct Spec
        {
            juce::String name;       // display name, e.g. "CUTOFF"
            juce::String units;      // full unit, e.g. "Hz" / "%" / "semitones"
            juce::String text;       // the number as it is edited (no unit)
            juce::String range;      // "20 Hz - 20 kHz"
            juce::String fallback;   // "default 1 kHz"
            juce::Colour accent;     // the module's accent, resolved for now
        };

        // The field's text, not a parsed number: what the user typed may carry a
        // unit ("50%") or want a ramp only the control's own parser knows, and
        // one parser for the plate and for JUCE's text path is what keeps the
        // two from disagreeing.
        using CommitFn = std::function<void (const juce::String& text)>;
        using StepFn   = std::function<double (double shown, int notches)>;  // returns new displayed value
        using Action   = std::function<void()>;

        ValueEntry()
        {
            setVisible (false);
            setWantsKeyboardFocus (false);

            editor_.setMultiLine (false, false);
            editor_.setReturnKeyStartsNewLine (false);
            editor_.setJustification (juce::Justification::centredLeft);
            editor_.setIndents (0, 3);
            editor_.setBorder ({ 0, 0, 0, 0 });
            editor_.setSelectAllWhenFocused (true);
            editor_.setFont (osui::valueFont (14.0f));
            editor_.setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
            editor_.setColour (juce::TextEditor::outlineColourId,    juce::Colours::transparentBlack);
            editor_.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
            // Numeric only. Letters are refused rather than parsed, so a typo
            // cannot reach fromDisplayed() as a zero - see commit().
            editor_.setInputRestrictions (18, "0123456789.-+eE%");

            editor_.onReturnKey = [this] { commitAndClose(); };
            editor_.onEscapeKey = [this] { cancelAndClose(); };
            editor_.onFocusLost = [this]
            {
                // The way out when the host eats Escape (FL keeps a key grab on
                // the plugin), and what clicking away from the field means.
                //
                // Deferred, because losing focus is what a click *inside* this
                // plate does first: the press on the reset line would arrive
                // after the commit and find nothing to reset. By the time the
                // message loop runs, the press has been handled.
                if (closing_)
                    return;

                juce::Component::SafePointer<ValueEntry> safe (this);
                juce::MessageManager::callAsync ([safe]
                {
                    if (safe == nullptr || safe->closing_ || ! safe->isVisible())
                        return;

                    // Still under the pointer = the click was ours.
                    if (safe->isMouseOverOrDragging (true))
                        return;

                    safe->commitAndClose();
                });
            };

            editor_.onKey = [this] (const juce::KeyPress& key)
            {
                if (key.getKeyCode() == juce::KeyPress::upKey
                    || key.getKeyCode() == juce::KeyPress::downKey)
                {
                    applyStep (key.getKeyCode() == juce::KeyPress::upKey ? 1 : -1);
                    return true;
                }
                return false;
            };

            addAndMakeVisible (editor_);
            refreshSkinColours();
        }

        void refreshSkinColours() override
        {
            ostheme::skinColour (*this, plateColourId, kWidgetBg);
            ostheme::skinColour (*this, nameColourId,  kHeadingText);
            ostheme::skinColour (*this, hintColourId,  kBodyText);
            ostheme::skinColour (*this, edgeColourId,  kBodyText);
            repaint();
        }

        // Opens over `anchor` (the cell, or the readout bar). Returns false when
        // there is no host to live in - a cell built in a test rig with nothing
        // above it, same as ValueBubble::showFor.
        bool openFor (const juce::Component& anchor, Spec spec,
                      CommitFn commit, StepFn step, Action reset, Action cancel)
        {
            if (getParentComponent() == nullptr)
            {
                traceEntry ("open-no-host");
                return false;
            }

            // A second double-click elsewhere while this one is open: the first
            // control has to be let go, or its text would stay frozen behind a
            // flag that is no longer anybody's. Cancel rather than commit - the
            // half-typed number was not aimed at the new control.
            if (isVisible() && anchor_ != &anchor)
            {
                auto previous = cancel_;
                cancel_ = nullptr;
                close();
                if (previous)
                    previous();
            }

            spec_ = std::move (spec);
            commit_ = std::move (commit);
            step_ = std::move (step);
            reset_ = std::move (reset);
            cancel_ = std::move (cancel);
            anchor_ = &anchor;
            closing_ = false;
            defaultHot_ = false;

            editor_.setColour (juce::TextEditor::textColourId, spec_.accent);
            editor_.setColour (juce::TextEditor::highlightColourId, spec_.accent.withAlpha (0.28f));
            editor_.setText (spec_.text, false);
            editor_.setHighlightedRegion ({ 0, spec_.text.length() });

            place (anchor);
            setVisible (true);
            toFront (true);
            editor_.grabKeyboardFocus();
            traceEntry ("open-ok", getWidth(), getHeight());
            return true;
        }

        void close()
        {
            if (! isVisible())
                return;

            closing_ = true;
            editor_.giveAwayKeyboardFocus();
            anchor_ = nullptr;
            setVisible (false);
            reset_ = nullptr;
            commit_ = nullptr;
            step_ = nullptr;
            cancel_ = nullptr;
        }

        bool isOpen() const noexcept { return isVisible(); }
        const juce::Component* anchor() const noexcept { return anchor_; }

        void paint (juce::Graphics& g) override
        {
            const auto plate = getLocalBounds().toFloat().reduced ((float) kShade);

            neu::raised (g, plate, kCorner, findColour (plateColourId), kDepth);

            if (! neu::on())
            {
                g.setColour (findColour (edgeColourId).withAlpha (0.55f));
                g.drawRoundedRectangle (plate.reduced (0.5f),
                                        neu::corner (kCorner, plate.getHeight()), 1.0f);
            }

            auto r = plate.reduced ((float) kPadX, 0.0f).toNearestInt();

            auto nameRow = r.removeFromTop (kNameH);
            auto hintRow = r.removeFromBottom (kHintH);

            g.setColour (findColour (nameColourId));
            g.setFont (osui::labelFont (10.0f));
            auto unitArea = nameRow;
            const int unitW = juce::jmin (unitArea.getWidth(),
                                          (int) std::ceil (osui::labelFont (10.0f)
                                                               .getStringWidthFloat (spec_.units)));
            g.drawText (spec_.units, unitArea.removeFromRight (unitW),
                        juce::Justification::centredRight, false);
            g.drawText (spec_.name, nameRow, juce::Justification::centredLeft, false);

            // The rule under the field is the only thing saying "this is where
            // the number goes" - the editor itself is transparent and has no
            // outline, so without it the plate reads as a label.
            const int ruleY = editor_.getBottom() + 1;
            g.setColour (spec_.accent.withAlpha (0.75f));
            g.fillRect (kPadX, ruleY, getWidth() - 2 * kPadX, 1);

            g.setColour (findColour (hintColourId).withAlpha (defaultHot_ ? 0.95f : 0.55f));
            g.setFont (osui::labelFont (9.0f));
            g.drawText (hintText(), hintRow, juce::Justification::centredLeft, false);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (kPadX, 0);
            r.removeFromTop (kPadY + kNameH);
            editor_.setBounds (r.removeFromTop (kEditH));

            const auto plate = getLocalBounds().toFloat().reduced ((float) kShade).toNearestInt();
            defaultArea_ = plate.withTrimmedLeft (kPadX).withTrimmedRight (kPadX)
                                .removeFromBottom (kHintH);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            // Clicking the hint line is the reset. Anywhere else is "I am still
            // editing" - swallowed so the press cannot reach the control under
            // the plate.
            //
            // Traced because "nothing happened" has three different causes here
            // (the press never arrived, it arrived outside the row, it arrived
            // on the row with no reset to run) and a screenshot cannot tell them
            // apart. See errasynth_value_entry_probe.py.
            traceEntry ("down-y", e.getPosition().y,
                        defaultArea_.contains (e.getPosition()) ? 1 : 0);

            if (defaultArea_.contains (e.getPosition()))
            {
                if (reset_)
                {
                    auto reset = reset_;
                    close();
                    reset();
                    return;
                }
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const bool hot = defaultArea_.contains (e.getPosition());
            if (hot != defaultHot_)
            {
                defaultHot_ = hot;
                setMouseCursor (hot ? juce::MouseCursor::PointingHandCursor
                                    : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (defaultHot_)
            {
                defaultHot_ = false;
                repaint();
            }
        }

        // The editor as a child that reports the keys we claim. A plain
        // TextEditor swallows Up/Down for caret movement; here they are the
        // step, which is the whole point of having the number under the hand.
        class Editor : public juce::TextEditor
        {
        public:
            std::function<bool (const juce::KeyPress&)> onKey;

            bool keyPressed (const juce::KeyPress& key) override
            {
                if (onKey && onKey (key))
                    return true;
                return juce::TextEditor::keyPressed (key);
            }
        };

    private:
        static constexpr int kShade   = 4;
        static constexpr float kCorner = 6.0f;
        static constexpr float kDepth  = 2.0f;
        static constexpr int kPadX    = 10;
        static constexpr int kPadY    = 7;
        static constexpr int kNameH   = 13;
        static constexpr int kEditH   = 24;
        static constexpr int kHintH   = 13;
        static constexpr int kMinW    = 168;

        juce::String hintText() const
        {
            juce::String s = spec_.range;
            if (spec_.fallback.isNotEmpty())
            {
                if (s.isNotEmpty())
                    s += juce::String::fromUTF8 (" \xc2\xb7 ");
                s += spec_.fallback;
            }
            return s;
        }

        void place (const juce::Component& anchor)
        {
            auto* host = getParentComponent();
            if (host == nullptr)
                return;

            const auto box = host->getLocalArea (&anchor, anchor.getLocalBounds());

            const int hintW = (int) std::ceil (osui::labelFont (9.0f)
                                                   .getStringWidthFloat (hintText()));
            const int nameW = (int) std::ceil (osui::labelFont (10.0f)
                                                   .getStringWidthFloat (spec_.name + "  " + spec_.units));
            const int w = juce::jmax (kMinW, juce::jmax (hintW, nameW) + 2 * kPadX + 2 * kShade);
            const int h = 2 * kShade + 2 * kPadY + kNameH + kEditH + kHintH;

            int x = box.getCentreX() - w / 2;
            int y = box.getY() - h - 4;

            if (y < kShade)
                y = box.getBottom() + 4;

            x = juce::jlimit (kShade, juce::jmax (kShade, host->getWidth() - w - kShade), x);
            y = juce::jlimit (kShade, juce::jmax (kShade, host->getHeight() - h - kShade), y);

            setBounds (x, y, w, h);

            //  Where it landed, in the host's coordinates. A probe cannot read a
            //  component, so this line is how a test knows where the plate's own
            //  bottom "default" row is - see errasynth_value_entry_probe.py.
            traceEntry ("place-xy", x, y);
            traceEntry ("place-wh", w, h);
        }

        void applyStep (int notches)
        {
            if (! step_)
                return;

            const double current = editor_.getText().getDoubleValue();
            const double next = step_ (current, notches);
            const auto text = juce::String (next, next == std::round (next) ? 0 : 3);

            editor_.setText (text, false);
            editor_.setHighlightedRegion ({ 0, text.length() });

            if (commit_)
                commit_ (text);      // a step is audible immediately
        }

        void commitAndClose()
        {
            if (closing_)
                return;

            const auto text = editor_.getText().trim();

            // `getDoubleValue` answers 0 for "abc" and for "". A silent zero is
            // the worst possible outcome for a cutoff, so a field with no digits
            // in it commits nothing at all - the same rule as an empty one.
            if (text.isEmpty() || ! text.containsAnyOf ("0123456789"))
            {
                cancelAndClose();
                return;
            }

            auto commit = commit_;
            close();
            if (commit)
                commit (text);
        }

        void cancelAndClose()
        {
            if (closing_)
                return;

            auto cancel = cancel_;
            close();
            if (cancel)
                cancel();
        }

        Editor editor_;
        Spec spec_;
        const juce::Component* anchor_ = nullptr;
        CommitFn commit_;
        StepFn step_;
        Action reset_, cancel_;
        juce::Rectangle<int> defaultArea_;
        bool defaultHot_ = false;
        bool closing_ = false;
    };

    // How a cell finds the entry plate - the same walk as findValueBubble, and
    // for the same reason: no container in between has to know it exists.
    inline ValueEntry* findValueEntry (juce::Component& c)
    {
        for (auto* p = c.getParentComponent(); p != nullptr; p = p->getParentComponent())
            for (auto* child : p->getChildren())
                if (auto* v = dynamic_cast<ValueEntry*> (child))
                    return v;

        return nullptr;
    }
}
