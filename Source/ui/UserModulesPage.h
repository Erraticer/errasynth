#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ControlWidgets.h"
#include "ErraSynthTheme.h"
#include "ModDrag.h"
#include "PluginProcessor.h"
#include "wasm_module_chain.h"

// ============================================================================
//  USER MODULES — the tab where a patch can be extended with DSP the engine did
//  not ship with.
//
//  This page started as a bench rather than a product surface: load a .wasm,
//  turn its knobs, hear it - so the audio path can be checked by ear for the
//  things assertions cannot check: that a knob changes the sound, that a module
//  added while a note is held does not click, that an unloaded module leaves the
//  dry signal exactly as it found it.  That is still what it is for.
//
//  What it gained is a home.  A module lives as a .wasm with a same-named .json
//  beside it, in one of two folders: Documents\ErraSynth\Modules for what the
//  user writes, and a Modules folder beside the plugin binary for what this
//  build ships.  Both are read as one list; on a name clash the user's copy
//  wins, which is what makes a shipped module a starting point rather than a
//  fixed part.  The rack rides inside the host's state, so a project brings its
//  modules back when it is reopened.
//
//  It is header-only like every other page here, and follows the same two rules
//  the rest of this UI does:
//
//  · Nothing caches engine state.  Every knob reads the module on repaint and
//    writes straight through on drag.  A module removed on another thread
//    therefore shows up as a card that disappears, not as a knob pointing at
//    freed memory.
//
//  · Cards are rebuilt wholesale rather than patched.  collectGarbage() frees
//    modules on the message thread, the cards hold raw pointers to them, and
//    both run on that same thread — so rebuilding whenever the module count
//    changes is enough to keep every pointer honest, with no lock on this side.
// ============================================================================
namespace osui
{
    // ---- the engine's spelling of a parameter slot, in one place -------------
    //  UserModuleRack builds these names in D:/vital, the control port takes them
    //  as strings, and this page has to drop onto exactly the same ones. A second
    //  spelling living here would present as "the drag does nothing", with no
    //  error printed anywhere.
    //
    //  POSITION, not identity: slot m belongs to whichever module currently sits
    //  at chain position m, so moving a module moves its slots and a connection
    //  made before the move keeps pointing at the position it was made against.
    //  That is the gap this project calls P2 - not something this page can fix.
    inline std::string userModSlotName (int position, int paramIndex)
    {
        return "user_mod_" + std::to_string (position + 1)
             + "_param_" + std::to_string (paramIndex + 1);
    }

    class UserModulesPage : public juce::Component,
                            private juce::Timer
    {
    public:
        explicit UserModulesPage (ErraSynthAudioProcessor& proc)
            : proc_ (proc)
        {
            setOpaque (true);

            loadButton_.onClick = [this] { loadModuleViaChooser(); };
            addAndMakeVisible (loadButton_);

            // The Modules folder is the one place a user is told to put a .wasm,
            // so it gets a picker of its own: LOAD .WASM is for coming in from
            // anywhere, this is for a file already sitting where it belongs.
            // Re-scanned, never cached - a file dropped in while the synth is
            // open should show up, and a stale list is wrong rather than slow.
            availableBox_.setTextWhenNothingSelected ("From Modules folder");
            availableBox_.onChange = [this] { loadFromAvailableBox(); };
            addAndMakeVisible (availableBox_);

            refreshButton_.onClick = [this] { scanModulesDir(); };
            addAndMakeVisible (refreshButton_);

            // collectGarbage() is what actually frees a removed module (after the
            // audio thread has confirmed it detached).  Exposing it here means a
            // failed load can be retried without waiting for the next timer tick.
            collectButton_.onClick = [this]
            {
                if (auto* c = chain())
                    c->collectGarbage();
                rebuild();
            };
            addAndMakeVisible (collectButton_);

            status_.setFont (osui::labelFont (10.5f));
            status_.setColour (juce::Label::textColourId, osui::kBodyText);
            status_.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (status_);

            hint_.setFont (osui::labelFont (10.5f));
            hint_.setColour (juce::Label::textColourId, osui::kBodyText.withAlpha (0.7f));
            hint_.setJustificationType (juce::Justification::centredLeft);
            hint_.setText ("Modules are mono-in/stereo-out DSP compiled from Faust to wasm. "
                           "They run after the effect chain and before the output decimator, "
                           "so they see the oversampled signal.",
                           juce::dontSendNotification);
            // The origin suffixes are short enough to read at a glance and too
            // short to explain themselves, so the explanation lives here.
            hint_.setTooltip ("factory - shipped with this build, found beside the plugin binary.\n"
                              "user - Documents\\ErraSynth\\Modules.\n"
                              "Same name in both: the user's copy wins, and is marked "
                              "\"overrides factory\".");
            addAndMakeVisible (hint_);

            empty_.setFont (osui::labelFont (12.0f));
            empty_.setColour (juce::Label::textColourId, osui::kBodyText.withAlpha (0.5f));
            empty_.setJustificationType (juce::Justification::centred);
            empty_.setText ("No user modules loaded.  Use LOAD .WASM to add one.", juce::dontSendNotification);
            content_.addAndMakeVisible (empty_);

            viewport_.setViewedComponent (&content_, false);
            viewport_.setScrollBarsShown (true, false);
            viewport_.setColour (juce::ScrollBar::thumbColourId, osui::kBody.withAlpha (0.4f));
            addAndMakeVisible (viewport_);

            scanModulesDir();   // fill the folder picker before the first paint
            rebuild();
            startTimerHz (12);
        }

        ~UserModulesPage() override { stopTimer(); }

        // ---- what the editor asks of every page that owns drop targets --------

        // When a modulation drag starts the editor walks its pages and the dock
        // so every control that would take the drop says so at once.  This page
        // is a tab of its own and sits in none of those lists, which is exactly
        // why its dials used to sit there silently while the native pages lit up
        // - the drop worked, and nothing on screen said it could.
        void setDropHintVisible (bool on)
        {
            for (auto& card : cards_)
                card->setDropHintVisible (on);
        }

        // ---- layout -----------------------------------------------------------

        int contentHeight() const
        {
            int h = metrics::kPanelGap;
            for (auto& card : cards_)
                h += card->getHeight() + metrics::kPanelGap;
            for (auto& card : missingCards_)
                h += card->getCardHeight() + metrics::kPanelGap;
            return juce::jmax (180, h);
        }

        void resized() override
        {
            auto area = getLocalBounds().reduced (10, 8);

            auto top = area.removeFromTop (26);
            loadButton_.setBounds (top.removeFromLeft (110).reduced (0, 2));
            top.removeFromLeft (6);
            availableBox_.setBounds (top.removeFromLeft (240).reduced (0, 2));
            top.removeFromLeft (6);
            refreshButton_.setBounds (top.removeFromLeft (78).reduced (0, 2));
            collectButton_.setBounds (top.removeFromRight (80).reduced (0, 2));
            if (top.getWidth() > 20)
                status_.setBounds (top.reduced (8, 0));

            area.removeFromTop (4);
            hint_.setBounds (area.removeFromTop (18));
            area.removeFromTop (6);

            viewport_.setBounds (area);
            content_.setSize (juce::jmax (100, viewport_.getMaximumVisibleWidth()), contentHeight());

            // lay the cards out inside the (possibly wider) content component
            auto inner = content_.getLocalBounds().reduced (2);
            if (cards_.empty() && missingCards_.empty())
            {
                empty_.setBounds (inner);
            }
            else
            {
                empty_.setBounds ({});
                for (auto& card : cards_)
                    card->setBounds (inner.removeFromTop (card->getHeight())
                                          .withTrimmedBottom (metrics::kPanelGap));
                // Missing modules go last: they are what the rack could not
                // restore, not what it is running, and a card that does nothing
                // should not sit among the ones that do.
                for (auto& card : missingCards_)
                    card->setBounds (inner.removeFromTop (card->getCardHeight())
                                          .withTrimmedBottom (metrics::kPanelGap));
            }
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (osui::kPageBg);
        }

    private:
        // ---- a module knob a modulation source can be dropped on -------------
        //  The engine has accepted these names as destinations since S4.2:
        //  UserModuleRack calls createBaseModControl() for all 64 of them, so
        //  isModulationDestination(), the control port's mod_connect and the
        //  editor's drag guard already agree that they exist. What was missing was
        //  a control to drop onto - this page drew plain juce::Sliders, and a
        //  plain Slider is not a ModDropTarget. The drag was correct and had
        //  nowhere to land.
        //
        //  Subclassed rather than wrapped, so knobs_ can stay a
        //  vector<unique_ptr<juce::Slider>>: an extra owning component around
        //  every dial would add a second lifetime to keep straight for nothing.
        //
        //  ---- B2: the gesture half, borrowed from the native cells ----------
        //  A drop can be made (U1) and seen (B1). What was still missing is the
        //  rest of what the native pages do with a connection once it exists:
        //  press the band it is drawn in and drag up or down to retune it, and
        //  right-click for the menu that reads it back and takes it off again.
        //  Nothing on screen said so before, and the only way off a mis-drop was
        //  the matrix page.
        //
        //  None of it is reimplemented here. ControlKnob owns the collar - the
        //  ring the bands are drawn in - and the press/drag/double-click routing
        //  that retunes one, because it is the only thing that knows which
        //  rectangle the dial was actually given; the menu is
        //  ModDropTarget::showMenu, which is what the native cells open too.
        //  What is left over is the half native keeps in the *cell*: the
        //  connection list, its colours, and the write that follows a collar
        //  drag. This knob is its own cell.
        //
        //  ★ Three things ControlKnob does that must not happen on a slot, all
        //    shadowed below rather than left to be picked up by accident. They
        //    are all one cause: ControlKnob's value model is vital's, where the
        //    number the engine holds *is* the number on the dial. A slot's is
        //    not - see basePosition().
        //
        //      baseValue()       would answer in the slot's normalised domain
        //                        while the dial's range is the module's own.
        //      modulated()       would answer false forever, because the flag
        //                        behind it is only set by the sync we shadow.
        //      syncFromEngine()  would write that 0..1 into a dial that runs
        //                        20..20000, parking every knob at the bottom.
        //                        The one-argument version below hides it, so a
        //                        call through this type cannot pick the wrong
        //                        one - it stops compiling instead.
        class SlotKnob : public ControlKnob,
                         public moddrag::ModDropTarget
        {
        public:
            SlotKnob (ErraSynthAudioProcessor& proc, const std::string& name,
                      juce::Colour accent, juce::Colour accentTip)
                : ControlKnob (proc, name, accent, accentTip),
                  moddrag::ModDropTarget (proc, *this, name, accent)
            {
                // No readout box: a card already carries the parameter name under
                // the dial, and the modulation this page is about is the band, not
                // a number. Compact gives the whole cell to the dial - which also
                // keeps the collar above kCollarMinDialSize.
                setCompact (true);

                // ★ Kept as it was, not inherited: ControlKnob's default is
                //   RotaryVerticalDrag, and these dials have always taken a drag
                //   on either axis. Which axis turns a knob is a feel question
                //   that this change was not asked to answer, and the two are not
                //   interchangeable in practice - JUCE drives a rotary through
                //   handleVelocityDrag, whose sign and axis both come from the
                //   style. One line to align it with the rest of the plugin if
                //   that is what the page should do.
                setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);

                // A dial knows where it sits, so a source dropped on it takes the
                // travel that is left rather than a flat amount, and the band a
                // connection draws is measured from that same place. The base
                // value, not the live one - see moddrag::defaultAmount.
                setAnchor ([this] { return basePosition(); });

                // Geometry first (is this press in the collar at all, and is the
                // dial big enough to have one), then the connections. See
                // ControlKnob::setCollarHandlers for why the split falls there.
                setCollarHandlers ([this] (float a) { return collarProbe (a); },
                                   [this] (int i) { setCollarHover (i); },
                                   [this] (int i, double v, bool commit)
                                   { setCollarAmount (i, v, commit); });

                // The menu writes amounts and disconnects behind this page's back,
                // and the 12Hz tick is up to 80ms away - long enough for a band to
                // visibly lie about what the user just did.
                setChangeHandler ([this] { refreshConnections(); repaint(); });
            }

            // The ring is the whole of what tells the user a drop can land here.
            // Without it the feature works and looks exactly like one that does
            // not - the failure mode this project has already paid for once on the
            // engine side.
            //
            // Everything here is drawn with the same free functions the native
            // pages draw with (moddrag::paintModulationRing / makeModRing /
            // paintDropMark), so this page cannot drift from the others: there is
            // only one definition of what a modulation band looks like.
            void paint (juce::Graphics& g) override
            {
                juce::Slider::paint (g);

                // The rectangle drawRotarySlider() was actually given, not this
                // component's own bounds.  A slider reserves room for its readout
                // before painting, so the two differ by the height of the text box
                // - and computing the collar from the larger rectangle put the
                // bands at a radius intended for a dial that was never drawn.
                // NoTextBox here, so the two agree today; it is the call, not the
                // coincidence, that is load-bearing.
                const auto dial = getLookAndFeel().getSliderLayout (*this).sliderBounds;

                std::vector<moddrag::ModRing> rings;
                rings.reserve (pending_.size() + 1);

                const double anchor = basePosition();
                for (int i = 0; i < (int) pending_.size(); ++i)
                {
                    const auto& p = pending_[(size_t) i];
                    auto ring = moddrag::makeModRing (p.colour, anchor, p.amount,
                                                      p.bipolar, p.bypassed);
                    ring.hot = (i == collarHover_);   // the band a press would take
                    rings.push_back (ring);
                }

                // What a source still in the air would land as.  There is no
                // connection to read yet, so the only place this can come from is
                // the drag itself - see ModDropTarget::incomingAmount.
                if (hasIncoming())
                {
                    auto preview = moddrag::makeModRing (moddrag::colourForSource (incomingSource()),
                                                         anchor, incomingAmount(), false, false);
                    preview.preview = true;
                    rings.push_back (preview);
                }

                if (! rings.empty())
                {
                    const auto sweep = getRotaryParameters();
                    moddrag::paintModulationRing (g, dial,
                                                  sweep.startAngleRadians, sweep.endAngleRadians,
                                                  rings);
                    paintBaseTick (g, dial);
                }

                moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
            }

            // Right-click is how a connection is read back, retuned and taken off;
            // the dial's own drag and the collar both live in ControlKnob, which
            // decides between them. This override exists only to keep the popup
            // away from the slider: Slider::mouseDown treats a right press as the
            // start of a drag (its own popup menu is off by default), so a
            // right-drag would turn the knob as well as open the menu.
            void mouseDown (const juce::MouseEvent& e) override
            {
                if (e.mods.isPopupMenu())
                {
                    showMenu (this);
                    return;
                }

                ControlKnob::mouseDown (e);
            }

            // What the dial shows, in the module's own range: the value the module
            // is running with, which is the base plus whatever the modulators are
            // adding (UserModuleRack::pushSlotValues writes that sum into the
            // module every block, so this page reads it rather than adding it up).
            //
            // ★ Except while a hand is on the dial: then it shows the base. The
            //   user is setting that value, not watching the one it is being
            //   dragged towards, and without this the next tick pulls the dial out
            //   from under the finger the moment anything is connected - a knob
            //   that cannot be turned while it is modulated. ControlKnob does the
            //   same thing for the same reason.
            //
            // Shadows ControlKnob::syncFromEngine() on purpose; see the note on
            // the class.
            void syncFromEngine (float moduleValue)
            {
                const double shown = isMouseButtonDown() ? (double) baseValue()
                                                         : (double) moduleValue;

                if (std::abs (shown - getValue()) > 1.0e-5)
                    setValue (shown, juce::dontSendNotification);
            }

            // The base in the module's own range.
            //
            // The slot is a 0..1 linear parameter in the engine (synth_parameters
            // .cpp) and a module parameter maps linearly onto it
            // (UserParamInfo::fromNormalized is min + t * (max - min)), so the two
            // end up measuring the same travel: the engine's 0..1 is this dial's
            // own range. Not Slider::getPositionOfValue(), which is about a linear
            // track and asserts on a rotary.
            //
            // Shadows ControlKnob::baseValue(): that one answers in the engine's
            // domain, which for a slot is not the dial's.
            float baseValue() const
            {
                const double lo = getMinimum();
                const double hi = getMaximum();
                const float raw = engineRawValue (processor(), destination());

                return (float) juce::jlimit (lo, hi,
                                             lo + (double) juce::jlimit (0.0f, 1.0f, raw) * (hi - lo));
            }

            // Is a modulator moving this dial right now? The dial holds the
            // module's value and the base is what it was told to be, so the
            // difference between them is the whole answer - no extra engine call,
            // and the same test ControlKnob makes. Shadows
            // ControlKnob::modulated() for the note on the class.
            bool modulated() const
            {
                return std::abs ((double) baseValue() - getValue()) > 1.0e-4;
            }

            // Called on the page's timer.  Reads the engine's own link table
            // rather than keeping a second copy of it, so a connection made
            // anywhere else - the matrix, a preset load - shows up here too.
            void refreshConnections()
            {
                std::vector<Pending> pending;
                for (const auto& link : processor().modulationLinks())
                {
                    if (link.destination != destination())
                        continue;
                    pending.push_back ({ link.slot, link.source,
                                         moddrag::colourForSource (link.source), link.amount,
                                         link.bipolar, link.bypassed });
                }

                if (pending != pending_)
                {
                    pending_ = std::move (pending);
                    repaint();

                    // Once, when the set of connections here actually changes - not
                    // on every tick. Same call and same reason as the native cells:
                    // the collar is a couple of pixels wide, its position depends
                    // on where the dial ended up, and nothing outside this knob can
                    // work out where to press to take hold of a band.
                    publishCollar();
                }
            }

        private:
            // One connection pointing at this slot, minus the part only the paint
            // can know.  Same shape as KnobCell::Pending, and for the same reason:
            // the band is drawn from the connection's own depth, not from the
            // slot's current value.
            struct Pending
            {
                int slot = 0;
                std::string source;
                juce::Colour colour;
                double amount = 0.0;
                bool bipolar = false;
                bool bypassed = false;

                bool operator== (const Pending& o) const
                {
                    return slot == o.slot && source == o.source && colour == o.colour
                        && amount == o.amount
                        && bipolar == o.bipolar && bypassed == o.bypassed;
                }
                bool operator!= (const Pending& o) const { return ! (*this == o); }
            };

            // 0..1 where the dial's *base* sits - the same measure
            // defaultAmount() takes, and the one the band is drawn against.
            //
            // ★ Read from the engine, *not* from the dial. The dial does not hold
            //   the base: while a slot is connected, UserModuleRack::pushSlotValues
            //   writes the modulated sum into the module every block, so the number
            //   this page reads back and displays is base + modulation. Anchoring a
            //   band on that makes it chase the modulator around the collar, and
            //   makes a collar press aim at wherever the band happened to be at
            //   that instant rather than where it is drawn.
            //
            //   The base is the slot control's own value - the thing a drag on this
            //   knob writes, and the thing the modulators are added to.
            //
            // Not Slider::getPositionOfValue(): that one is about a linear track
            // and asserts and returns zero on a rotary slider.
            double basePosition() const
            {
                const double lo = getMinimum();
                const double hi = getMaximum();
                return hi > lo ? juce::jlimit (0.0, 1.0, ((double) baseValue() - lo) / (hi - lo))
                               : 0.0;
            }

            // ---- the collar: retuning a connection on the dial itself ----------
            //  Which band a press at this point along the sweep would take hold of.
            //  Picked by angle rather than by radius, because three lanes live
            //  inside two pixels and a press cannot be aimed at one of them - but
            //  it can be aimed at a place on the sweep, which is what the hand has
            //  to go on anyway. Nearest band wins, ties going to the one drawn
            //  outermost, which the iteration order already gives us.
            //
            //  Nearest is not the same as aimed at: a press past the end of every
            //  band is a press on the dial, and must fall through to the dial's own
            //  drag. The tolerance is a length along the ring, so it has to be
            //  asked for at the radius this band is drawn at - see
            //  moddrag::collarAimRadians.
            //
            //  Same body as KnobCell::collarProbe, and deliberately so: the cell
            //  half of the collar is the half this knob has to be its own. It works
            //  off pending_, which is refreshed from the engine's own link table,
            //  so a connection made anywhere else is grabbable here too.
            moddrag::CollarHit collarProbe (float angle01)
            {
                moddrag::CollarHit hit;
                if (pending_.empty())
                    return hit;

                const auto sweep = getRotaryParameters();
                const float span = sweep.endAngleRadians - sweep.startAngleRadians;
                const float press = sweep.startAngleRadians + angle01 * span;
                const double anchor = basePosition();

                float best = 0.0f;
                bool have = false;
                for (int i = 0; i < (int) pending_.size(); ++i)
                {
                    const auto& p = pending_[(size_t) i];
                    const auto ring = moddrag::makeModRing (p.colour, anchor, p.amount,
                                                            p.bipolar, p.bypassed);
                    const float lo = sweep.startAngleRadians
                                   + juce::jmin (ring.from, ring.to) * span;
                    const float hi = sweep.startAngleRadians
                                   + juce::jmax (ring.from, ring.to) * span;
                    const float d = press < lo ? lo - press : (press > hi ? press - hi : 0.0f);

                    if (! have || d < best)
                    {
                        have = true;
                        best = d;
                        hit.index = i;
                        hit.amount = p.amount;
                    }
                }

                if (! have)
                    return moddrag::CollarHit {};

                const auto geo = moddrag::collarOf (getLookAndFeel().getSliderLayout (*this)
                                                        .sliderBounds);
                const float bandRadius = moddrag::collarLaneRadius (geo, hit.index,
                                                                   (int) pending_.size());
                if (best > moddrag::collarAimRadians (bandRadius))
                    return moddrag::CollarHit {};

                return hit;
            }

            // The drag that follows the grab. Written to the engine, and to the
            // local copy as well, because the band has to follow the hand: a write
            // through the change handler would rebuild this list from the engine's
            // last poll and pull the band back out from under the finger. The 12Hz
            // tick settles the two afterwards.
            //
            // `commit` is the release. Only then is the change handler allowed to
            // run, which is what tells the host the state moved and lets this knob
            // re-read the engine - by which time the engine already holds this
            // value, so the band does not move.
            void setCollarAmount (int index, double amount, bool commit)
            {
                if (index < 0 || index >= (int) pending_.size())
                    return;

                auto& p = pending_[(size_t) index];
                p.amount = juce::jlimit (-1.0, 1.0, amount);
                setAmount (p.slot, p.amount, commit);
                repaint();
            }

            void setCollarHover (int index)
            {
                if (index == collarHover_)
                    return;

                collarHover_ = index;
                repaint();
            }

            // Where a test should press to take hold of each band, and how big the
            // dial resolved. Published for the same reason the native cells publish
            // it: the collar is a couple of pixels wide and the band's position
            // depends on where the dial is sitting, which nothing outside this knob
            // can work out. Only while a trace is on.
            void publishCollar()
            {
                if (! moddrag::traceEnabled() || pending_.empty() || ! isShowing())
                    return;

                const auto localDial = getLookAndFeel().getSliderLayout (*this).sliderBounds;
                const auto geo = moddrag::collarOf (localDial);
                if (! geo.valid)
                    return;

                const auto dial = localPointToGlobal (localDial.getTopLeft());
                const auto sweep = getRotaryParameters();
                const float span = sweep.endAngleRadians - sweep.startAngleRadians;
                const float grabInner = moddrag::collarGrabInner (geo);

                // Midway through what a press can actually take hold of, not midway
                // through the band that is drawn. The grab is biased outward and is
                // wider than the ink, and aiming at the drawn band's centre puts the
                // published point half a pixel inside the grab - enough to miss once
                // it is rounded to whole pixels.
                const float r = (grabInner + geo.body) * 0.5f;

                juce::String line ("collar     " + juce::String (destination())
                                   + "  size " + juce::String (geo.size, 1)
                                   + "  draggable "
                                   + juce::String (geo.size >= moddrag::kCollarMinDialSize ? 1 : 0)
                                   + "  dial " + juce::String (dial.x) + " " + juce::String (dial.y)
                                   + " " + juce::String (localDial.getWidth())
                                   + " " + juce::String (localDial.getHeight())
                                   + "  grab " + juce::String (grabInner, 2)
                                   + " " + juce::String (geo.body, 2)
                                   + "  rings " + juce::String ((int) pending_.size()));

                for (int i = 0; i < (int) pending_.size(); ++i)
                {
                    const auto& p = pending_[(size_t) i];
                    const auto ring = moddrag::makeModRing (p.colour, basePosition(), p.amount,
                                                            p.bipolar, p.bypassed);
                    const float a = sweep.startAngleRadians
                                  + (ring.from + ring.to) * 0.5f * span;

                    // getPointOnCircumference, not cos/sin: JUCE measures a rotary
                    // slider's angles from twelve o'clock and runs clockwise, and
                    // this call is the inverse of the getAngleToPoint the sweep
                    // position is measured with. Hand-rolled trig lands a quarter
                    // turn away - inside the collar, so the press still looks
                    // plausible, and then finds no band.
                    const auto point = geo.centre.getPointOnCircumference (r, a);
                    const auto screen = localPointToGlobal (point.roundToInt());

                    line << "  grab" << i << " " << screen.x << " " << screen.y
                         << " amount " << juce::String (p.amount, 3);
                }

                moddrag::trace (line);
            }

            // Where the dial settles when the modulators let go. Drawn only while
            // something is actually driving the slot: with nothing driving it, the
            // tick would sit exactly under the pointer and say nothing.
            void paintBaseTick (juce::Graphics& g, juce::Rectangle<int> dial)
            {
                if (! modulated())
                    return;

                const auto geo = moddrag::collarOf (dial);
                if (! geo.valid)
                    return;

                const auto sweep = getRotaryParameters();
                const float span = sweep.endAngleRadians - sweep.startAngleRadians;
                const float angle = sweep.startAngleRadians + (float) basePosition() * span;
                const auto dir = juce::Point<float> (std::cos (angle), std::sin (angle));

                const float r0 = geo.arcRadius - geo.thickness * 1.4f;
                const float r1 = geo.arcRadius + geo.thickness * 0.4f;

                juce::Path tick;
                tick.startNewSubPath (geo.centre + dir * r0);
                tick.lineTo (geo.centre + dir * r1);
                g.setColour (juce::Colours::white.withAlpha (0.85f));
                g.strokePath (tick, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                               juce::PathStrokeType::rounded));
            }

            std::vector<Pending> pending_;
            int collarHover_ = -1;   // the band a press would take, -1 for none
        };

        // ---- one loaded module -------------------------------------------------
        class ModuleCard : public juce::Component
        {
        public:
            ModuleCard (ErraSynthAudioProcessor& proc,
                        errasynth::UserModuleHost& host, int position, int chainSize,
                        std::function<void (int)> onRemove,
                        std::function<void (int, int)> onNudge)
                : proc_ (proc),
                  host_ (host),
                  onRemove_ (std::move (onRemove)),
                  onNudge_ (std::move (onNudge)),
                  position_ (position),
                  id_ (host.id())
            {
                const auto& info = host_.info();
                title_.setText (juce::String (info.name.empty() ? "user module" : info.name)
                                    + "   #" + juce::String (id_)
                                    + "   " + juce::String ((int) host_.numParameters()) + " params"
                                    + "   (" + juce::String (position + 1)
                                    + " of " + juce::String (chainSize) + ")",
                                juce::dontSendNotification);
                title_.setFont (osui::valueFont (11.0f));
                title_.setColour (juce::Label::textColourId, osui::kHeadingText);
                title_.setJustificationType (juce::Justification::centredLeft);
                addAndMakeVisible (title_);

                // The loader reports non-fatal problems: an env symbol the host
                // could not register, a JSON channel count that disagrees with
                // the wasm.  None of them stop the module running - which is
                // exactly why they have to be on screen.  A warning nobody can
                // read is a behaviour difference nobody can explain.
                const auto& w = host_.warnings();
                if (! w.empty())
                {
                    juce::String text;
                    for (size_t i = 0; i < w.size(); ++i)
                        text << (i ? juce::String ("   |   ") : juce::String())
                             << juce::String (w[i]);

                    warning_.setText (juce::String ((int) w.size())
                                          + (w.size() == 1 ? " warning: " : " warnings: ")
                                          + text,
                                      juce::dontSendNotification);
                    warning_.setFont (osui::labelFont (9.5f));
                    // Amber rather than the error red: this module works, it just
                    // is not doing quite what its JSON says.
                    warning_.setColour (juce::Label::textColourId, juce::Colour (0xffe8a33d));
                    warning_.setJustificationType (juce::Justification::centredLeft);
                    warning_.setTooltip (text);   // the label truncates; the tooltip does not
                    addAndMakeVisible (warning_);
                    hasWarnings_ = true;
                }

                remove_.setButtonText ("REMOVE");
                remove_.onClick = [this] { if (onRemove_) onRemove_ (id_); };
                addAndMakeVisible (remove_);

                // Order is audible, so the rack has to be able to change it.  Two
                // arrows rather than a drag: a chain is at most eight long, and a
                // button is reachable with a keyboard and provable from a script,
                // which a drag is not.  Disabled at the ends so the card never
                // offers a move that does nothing.
                auto makeArrow = [this] (juce::TextButton& b, const char* glyph,
                                         int delta, bool enabled)
                {
                    b.setButtonText (juce::String (juce::CharPointer_UTF8 (glyph)));
                    b.setEnabled (enabled);
                    b.onClick = [this, delta] { if (onNudge_) onNudge_ (id_, delta); };
                    addAndMakeVisible (b);
                };
                makeArrow (up_,   "\xe2\x96\xb2", -1, position > 0);
                makeArrow (down_, "\xe2\x96\xbc", +1, position + 1 < chainSize);

                // One rotary per Faust UI parameter.  The dial itself is left at
                // the LookAndFeel's colours; this page has no accent of its own
                // and inventing one would imply a category the module does not
                // have.  The accent passed in is only ever drawn as the drop
                // ring, so it says "modulation", which is true of every dial
                // here, rather than "category", which is true of none.
                for (int i = 0; i < host_.numParameters(); ++i)
                {
                    const auto& p = host_.parameterInfo (i);
                    const std::string slotName = userModSlotName (position_, i);

                    auto knob = std::make_unique<SlotKnob> (proc_, slotName,
                                                            osui::kAccentMatrix.base,
                                                            osui::kAccentMatrix.tip);
                    knob->setRange ((double) p.min, (double) p.max, (double) juce::jmax (1e-6f, p.step));
                    knob->setValue ((double) host_.pendingValue (i), juce::dontSendNotification);
                    knob->setDoubleClickReturnValue (true, (double) p.init);
                    knob->setTooltip (juce::String (p.label.empty() ? p.address : p.label)
                                          + "   [" + juce::String (p.min, 3) + " .. " + juce::String (p.max, 3) + "]"
                                          + "   -   " + juce::String (slotName)
                                          + " (drag a modulator onto it)");

                    const int index = i;
                    knob->onValueChange = [this, index, slotName, info = p,
                                           knobPtr = knob.get()]
                    {
                        const float value = (float) knobPtr->getValue();
                        host_.setParameter (index, value);

                        // ★ The slot's BASE is the knob's position, not the other
                        //   way round.  Without this line a drop would modulate
                        //   from 0 and throw the knob's setting away the moment a
                        //   source landed on it; with it, the drop swings around
                        //   where the user left the dial - which is what the same
                        //   gesture does everywhere else in this plugin.
                        //   The slot is a 0..1 parameter (synth_parameters.cpp),
                        //   so the normalised value is what setControlValue wants.
                        proc_.setControlValue (slotName,
                                               (vital::mono_float) info.toNormalized (value));
                    };

                    // Seed the base from the value the module initialised the
                    // parameter to, so the first drop swings around the sound the
                    // user already has instead of snapping it to 0.  Harmless
                    // while nothing is connected: pushSlotValues() skips a slot
                    // with no connection, so this alone changes no audio.
                    proc_.setControlValue (slotName,
                                           (vital::mono_float) p.toNormalized ((float) host_.pendingValue (i)));

                    addAndMakeVisible (*knob);
                    knobs_.push_back (std::move (knob));

                    auto caption = std::make_unique<juce::Label>();
                    caption->setText (juce::String (p.label.empty() ? p.address : p.label), juce::dontSendNotification);
                    caption->setFont (osui::labelFont (9.5f));
                    caption->setColour (juce::Label::textColourId, osui::kBodyText.withAlpha (0.8f));
                    caption->setJustificationType (juce::Justification::centred);
                    addAndMakeVisible (*caption);
                    captions_.push_back (std::move (caption));
                }

                // One flag per parameter: whether its slot had a modulation
                // connection as of the last timer tick.  See syncFromEngine().
                slotWasConnected_.assign (knobs_.size(), false);
            }

            void resized() override
            {
                auto area = getLocalBounds().reduced (8, 6);

                auto header = area.removeFromTop (18);
                remove_.setBounds (header.removeFromRight (72).reduced (0, 1));
                header.removeFromRight (4);
                down_.setBounds (header.removeFromRight (24).reduced (0, 1));
                header.removeFromRight (2);
                up_.setBounds (header.removeFromRight (24).reduced (0, 1));
                title_.setBounds (header);

                if (hasWarnings_)
                {
                    area.removeFromBottom (2);
                    warning_.setBounds (area.removeFromBottom (13));
                }

                if (knobs_.empty())
                    return;

                area.removeFromTop (4);
                const int n = (int) knobs_.size();
                const int cellW = juce::jlimit (56, 86, area.getWidth() / juce::jmax (1, n));
                int x = area.getX();
                for (int i = 0; i < n; ++i)
                {
                    auto cell = juce::Rectangle<int> (x, area.getY(), cellW, area.getHeight());
                    knobs_[(size_t) i]->setBounds (cell.removeFromTop (cell.getHeight() - 12).reduced (6, 2));
                    captions_[(size_t) i]->setBounds (cell);
                    x += cellW;
                }
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (osui::kWidgetBg);
                g.fillRoundedRectangle (r, 5.0f);

                // A removed module is still draining its fade, so say so rather
                // than leaving a card that looks live but is silent.
                g.setColour (host_.isRemoveRequested() ? juce::Colour (0xffe64a19)
                                                       : osui::kBody.withAlpha (0.35f));
                g.drawRoundedRectangle (r, 5.0f, 1.0f);
            }

            // The editor lights every reachable drop target for the duration of a
            // drag - that is how a user sees where a source can land before
            // letting go.  It reaches these dials the same way it reaches the
            // native ones, one level down: card by card.
            void setDropHintVisible (bool on)
            {
                for (auto& k : knobs_)
                    if (auto* target = dynamic_cast<moddrag::ModDropTarget*> (k.get()))
                    {
                        if (on)
                            target->beginDragHint();
                        else
                            target->endDragHint();
                    }
            }

            // Called on the page's timer.  dontSendNotification, or every tick
            // would look like the user turning a knob.
            void syncFromEngine()
            {
                dumpDestsOnce();

                // What each dial draws a band from.  Read before the values are
                // synced below, so the bands and the numbers they are measured
                // against come from the same tick.
                for (auto& k : knobs_)
                    if (auto* slot = dynamic_cast<SlotKnob*> (k.get()))
                        slot->refreshConnections();

                for (int i = 0; i < (int) knobs_.size(); ++i)
                    if (auto* slot = dynamic_cast<SlotKnob*> (knobs_[(size_t) i].get()))
                        slot->syncFromEngine (host_.pendingValue (i));

                // ★ A disconnected slot stops being pushed - UserModuleRack::
                //   pushSlotValues only speaks for a slot while something is
                //   connected to it, which is what keeps an idle slot from
                //   dragging every dial down to its 0 default.  The cost is that
                //   the module keeps the last modulated value forever, so the dial
                //   on screen would go on lying about the sound.  Pull the module
                //   back to the dial the moment the connection goes away.
                //
                //   ★★ The *base*, not the value the dial is showing. After the
                //   disconnect the module still holds the last modulated value and
                //   the dial was last told to show it, so pushing that back would
                //   freeze the sound at the very value this is here to undo.
                for (int i = 0; i < (int) knobs_.size(); ++i)
                {
                    const bool live = proc_.engine().getNumModulations (
                                          userModSlotName (position_, i)) > 0;

                    if (slotWasConnected_[(size_t) i] && ! live)
                        if (auto* slot = dynamic_cast<SlotKnob*> (knobs_[(size_t) i].get()))
                            host_.setParameter (i, slot->baseValue());

                    slotWasConnected_[(size_t) i] = live;
                }
            }

            // The dump every other page that owns drop targets already does, for
            // the same reason ParamPanel gives: a test finds a target by reading
            // its rectangle instead of deriving the layout through three levels
            // of arithmetic and getting it wrong.  Deferred to the first timer
            // tick that finds the card showing, because before that the
            // rectangles are not on screen yet and the dump would be a lie.
            void dumpDestsOnce()
            {
                if (dumpedDests_ || ! moddrag::traceEnabled() || ! isShowing())
                    return;

                dumpedDests_ = true;
                for (auto& k : knobs_)
                    if (auto* target = dynamic_cast<moddrag::ModDropTarget*> (k.get()))
                        if (target->acceptsDrop())
                            moddrag::trace ("dest        "
                                            + juce::String (target->destination())
                                            + "  screen " + k->getScreenBounds().toString());
            }

            int moduleId() const { return id_; }

            // Comfortably fits a header row plus one row of knobs and captions;
            // a module that loaded with warnings needs one line more.
            static constexpr int kCardHeight        = 96;
            static constexpr int kWarningCardHeight = 112;

            int getCardHeight() const { return hasWarnings_ ? kWarningCardHeight : kCardHeight; }

        private:
            ErraSynthAudioProcessor&    proc_;
            errasynth::UserModuleHost& host_;
            std::function<void (int)>    onRemove_;
            std::function<void (int, int)> onNudge_;
            int                        position_ = 0;
            int                        id_ = -1;
            bool                       hasWarnings_ = false;
            bool                       dumpedDests_ = false;
            std::vector<bool>          slotWasConnected_;   // per parameter

            juce::TextButton remove_;
            juce::TextButton up_, down_;      // move within the chain
            juce::Label      title_;
            juce::Label      warning_;
            std::vector<std::unique_ptr<juce::Slider>> knobs_;
            std::vector<std::unique_ptr<juce::Label>>  captions_;
        };

        // ---- one module the project wanted and did not get ---------------------
        //
        //  Drawn where the module's own card would have been.  It is deliberately
        //  inert and grey: nothing here is running, and the two buttons are the
        //  only honest actions left.  The saved knob values live behind RELOCATE,
        //  which is the whole reason to point the slot at a file rather than
        //  start over - a module that has moved is far more common than one that
        //  has been deleted.
        class MissingCard : public juce::Component
        {
        public:
            MissingCard (ErraSynthAudioProcessor::MissingUserModule info,
                         std::function<void (const juce::String&)> onRelocate,
                         std::function<void (const juce::String&)> onDiscard)
                : info_ (std::move (info)),
                  onRelocate_ (std::move (onRelocate)),
                  onDiscard_ (std::move (onDiscard))
            {
                title_.setText (info_.name + "   MISSING"
                                    + (info_.params.empty()
                                           ? juce::String()
                                           : "   -   " + juce::String ((int) info_.params.size())
                                                 + " saved setting"
                                                 + (info_.params.size() == 1 ? "" : "s") + " kept"),
                                juce::dontSendNotification);
                title_.setFont (osui::valueFont (11.0f));
                title_.setColour (juce::Label::textColourId, osui::kHeadingText.withAlpha (0.75f));
                title_.setJustificationType (juce::Justification::centredLeft);
                addAndMakeVisible (title_);

                // The reason and the path on one line: between them they are the
                // only thing that tells the user whether to hunt for a file or
                // stop looking, and the tooltip carries them in full when the
                // label runs out of room.
                detail_.setText (info_.reason + "   " + info_.path, juce::dontSendNotification);
                detail_.setFont (osui::labelFont (9.5f));
                detail_.setColour (juce::Label::textColourId, osui::kBodyText.withAlpha (0.65f));
                detail_.setJustificationType (juce::Justification::centredLeft);
                detail_.setTooltip (info_.reason + "\n" + info_.path);
                addAndMakeVisible (detail_);

                relocate_.setButtonText ("RELOCATE");
                relocate_.onClick = [this] { if (onRelocate_) onRelocate_ (info_.path); };
                addAndMakeVisible (relocate_);

                discard_.setButtonText ("DISCARD");
                discard_.onClick = [this] { if (onDiscard_) onDiscard_ (info_.path); };
                addAndMakeVisible (discard_);
            }

            void resized() override
            {
                auto area = getLocalBounds().reduced (8, 6);

                auto header = area.removeFromTop (18);
                discard_.setBounds (header.removeFromRight (72).reduced (0, 1));
                header.removeFromRight (4);
                relocate_.setBounds (header.removeFromRight (84).reduced (0, 1));
                title_.setBounds (header);

                area.removeFromTop (4);
                detail_.setBounds (area.removeFromTop (13));
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds().toFloat().reduced (0.5f);

                // Faded fill and a dashed edge: this card is a placeholder, and
                // the dashes say "something is missing here" without needing a
                // colour that would read as an error.
                g.setColour (osui::kWidgetBg.withAlpha (0.45f));
                g.fillRoundedRectangle (r, 5.0f);

                juce::Path outline;
                outline.addRoundedRectangle (r, 5.0f);
                const float dashes[] = { 4.0f, 3.0f };
                juce::PathStrokeType (1.0f).createDashedStroke (outline, outline, dashes, 2);
                g.setColour (osui::kBody.withAlpha (0.45f));
                g.fillPath (outline);
            }

            static constexpr int kCardHeight = 62;
            int getCardHeight() const { return kCardHeight; }

        private:
            ErraSynthAudioProcessor::MissingUserModule info_;
            std::function<void (const juce::String&)> onRelocate_, onDiscard_;

            juce::Label      title_, detail_;
            juce::TextButton relocate_, discard_;
        };

        // -----------------------------------------------------------------------
        errasynth::WasmModuleChain* chain() const
        {
            return proc_.getUserModuleChain();
        }

        // status_ is the chain's own one-line description, repainted 12 times a
        // second.  Anything a load reports has to outlive that tick, or it is
        // on screen for about 80 ms and the user never sees why nothing loaded -
        // which is exactly how a deliberately broken module (missing .json, a
        // symbol outside the host's libm whitelist) turns into "it just does
        // nothing".  hold() wins until the hold expires; after that the chain
        // takes the line back.
        void hold (const juce::String& message)
        {
            status_.setText (message, juce::dontSendNotification);
            statusHoldUntil_ = juce::Time::getMillisecondCounter() + 6000;
        }

        void statusFromChain()
        {
            auto* c = chain();

            if (c == nullptr)
            {
                status_.setText ("audio engine not ready", juce::dontSendNotification);
                return;
            }

            if (juce::Time::getMillisecondCounter() < statusHoldUntil_)
                return;   // a recent hold() still owns the line

            status_.setText (juce::String (c->describe()), juce::dontSendNotification);
        }

        void timerCallback() override
        {
            auto* c = chain();

            // This is the only place in the program that runs it.  A removed
            // module is flagged and muted by removeModule(), but the actual free
            // waits for the audio thread to confirm it detached, and only
            // collectGarbage() takes it off the chain after that.  Without the
            // call here a REMOVE leaves the module in the chain for ever: the
            // owned count below never moves, so the cards are never rebuilt and
            // the card sits there looking like a failed delete, while the module
            // keeps occupying one of the eight slots although it stopped
            // running.  Cheap when there is nothing to collect - one lock and a
            // size check.
            if (c != nullptr)
                c->collectGarbage();

            // A module can leave the chain without this page asking (it faded out
            // after a REMOVE), and a project load can change what the rack is
            // missing.  Either count moving means the cards no longer describe
            // the rack, so both are watched here rather than only where a change
            // is expected.
            const int owned = (c != nullptr) ? c->ownedModuleCount() : 0;
            const int missing = (int) proc_.missingUserModules().size();

            if (owned != lastOwnedCount_ || missing != lastMissingCount_)
            {
                rebuild();
                return;
            }

            for (auto& card : cards_)
                card->syncFromEngine();

            statusFromChain();
        }

        void rebuild()
        {
            cards_.clear();
            missingCards_.clear();
            content_.removeAllChildren();
            content_.addAndMakeVisible (empty_);

            auto* c = chain();
            lastOwnedCount_ = (c != nullptr) ? c->ownedModuleCount() : 0;

            if (c != nullptr)
            {
                // The chain's own order, which is the order the audio runs in -
                // cards drawn in any other order would be a picture of something
                // that is not happening.
                const auto list = c->modules();
                const int size = (int) list.size();

                for (int i = 0; i < size; ++i)
                {
                    auto card = std::make_unique<ModuleCard> (
                        proc_, *list[(size_t) i].second, i, size,
                        [this] (int id)
                        {
                            if (auto* ch = chain())
                                ch->removeModule (id);
                            rebuild();
                        },
                        [this] (int id, int delta) { nudge (id, delta); });
                    card->setSize (juce::jmax (100, viewport_.getMaximumVisibleWidth()),
                                   card->getCardHeight());
                    content_.addAndMakeVisible (*card);
                    cards_.push_back (std::move (card));
                }
            }

            const auto missing = proc_.missingUserModules();
            lastMissingCount_ = (int) missing.size();

            for (const auto& m : missing)
            {
                auto card = std::make_unique<MissingCard> (
                    m,
                    [this] (const juce::String& path) { relocateMissing (path); },
                    [this] (const juce::String& path)
                    {
                        proc_.discardMissingUserModule (path);
                        hold ("forgotten: " + juce::File (path).getFileName());
                        rebuild();
                    });
                card->setSize (juce::jmax (100, viewport_.getMaximumVisibleWidth()),
                               card->getCardHeight());
                content_.addAndMakeVisible (*card);
                missingCards_.push_back (std::move (card));
            }

            statusFromChain();
            resized();
            repaint();
        }

        // Move one step along the chain.  The index is read from the same list
        // the cards were built from, so the arrows act on the order on screen.
        void nudge (int id, int delta)
        {
            auto* c = chain();
            if (c == nullptr)
                return;

            const auto list = c->modules();
            int index = -1;
            for (int i = 0; i < (int) list.size(); ++i)
                if (list[(size_t) i].first == id)
                {
                    index = i;
                    break;
                }

            if (index < 0)
                return;

            const int target = index + delta;
            if (target < 0 || target >= (int) list.size())
                return;

            const juce::String name (list[(size_t) index].second->info().name);

            if (! c->moveModule (id, target))
                hold ("move failed: " + juce::String (c->lastError()));
            else
                hold (name + " moved to position " + juce::String (target + 1)
                      + " of " + juce::String ((int) list.size()));

            rebuild();
        }

        // Point a slot the project could not restore at a file that exists.  The
        // outcome is always shown, including the partial one: a replacement that
        // matched none of the saved addresses loaded fine and silently kept none
        // of the user's settings, and that is worth knowing.
        void relocateMissing (const juce::String& path)
        {
            relocateTarget_ = path;

            relocateChooser_ = std::make_unique<juce::FileChooser> (
                "Point this slot at a module (.wasm beside .json)",
                ErraSynthAudioProcessor::erraSynthModulesDir(),
                "*.wasm");

            relocateChooser_->launchAsync (juce::FileBrowserComponent::openMode |
                                           juce::FileBrowserComponent::canSelectFiles,
                                           [this] (const juce::FileChooser& fc)
            {
                const juce::File file = fc.getResult();
                if (file == juce::File())
                    return;

                hold (proc_.relocateMissingUserModule (relocateTarget_, file));
                rebuild();
            });
        }

        // ---- the two Modules folders -------------------------------------------
        //
        //  There are two places a module can live, and they are read as one list:
        //
        //    factory  beside the binary that is running - what this build ships
        //    user     Documents\ErraSynth\Modules      - what the user wrote
        //
        //  Same name in both means the user's copy wins.  That is the whole point
        //  of shipping modules as files rather than compiling them in: a factory
        //  module is a starting point a user can replace, not a fixed part.
        //
        //  The scan is never cached: it is a handful of directory entries, and a
        //  file dropped in while the synth is open should show up.

        enum class ModuleOrigin { factory, user };

        struct AvailableModule
        {
            juce::File   wasm;
            juce::String name;
            bool         complete = true;    // a .json sits beside it
            ModuleOrigin origin   = ModuleOrigin::user;
            bool         overrides = false;  // a user module shadowing a factory one
        };

        static constexpr int kPlaceholderId = 1;
        static constexpr int kFirstItemId   = 2;

        void collectFrom (const juce::File& dir, ModuleOrigin origin)
        {
            if (! dir.isDirectory())
                return;   // an absent factory folder is normal, not an error

            for (const auto& entry : juce::RangedDirectoryIterator (
                                         dir, false, "*.wasm", juce::File::findFiles))
            {
                const juce::File wasm = entry.getFile();

                AvailableModule m;
                m.wasm = wasm;
                m.name = wasm.getFileNameWithoutExtension();
                // The metadata JSON is not optional - the DSP state size lives
                // in it - so an unpaired .wasm is listed but flagged rather than
                // hidden: the user should see the file they dropped, and see why
                // it cannot be used.
                m.complete = wasm.withFileExtension ("json").existsAsFile();
                m.origin   = origin;

                auto it = std::find_if (available_.begin(), available_.end(),
                                        [&m] (const AvailableModule& o)
                                        { return o.name.equalsIgnoreCase (m.name); });

                if (it == available_.end())
                {
                    available_.push_back (std::move (m));
                }
                else if (origin == ModuleOrigin::user)
                {
                    // The user's copy wins, but the fact that it displaced a
                    // factory one is worth saying: that is the difference between
                    // "mine" and "mine, replacing the built-in one".
                    m.overrides = true;
                    *it = std::move (m);
                }
                // A factory file can never land on a user one here - factory is
                // collected first, so by the time user runs, factory is the only
                // thing it can find.
            }
        }

        void scanModulesDir()
        {
            available_.clear();

            collectFrom (ErraSynthAudioProcessor::erraSynthFactoryModulesDir(), ModuleOrigin::factory);
            collectFrom (ErraSynthAudioProcessor::erraSynthModulesDir(),        ModuleOrigin::user);

            std::sort (available_.begin(), available_.end(),
                       [] (const AvailableModule& a, const AvailableModule& b)
                       { return a.name.compareIgnoreCase (b.name) < 0; });

            // Rebuilt wholesale on every scan.  The placeholder carries the count
            // and is not selectable, so the box always reads as a list summary
            // rather than as a chosen module.
            availableBox_.clear (juce::dontSendNotification);
            availableBox_.addItem ("Available modules (" + juce::String ((int) available_.size()) + ")",
                                   kPlaceholderId);
            availableBox_.setItemEnabled (kPlaceholderId, false);

            for (int i = 0; i < (int) available_.size(); ++i)
            {
                const auto& m = available_[(size_t) i];

                juce::String label = m.name;

                if (m.origin == ModuleOrigin::factory)
                    label << "   " + juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) + " factory";
                else if (m.overrides)
                    label << "   " + juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) + " user, overrides factory";

                if (! m.complete)
                    label << "  (no .json)";

                availableBox_.addItem (label, kFirstItemId + i);
            }

            availableBox_.setSelectedId (kPlaceholderId, juce::dontSendNotification);
        }

        void loadFromAvailableBox()
        {
            const int id = availableBox_.getSelectedId();
            if (id < kFirstItemId)
                return;

            const int index = id - kFirstItemId;
            if (index < 0 || index >= (int) available_.size())
                return;

            loadModuleFile (available_[(size_t) index].wasm);

            // Snap back to the folder summary: the box reports the folder, the
            // loaded rack below reports what is in the chain.
            availableBox_.setSelectedId (kPlaceholderId, juce::dontSendNotification);
        }

        // ---- loading -----------------------------------------------------------

        // The one place a module actually joins the chain.  Both the folder picker
        // and the .wasm chooser end here, so they cannot drift apart.
        void loadModuleFile (const juce::File& wasmFile)
        {
            if (chain() == nullptr)
            {
                hold ("engine not ready - cannot load yet");
                return;
            }

            if (! wasmFile.existsAsFile())
            {
                hold ("missing: " + wasmFile.getFileName());
                return;
            }

            // The metadata JSON is not optional: without it the DSP state size is
            // unknown and the memory layout cannot be laid out safely.  Same
            // directory, same stem, as Faust emits them.
            const juce::File json = wasmFile.withFileExtension ("json");
            if (! json.existsAsFile())
            {
                hold ("missing metadata: " + json.getFileName());
                return;
            }

            auto host = std::make_unique<errasynth::UserModuleHost>();
            if (! host->loadFromFile (wasmFile.getFullPathName().toStdString(),
                                      json.getFullPathName().toStdString()))
            {
                hold ("load failed: " + juce::String (host->lastError()));
                return;
            }

            auto* c = chain();
            const int id = (c != nullptr) ? c->addModule (std::move (host)) : -1;
            if (id < 0)
                hold ("add failed: " + juce::String (c ? c->lastError() : "no chain"));
            else
                hold ("added module #" + juce::String (id));

            rebuild();
        }

        void loadModuleViaChooser()
        {
            if (chain() == nullptr)
            {
                hold ("engine not ready - cannot load yet");
                return;
            }

            // Opens in the Modules folder rather than the home directory: it is
            // where a module is meant to live, so it is where the user is most
            // likely to be looking.
            chooser_ = std::make_unique<juce::FileChooser> (
                "Load a user module (.wasm beside .json)",
                ErraSynthAudioProcessor::erraSynthModulesDir(),
                "*.wasm");

            chooser_->launchAsync (juce::FileBrowserComponent::openMode |
                                   juce::FileBrowserComponent::canSelectFiles,
                                   [this] (const juce::FileChooser& fc)
            {
                const juce::File file = fc.getResult();
                if (file == juce::File())
                    return;

                loadModuleFile (file);
            });
        }

        ErraSynthAudioProcessor& proc_;

        juce::Viewport  viewport_;
        juce::Component content_;

        juce::TextButton loadButton_    { "LOAD .WASM" };
        juce::TextButton refreshButton_ { "REFRESH" };
        juce::TextButton collectButton_ { "COLLECT" };
        juce::ComboBox   availableBox_;
        juce::Label      status_;
        juce::Label      hint_;
        juce::Label      empty_;

        std::unique_ptr<juce::FileChooser> chooser_;
        std::unique_ptr<juce::FileChooser> relocateChooser_;   // why: the two pickers answer different questions
        juce::String                       relocateTarget_;    // the missing entry the picker is for
        std::vector<std::unique_ptr<ModuleCard>>  cards_;
        std::vector<std::unique_ptr<MissingCard>> missingCards_;
        std::vector<AvailableModule> available_;   // what the Modules folders hold now
        int lastOwnedCount_ = -1;
        int lastMissingCount_ = -1;
        juce::uint32 statusHoldUntil_ = 0;         // see hold() / statusFromChain()

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UserModulesPage)
    };
}
