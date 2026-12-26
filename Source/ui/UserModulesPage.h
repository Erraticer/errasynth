#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "Menu.h"                  // osui::menu: one way to open a popup
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ControlWidgets.h"
#include "ValueEntry.h"
#include "ErraSynthTheme.h"
#include "ModDrag.h"
#include "NeuStyle.h"
#include "Shapes.h"
#include "PluginProcessor.h"
#include "wasm_module_chain.h"
#include "usermod/ModuleEdits.h"
#include "TidePanel.h"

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
//  What it gained is a home.  A module is a folder named after it, holding the
//  .wasm and whatever belongs to it - its .json (required: the state size lives
//  in it) and its .png face (optional).  Like this:
//
//      <content>/Modules/scale_lock/scale_lock.wasm
//                                   scale_lock.json
//                                   scale_lock.png
//
//  There are two such folders: Modules under the selected content folder for
//  user modules, and Modules beside the ErraSynth binary for what this build
//  ships.  Both are read as one list; on a name clash the user's copy wins,
//  which is what makes a shipped module a starting point rather than a fixed
//  part.  The rack rides inside the host's state, so a project brings its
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
    using errasynth::module_edits::userModSlotName;
    using errasynth::module_edits::seedModuleBase;
    using errasynth::module_edits::writeModuleParam;
    using errasynth::module_edits::kUserModSlotsPerModule;

    // ---- the header's three controls ---------------------------------------
    //  Every juce::TextButton in this skin is a raised pill (see
    //  ErraSynthLookAndFeel::drawButtonBackground), which is the right drawing
    //  for a row of like-ranked controls and the wrong one for the single row
    //  that has a rank.  This page used to open with four of them - LOAD .WASM,
    //  the folder menu, REFRESH, COLLECT - and the row gave the eye no entry
    //  point: the way in looked exactly like the maintenance buttons beside it.
    //
    //  So the rank is built into the control rather than borrowed from the
    //  style: one filled with the page's accent, two flat until the pointer is
    //  on them.  All three are juce::Button subclasses, because paintButton() is
    //  the only thing that has to differ - the click, the enablement and the
    //  tooltip are Button's already.
    class PrimaryButton : public juce::Button
    {
    public:
        explicit PrimaryButton (const juce::String& text) : juce::Button (text) {}

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)

            const auto r = getLocalBounds().toFloat().reduced (0.0f, 2.0f);

            //  The matrix accent, not a colour of its own: this page already
            //  draws its piano keys in it, so the one filled control on the page
            //  and the twelve lit keys agree about which page this is.
            auto fill = juce::Colour (osui::kAccentMatrix.base);
            if (! isEnabled()) fill = fill.withMultipliedAlpha (0.35f);
            else if (down)     fill = fill.darker (0.12f);
            else if (over)     fill = fill.brighter (0.10f);

            g.setColour (fill);
            g.fillRoundedRectangle (r, 4.0f);

            //  contrasting() rather than a hard-coded white: the skins put
            //  everything from amber to near-black in this slot.
            g.setColour (ostheme::inkOn (fill, juce::Colours::white));
            g.setFont (valueFont (11.f));
            g.drawText (getButtonText(), r.toNearestInt(), juce::Justification::centred, false);
        }
    };

    class FlatTextButton : public juce::Button
    {
    public:
        explicit FlatTextButton (const juce::String& text) : juce::Button (text) {}

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            ostheme::SectionScope sectionScope (*this);

            const auto r = getLocalBounds().toFloat().reduced (0.0f, 2.0f);

            //  Nothing at rest.  A maintenance button does not need to be a
            //  shape on the page until somebody is aiming at it.
            if (isEnabled() && (over || down))
            {
                g.setColour (osui::kBody.withAlpha (down ? 0.20f : 0.11f));
                g.fillRoundedRectangle (r, 4.0f);
            }

            g.setColour (osui::kBodyText.withAlpha (! isEnabled() ? 0.30f
                                                  : down         ? 0.95f
                                                  : over         ? 0.85f
                                                                 : 0.80f));
            g.setFont (valueFont (11.f));
            g.drawText (getButtonText(), r.toNearestInt(), juce::Justification::centred, false);
        }
    };

    //  The folder menu, without a combo box.
    //
    //  A juce::ComboBox is the one control in this app whose *font* does not come
    //  from the row it sits in: positionComboBoxText() in
    //  ErraSynthLookAndFeel.h hands any box wider than 124px the stock 16px face,
    //  and only the narrow dock cells fall through to the 10px rule.  Measured on
    //  the header before this existed: 16px menu text against 11.5px buttons, on
    //  one line - which is most of why the row read as assembled from parts.  A
    //  Button that opens the same menu is one triangle of drawing, one face for
    //  the whole row, and no pill.
    class MenuButton : public juce::Button
    {
    public:
        explicit MenuButton (const juce::String& text) : juce::Button (text) {}

        //  A menu with no text (an empty Modules folder) is still a menu: the
        //  arrow is what says "there is a list behind this".
        static juce::Font menuFont()
        {
            return valueFont (11.f);
        }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            ostheme::SectionScope sectionScope (*this);

            const auto r = getLocalBounds().toFloat().reduced (0.0f, 2.0f);
            const auto font = menuFont();
            const int textW = juce::roundToInt (font.getStringWidth (getButtonText()));

            //  The tint hugs the word and its arrow, not the component.  The
            //  component is given a fixed width so the row does not have to be
            //  laid out again when the count in the label changes; the *drawing*
            //  is what the eye reads, and a 150px tint around a 100px label
            //  would put the arrow adrift in the middle of nothing - which is
            //  exactly what the first cut of this looked like (arrow at 305,
            //  word ending at 240).
            const juce::Rectangle<float> lit (r.getX(), r.getY(),
                                              (float) (6 + textW + 6 + 7 + 4), r.getHeight());
            if (isEnabled() && (over || down))
            {
                g.setColour (osui::kBody.withAlpha (down ? 0.20f : 0.11f));
                g.fillRoundedRectangle (lit, 4.0f);
            }

            //  The triangle is drawComboBox's own, to the pixel: 3.5 by 4.4, so
            //  a menu here and a menu elsewhere on the page cannot come out at
            //  two different sizes.  It sits six pixels past the last glyph
            //  instead of nine in from the right edge: this control is a word
            //  with an arrow after it, not a field with an arrow in its corner.
            const float cy = r.getCentreY();
            const float cx = r.getX() + 6.0f + (float) textW + 6.0f + 3.5f;
            juce::Path arrow;
            arrow.addTriangle (cx - 3.5f, cy - 2.0f, cx + 3.5f, cy - 2.0f, cx, cy + 2.4f);
            g.setColour (osui::kBodyText.withAlpha (isEnabled() ? (over ? 0.80f : 0.55f)
                                                                : 0.30f));
            g.fillPath (arrow);

            //  One step louder than REFRESH: this control carries a name (the
            //  folder, and how many modules are in it), and a name is read at
            //  0.75 where a verb is read at 0.60.
            g.setColour (osui::kBodyText.withAlpha (isEnabled() ? (over ? 0.95f : 0.75f)
                                                                : 0.30f));
            g.setFont (font);
            g.drawText (getButtonText(),
                        r.withTrimmedLeft (6.0f).withTrimmedRight (14.0f).toNearestInt(),
                        juce::Justification::centredLeft, false);
        }
    };

    class UserModulesPage : public juce::Component,
                            private juce::Timer
    {
    public:
        explicit UserModulesPage (ErraSynthAudioProcessor& proc)
            : proc_ (proc)
        {
            setOpaque (true);

            loadButton_.onClick = [this] { loadModuleViaChooser(); };
            loadButton_.setTooltip ("Load a .wasm from anywhere on disk (its .json beside it).");
            addAndMakeVisible (loadButton_);

            // The Modules folder is the one place a user is told to put a
            // module, so it gets a picker of its own: LOAD .WASM is for coming
            // in from anywhere, this is for a module already sitting where it
            // belongs.  Re-scanned, never cached - a module dropped in while the
            // synth is open should show up, and a stale list is wrong rather
            // than slow.
            availableButton_.onClick = [this] { showAvailableMenu(); };

            //  This tooltip is where the page's one paragraph of prose went.  It
            //  used to be a 10.5px line under the header - 148 characters
            //  explaining what a module *is*, permanently on screen, at the top
            //  of a page whose whole point is the cards below it.  It was the
            //  largest block of text on the tab and said nothing a user needs at
            //  the moment of loading one.  Tooltips are what this project keeps
            //  for "true, but not now" (see the same choice on the origin
            //  suffixes below).
            availableButton_.setTooltip (
                "Faust effects run after FX. 1 in / 1 out processes each channel separately. "
                "2 in / 2 out processes stereo together.\n"
                "Factory modules live beside the ErraSynth binary in Modules.\n"
                "User modules live in the content folder under Modules/<name>/ and override "
                "factory modules of the same name.");
            addAndMakeVisible (availableButton_);

            refreshButton_.onClick = [this]
            {
                scanModulesDir();
                // Reload sidecars for the current rack without reloading DSP,
                // reseeding existing slots or changing the chain order.
                const auto scroll = viewport_.getViewPosition();
                rebuild();
                viewport_.setViewPosition (scroll);
            };
            refreshButton_.setTooltip ("Rescan factory and user modules and refresh rack layouts.");
            addAndMakeVisible (refreshButton_);

            faustGuide_.setComponentID ("faustGuide");
            faustGuide_.setTooltip ("Build a Faust effect for ErraSynth. Opens the local guide or GitHub if missing.");
            faustGuide_.onClick = [this]
            {
                // The host executable may be a DAW. Resolve the kit beside ErraSynth itself.
                const auto& factory = ErraSynthAudioProcessor::erraSynthFactoryModulesDir();
                juce::URL guide ("https://github.com/Erraticer/errasynth/blob/main/faust/AUTHORING.md");
                if (factory != juce::File())
                {
                    const auto local = factory.getSiblingFile ("ModuleKit").getChildFile ("START_HERE.html");
                    if (local.existsAsFile())
                        guide = juce::URL (local);
                }
                if (! guide.launchInDefaultBrowser())
                    hold ("Could not open the Faust guide.");
            };
            addAndMakeVisible (faustGuide_);

            // collectGarbage() is what actually frees a removed module (after the
            // audio thread has confirmed it detached).  Exposing it here means a
            // failed load can be retried without waiting for the next timer tick.
            collectButton_.onClick = [this]
            {
                if (auto* c = chain())
                    c->collectGarbage();
                rebuild();
            };
            collectButton_.setTooltip ("Free the modules already removed from the rack.");
            addAndMakeVisible (collectButton_);

            //  Right-aligned, and it is the only text in the row: the chain's own
            //  one-line report, which is where "added module #0" lands for six
            //  seconds after a load.  Left-aligned it sat in the middle of the
            //  row's empty half with nothing to anchor it to, which read as a
            //  fragment rather than as a status.
            status_.setFont (osui::labelFont (10.5f));
            ostheme::skinColour (status_, juce::Label::textColourId, osui::kBodyText);
            status_.setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (status_);

            empty_.setFont (osui::labelFont (12.0f));
            ostheme::skinColour (empty_, juce::Label::textColourId, osui::kOffText);
            empty_.setJustificationType (juce::Justification::centred);
            empty_.setText ("No modules loaded", juce::dontSendNotification);
            content_.addAndMakeVisible (empty_);

            viewport_.setViewedComponent (&content_, false);
            viewport_.setScrollBarsShown (true, false);

            //  On the bar, not on the viewport. The record is what the designer
            //  reads to answer "which colour is under this pixel", and the
            //  viewport's rectangle is the entire list - 56% of the page. Naming
            //  the thumb colour there meant every gap between two module cards
            //  answered `body` (the unfilled-slider colour) and a click on empty
            //  space recoloured the scrollbar thumb. juce asks the scrollbar for
            //  this id anyway, so the record belongs where the colour is used.
            ostheme::skinColour (viewport_.getVerticalScrollBar(),
                                 juce::ScrollBar::thumbColourId, osui::kBody, 0.4f);

            addAndMakeVisible (viewport_);

            scanModulesDir();   // fill the folder picker before the first paint
            rebuild();
            startTimerHz (12);

            //  ---- 自动化入口：ERRA_LOAD_MODULE=<path.wasm> ----
            //  这个页面唯一的加载入口是「点按钮 → 菜单 / 文件对话框」，而两者都是
            //  JUCE 的模态弹窗：脚本用 SetCursorPos + mouse_event 点它们时，第一下
            //  往往只把窗口激活、不触发按钮（前台锁），于是截图脚本在这条路上反复
            //  点到空处。留一个环境变量做入口，验证 UI 就不需要合成鼠标了。
            //  ★ 生产里它什么都不做：环境变量没设就是一条 if。
            //  ★ 延后一拍再加载：构造函数里 engine 还没建好，chain() 会是空指针，
            //    loadModuleFile 会以 "engine not ready" 直接返回。
            {
                juce::Component::SafePointer<UserModulesPage> safe (this);

                juce::MessageManager::callAsync ([safe]
                {
                    if (safe == nullptr)
                        return;

                    if (const char* autoLoad = std::getenv ("ERRA_LOAD_MODULE"))
                    {
                        //  ★ 必须用花括号：`File file (String (x))` 是 the most
                        //    vexing parse —— 编译器把它读成"声明一个叫 file、
                        //    接受 String 返回 File 的函数"，于是下一行报 C2228
                        //    （对函数类型用 .existsAsFile）。花括号没有这个歧义。
                        const juce::File file { juce::String (autoLoad) };

                        if (file.existsAsFile())
                            safe->loadModuleFile (file);
                    }
                });
            }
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
                h += card->getCardHeight() + metrics::kPanelGap;
            for (auto& card : missingCards_)
                h += card->getCardHeight() + metrics::kPanelGap;
            return juce::jmax (180, h);
        }

        void resized() override
        {
            auto area = getLocalBounds().reduced (osui::metrics::kPageEdgeX,
                                                  osui::metrics::kPageEdgeY);
            // Bottom inset dropped to zero, as on the FX and REC pages: the
            // rack is the last thing on the page, so the 6px the page kept
            // under it was 6px of flat background between the last card and
            // the dock's own card. The dock starts on the page's bottom edge
            // and keeps 4px of padding of its own, so nothing touches.
            area.setBottom (getLocalBounds().getBottom());

            //  One row, two clusters.  Left is the job - get a module into the
            //  rack - and its three controls are ordered by how often they are
            //  wanted, tight enough (6px) to read as one group.  Right is the
            //  page's report and its one piece of housekeeping.  The gap between
            //  them is the whole point of the row: it is what says the two
            //  clusters are not the same kind of thing.
            auto top = area.removeFromTop (26);
            loadButton_.setBounds (top.removeFromLeft (104).reduced (0, 2));
            top.removeFromLeft (osui::metrics::kGapRow);

            //  Snug, from the label's own width.  A fixed box wide enough for
            //  the longest label this button ever carried left the arrow forty
            //  pixels from REFRESH and the row stopped reading as one group; a
            //  fixed box narrow enough for the shortest clips as soon as the
            //  text changes.  The label is the only thing that knows, so it is
            //  asked - and scanModulesDir() asks resized() again when it changes.
            const int menuW = 6 + juce::roundToInt (MenuButton::menuFont()
                                                        .getStringWidth (availableButton_.getButtonText()))
                            + 6 + 7 + 4;
            availableButton_.setBounds (top.removeFromLeft (menuW).reduced (0, 2));
            top.removeFromLeft (osui::metrics::kGapRow);
            refreshButton_.setBounds (top.removeFromLeft (64).reduced (0, 2));

            // Keep the status readable and the guide reachable on narrow hosts.
            constexpr int gap = osui::metrics::kGapRow, collectW = 62;
            const int guideW = 16 + valueFont (11.f).getStringWidth (faustGuide_.getButtonText());
            if (top.getWidth() < gap + guideW + 128 + gap + collectW)
                top = area.removeFromTop (26);
            else
                top.removeFromLeft (gap);
            faustGuide_.setBounds (top.removeFromLeft (guideW).reduced (0, 2));
            collectButton_.setBounds (top.removeFromRight (collectW).reduced (0, 2));
            top.removeFromRight (gap);
            status_.setBounds (top.reduced (8, 0));

            // The viewport is the only thing on this page that grows, so every
            // pixel spent above it is a pixel off the bottom of a module card -
            // and a card is exactly the height the frame constants say, which is
            // the height that fits.  The 20px the hint line used to take now
            // belongs to the rack.
            area.removeFromTop (osui::metrics::kGapHair);

            viewport_.setBounds (area);
            for (auto& card : cards_)
                card->fitPanelToViewport (viewport_.getHeight());
            content_.setSize (juce::jmax (100, viewport_.getMaximumVisibleWidth()),
                              juce::jmax (viewport_.getHeight(), contentHeight()));

            // lay the cards out inside the (possibly wider) content component
            auto inner = content_.getLocalBounds().reduced (2);
            if (cards_.empty() && missingCards_.empty())
            {
                empty_.setBounds (inner);
            }
            else
            {
                // A card is as wide as the page, not a number of its own.  What
                // is held fixed is the dial grid (see ModuleCard::resized), and
                // the width the window has past that grid goes to the picture
                // slot - so a wide window buys a wider picture instead of
                // leaving the right-hand half of the page empty.
                const int cardW = juce::jmax (0, inner.getWidth());

                empty_.setBounds ({});
                for (auto& card : cards_)
                    card->setBounds (inner.removeFromTop (card->getCardHeight()
                                                          + metrics::kPanelGap)
                                          .withTrimmedBottom (metrics::kPanelGap)
                                          .withWidth (cardW));
                // Missing modules go last: they are what the rack could not
                // restore, not what it is running, and a card that does nothing
                // should not sit among the ones that do.
                for (auto& card : missingCards_)
                    card->setBounds (inner.removeFromTop (card->getCardHeight())
                                          .withTrimmedBottom (metrics::kPanelGap)
                                          .withWidth (cardW));
            }

            traceLayoutOnce();
        }

        // A layout question and a screenshot are a bad pair: the frame is
        // arithmetic, but whether the arithmetic arrived is a fact about the
        // running build, and reading it off pixels means guessing at the
        // bitmap's scale.  ERRA_SYNTH_TRACE_DRAG=1 routes the numbers into the
        // same log a drag writes to - the window the page gave the cards, and
        // where each card's own parts landed inside it.
        //
        //  Not on the first resized() call: the page is a tab, so it is laid
        //  out once at 0x0 before anything has a size, and the content
        //  component's 100px floor then sizes every card to 96 wide with a
        //  0-wide artwork slot.  Waiting for a real width is what makes the
        //  numbers below the ones the user is looking at.
        void traceLayoutOnce()
        {
            if (tracedLayout_ || ! moddrag::traceEnabled() || getWidth() < 100)
                return;

            tracedLayout_ = true;
            moddrag::trace ("page        bounds " + getLocalBounds().toString()
                            + "  viewport " + viewport_.getBounds().toString()
                            + "  visible " + viewport_.getViewArea().toString()
                            + "  content " + content_.getBounds().toString());

            for (auto& card : cards_)
                card->traceLayout();
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            g.fillAll (osui::kPageBg);

            // The rack is a channel cut into the page, not a card floating on it.
            // A raised card has to be raised out of *something*, and with the
            // rack empty there was nothing saying where the cards would appear -
            // the page was a single flat field from the hint text to the dock.
            //
            // The rectangle is the viewport's, not the page's, so the groove ends
            // where the scrolling ends; drawn across the whole page it would run
            // out from under the last card and read as one more, empty card.
            if (neu::on() && ! viewport_.getBounds().isEmpty())
                neu::inset (g, viewport_.getBounds().toFloat(), 5.0f, osui::kPageBg, 0.45f);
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
                      ostheme::ThemeColour accent, ostheme::ThemeColour accentTip)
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
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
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
                                                      p.bipolar, p.bypassed, p.drive);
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

                // ControlKnob remembers the first press for a double click. Never
                // let that snapshot contain an instantaneous LFO value.
                if (e.mods.isLeftButtonDown() && e.getNumberOfClicks() <= 1 && hasActiveModulation())
                    setValue (baseValue(), juce::dontSendNotification);
                ControlKnob::mouseDown (e);
            }

            // The shared value plate edits module units. The engine parameter
            // behind this knob is only a normalised slot, with a different init.
            void bindEntry (const errasynth::UserParamInfo& p, std::function<void (float)> write)
            {
                setName (juce::String (p.label.empty() ? p.address : p.label));
                auto reset = [this, init = p.init, write]
                {
                    setValue (init, juce::dontSendNotification);
                    write (init); // also when the modulated dial already shows init
                };
                auto open = [this, init = p.init, reset, write]
                {
                    auto* entry = findValueEntry (*this);
                    if (entry == nullptr)
                    {
                        reset(); // card-only hosts without an editor overlay
                        return;
                    }

                    const auto range = getNormalisableRange();
                    auto text = [this] (double v)
                    {
                        return juce::String (v, juce::jlimit (0, 6, getNumDecimalPlacesToDisplay()));
                    };
                    ValueEntry::Spec spec;
                    spec.name = getName();
                    spec.text = text (range.snapToLegalValue (baseValue()));
                    spec.range = text (range.start) + " - " + text (range.end);
                    spec.fallback = "default " + text (init);
                    spec.accent = entryAccent();

                    juce::Component::SafePointer<SlotKnob> safe (this);
                    entry->openFor (*this, spec,
                        [safe, write, range] (const juce::String& input)
                        {
                            const double v = input.getDoubleValue();
                            if (! safe || ! std::isfinite (v)) return;
                            const double value = range.snapToLegalValue (v);
                            safe->setValue (value, juce::dontSendNotification);
                            write ((float) value);
                        },
                        [range] (double v, int steps)
                        {
                            return range.snapToLegalValue (v + steps * range.interval);
                        },
                        [safe, reset] { if (safe) reset(); }, [] {});
                };
                setEntryRequestHandler (open);
                setValueEntryRequests (open, reset);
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

            //  这个槽上有没有一条**真在起作用**的连接：有量、没被旁路。
            //
            //  refreshConnections() 在每一拍的这个调用之前先跑，所以 pending_
            //  就是当前的连接表 —— 不必再问引擎一次（问出来的
            //  getNumModulations() 把旁路掉的连接也算进去了）。
            bool hasActiveModulation() const
            {
                for (const auto& p : pending_)
                    if (! p.bypassed && std::abs (p.amount) > 1.0e-6)
                        return true;

                return false;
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
                                         link.bipolar, link.bypassed,
                                         moddrag::staticSourceLevel (processor(), link.source) });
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
                float drive = -1.f;

                bool operator== (const Pending& o) const
                {
                    return slot == o.slot && source == o.source && colour == o.colour
                        && amount == o.amount
                        && bipolar == o.bipolar && bypassed == o.bypassed && drive == o.drive;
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
            // Pick the closest arc, then use its painted radius to resolve overlaps.
            moddrag::CollarHit collarProbe (float angle01)
            {
                const auto bounds = getLookAndFeel().getSliderLayout (*this).sliderBounds;
                return moddrag::pickCollar (pending_, basePosition(), angle01,
                                            collarPressRadius(), moddrag::collarOf (bounds), processor());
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

            std::vector<Pending> pending_;
            int collarHover_ = -1;   // the band a press would take, -1 for none
        };

        // ---- the artwork slot -------------------------------------------------
        //
        //  The right-hand side of a card, and the reason a card is as tall as it
        //  is: a module is an algorithm *and* a face.  Every module that exists
        //  today predates this slot, so the state that has to look right today
        //  is the empty one - and an empty frame with a caption reads as "there
        //  is a place for a picture here", which a card offering no such place
        //  cannot say.
        //
        //  What fills it meanwhile is a pattern generated once from a fixed
        //  seed: no file, no I/O, nothing that can fail on a machine with a
        //  locked user folder.  It is deliberately identical on every module,
        //  so it reads as "not supplied" rather than as "this module's picture".
        // ---- the picture slot on the right of a card ---------------------------
        //  A module's face, if it has one.  Nothing declares it: the picture is
        //  a file whose name is the module's own, beside the .wasm -
        //  scale_lock.wasm gets scale_lock.png - which is the same rule the
        //  sidecar .json already follows, so a module with a picture is a module
        //  with one more file in the same folder and no metadata change at all.
        //
        //  A slot with nothing in it still has to look deliberate, so it draws a
        //  dot field and says "no artwork" rather than sitting empty: an empty
        //  rectangle beside four dials reads as a loading failure.
        class ArtSlot : public juce::Component
        {
        public:
            void setArtFile (const juce::File& file)
            {
                if (file == file_)
                    return;

                file_ = file;
                picture_ = file.existsAsFile() ? juce::ImageFileFormat::loadFrom (file)
                                               : juce::Image();
                repaint();
            }

            bool hasArtwork() const { return picture_.isValid(); }
            const juce::File& artFile() const { return file_; }
            juce::Point<int> getArtworkSize() const { return { picture_.getWidth(),
                                                               picture_.getHeight() }; }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
                const auto r = getLocalBounds().toFloat().reduced (0.5f);
                if (r.getWidth() < 4.0f || r.getHeight() < 4.0f)
                    return;

                g.setColour (osui::kPageBg.withAlpha (0.6f));
                g.fillRoundedRectangle (r, 4.0f);

                {
                    const juce::Graphics::ScopedSaveState save (g);
                    g.reduceClipRegion (r.toNearestInt());

                    if (picture_.isValid())
                        drawCover (g, picture_, r);
                    else
                        drawDotField (g, r);
                }

                // The frame last, so it is the picture's frame rather than the
                // picture's neighbour - a picture that reaches the edge would
                // otherwise cover it.
                g.setColour (osui::kBody.withAlpha (0.16f));
                g.drawRoundedRectangle (r, 4.0f, 1.0f);

                if (! picture_.isValid() && r.getWidth() > 110.0f && r.getHeight() > 34.0f)
                {
                    //  A word, not a watermark. At kBodyText 0.30 this composited
                    //  to 1.6:1 - the corner of an empty frame carrying the only
                    //  sentence that says why it is empty, at the threshold where
                    //  you have to already know it is there to find it.
                    g.setColour (osui::kOffText);
                    g.setFont (osui::labelFont (9.0f));
                    g.drawText ("no artwork", r.reduced (7.0f).toNearestInt(),
                                juce::Justification::bottomRight, false);
                }
            }

            //  Cover rather than contain: the frame is the frame, so the picture
            //  fills it and the overhang is cropped.  Containing would letterbox
            //  a picture whose proportions differ from the frame's, which is the
            //  case that always happens - the slot's width follows the window
            //  while its 136px height is fixed by the grid, and the card's own
            //  backdrop is a frame that gets wider every time the window does.
            //
            //  Static and shared because the backdrop fills the whole card by
            //  exactly this rule: one implementation, two frames.  A second copy
            //  of these eight lines is how the two would come to disagree about
            //  what "fills the frame" means.
            static void drawCover (juce::Graphics& g, const juce::Image& im,
                                   juce::Rectangle<float> r)
            {
                const auto src = im.getBounds().toFloat();
                if (src.isEmpty())
                    return;

                const float s = juce::jmax (r.getWidth()  / src.getWidth(),
                                            r.getHeight() / src.getHeight());
                const auto dst = juce::Rectangle<float> (
                    r.getCentreX() - src.getWidth()  * s * 0.5f,
                    r.getCentreY() - src.getHeight() * s * 0.5f,
                    src.getWidth()  * s,
                    src.getHeight() * s);

                g.drawImage (im, dst, juce::RectanglePlacement::stretchToFit);
            }

        private:
            // Built once and shared by every card: the pattern is not per
            // module, so neither is the image. Same 0x45525241 ("ERRA") seed
            // AiPage uses for its own grain, for the same reason - a texture
            // that comes out the same on every build is one you can recognise.
            void drawDotField (juce::Graphics& g, juce::Rectangle<float> r) const
            {
                const auto& t = tile();
                for (int y = (int) r.getY(); y < (int) r.getBottom(); y += t.getHeight())
                    for (int x = (int) r.getX(); x < (int) r.getRight(); x += t.getWidth())
                        g.drawImageAt (t, x, y);
            }

            static const juce::Image& tile()
            {
                static const juce::Image image = []
                {
                    constexpr int kTile = 48;
                    juce::Image im (juce::Image::ARGB, kTile, kTile, true);
                    juce::Graphics g (im);
                    juce::Random rng (0x45525241);

                    for (int y = 0; y < kTile; ++y)
                        for (int x = 0; x < kTile; ++x)
                        {
                            const float n = rng.nextFloat();
                            if (n < 0.78f)
                                continue;   // sparse: a field of dots, not a wash

                            g.setColour (juce::Colours::white.withAlpha ((n - 0.78f) * 0.8f));
                            g.fillRect (x, y, 1, 1);
                        }
                    return im;
                }();

                return image;
            }

            juce::File  file_;
            juce::Image picture_;   // invalid while there is no artwork
        };

        // ---- a picture placed by a canvas --------------------------------------
        //
        //  The artwork slot is one fixed rectangle on the right of every card.
        //  A module that ships a `<name>.ui.json` gives that up (the slot would
        //  land underneath whatever the sidecar put at 0.67..1.00), so the face
        //  has to come back as something the layout can position: that is this.
        //
        //  Drawn cover, like the slot, so a logo keeps its proportions at any
        //  card width instead of stretching with the rectangle.  Clipped to a
        //  small radius of its own rather than the card's, because a picture
        //  sitting in the middle of a card has no corner of the card to match.
        //
        //  Deliberately inert: a canvas image is decoration, and anything that
        //  swallowed a click here would eat a modulator drag aimed at a dial
        //  underneath it.  Cards put it behind the dials for the same reason.
        class CanvasImage : public juce::Component
        {
        public:
            CanvasImage()
            {
                setInterceptsMouseClicks (false, false);
            }

            void setImage (juce::Image image)
            {
                image_ = std::move (image);
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                if (! image_.isValid())
                    return;

                const auto r = getLocalBounds().toFloat();
                if (r.getWidth() < 2.0f || r.getHeight() < 2.0f)
                    return;

                juce::Path clip;
                clip.addRoundedRectangle (r, 4.0f);

                juce::Graphics::ScopedSaveState save (g);
                g.reduceClipRegion (clip);
                ArtSlot::drawCover (g, image_, r);
            }

        private:
            juce::Image image_;
        };

        // ---- a block that follows a parameter, not a signal --------------------
        //
        //  A canvas image is dead pixels.  It can only say "this is what the knob
        //  does at some position", and then it sits there while the knob moves -
        //  which reads as a lie the moment the player touches the dial.  This is
        //  the same idea with the parameter wired in: the page asks the slot for
        //  its value on the 12 Hz tick and redraws, so the block *is* the state.
        //
        //  Two shapes, because the two parameters say different things:
        //    stripes  - bit depth.  Bar width 5 -> 26px and colour light -> deep,
        //               so 16 bit is a fine even rake and 2 bit is four fat bars.
        //    gradient - drive.  A 45-degree light-to-dark ramp, deeper as the
        //               knob goes up.  Diagonal and not horizontal: a
        //               left-to-right ramp reads as a colour swatch, a diagonal
        //               reads as something being pushed down.
        //
        //  ★ Read-only by default, for the reason CanvasImage has it: a drag
        //    meant for a modulator must reach the dial, and this block sits
        //    behind the dials anyway.
        //
        //  ★★ 2026-11-16（用户："能不能让那个曲线可拖动，而不是用旋钮搞"）：
        //     `duck` 是唯一的例外，而且它必须例外 —— 它的 depth / shift 在
        //     sidecar 里被 `owns` 声明过了，那两条参数**没有旋钮**。窗口如果
        //     还是只读的，这两条就没有任何操作入口了。所以 duck 接手自己的
        //     点击，bits / fold 一个像素都没变。
        //
        //  ★ It costs no modulation slot and no meter slot - it reads the slot's
        //    driven value (the dial's own number, modulation included), so a
        //    card can carry both.  See value01() for why that is not
        //    pendingValue().
        //
        //  ★★ duck 曲线的公式抽到 DuckCurve 里，因为下面的 ShapeChips 也要
        //     用同一条曲线画缩略图 —— 两处各抄一份的话，chip 上画的和窗口里
        //     画的迟早会分家，而那正是"预设图标与实际不符"的来源。
        struct DuckCurve
        {
            //  duck_shape.dsp 的 shapeOf()：六档都连续（端点 0/1 正确），
            //  所以切档只是形状变，不会有台阶。
            static float shapeOf (int c, float u)
            {
                const float u2 = u * u;
                const float u4 = u2 * u2;

                if (c <= 0) return u;          // linear
                if (c == 1) return u2;         // quad
                if (c == 2) return u2 * u;     // cubic
                return u4 * u4;                // gate 系列：u⁸
            }

            //  duck_shape.dsp 的 holdOf()：谷底平顶占一个周期的比例。
            static float holdFor (int c)
            {
                if (c <= 3) return 0.0f;
                return c == 4 ? 0.50f : 0.75f;
            }

            //  相位 → 增益。三行照抄 dsp 的 t / u / g。
            static float gain (int shapeIdx, float depth, float ph)
            {
                const float h = holdFor (shapeIdx);
                const float t = juce::jmax (0.0f,
                                            (ph - h) / juce::jmax (1e-4f, 1.0f - h));

                //  起音斜坡 (ph*50)：dsp 里它让"绕回 0 的那一个样本"不至于
                //  从 1 直接跳到 1-depth。窗口里必须一起画，否则最左端会
                //  出现一条到不了的竖线 —— 而那正是真实曲线。
                const float u = juce::jmin (juce::jmax (0.0f, 1.0f - t), ph * 50.0f);

                return juce::jlimit (0.0f, 1.0f, 1.0f - depth * shapeOf (shapeIdx, u));
            }
        };

        class VizBlock : public juce::Component, private juce::Timer
        {
        public:
            //  ★ 三种样式各对应一件**看得见的物理量**，不是为了好看：
            //    - `bits` 画"幅度分辨率"：格子越粗 = bit 越少。
            //    - `fold` 画"折返次数"：波形折得越密 = 谐波越多。
            //    - `duck` 画"周期包络"：曲线掉多深 = 那一刻音量被压掉多少。
            //    三者的公式都从各自的 .dsp 逐字抄来（见各自注释），
            //    所以色块和耳朵听到的是同一件事，不是两套互不相干的参数。
            //
            //  ★★ 2026-11-16（用户："其实只需要一个大旋钮，然后用户选一个波形"）：
            //     前两种跟着**一条**参数走，`duck` 不行 —— 它的曲线是
            //     shape（选哪条曲线）+ depth（掉多深）+ shift（整体横移）
            //     合起来的结果。所以 `watch_` 从"一个参数"扩成"一串参数"，
            //     下标顺序由各自的 .dsp 决定（duck 是 shape, depth, shift）。
            //     只跟一条参数的话，窗口里选档不动、拧 depth 也不动，
            //     那就不是"看得见"，只是"有块东西"。
            enum class Style { bits, fold, duck, tape, sampleRate, waveFold };

            //  `inputs` 是 (参数序号, 调制槽名) 的列表；下标 0 是主参数
            //  （bits/fold 只用它，duck 用它当 shape）。
            VizBlock (ErraSynthAudioProcessor& proc, errasynth::UserModuleHost& host,
                      std::vector<std::pair<int, std::string>> inputs, Style style,
                      bool draggable)
                : proc_ (proc), host_ (host), watch_ (std::move (inputs)),
                  style_ (style)
            {
                hostId_ = host.id();
                shown_.assign (watch_.size(), -1.0f);

                //  ★ `draggable` 由 sidecar 的 `owns` 决定，不是由 style 决定：
                //    只有 depth / shift 真的**没有旋钮**时，窗口才是它们唯一的
                //    入口。若旁边还摆着同一颗旋钮，拖完窗口下一拍旋钮把值读回去，
                //    看着像拖动没生效 —— 所以这件事必须由"谁接管了参数"来定，
                //    不能靠样式猜。
                interactive_ = draggable && style == Style::duck && watch_.size() >= 3;

                setInterceptsMouseClicks (interactive_, false);

                if (interactive_)
                    setMouseCursor (juce::MouseCursor::UpDownLeftRightResizeCursor);

                //  ★★ 2026-11-21 第四版（用户："重绘率直接给到 60 Hz 吧"）：
                //     duck 窗是**扫掠**的 —— head 按真实时间从左往右走，一拍
                //     走完清空重来。1/16 @ 120 BPM 一个拍长才 125 ms，12 Hz
                //     一屏只有 1.5 帧，看到的是闪烁而不是"在长"。60 Hz 下
                //     4.5 帧/拍，能读出方向。
                //
                //     只有 duck 起这个定时器：bits / fold 不跟信号走，仍由页面
                //     的 12 Hz tick 在参数变化时重画（见 sync()）。
                if (style_ == Style::duck)
                    startTimerHz (60);
                if (style_ == Style::tape)
                {
                    tape_ = std::make_unique<TapeDisplay>();
                    tape_->bypass = host_.findParameter ("bypass");
                    startTimerHz (30);
                }
            }

            //  ★ 60 Hz 只负责这一个窗。`isShowing()` 挡住"卡片被滚到看不见"
            //    或页面切走的情况 —— 否则后台每秒 60 次矢量重绘，白烧 CPU。
            // Scope timers and paints can run before the page's next 12 Hz sync.
            bool hasLiveHost() const
            {
                if (auto* chain = proc_.getUserModuleChain())
                    for (const auto& entry : chain->modules())
                        if (entry.first == hostId_) return true;
                return false;
            }

            int hostId_ = -1;

            void timerCallback() override
            {
                if (isShowing() && (! tape_ || (hasLiveHost() && tape_->advance (host_, tapeMix() > 0.0f))))
                    repaint();
            }

            //  Page tick.  Threshold rather than "repaint every 83 ms": a block
            //  that repaints on an unchanged value is a repaint the card pays for
            //  on every card, and 0.002 is below one pixel of bar width here.
            //
            //  ★ 逐个参数比，不要加起来比：duck 的三条参数归一化后是
            //    0..1 的同一个量级，相加会让"shape 涨 0.2、depth 跌 0.2"
            //    正好抵消 —— 切档时窗口纹丝不动，正好是最该动的那一下。
            void sync()
            {
                bool changed = false;

                for (size_t k = 0; k < watch_.size(); ++k)
                {
                    const float v = value01At (k);
                    if (std::abs (v - shown_[k]) > 0.002f)
                    {
                        shown_[k] = v;
                        changed = true;
                    }
                }

                if (changed)
                    repaint();

                //  ★ 2026-11-21：duck 窗里的实测波形**不跟参数走** —— 参数一动不动
                //    时信号还在变。它现在由自己那条 60 Hz 定时器刷（见构造函数），
                //    所以这里不再无条件 repaint：页面这一拍只处理参数变化。
                //    bits / fold 没有波形，行为和以前完全一样。
            }

            void paint (juce::Graphics& g) override
            {
                if (! hasLiveHost()) return;
                const auto r = getLocalBounds().toFloat();
                if (r.getWidth() < 8.0f || r.getHeight() < 8.0f)
                    return;

                //  ★ shown_[0] 是主参数（bits/fold 唯一那条，duck 的 shape）；
                //    duck 另外两条在 paintDuck 里按需读，因为它的纵轴是
                //    depth、横轴是 shift，两者都不能压成一个 t。
                const float t = juce::jlimit (0.0f, 1.0f,
                                              shown_.empty() ? 0.0f : shown_[0]);

                if (style_ == Style::sampleRate || style_ == Style::waveFold)
                {
                    ostheme::SectionScope scope (*this);
                    paintCrushStage (g, r, value01At (0), watch_.size() > 1 ? value01At (1) : 1.f);
                    return;
                }

                juce::Path clip;
                clip.addRoundedRectangle (r, tape_ ? 5.0f : style_ == Style::duck ? 4.0f : juce::jmin (9.0f, r.getHeight() * 0.12f));

                juce::Graphics::ScopedSaveState save (g);
                g.reduceClipRegion (clip);

                if (tape_)
                {
                    ostheme::SectionScope scope (*this);
                    tape_->draw (g, r, tapeMix());
                }
                else if (style_ == Style::bits)
                    paintBits (g, r, t);
                else if (style_ == Style::fold)
                    paintFold (g, r, t);
                else
                    paintDuck (g, r);
            }

        private:
            //  ★ 读驱动值，不读 pendingValue。
            //
            //  pendingValue() 是"最近一次写进去的期望值"：它要等音频块处理才
            //  刷新 —— 音频没跑（standalone 空转）的时候拧旋钮，块是不动的；
            //  更要紧的是它只有基值，调制器把参数推到哪里它一概不知道，于是
            //  「LFO 扫着 crush，色块纹丝不动」。
            //
            //  osui::engineDrivenValue 就是别的页面画调制环用的那个口子（它
            //  自己的注释写着 "the only place a modulator is visible"）：
            //  有调制器连着就是调制后的值，没连着就回落到我们给的 fallback，
            //  也就是旋钮的基值 —— 正好是"停掉调制回初始值"想要的语义，
            //  而且是 Vital 自己的门槛（owner->enabled()），不是这里另造一套。
            float value01At (size_t k) const
            {
                if (k >= watch_.size())
                    return 0.0f;

                const int pi = watch_[k].first;
                if (pi < 0 || pi >= host_.numParameters())
                    return 0.0f;

                const auto& info = host_.parameterInfo (pi);

                //  ★★ 基准值必须**先归一化**再拿去做 fallback（2026-11-16）。
                //
                //  引擎里那 64 个 `user_mod_*_param_*` 的 ValueDetails 范围
                //  全部是 0..1（synth_parameters.cpp），而模块参数的 Faust 范围
                //  是各自的 min..max（shape 0..5、rate 1..16）。两者只在
                //  "0..1 的参数"上恰好相等 —— glitch_crush 的两个参数正是
                //  0..1，所以这条一直没暴露。
                //
                //  `duck` 的 shape 是 0..5：把 Faust 原值 4.0 当 fallback 递进
                //  0..1 的空间，档位会一律夹成 1，窗口永远停在 quad 档。
                const float base01 = juce::jlimit (0.0f, 1.0f,
                                                   info.toNormalized (host_.pendingValue (watch_[k].first)));

                const std::string& slot = watch_[k].second;
                if (proc_.engine().getControls().count (slot) == 0)
                    return base01;

                //  有调制器连着就是调制后的值（音频听到的也是它，rack 只在
                //  modulated 分支走引擎值），否则回落到旋钮的数。
                return juce::jlimit (0.0f, 1.0f,
                                     osui::engineDrivenValue (proc_, slot, base01));
            }

            //  ★ 原始值（Faust 单位）：`duck` 的 shape 是 0..5 的档位、
            //    shift 是一个整周期，两者都要真实单位才能画。归一化的空间
            //    里没有"第几档"这个概念。
            float rawAt (size_t k) const
            {
                if (k >= watch_.size())
                    return 0.0f;

                return host_.parameterInfo (watch_[k].first).fromNormalized (value01At (k));
            }

            // Stage illustrations for GlitchCrush. Mix changes their emphasis,
            // not the stage shapes (the dry path is added after both stages).
            void paintCrushStage (juce::Graphics& g, juce::Rectangle<float> r,
                                  float amount, float mix) const
            {
                const auto plot = r.reduced (juce::jmin (12.f, r.getWidth() * 0.06f),
                                             juce::jmin (13.f, r.getHeight() * 0.12f));
                const juce::Colour ink = kHeadingText;
                const juce::Colour accent = kAccentMatrix.base;
                const auto line = ink.interpolatedWith (accent, mix).withAlpha (0.44f + 0.56f * mix);
                g.setColour (kPlotBg);
                g.fillRoundedRectangle (r, 5.f);
                g.setColour (ink.withAlpha (0.12f));
                g.drawRoundedRectangle (r.reduced (0.5f), 5.f, 1.f);
                const auto x = [plot] (float u) { return plot.getX() + u * plot.getWidth(); };
                const auto y = [plot] (float v) { return plot.getCentreY() - v * plot.getHeight() * 0.5f; };
                for (int i = 0; i <= 4; ++i)
                {
                    g.setColour (ink.withAlpha (i == 2 ? 0.14f : 0.065f));
                    g.drawLine (x (i * 0.25f), y (-1), x (i * 0.25f), y (1));
                    g.drawLine (x (0), y (i * 0.5f - 1), x (1), y (i * 0.5f - 1));
                }

                juce::Path reference, curve;
                float width = 1.85f;
                if (style_ == Style::sampleRate)
                {
                    // Two cycles of a reference signal. Show evenly spaced ideal
                    // sampling instants with linear reconstruction between them.
                    constexpr float span = 160.f;
                    const float interval = std::pow (64.f, amount);
                    const auto signal = [] (float u) { return 0.9f * std::sin (juce::MathConstants<float>::twoPi * 2.f * u); };
                    reference.startNewSubPath (x (0), y (0));
                    curve.startNewSubPath (x (0), y (0));
                    for (int i = 1; i <= 160; ++i)
                        reference.lineTo (x (i / span), y (signal (i / span)));
                    for (int i = 0; i * interval < span; ++i)
                    {
                        const float a = i * interval / span, b = (i + 1) * interval / span;
                        const float end = juce::jmin (1.f, b);
                        curve.lineTo (x (end), y (juce::jmap ((end - a) / (b - a), signal (a), signal (b))));
                        if (x (b) - x (a) >= 2.f)
                        {
                            const float px = x (a), py = y (signal (a));
                            g.setColour (line.withMultipliedAlpha (0.28f));
                            g.drawLine (px, y (0), px, py, 1.f);
                            if (x (b) - px > 8.f)
                            {
                                g.setColour (line);
                                g.fillEllipse (px - 2.4f, py - 2.4f, 4.8f, 4.8f);
                            }
                        }
                    }
                }
                else
                {
                    // Exact breakpoints of sfold(x * gain) for x in [-1, 1].
                    const float gain = 1.f + amount * 38.f;
                    const auto fold = [] (float v) {
                        return 1.f - std::abs (1.f - (v - 4.f * std::floor ((v + 1.f) * 0.25f)));
                    };
                    reference.startNewSubPath (x (0), y (-1));
                    reference.lineTo (x (1), y (1));
                    curve.startNewSubPath (x (0), y (fold (-gain)));
                    for (int v = -39; v <= 39; v += 2)
                        if (std::abs (v) < gain)
                            curve.lineTo (x (0.5f + v * 0.5f / gain), y (fold ((float) v)));
                    curve.lineTo (x (1), y (fold (gain)));
                    width -= amount * 0.65f;
                }
                g.setColour (ink.withAlpha (0.26f));
                g.strokePath (reference, juce::PathStrokeType (1.1f));
                g.setColour (line);
                g.strokePath (curve, juce::PathStrokeType (width, juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            }

            // The scope is the module input. Reel speed illustrates activity,
            // not a transport position or a measurement of wow.
            struct TapeDisplay
            {
                std::array<float, errasynth::UserModuleHost::kScopeSize> samples {};
                uint32_t generation = 0;
                double lastTime = 0.0, lastInput = 0.0;
                float phase = 0, speed = 0;
                int count = 0;
                int bypass = -1;

                bool advance (errasynth::UserModuleHost& host, bool enabled)
                {
                    const double now = juce::Time::getMillisecondCounterHiRes();
                    const float dt = (float) juce::jlimit (0.0, 0.12, (now - lastTime) * 0.001);
                    lastTime = now;
                    const auto next = host.scopeGeneration();
                    const bool fresh = next != generation;
                    const bool hadTrace = count != 0;
                    if (fresh)
                    {
                        generation = next;
                        count = host.readScope (samples.data(), (int) samples.size());
                        float peak = 0.0f;
                        for (int i = 0; i < count; ++i)
                            peak = juce::jmax (peak, std::abs (samples[(size_t) i]));
                        if (peak < 0.0001f) count = 0;
                        else lastInput = now;
                    }
                    if (now - lastInput > 135.0) count = 0;
                    const bool moving = speed > 0.0f;
                    const float target = count > 0 ? 1.0f : 0.0f;
                    speed = enabled ? speed + (target - speed) * (1.0f - std::exp (-dt * 12.f)) : 0.0f;
                    if (speed < 0.01f) speed = 0.0f;
                    phase = std::fmod (phase + dt * speed * 2.1f, juce::MathConstants<float>::twoPi);
                    return moving || speed > 0 || (count && fresh) || hadTrace != (count != 0);
                }

                void draw (juce::Graphics& g, juce::Rectangle<float> r, float mix) const
                {
                    const juce::Colour ink = kHeadingText, bg = kPlotBg;
                    const auto accent = ink.interpolatedWith (kAccentMatrix.base, mix);
                    const float radius = juce::jmin (r.getHeight() * 0.355f, r.getWidth() * 0.155f);
                    if (radius < 8.0f) return;
                    const float cy = r.getY() + r.getHeight() * 0.414f;
                    const float left = r.getX() + radius * 1.33f, right = r.getRight() - radius * 1.33f;
                    const float mid = r.getCentreX();
                    const float guideY = r.getBottom() - radius * 0.36f;
                    g.setColour (bg);
                    g.fillRoundedRectangle (r, 5.f);
                    g.setColour (ink.withAlpha (0.12f));
                    g.drawRoundedRectangle (r.reduced (0.5f), 5.f, 1.f);

                    // Tape travels from the outside of each pack to the guides.
                    juce::Path tape;
                    tape.startNewSubPath (left - radius * 0.78f, cy);
                    tape.lineTo (left - radius * 0.36f, guideY);
                    tape.quadraticTo (left - radius * 0.32f, guideY + 4, left - radius * 0.22f, guideY + 4);
                    tape.lineTo (right + radius * 0.22f, guideY + 4);
                    tape.quadraticTo (right + radius * 0.32f, guideY + 4, right + radius * 0.36f, guideY);
                    tape.lineTo (right + radius * 0.78f, cy);
                    g.setColour (ink.withAlpha (0.65f));
                    g.strokePath (tape, juce::PathStrokeType (1.4f));
                    for (float side : { -1.f, 1.f })
                    {
                        const float cx = side < 0 ? left : right;
                        auto disc = [=] (float f) {
                            return juce::Rectangle<float> (2*radius*f, 2*radius*f).withCentre ({cx,cy});
                        };
                        const float guideX = cx + side * radius * 0.24f;
                        g.setColour (ink.withAlpha (0.65f));
                        g.fillEllipse (guideX - 5, guideY - 5, 10.f, 10.f);
                        g.setColour (bg);
                        g.fillEllipse (guideX - 2, guideY - 2, 4.f, 4.f);
                        g.setColour (bg);
                        g.fillEllipse (disc (1));
                        g.setColour (ink.withAlpha (0.20f));
                        g.drawEllipse (disc (1), 1.2f);
                        g.setColour (ink.withAlpha (0.10f));
                        g.fillEllipse (disc (.94f));
                        g.setColour (accent.withAlpha (.84f));
                        g.fillEllipse (disc (.80f));
                        g.setColour (ink.withAlpha (.36f));
                        g.drawEllipse (disc (.80f), 1.1f);
                        for (int i = 0; i < 3; ++i)
                        {
                            const float angle = phase + side * 0.32f + (float) i * juce::MathConstants<float>::twoPi / 3.f;
                            juce::Path spoke;
                            spoke.addRoundedRectangle (cx - radius * .115f, cy - radius * .94f,
                                                       radius * .23f, radius * .72f, radius * .09f);
                            g.setColour (bg);
                            g.fillPath (spoke, juce::AffineTransform::rotation (angle, cx, cy));
                        }
                        g.setColour (bg);
                        g.fillEllipse (disc (.39f));
                        g.setColour (ink.withAlpha (.65f));
                        g.drawEllipse (disc (.29f), 1.2f);
                        g.fillEllipse (disc (.13f));
                    }
                    g.setColour (ink.withAlpha (.58f));
                    g.fillRoundedRectangle (mid - 18.f, guideY - 6.f, 36.f, 10.f, 2.f);
                    g.setColour (bg);
                    g.fillRect (mid - 1.f, guideY - 6.f, 2.f, 7.f);

                    const float x0 = left + radius * 1.18f, width = right - radius * 1.18f - x0;
                    if (width < 12.f) return;
                    g.setColour (ink.withAlpha (.19f));
                    g.drawLine (x0, cy, x0 + width, cy);
                    for (int i = 0; i <= 8; ++i)
                    {
                        const float x = x0 + width * i / 8.f;
                        const float h = i % 4 == 0 ? 5.f : 2.5f;
                        g.drawLine (x, cy - radius * .62f, x, cy - radius * .62f + h);
                        g.drawLine (x, cy + radius * .62f, x, cy + radius * .62f - h);
                    }
                    if (count < 2) return;
                    juce::Path wave;
                    const int n = juce::jmin (count, 512);
                    for (int i = 0; i < n; ++i)
                    {
                        const float x = x0 + width * i / (float) (n - 1);
                        const float y = cy - radius * .60f * juce::jlimit (-1.f, 1.f, samples[(size_t) (count - n + i)]);
                        if (i == 0) wave.startNewSubPath (x, y);
                        else wave.lineTo (x, y);
                    }
                    g.setColour (accent);
                    g.strokePath (wave, juce::PathStrokeType (1.25f, juce::PathStrokeType::curved));
                }
            };

            std::unique_ptr<TapeDisplay> tape_;

            float tapeMix() const
            {
                return tape_->bypass >= 0 && host_.pendingValue (tape_->bypass) >= 0.5f ? 0.0f : value01At (0);
            }

            //  ---- 两块图形共用的调色板 -------------------------------
            //
            //  ★ 2026-11-11（用户："图块颜色是紫色的？感觉不好看，bitcrush 那边
            //    黑白更好，drive 那边能不能用颜色表示程度"）：之前两块都是
            //    #C686E6 到 #4C1A6A 的紫色实心块。问题不只是"不好看"——
            //    紫色在这套界面里是旋钮的强调色，可操作的东西才是紫的；
            //    两个纯装饰块也涂成紫的，等于把唯一的强调色用在了不可交互的
            //    地方，卡片里就没有"哪个能拧"的层次了。
            //
            //  现在两块共用同一层中性深底（= 一块屏），图案自己去编码信息：
            //    · 左块无彩 —— 比特精度说的是"信息少了多少"，灰阶最直接，
            //      而且去色之后"降级"这件事不会被色相干扰。
            //    · 右块有彩 —— 失真说的是"能量被挤进去了"，冷 → 热是音频界
            //      通用语汇（clean 冷、distorted 热）。同一张卡上一个无彩、
            //      一个有彩，两件事一眼分得开。
            static juce::Colour screenBg() { return juce::Colour (0xff1f1c26); }   // 屏幕底，中性深灰
            static juce::Colour inkLo()    { return juce::Colour (0xff2e2b38); }   // 最暗的格（只比屏底亮一点）
            static juce::Colour inkHi()    { return juce::Colour (0xfff7f5fa); }   // 最亮的格（近白）

            //  drive 的冷暖带：青 → 琥珀 → 橙红。三段而不是两端，因为
            //  clean→hot 中间要有一档"开始脏了"的暖黄，否则 0→1 直接
            //  从青跳到橙，半程的值反而难判断。
            static juce::Colour driveColour (float t)
            {
                const auto cool = juce::Colour (0xff58c8e8);   // 干净：冷青
                const auto warm = juce::Colour (0xffffcf5c);   // 中段：琥珀
                const auto hot  = juce::Colour (0xffff5a33);   // 折满：橙红

                return t < 0.5f ? cool.interpolatedWith (warm, t * 2.0f)
                                : warm.interpolatedWith (hot, (t - 0.5f) * 2.0f);
            }

            //  ★ 确定性噪声。块每秒最多重绘 12 次，用 rand 会让同一格每帧换
            //    灰度，读成雪花/故障；"分辨率低"要的是**稳定的**大格子。
            static float hash01 (int a, int b)
            {
                juce::uint32 x = (juce::uint32) (a * 374761393 + b * 668265263);
                x = (x ^ (x >> 13)) * 1274126177u;
                return (float) ((x ^ (x >> 16)) & 0xffffu) / 65535.0f;
            }

            //  ★ 低频值噪声：在粗网格上取 hash，格内做双线性插值。
            //
            //  ★★ 不能写成 hash01(col / nscale, row / nscale)。那样相邻的
            //     nscale×nscale 格共用**一粒**哈希，得到的是与格子严丝合缝
            //     的方块 —— 离线渲染出来就是马赛克拼贴，正好是用户当初否掉
            //     的"很塑料"观感，只是把"放大"换成了"合并"。
            //     插值之后块边界是斜的、有机的，读成"一张低分辨率的真图"。
            //
            //  ★ scale == 1 时 fx == fy == 0（nx 是整数），结果退化成
            //     hash01(col, row)，所以低档那端和旧的逐格噪声逐像素相同：
            //     要变的只是高档。
            static float valueNoise (float x, float y, float scale)
            {
                const float nx = x / scale, ny = y / scale;
                const int   ix = (int) std::floor (nx), iy = (int) std::floor (ny);
                const float fx = nx - (float) ix, fy = ny - (float) iy;

                const float n00 = hash01 (ix,     iy);
                const float n10 = hash01 (ix + 1, iy);
                const float n01 = hash01 (ix,     iy + 1);
                const float n11 = hash01 (ix + 1, iy + 1);

                const float top = n00 + (n10 - n00) * fx;
                const float bot = n01 + (n11 - n01) * fx;
                return top + (bot - top) * fy;
            }

            //  ★ 左块：幅度分辨率。
            //
            //  对应 glitch_crush.dsp 的 `bitDepth = 16 * 0.125^crush`（16 → 2 bit）。
            //
            //  ★ 格栅**钉死**，不随参数变。上一版是 13 → 4 列随 crush 缩，
            //    那等于把同一张图用最近邻放大 —— 实机读成马赛克滤镜，
            //    用户的评价是"很塑料"。参数现在只动两件事：色阶数、抖动图案。
            //
            //  ★ "柔化的像素"是两层叠出来的，缺一层都不对：
            //    1) 先在 cols×rows 的低分辨率图上画量化后的格子，整块用
            //       drawImage 双线性放大 ⇒ 边缘是渐变的，不是硬切；
            //       但**只有这一层**会糊成色带，看不出是像素；
            //    2) 再把硬格以 0.55 叠回去 ⇒ 格子结构回来。
            //       但**只有硬格**就是马赛克（上一版）。两层都要。
            //
            //  ★ Bayer 4×4 抖动才是"低比特"的关键读法：levels 只剩 2 时，
            //    不抖就是一整片黑加几个白块；抖过之后中间调靠**点密度**
            //    表达，才读成"老游戏的 2 bit 图"而不是"海报化滤镜"。
            void paintBits (juce::Graphics& g, juce::Rectangle<float> r, float t)
            {
                g.setColour (screenBg());
                g.fillRect (r);

                //  一格 7 px 逻辑：块宽 94 ⇒ 13 列。这个数**不随 t 变**，
                //  否则就是"用 Ctrl+T 放大"的观感。
                constexpr float kCell = 7.0f;
                const int cols = juce::jlimit (8, 16, (int) std::round (r.getWidth()  / kCell));
                const int rows = juce::jlimit (6, 14, (int) std::round (r.getHeight() / kCell));

                const float cw = r.getWidth()  / (float) cols;
                const float ch = r.getHeight() / (float) rows;

                const float tt = juce::jlimit (0.0f, 1.0f, t);

                //  ★ 用 DSP 自己的换算式，不用线性：`bitDepth = 16 * 0.125^crush`。
                //    线性（16-14t）在 0.5 处给 9 级，跟 0.05 的 16 级看着几乎
                //    没差别 —— 实机三档里前两档差点分不出来。指数式在 0.5 处
                //    是 5.7 级，档档都有台阶。
                //
                //  ★ 下限 2 而不是 3：满档就是 DSP 的 16*0.125 = 2 bit，卡在
                //    3 级等于把最该难看的那一档削平了 —— 满档反倒不如半档黑。
                const float bits   = 16.0f * std::pow (0.125f, tt);
                const int   levels = juce::jmax (2, (int) std::round (bits));

                //  ★★★ 2026-11-13（用户："左侧那个图变化的太不明显了"）
                //
                //    上一版把"低比特"全押在 levels 一个数上，于是三档几乎
                //    一样。根因是**抖动一直是满强度**：Bayer 阈值铺满 [0,1)，
                //    把量化台阶抹成了网点密度 —— 16 级和 2 级抖完平均亮度
                //    相同，人眼读到的是同一张颗粒纹理。抖动保住了"老游戏
                //    灰阶"的真实感，代价恰好是**程度不可读**。保真和可读在
                //    这里互相打架，而用户要的是后者。
                //
                //    现在"信息在减少"同时压在四个维度上，且四条都朝同一个
                //    方向推，所以三档之间是叠加拉开、不是各自挪一点：
                //      1) 量化级数   16 → 2        （值域）
                //      2) 抖动强度   0.95 → 0.10   （台阶硬起来）
                //      3) 噪声簇尺度 1 → 3 格      （图案本身变粗）
                //      4) 硬格权重   0.58 → 0.93   （从"图"滑向"块"）
                //
                //    ★ 第 3 条是这次的重点。用户当初否掉的是"把同一张图用
                //      最近邻放大"（他的原话是"很塑料"）；**画面本身的信息
                //      变少**是另一回事：格栅一格没动，是一格里的内容被合并
                //      成了 3×3 的大簇 —— 读出来是低分辨率的真图，不是被
                //      拉皮的图。
                const float dither = 0.95f - 0.85f * tt;

                //  ★ th 的"无抖动"点是 0.5，不是 0：floor(vg*L + 0.5)/L 就是
                //    四舍五入，等价于硬台阶。所以这里是在"满抖阈值"与 0.5
                //    之间插值。若写成 th*系数 就只是缩小抖动幅度，永远到不了
                //    硬台阶 —— 上一版正是这个坑。
                //
                //  ★ 噪声尺度是连续的 float（1 → 3 格），不是整数量化：5 档
                //    旋程里每一点都该有自己的画面，而不是四档共用三个值。
                const float nscale = 1.0f + 2.0f * tt;

                static const int kBayer[4][4] = { {  0,  8,  2, 10 },
                                                  { 12,  4, 14,  6 },
                                                  {  3, 11,  1,  9 },
                                                  { 15,  7, 13,  5 } };

                juce::Image low (juce::Image::RGB, cols, rows, false);

                //  q 存一份：柔化层要压暗、硬格要原色，两层同源才不会出现
                //  "提亮回去"的偏色（withMultipliedBrightness 会把暗格也一起
                //  拉起来，黑就不是黑了）。
                std::vector<float> qs ((size_t) (cols * rows), 0.0f);

                for (int row = 0; row < rows; ++row)
                {
                    for (int col = 0; col < cols; ++col)
                    {
                        //  对角渐变给画面一个方向（纯噪声没有形状），噪声给相邻
                        //  同值格子一点差异（否则整块变成均匀网格）。
                        const float u = 0.60f * ((float) col + 0.5f) / (float) cols
                                      + 0.40f * ((float) row + 0.5f) / (float) rows;

                        //  噪声权重随 t 抬（0.45 → 0.70）：簇内得更接近同色，
                        //  大块才立得住；否则 u 的渐变会把粗噪声又抹回一片
                        //  平滑过渡，白结块一场。
                        const float nw = 0.45f + 0.25f * tt;
                        const float v  = (1.0f - nw) * u
                                       + nw * valueNoise ((float) col, (float) row, nscale);

                        //  ★ 把亮度场拉开：v 天生集中在中段（0.55·渐变 + 0.45·噪声，
                        //    两者都不极端），gamma 只能整体压暗、拉不开差距 ——
                        //    实机就是"满屏中灰格子"。smoothstep 才把中段往两端推。
                        //
                        //  ★ 但**推多少要随 t 变**：一上来就推满，crush 0.05 也成了
                        //    黑白马赛克，三档看不出区别。k 从 0.35 涨到 0.95。
                        //  ★ 起点 0.35 而不是 0.15（试过）：0.15 时低档整块是
                        //    一片中灰 —— "连续"是连续了，可它读成"糊"而不是
                        //    "清晰"。高保真那一端得先像一张正常的灰度图。
                        const float vs = juce::jlimit (0.0f, 1.0f, (v - 0.26f) / 0.50f);
                        const float vss = vs * vs * (3.0f - 2.0f * vs);
                        const float k   = 0.35f + 0.60f * tt;
                        const float vg  = juce::jlimit (0.0f, 1.0f, v * (1.0f - k) + vss * k);

                        //  抖动：用 Bayer 阈值把量化点提前或推迟一档，于是
                        //  levels 只有 2 时相邻格子一半黑一半白，平均下来仍是
                        //  原来的亮度 —— 2 bit 图能表现灰阶就是这个原理。
                        //  ★ 强度由 dither 控：t=0 满抖（连续的灰），t=1 收敛到
                        //    0.5（四舍五入 = 硬台阶，黑白分明）。
                        const float bayer = (float) kBayer[row & 3][col & 3] / 16.0f;
                        const float th    = 0.5f + (bayer - 0.5f) * dither;
                        const float q  = juce::jlimit (0.0f, 1.0f,
                                                       std::floor (vg * (float) levels + th)
                                                       / (float) levels);

                        qs[(size_t) (row * cols + col)] = q;

                        //  ★ 柔化层压到 0.62：它只是"光晕"，不是画面主体。
                        //    不压的话它会顶替硬格成为主色，实机就是一坨糊的
                        //    色块拼贴 —— 第一版就是这么糊的。
                        //  ★ 而且它要**随 t 退**（0.75 → 0.50）：低比特档里
                        //    硬格才是主角，柔化层还亮着就成了两边打架，黑白
                        //    起不来。
                        low.setPixelAt (col, row, inkLo().interpolatedWith (inkHi(), q * (0.75f - 0.25f * tt)));
                    }
                }

                //  第一层：放大（默认双线性插值）—— 这一层负责"模糊"。
                //  ★ 0.72 而不是不透明：这一层是"蒙版"，底下的深屏得透出来。
                //    铺满不透明的话，整块就变成一片中灰的贴图 —— 实机上看
                //    左块明显比右边波形块"平"，因为深底被吃光了，没有屏幕感。
                g.setOpacity (0.72f);
                g.drawImage (low, r);

                //  第二层：硬格叠回去 —— 这一层负责"像素"。
                //  ★ 0.58 → 0.93 随 t 涨：t=0 硬格只是把柔化层"钉"出格子
                //    （读起来是一张带格纹的平滑图），t=1 硬格完全接管
                //    （读起来是一堆方块）。这一条是"图 → 块"的质变开关，
                //    光靠 levels 掉下去只会变脏，不会变"块"。
                const float gap = juce::jmin (cw, ch) * 0.015f;
                g.setOpacity (0.58f + 0.35f * tt);

                for (int row = 0; row < rows; ++row)
                {
                    for (int col = 0; col < cols; ++col)
                    {
                        //  硬格取**未压暗**的 q：亮格才够亮，低比特时
                        //  黑白的对比才立得住。
                        g.setColour (inkLo().interpolatedWith (inkHi(), qs[(size_t) (row * cols + col)]));
                        g.fillRect (juce::Rectangle<float> (r.getX() + (float) col * cw + gap * 0.5f,
                                                            r.getY() + (float) row * ch + gap * 0.5f,
                                                            cw - gap, ch - gap));
                    }
                }

                g.setOpacity (1.0f);
            }

            //  ★ 右块：drive 把一条正弦折成什么样。
            //
            //  公式逐字抄自 glitch_crush.dsp 的 sfold / driveSig：
            //      sfold(y) = 1 - |1 - (y - 4*floor((y+1)/4))|
            //      y        = x * (1 + 38 * drive)
            //
            //  ★ 两个已否决的画法，写在这里省得再走一遍：
            //
            //  1) 时域、DSP 的 1+38t 增益。drive 0.55 就是 21.9 倍，在 97 px
            //     宽的块里等于每 2 px 折一个来回 —— 实机是一坨竖线。密度是
            //     真的，形状读不出。
            //  2) 传输曲线（横轴输入、纵轴输出），照着 sfold 描点，gain 降到
            //     1+6t。这一版活到了实机：出来是**三角波**。因为 gain 6 时
            //     折返已经把正弦每一段压成近直线，而"全由直线段连成、顶点在
            //     上下两条水平线上"就是三角波的定义。公式没错，读出来的东西
            //     错了 —— 用户看到的是"三角波图标"，不是"波形被压爆了"。
            //
            //  现在：时域，但**两条线**。淡的一条是干声（gain 1，不折），亮的
            //  一条是折返后的。t=0 两条完全重合 = 一条干净正弦 = 没有失真；
            //  越拧白线折得越狠，两线的间距就是"被扭掉多少"。这个读法不需要
            //  看懂传递函数：一条好的正弦和一条被绞过的正弦，形状差异本身
            //  就是失真。gain 收到 1+1.6t，保住折角附近的**曲率** —— 有曲率
            //  才读成"被折的正弦"，全直线就退回三角波。
            static float sfold (float y)
            {
                return 1.0f - std::abs (1.0f - (y - 4.0f * std::floor ((y + 1.0f) * 0.25f)));
            }

            void paintFold (juce::Graphics& g, juce::Rectangle<float> r, float t)
            {
                //  同一层屏底 + 一层随 t 变浓的同色相微光。微光不参与读数
                //  （太淡，认不出具体色相），但它让"整块在升温"可读 ——
                //  扫一眼卡片就知道 drive 拧到哪了，不用去分辨折角数量。
                g.setColour (screenBg());
                g.fillRect (r);

                g.setColour (driveColour (t).withAlpha (0.05f + 0.10f * t));
                g.fillRect (r);

                const float mid  = r.getCentreY();
                const float amp  = juce::jmax (2.0f, r.getHeight() * 0.5f - 7.0f);
                const float x0   = r.getX() + 5.0f;
                const float span = r.getWidth() - 10.0f;
                const float gain = 1.0f + 1.6f * t;

                //  1.25 个周期：一屏里能看到"上-回-下"三段，折返才显出来；
                //  只画半周期的话折得再狠也只是一段弯弧。
                constexpr float cycles = 1.25f;
                constexpr int   steps  = 360;

                //  零轴。折返是对称的，有中线才数得出"上下各折了几下"。
                //  中性灰而不是彩色：它是坐标系，不该被当成信号的一部分。
                g.setColour (inkHi().withAlpha (0.12f));
                g.fillRect (juce::Rectangle<float> (x0, mid - 0.5f, span, 1.0f));

                const auto trace = [&] (float gainToUse, juce::Path& p)
                {
                    for (int i = 0; i <= steps; ++i)
                    {
                        const float u = (float) i / (float) steps;
                        const float s = std::sin (u * juce::MathConstants<float>::twoPi * cycles);
                        const float x = x0 + span * u;
                        const float y = mid - amp * sfold (s * gainToUse);

                        if (i == 0)
                            p.startNewSubPath (x, y);
                        else
                            p.lineTo (x, y);
                    }
                };

                //  干声先画、暗一档细一档：t=0 时它正好被折返线盖住，看到的
                //  就是一条干净正弦；t>0 时它从下面露出来，充当"原来长这样"。
                //  刻意保持**无彩**：干声不带程度信息，它只是参照物；有彩的
                //  那条才是"现在的状态"，所以颜色只出现在折返线上。
                juce::Path dry;
                trace (1.0f, dry);
                g.setColour (juce::Colour (0xffa8a3b4).withAlpha (0.55f));
                g.strokePath (dry, juce::PathStrokeType (1.0f));

                juce::Path wet;
                trace (gain, wet);

                //  折返线 = 程度本身：冷青（干净）→ 琥珀（开始脏）→ 橙红
                //  （折满）。色相 + 明度一起走，所以色弱的用户也能从亮度
                //  读出同一个方向。
                g.setColour (driveColour (t).brighter (0.10f * t)
                                            .withAlpha (0.78f + 0.22f * t));
                g.strokePath (wet, juce::PathStrokeType (2.4f,
                                                         juce::PathStrokeType::curved,
                                                         juce::PathStrokeType::rounded));
            }

            // ============ 实测电平：曲线下面那条波形 ============
            //
            //  ★★ 2026-11-21（用户："能不能有实时的波形显示，就像这种的，
            //    能看出来是进行了压制，就在曲线后方显示就可以"）。
            //
            //  ★★★ 2026-11-21 第四版（用户："我们不是有设定好的节拍之类的吗，进了
            //    一个范围之后，整个轴是不动的，只不过从左往右填波形，填完了以后
            //    再从头"）。这是**扫掠窗**，不是滑动窗：
            //
            //        ├──────────────────────────────┤
            //        0          ▲ head              1
            //          本拍已填（实测峰值）    还没发生，空着
            //
            //    head 按真实时间从左往右走（= DSP 的原始相位），走到头整条清空、
            //    从 0 重填。于是横轴**永远不动**，一屏就是"当前这一拍"的全部
            //    内容，干湿两条包络按列对位 —— 它要回答的就是这一拍处理掉了多少。
            //
            //  ★ 相位从**模块自己的 meter** 取（duck_shape.dsp 的
            //    vbargraph("phase")），不在 UI 里按 tempo 积分：DSP 是 float32
            //    逐样本累加，UI 用 double 乘出来会漂（2026-11-16 量过），几十秒
            //    就差几个像素。模块没有这条表头（老 .wasm、别的模块）就整块不画
            //    —— 宁可不画，也不画一条错位的波形。
            //
            //  ★ 这条读数必须**不节流**（setMeterUnthrottled）：表头默认每 8 块
            //    （≈43 ms）才更新一次，拿它摆波形整块图会被转过一个角度 ——
            //    1/16 @ 120 BPM 一个周期才 125 ms。只有这张卡片付这笔钱。
            //
            //  ★★ 前几版为什么错，留在这里免得再走一遍：
            //    · 滑动窗（`frac(phaseNow − q)`）：窗口两端都是"现在"，中间夹着
            //      两个拍长的碎片，接缝随相位一路移动 —— 用户说的"随节奏走，
            //      但对不上"。
            //    · 改成"取上一个完整拍长"（`1 + phaseNow − q`）消掉了接缝，但
            //      整屏内容仍在横向平移，读不出"这一拍"的边界。
            //    · 用 `frac(x + shift)` 取历史：那是**加了 shift 的相位**，而列
            //      坐标是**原始相位**。等于把波形整体横移一个 shift —— shift=0
            //      时完全看不出来，一拖 shift 就和曲线错开。
            //      （曲线里的 `frac(x + shift)` 是对的：DSP 在 ph=x 时施加的增益
            //        正是 gain(frac(x+shift))，两处必须用同一个变量。）
            //
            //  ★ 只有湿声证明不了"低了一块"：素材本来就忽大忽小，某段矮到底是被
            //    压的还是那儿本来就没声音？⇒ 干声参照（EnvelopeTrace::dryData，
            //    链入口），干湿共用同一个纵向 scale，两者之差画成一层淡色 ——
            //    差值 = 1 − g，与素材无关（out = in·g）。
            void paintWave (juce::Graphics& g, juce::Rectangle<float> r, float shift)
            {
                auto* c = proc_.getUserModuleChain();
                if (c == nullptr)
                    return;

                const auto tr = c->envelopeTrace();
                if (tr.data == nullptr || tr.size < 8 || tr.written == 0)
                    return;

                //  首次调用时查一次名字（-2 = 没查过）。放到 paint 里而不是
                //  构造函数里：sidecar 建控件时模块参数表还没解析完。
                if (phaseMeter_ == -2)
                {
                    phaseMeter_ = host_.findMeter (meterName_.toStdString());

                    //  这张卡片按相位画图 ⇒ 这条读数不能滞后（见下面那段说明）。
                    if (phaseMeter_ >= 0)
                        host_.setMeterUnthrottled (true);
                }

                if (phaseMeter_ < 0)
                    return;

                //  ---- 播放头：只跟相位走，与周期无关 ----
                //
                //  meter 报的是 phS = frac(ph + shift)，列坐标是**原始相位** ph
                //  （曲线的 `frac(x + shift)` 也是从 ph 出发的），所以把 shift 减回去。
                const float meterPhase = host_.meterValue (phaseMeter_);   // 0..1
                float head = meterPhase - shift;
                head -= std::floor (head);                                 // 0..1

                auto drawHead = [&]
                {
                    const float hx = r.getX()
                                       + r.getWidth() * juce::jlimit (0.0f, 1.0f, head);
                    g.setColour (kHeadingText.withAlpha (0.42f));
                    g.fillRect (juce::Rectangle<float> (hx, r.getY(), 1.0f, r.getHeight()));
                };

                //  ---- 一个周期是几格：数"相位绕回之间 trace 走过多少格" ----
                //
                //  ★★ 2026-11-21 第五版。这里的每一条都是踩过坑才写下来的：
                //
                //  坑一（参数）：最早的 periodBuckets 是用 `tempo` × `unit` 两条
                //     参数折出来的。`unit` 用 `findParameter("unit")` 查不到
                //     （nentry 不在那张表里），退回 1/4 的默认档，而用户选的是
                //     1/1 —— 曲线画一个周期，波形把四个挤在一起。"怎么摆都对
                //     不上"、"被压那块看不出来"，根在这儿。
                //
                //  坑二（墙钟）：改成"两帧相位差 ÷ 墙钟差"。实测
                //     `.workbuddy/scratch/wave-dbg.csv`：拍长在 4.0~4.6 s 之间
                //     乱跳，而真实值是 2.0 s @1/1 120 BPM。引擎在截图压力下会
                //     掉块，相位走得比墙钟慢，dt 却是真的 ⇒ **时间轴不可信，
                //     就别拿它当中间变量**。
                //
                //  现在的做法只用两个**同一时钟**上的计数器：相位绕回一次 = 一个
                //     完整周期，这期间 `tr.written` 涨了多少格就是周期的格数。
                //     不经过秒、不经过采样率、不经过 tempo —— 掉块、改速度、
                //     切档、模块重载都自动跟上（实测 9232 格 ↔ 相位 3.08 s 自洽）。
                //
                //  代价：要等满**一个**周期才量得到。这期间只画播放头，不画波形
                //     —— 宁可空着，也不要先画一条错的（用户看的正是"对不对齐"）。
                if (lastPhase_ > 0.0f && meterPhase + 0.5f < lastPhase_)
                {
                    const long long two = (long long) tr.written - lastWrapWritten_;

                    //  掉块时 written 会倒退（prepareToPlay 清过缓冲），丢掉。
                    if (lastWrapWritten_ >= 0 && two > 8 && two < (long long) tr.size)
                        measBuckets_ = (measBuckets_ > 0.0) ? measBuckets_ * 0.5 + (double) two * 0.5
                                                            : (double) two;

                    lastWrapWritten_ = (long long) tr.written;
                }
                else if (lastWrapWritten_ < 0)
                {
                    lastWrapWritten_ = (long long) tr.written;
                }

                lastPhase_ = meterPhase;

                const double periodBuckets = measBuckets_;

                //  缓冲不够（超慢档 + 短缓冲）也整块不画 —— 画半截更误导。
                if (! (periodBuckets > 2.0) || periodBuckets > (double) (tr.size - 2))
                {
                    drawHead();
                    return;
                }

                const int cols = juce::jlimit (48, 480, (int) std::round (r.getWidth()));

                float wet[480] {};
                float dry[480] {};

                const long long newest = (long long) tr.written - 1;   // 最新一格
                const long long n      = (long long) tr.size;

                auto bucketAt = [&] (const std::atomic<float>* buf, long long age)
                {
                    const long long k = ((newest - age) % n + n) % n;
                    return buf[k].load (std::memory_order_relaxed);
                };

                //  ★★ 每一列都要有数据 —— 这是"一层一层覆盖"，不是"从左往右填"：
                //    head 左边取**本拍**，右边取**上一拍**（同一段 loop，接上就是
                //    连续的）。于是形状是稳的，动的只有 head 那条播放头。
                for (int i = 0; i < cols; ++i)
                {
                    const float x = (float) i / (float) (cols - 1);

                    float back = head - x;
                    if (back < 0.0f)
                        back += 1.0f;               // 本拍还没走到 → 上一次走到它的时候

                    //  一格是 32 个样本的**峰值**，时间标签是格**中心**，减半格。
                    const double age = juce::jmax (0.0, (double) back * periodBuckets - 0.5);

                    //  线性插值：快档下一格能占到两列，取整会画出楼梯。
                    const long long i0 = (long long) std::floor (age);
                    const float     fr = (float) (age - (double) i0);

                    wet[i] = bucketAt (tr.data, i0) * (1.0f - fr)
                           + bucketAt (tr.data, i0 + 1) * fr;

                    if (tr.dryData != nullptr)
                        dry[i] = bucketAt (tr.dryData, i0) * (1.0f - fr)
                               + bucketAt (tr.dryData, i0 + 1) * fr;
                }

                //  ---- 包络平滑（按能量，不是按峰值）----
                //
                //  ★ 一格只有 0.33~0.67 ms，存的是峰值。对 50~200 Hz 的素材，这个
                //    "峰值"就是波形本身 —— 直接画是一串锯齿（用户截图里那串 V），
                //    压制根本看不出来。改成滑窗内的**均方根**：正弦的每格峰值²
                //    在整周期上的均值是常数，所以持续音变成一条平线，压制的起伏
                //    原样留着。
                //
                //    窗宽 = 周期的 5%，上限 80 ms。★ 上限是给慢档留的：1/1 一个
                //    周期两三秒，5% 就是 150 ms，而窗口总共才 480 列 —— 一列
                //    6 ms 还不到一个低音周期，不糊一下全是纹理。80 ms 在 1/1 上
                //    只占 3% 宽，下陷本身（周期的 2%~75%）照样看得见；
                //    1/16（125 ms）那边 5% 才 6 ms，根本碰不到上限。
                const double periodSec  = periodBuckets * (double) tr.decim
                                            / juce::jmax (1.0, tr.sampleRate);
                const double winSec     = juce::jmin (0.080, 0.05 * periodSec);
                const double colsPerSec = (double) (cols - 1) / juce::jmax (1.0e-6, periodSec);
                const int    rad        = juce::jlimit (1, juce::jmax (1, cols / 6),
                                                       (int) std::round (winSec * colsPerSec * 0.5));

                float wetS[480] {};
                float dryS[480] {};

                auto smoothRms = [&] (const float* src, float* dst)
                {
                    for (int i = 0; i < cols; ++i)
                    {
                        double acc = 0.0;
                        for (int k = -rad; k <= rad; ++k)
                        {
                            int j = (i + k) % cols;
                            if (j < 0)
                                j += cols;

                            acc += (double) src[j] * (double) src[j];
                        }
                        dst[i] = (float) std::sqrt (acc / (double) (2 * rad + 1));
                    }
                };

                smoothRms (wet, wetS);

                if (tr.dryData != nullptr)
                    smoothRms (dry, dryS);

                //  静音时什么也不画：否则是一条贴基线的平线，看着像坏了。
                float refMax = 0.0f;
                for (int i = 0; i < cols; ++i)
                    refMax = juce::jmax (refMax, juce::jmax (wetS[i], dryS[i]));

                if (refMax < 1.0e-4f)
                    return;

                //  ★★ 单边、绝对刻度：从基线往上量，1.0 = 满幅，和曲线共用同一根
                //     纵轴（曲线的 0..1 是增益）。上一版以中线为中心、还按窗口
                //     最大值归一化，压制只表现为**厚度**变薄，几像素之差读不出来。
                //     现在同一列上：曲线高 = 增益，波形高 = 实际电平，输入恒定
                //     时两者重合，被压的地方就整块凹下去。
                const float base = r.getBottom() - 1.0f;

                auto xAt   = [&] (int i)
                {
                    return r.getX() + r.getWidth() * (float) i / (float) (cols - 1);
                };
                auto yAt = [&] (const float* a, int i)
                {
                    return base - (base - r.getY()) * juce::jlimit (0.0f, 1.0f, a[i]);
                };

                //  干湿之差 = 这段效果真正拿走的量：两条单边曲线的夹层。
                if (tr.dryData != nullptr)
                {
                    bool anyGap = false;
                    for (int i = 0; i < cols && ! anyGap; ++i)
                        anyGap = dryS[i] - wetS[i] > 1.0e-4f;

                    if (anyGap)
                    {
                        juce::Path gap;

                        gap.startNewSubPath (xAt (0), yAt (dryS, 0));
                        for (int i = 1; i < cols; ++i)
                            gap.lineTo (xAt (i), yAt (dryS, i));
                        for (int i = cols - 1; i >= 0; --i)
                            gap.lineTo (xAt (i), yAt (wetS, i));
                        gap.closeSubPath();

                        g.setColour (kBodyText.withAlpha (0.08f));
                        g.fillPath (gap);
                    }
                }

                juce::Path top;
                for (int i = 0; i < cols; ++i)
                {
                    const float x = xAt (i);
                    const float y = yAt (wetS, i);

                    if (i == 0) top.startNewSubPath (x, y);
                    else        top.lineTo (x, y);
                }

                juce::Path body (top);
                body.lineTo (xAt (cols - 1), base);
                body.lineTo (xAt (0), base);
                body.closeSubPath();

                //  ★ 中性墨色，不给紫：紫色是"可操作"的色，波形是读数。
                //    0.17 填充 / 0.40 上边，明显低于曲线的 0.92。
                g.setColour (kBodyText.withAlpha (0.12f));
                g.fillPath (body);
                g.setColour (kBodyText.withAlpha (0.40f));
                g.strokePath (top, juce::PathStrokeType (1.0f));

                //  ★ 播放头：轴不动之后，唯一还在动的就是这一条线（见函数开头那个
                //    lambda —— 还没量到周期时也靠它，窗口才不至于整块空着）。
                drawHead();
            }

            //  ★ 2026-11-16：`duck` 样式的曲线。
            //
            //  公式逐字抄自 duck_shape.dsp（shapeOf / holdOf / 起音斜坡），
            //  所以窗口里画出来的下陷就是耳朵听到的那条增益曲线，不是另画
            //  一条"示意图"。
            //
            //  ★ 横轴是**小节时间**，不是相位：x = 0 是周期起点，曲线按
            //    `frac(x + shift)` 取值。这样 shift 的效果是整条曲线横向
            //    滑动 —— 正好就是它的用途（把下陷对齐到拍子上）。若按相位画，
            //    shift 会把曲线画得一模一样，那个旋钮在窗口里就消失了。
            //
            //  ★ 只画**一个**周期，不画 `unit` 那么多拍进去：窗口宽 300~500 px
            //    时 1/16 分下来每个下陷只有 20 px，形状全糊成竖条，而
            //    "选的是哪条波形"恰恰是这块窗要回答的唯一问题。
            //    （`unit` 改的是这一条曲线在时间上的长度，不是窗里画几条 ——
            //     窗永远画"一个周期"，所以改拍长时这张图纹丝不动，这是对的。）
            //
            //  ★ 配色沿用 2026-11-11 那条规矩：紫色是"可操作"的色，装饰块
            //    不能抢。所以曲线本身是中性近白，只有**填充**带一点紫，且
            //    透明度跟着 depth 走 —— "压得多深"在读出曲线之前就能看到。
            void paintDuck (juce::Graphics& g, juce::Rectangle<float> r)
            {
                ostheme::SectionScope scope (*this);
                const juce::Colour accent = kAccentMatrix.base;
                g.setColour (kPlotBg);
                g.fillRect (r);

                //  顺序由解析处定死：0=shape 1=depth 2=shift 3=mix。
                const int   shapeIdx = juce::jlimit (0, 5,
                                                     (int) std::round (rawAt (0)));
                const float depth    = juce::jlimit (0.0f, 1.0f, rawAt (1));
                const float shiftRaw = rawAt (2);
                const float shift    = shiftRaw - std::floor (shiftRaw);

                //  ★ mix 是第 4 条（2026-11-16 才回到卡片上）。缺它就当 1.0 ——
                //    一张老 sidecar 配新 .dsp 时窗口画"全部湿"，而不是画成平线。
                const float mix = watch_.size() > 3
                                      ? juce::jlimit (0.0f, 1.0f, rawAt (3))
                                      : 1.0f;

                //  听到的那条：dsp 里 g = 1 − (depth·mix)·shapeOf(u)。
                //  mix 与 depth 只以乘积出现，所以这里是"同一个数"的两种操作方式。
                const float heard = depth * mix;

                float top = r.getY() + 6.0f;
                float bot = r.getBottom() - 6.0f;

                //  块被压到 12 px 以下时上下边会翻过来（bot < top），
                //  那就退回 1 px 的内边距；再不够就只填底色。
                if (bot - top < 8.0f)
                {
                    top = r.getY() + 1.0f;
                    bot = r.getBottom() - 1.0f;
                    if (bot - top < 4.0f)
                        return;
                }

                const float x0 = r.getX() + 6.0f;
                const float span = juce::jmax (2.0f, r.getWidth() - 12.0f);
                for (int q = 0; q <= 8; ++q)
                {
                    const float x = x0 + span * (float) q / 8.0f;
                    g.setColour (kBodyText.withAlpha (q % 2 == 0 ? 0.115f : 0.052f));
                    g.drawVerticalLine (juce::roundToInt (x), top, bot);
                }
                for (int q = 0; q <= 4; ++q)
                {
                    const float y = top + (bot - top) * (float) q / 4.0f;
                    g.setColour (kBodyText.withAlpha (q == 0 ? 0.16f : 0.07f));
                    g.drawHorizontalLine (juce::roundToInt (y), x0, x0 + span);
                }

                const float hold = DuckCurve::holdFor (shapeIdx);
                const float dip = hold > 0.0f ? (0.02f + hold) * 0.5f : 1.0f / 51.0f;
                const float dipX = dip - shift - std::floor (dip - shift);
                const float peakX = shift == 0.0f ? 0.0f : 1.0f - shift;
                auto yAt = [&] (float d, float phase) {
                    return bot - (bot - top) * DuckCurve::gain (shapeIdx, d, phase);
                };
                const int steps = juce::jlimit (48, 480, (int) std::round (span));

                //  一条包络。抽成 lambda 是因为下面要画**两遍**：一遍是听到的
                //  那条（depth·mix），一遍是正在拖的那个 depth（mix<1 时的虚影）。
                auto envelope = [&] (float d)
                {
                    juce::Path p;
                    // Include the attack and trough exactly, even between samples.
                    auto addPoint = [&] (float f, float ph) { p.lineTo (x0 + span * f, yAt (d, ph)); };
                    for (int i = 0; i <= steps; ++i)
                    {
                        const float f  = (float) i / (float) steps;
                        const float ph = f + shift;
                        if (i == 0)
                            p.startNewSubPath (x0, yAt (d, shift));
                        else
                        {
                            const float prev = (float) (i - 1) / (float) steps;
                            if (peakX > prev && peakX < f) addPoint (peakX, 0.0f);
                            if (dipX > prev && dipX < f) addPoint (dipX, dip);
                            addPoint (f, ph - std::floor (ph));
                        }
                    }
                    return p;
                };

                const juce::Path heardCurve = envelope (heard);

                //  填充 = 被压掉的面积。透明度跟 heard 走，所以"压了多少"在
                //  看清曲线形状之前就能估出来。
                juce::Path area;
                area.addPath (heardCurve);
                area.lineTo (x0 + span, bot);
                area.lineTo (x0, bot);
                area.closeSubPath();

                g.setColour (accent.withAlpha (0.045f + 0.095f * heard));
                g.fillPath (area);

                //  ★ 实测波形画在这层面积的**上面**、曲线的**下面** ——
                //    它读的是刚刚过去那一个周期的真实输出，所以压到哪儿，
                //    它的包络就在哪儿收窄（"音头少一块"），而且和曲线同一横轴。
                paintWave (g, { x0, top, span, bot - top }, shift);

                //  ★ 虚影：mix < 1 时另画一条 depth 本身的包络。
                //
                //    depth 在这块窗里是**上下拖**的那条数；mix 拉小之后实心曲线
                //    被压平，这时候再拖 depth 就没有可见反馈（"我拖了它不动"）。
                //    所以让另一条线一直标着"你正在拖的目标"，实心那条是"你听到的"。
                //    mix=1 时两者重合，虚影不画 —— 否则窗口里永远多一层线，
                //    读成"这里有两件事"，而实际只有一件。
                if (mix < 0.985f)
                {
                    g.setColour (kBodyText.withAlpha (0.43f));
                    g.strokePath (envelope (depth), juce::PathStrokeType (1.0f));
                }

                g.setColour (accent);
                g.strokePath (heardCurve, juce::PathStrokeType (1.85f,
                                                                juce::PathStrokeType::curved,
                                                                juce::PathStrokeType::rounded));

                //  ★★ 2026-11-16 第四版（用户："我们的图上的调节反直觉，能不能
                //  显示那种点可以凸显是可以调节的"）：一颗圆点钉在**谷底**上。
                //
                //  竖直跟着 depth（往上拖 = 抬起来 = 压得浅），水平跟着 shift
                //  （点是下陷最低处，它跟着下陷走）。所以这一点同时回答两件事：
                //  "这块能拖"和"我拖的是哪两个数"。
                //
                //  ★ 它替掉了原来那行 "DRAG ↕ DEPTH  ↔ SHIFT"（用户："这个字不用
                //    显示"）：一行 8.5 px 的说明要读、要压住曲线底部、还得悬停才
                //    亮起来；一个点不需要读。★ 位置用"谷底"而不是"曲线中点"，
                //    因为它就是那个会随这两个参数移动的点 —— 中点会随形状乱跑。
                //
                //  ★ 纵坐标用 `depth` 而不是 `heard`（= depth·mix）：mix<1 时窗里
                //    还有一条 depth 的虚影，点落在**虚影**上 —— 那才是你在拖的数。
                //    mix=1 时两者重合，所以平常看不出这个区别。
                if (interactive_)
                {
                    const bool hot = hover_ || dragging_;
                    const auto dot = juce::Point<float> (x0 + span * dipX, yAt (depth, dip));
                    const auto disc = juce::Rectangle<float> (8.6f, 8.6f).withCentre (dot);
                    if (hot)
                    {
                        g.setColour (accent.withAlpha (0.19f));
                        g.fillEllipse (disc.expanded (3.0f));
                    }
                    g.setColour (accent);
                    g.fillEllipse (disc);
                    g.setColour (kPlotBg);
                    g.drawEllipse (disc, 1.35f);
                }
            }

        public:
            //  ---- 拖动：窗口就是 depth / shift 的旋钮 -----------------------
            //
            //  ★ 竖直 = depth，水平 = shift，**同时**读两个轴而不是二选一：
            //    Kickstart 那种界面上人不会先问"我该往哪个方向拖"，手是斜着
            //    动的。只认一个轴的话，另一半动作被静默丢掉，读起来像"拖不动"。
            //
            //  ★ 走**差量**而不是绝对位置（跟 RangeAxis 的 dragOrigin_ 同一条
            //    理由）：窗口里曲线的最低点在谷底，按下时手指几乎不可能正好
            //    落在它上面，绝对映射会让曲线在按下那一瞬跳一大截。
            //
            //  ★ 灵敏度按"全行程像素数"定，不按窗口尺寸：窗口宽度会随卡片
            //    宽度变（1058 宽的页面比 900 宽的多出 150 px），按比例算的话
            //    同一个动作在大屏上改得多、小屏上改得少。250 px 走完全程，
            //    和 JUCE 旋钮的手感一致。
            void mouseDown (const juce::MouseEvent& e) override
            {
                if (! interactive_ || e.mods.isPopupMenu())
                    return;

                dragging_  = true;
                dragFrom_  = e.position;
                dragDepth0_ = juce::jlimit (0.0f, 1.0f, rawAt (1));
                shift0_     = rawAt (2);

                repaint();
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (! dragging_)
                    return;

                const float dx = e.position.x - dragFrom_.x;
                const float dy = e.position.y - dragFrom_.y;

                //  向下拖 = 曲线压得更深 = 点往下走 ⇒ depth 增大（dy 向下为正）。
                //
                //  ★★ 2026-11-21 修正（用户："这个点的拖动和实际曲线的方向是
                //    相反的"）：这里原来写的是 `- dy / 250` —— 往上拖反而把
                //    depth 加大，曲线和点一起往下跑，跟手的方向正好相反。
                //    代码旁边的注释当时写的就是"向上拖 = 压得浅"，是**实现**
                //    跟注释反了，不是注释错。把手点在曲线上，手感必须服从它：
                //    往下拖，点就往下。
                writeParam (1, dragDepth0_ + dy / 250.0f);

                //  向右拖 = 曲线右移。曲线按 frac(x + shift) 取值，所以 shift
                //  增大是**左**移 ⇒ 这里取反，否则方向跟手的动作相反。
                writeParam (2, shift0_ - dx / 250.0f);
            }

            void mouseUp (const juce::MouseEvent&) override
            {
                if (! dragging_)
                    return;

                dragging_ = false;
                repaint();
            }

            void mouseMove (const juce::MouseEvent&) override { setHover (true); }
            void mouseExit (const juce::MouseEvent&) override { setHover (false); }

        private:
            void setHover (bool on)
            {
                if (hover_ == on)
                    return;

                hover_ = on;
                repaint();
            }

            //  ★ 写参数走共享的 writeModuleParam（文件顶部）：这里曾经自己写一遍，
            //    漏了 setControlValue 的版本只在挂上调制后才露馅，而那是最难
            //    复现的场合。
            void writeParam (size_t k, float raw)
            {
                if (k >= watch_.size())
                    return;

                writeModuleParam (proc_, host_, watch_[k].first, raw);
            }

        private:
            ErraSynthAudioProcessor& proc_;
            errasynth::UserModuleHost& host_;

            //  (参数序号, 调制槽名)。下标 0 是主参数；duck 用 0/1/2 = shape/depth/shift。
            std::vector<std::pair<int, std::string>> watch_;
            Style  style_ = Style::fold;
            std::vector<float> shown_;  // 每条的归一化值；-1 forces the first tick to paint

            //  ---- 拖动状态（只有 duck 且 sidecar 声明了 owns 时才会用到）----
            bool  interactive_ = false;   // 接不接鼠标：见构造函数
            bool  hover_       = false;   // 只为了让那行提示亮起来
            bool  dragging_    = false;
            juce::Point<float> dragFrom_  { 0.0f, 0.0f };
            float dragDepth0_ = 0.0f;     // 按下时的 depth，拖动只消费差量
            float shift0_     = 0.0f;     // 按下时的 shift

            //  ---- 实测波形（paintWave）----
            //  -2 = 还没查过（sidecar 建控件时参数表还没解析完），-1 = 模块没有
            int   phaseMeter_ = -2;

            //  ★ 2026-11-21 第五版：一个周期有多少**格**，靠数"相位绕回之间
            //    trace 写了多少格"实测（见 paintWave 里那段长注释）。
            //    0 = 还没测到，那时只画播放头、不画波形。
            float     lastPhase_       = -1.0f;
            long long lastWrapWritten_ = -1;
            double    measBuckets_     = 0.0;

            //  sidecar 的 `meter`：这块窗读哪一条表头。缺省 `phase`
            //  （duck 的约定，见 UI_GUIDE §4.2.6）。★ 声明了它的表头不再单独
            //  摆一根读数条 —— 那个数已经画在窗里了，再摆一根是同一件事说两遍。
            juce::String meterName_ { "phase" };
        public:
            void setMeterName (const juce::String& name)
            {
                if (name.isEmpty() || name == meterName_)
                    return;

                meterName_ = name;
                phaseMeter_ = -2;      // 名字变了，缓存的那条下标作废
            }
        };

        // ---- a row of selectable steps (sidecar 的 `chips`) --------------------
        //
        //  ★ 2026-11-16（用户："底下能不能像 kickstart 一样有个可选的预设那种"）：
        //    Kickstart 底下那排小格子就是"形状"这件事本身 —— 点一下换一条曲线，
        //    没有旋钮、没有档位数字。这里做的是同一件事，只是把每一格画成
        //    **那条曲线的缩略图**，而不是写 "QUAD"。
        //
        //    画图而不是写字，理由是这块卡上"选的是哪条波形"必须一眼看出：
        //    linear / quad / cubic 三个词在 9 px 下几乎分不开，三条曲线分得开。
        //    `icons` 缺省时退化成文字标签 —— 这个控件本身是通用的，
        //    "画成曲线"是 duck 模块的声明，不是 chips 的默认行为。
        //
        //  ★ 档位数从参数的 min/step/max 推出来，不在 sidecar 里另外写一遍：
        //    sidecar 与 .dsp 各存一份档数的时候，改了 .dsp 忘了改 json 就是
        //    一排点不到的格（或者是点了写不进去的格）。
        class ShapeChips : public juce::Component
        {
        public:
            ShapeChips (ErraSynthAudioProcessor& proc, errasynth::UserModuleHost& host,
                        int paramIndex, bool curveIcons, juce::StringArray labels)
                : proc_ (proc), host_ (host), param_ (paramIndex),
                  icons_ (curveIcons), labels_ (std::move (labels))
            {
                if (param_ >= 0 && param_ < host_.numParameters())
                {
                    const auto& info = host_.parameterInfo (param_);
                    const float step = juce::jmax (1.0e-6f, info.step);
                    steps_ = juce::jlimit (1, 16,
                                           (int) std::round ((info.max - info.min) / step) + 1);
                }

                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }

            void sync()
            {
                const int i = selectedIndex();
                if (i != shown_)
                {
                    shown_ = i;
                    repaint();
                }
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                if (steps_ <= 0 || r.getHeight() < 8.0f)
                    return;

                //  ★ 主题要在**这一段**的 section 里取：皮肤可以只给某个区域
                //    换一套色，没进 scope 就会读到全局表（别处都对、这里不对）。
                ostheme::SectionScope sectionScope (*this);
                const juce::Colour ink = kBodyText;
                const int sel = selectedIndex ();

                //  ★ 间隙 3 px 而不是 0：这几格是**可点的独立目标**，挨在一起
                //    会读成一整条连续的图形，点哪一格变成猜的。
                //    纵向各让 2 px：底板自己有一圈描边，格子不能压到它上面。
                const float gap  = 3.0f;
                const float cellW = (r.getWidth() - gap * (float) (steps_ - 1))
                                        / (float) steps_;

                for (int i = 0; i < steps_; ++i)
                {
                    auto cell = juce::Rectangle<float> (r.getX() + (cellW + gap) * (float) i,
                                                        r.getY() + 2.0f, cellW,
                                                        r.getHeight() - 4.0f);
                    paintChip (g, cell, i, i == sel, ink);
                }
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                const int i = indexAt (e.position.x);
                if (i < 0 || i >= steps_ || param_ < 0 || param_ >= host_.numParameters())
                    return;

                const auto& info = host_.parameterInfo (param_);
                writeModuleParam (proc_, host_, param_, info.min + info.step * (float) i);
                sync();
            }

            void mouseMove (const juce::MouseEvent& e) override
            {
                const int i = indexAt (e.position.x);
                if (i == hover_)
                    return;

                hover_ = i;
                repaint();
            }

            void mouseExit (const juce::MouseEvent&) override
            {
                if (hover_ < 0)
                    return;

                hover_ = -1;
                repaint();
            }

        private:
            int selectedIndex() const
            {
                if (param_ < 0 || param_ >= host_.numParameters() || steps_ <= 0)
                    return 0;

                const auto& info = host_.parameterInfo (param_);
                const float step = juce::jmax (1.0e-6f, info.step);
                const float v    = host_.pendingValue (param_);

                return juce::jlimit (0, steps_ - 1,
                                     (int) std::round ((v - info.min) / step));
            }

            //  ★ 按 x 反算而不是给每一格存矩形：paint 和命中用同一套算术，
            //    所以"看着是 third 格、点下去是 fourth 格"这种错不会出现。
            int indexAt (float x) const
            {
                const auto r = getLocalBounds().toFloat();
                if (steps_ <= 0 || r.getWidth() <= 0.0f)
                    return -1;

                const float gap   = 3.0f;
                const float cellW = (r.getWidth() - gap * (float) (steps_ - 1))
                                        / (float) steps_;

                if (cellW <= 0.0f)
                    return -1;

                const float local = x - r.getX();
                const int   i     = (int) std::floor (local / (cellW + gap));

                if (i < 0 || i >= steps_)
                    return -1;

                //  落在间隙里不算命中：那 3 px 不属于任何一格，点它应该什么
                //  都不发生，而不是选中"离得近的那个"。
                const float inCell = local - (cellW + gap) * (float) i;
                return inCell <= cellW ? i : -1;
            }

            void paintChip (juce::Graphics& g, juce::Rectangle<float> cell,
                            int index, bool selected, juce::Colour ink)
            {
                const bool hot = (index == hover_);
                const juce::Colour accent = kAccentMatrix.base;
                g.setColour (selected ? accent.withAlpha (icons_ ? 0.13f : 1.0f)
                                      : ink.withAlpha (hot ? 0.105f : 0.052f));
                g.fillRoundedRectangle (cell, 3.0f);
                if (icons_ && (selected || hot))
                {
                    g.setColour (accent.withAlpha (selected ? 0.86f : 0.45f));
                    g.drawRoundedRectangle (cell.reduced (0.5f), 3.0f, 1.0f);
                }

                auto inner = cell.reduced (5.0f, 3.0f);
                if (inner.getWidth () < 6.0f || inner.getHeight () < 6.0f)
                    return;

                if (icons_)
                    paintCurveIcon (g, inner, index, selected, ink);
                else
                    paintLabel (g, inner, index, selected, ink);
            }

            //  一个周期的缩略曲线。depth 固定 0.75：这里要回答的是"形状",
            //  不是"当前压多深"（那是上面那块窗的事）。用 1.0 的话 gate 系列
            //  会掉到 0、在 9 px 高的格子里糊成一条贴底的线。
            void paintCurveIcon (juce::Graphics& g, juce::Rectangle<float> r,
                                 int shapeIdx, bool selected, juce::Colour ink)
            {
                const float padY = 2.0f;
                const float top  = r.getY() + padY;
                const float bot  = r.getBottom () - padY;
                const int   n    = juce::jlimit (24, 96, (int) std::round (r.getWidth ()));

                juce::Path p;
                for (int i = 0; i <= n; ++i)
                {
                    const float f    = (float) i / (float) n;
                    const float gain = DuckCurve::gain (shapeIdx, 0.75f, f);
                    const float x    = r.getX() + r.getWidth () * f;
                    const float y    = bot - (bot - top) * gain;

                    if (i == 0) p.startNewSubPath (x, y);
                    else        p.lineTo (x, y);
                }

                g.setColour (selected ? juce::Colour (kAccentMatrix.base) : ink.withAlpha (0.76f));
                g.strokePath (p, juce::PathStrokeType (selected ? 1.5f : 1.2f,
                                                       juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
            }

            void paintLabel (juce::Graphics& g, juce::Rectangle<float> r,
                             int index, bool selected, juce::Colour ink)
            {
                const juce::String text = index < labels_.size ()
                                              ? labels_[index]
                                              : juce::String (index);

                g.setColour (selected ? ostheme::inkOn (kAccentMatrix.base, juce::Colours::white) : ink);
                g.setFont (selected ? osui::valueFont (11.0f) : osui::labelFont (11.0f));
                g.drawText (text, r, juce::Justification::centred, false);
            }

            ErraSynthAudioProcessor& proc_;
            errasynth::UserModuleHost& host_;
            int param_ = -1;
            int steps_ = 0;
            bool icons_ = false;
            juce::StringArray labels_;

            int shown_ = -2;   // 强制首拍重绘
            int hover_ = -1;
        };

        // ---- a bargraph the module itself drives -------------------------------
        //
        //  This is the half of "visualisation" that costs the module author
        //  nothing: Faust already emits `hbargraph` / `vbargraph` as readable
        //  fields in the DSP struct, the loader already parses them into
        //  meters_, and `getParamValue` is the same export the host uses for
        //  dials.  Nothing new crosses the ABI - the host was simply never
        //  reading it.
        //
        //  ★ A meter does not use a modulation slot.  The engine's 8x8 matrix
        //    only covers params_, so a module can expose a level meter, a
        //    gain-reduction meter and eight spectrum bands *and still keep all
        //    eight of its dials*.  That is why this is the cheap path to a
        //    module that looks alive.
        //
        //  Inert to the mouse, like CanvasImage: a meter is a readout, and a
        //  readout that swallowed a click would eat a modulator drag aimed at
        //  a dial underneath it.
        class MeterWidget : public juce::Component
        {
        public:
            MeterWidget (errasynth::UserModuleHost& host, int meterIndex)
                : host_ (host), index_ (meterIndex)
            {
                setInterceptsMouseClicks (false, false);
            }

            int meterIndex() const { return index_; }
            void setDisplayName (const juce::String& name) { displayName_ = name; }

            // Called on the page's 12 Hz tick.
            //
            // ★ Ballistics: rise instantly, fall slowly.  A bargraph is
            //   passthrough, so what it reads is the signal **at the instant the
            //   audio block ran** - on a waveform that alternates every few
            //   samples, the raw value at 12 Hz is a random sample of the wave,
            //   and drawn straight it reads as flicker. Peak-hold turns the same
            //   data into something a person can read: the loudest moment since
            //   the last tick, decaying. That is also why the release lives
            //   here and not in the .dsp - it is a property of the display, and
            //   the audio path must stay bit-identical.
            void sync()
            {
                const float v = host_.meterValue (index_);
                const float next = (v >= shown_) ? v
                                                 : shown_ + (v - shown_) * kRelease;

                if (std::abs (next - shown_) > 0.002f)
                {
                    shown_ = next;
                    repaint();
                }

                //  A handful of readings, not a stream.  A number in the trace
                //  is the only evidence that separates "the bar is drawn" from
                //  "the bar is drawn at zero", and 12 Hz x N meters would drown
                //  the layout lines this file exists for - so: six changes, and
                //  only ones big enough to be a signal rather than a wobble.
                if (traced_ < kTraceBudget && moddrag::traceEnabled()
                    && std::abs (v - tracedValue_) > 0.05f)
                {
                    tracedValue_ = v;
                    ++traced_;
                    moddrag::trace ("meter       " + juce::String (host_.info().name)
                                        + "  " + juce::String (host_.meters()[(size_t) index_].label)
                                        + "  " + juce::String (v, 3)
                                        + "  raw " + juce::String (host_.meterReadout (index_), 2)
                                        + (host_.meters()[(size_t) index_].unit.empty()
                                               ? juce::String()
                                               : " " + juce::String (host_.meters()[(size_t) index_].unit)));
                }
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)

                const int mi = index_;
                if (mi < 0 || mi >= (int) host_.meters().size())
                    return;

                const auto& m = host_.meters()[(size_t) mi];
                auto r = getLocalBounds().toFloat();
                if (r.getWidth() < 6.0f || r.getHeight() < 6.0f)
                    return;

                // The reading, not the bar, decides what the bar shows - a
                // repaint that arrives between ticks must not go backwards.
                const float t = juce::jlimit (0.0f, 1.0f, shown_);

                g.setColour (osui::kFieldBgDeep);
                g.fillRoundedRectangle (r, 3.0f);

                if (m.is_vertical)
                    paintVertical (g, r, m, t);
                else
                    paintHorizontal (g, r, m, t);

                g.setColour (osui::kBody.withAlpha (0.18f));
                g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
            }

        private:
            juce::String displayName_;
            juce::String caption (const errasynth::UserMeterInfo& m) const
            {
                return (displayName_.isEmpty() ? juce::String (m.label) : displayName_).toUpperCase();
            }

            // A horizontal meter reads left to right, with its name at the left
            // and its number at the right: the bar in the middle is the part
            // that changes, so it gets the room.
            void paintHorizontal (juce::Graphics& g, juce::Rectangle<float> r,
                                  const errasynth::UserMeterInfo& m, float t)
            {
                const auto label = caption (m);
                const auto font = osui::labelFont (9.5f);
                const auto digits = osui::valueFont (10.0f);
                const auto text = readoutText (m);
                const int labelW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, label)) + 2;
                const int valueW = (int) std::ceil (osui::tabularWidth (text, digits)) + 2;

                // Reserve the complete reading first. Switch the entire strip
                // to the stacked layout if the actual caption cannot fit.
                auto area = r.toNearestInt().reduced (7, 0);
                const int nameW = juce::jmin (92, int (r.getWidth() * 0.34f)) - 14;
                const int numW = juce::jmax (valueW, juce::jmin (68, int (r.getWidth() * 0.22f)) - 7);
                juce::Rectangle<int> name, number, bar;
                if (r.getWidth() >= kStackBelow && labelW <= nameW
                    && area.getWidth() >= nameW + numW + 48)
                {
                    name = area.removeFromLeft (nameW);
                    number = area.removeFromRight (numW);
                    bar = area.withTrimmedLeft (9).withTrimmedRight (2).reduced (0, 6);
                }
                else
                {
                    area.reduce (0, 4);
                    auto head = area.removeFromTop (12);
                    if (labelW + valueW + 4 > head.getWidth() && area.getHeight() >= 20)
                    {
                        name = head;
                        number = area.removeFromTop (12);
                    }
                    else
                    {
                        number = head.removeFromRight (valueW);
                        name = head.withTrimmedRight (juce::jmin (4, head.getWidth()));
                    }
                    bar = area.reduced (0, 2);
                }

                g.setColour (osui::kHeadingText);
                if (valueW <= number.getWidth())
                    osui::drawTabular (g, text, number, digits, juce::Justification::centredRight);
                else if (! number.isEmpty())
                {
                    g.setFont (digits);
                    g.drawFittedText (text, number, juce::Justification::centredRight, 1);
                }
                g.setColour (osui::kBodyText);
                g.setFont (font);
                if (! name.isEmpty())
                    g.drawText (label, name, juce::Justification::centredLeft, true);
                fillBar (g, bar.toFloat(), t);
            }

            //  The bar itself, in both layouts: a left-to-right gradient from
            //  the accent to its tip, filled to `t`.  One implementation, so the
            //  two layouts cannot drift into two different-looking meters.
            void fillBar (juce::Graphics& g, juce::Rectangle<float> bar, float t)
            {
                if (bar.getWidth() <= 3.0f || bar.getHeight() <= 3.0f)
                    return;

                const auto fill = bar.withWidth (juce::jmax (2.0f, bar.getWidth() * t));
                const auto base = (juce::Colour) osui::kAccentVoice.base;
                const auto tip  = (juce::Colour) osui::kAccentVoice.tip;
                g.setGradientFill (juce::ColourGradient (base, bar.getX(), bar.getCentreY(),
                                                         tip, bar.getRight(), bar.getCentreY(),
                                                         false));
                g.fillRoundedRectangle (fill, 2.0f);
            }

            // Vertical meters fill from the bottom up.  The name goes on top and
            // the number underneath, both only while there is room: at a narrow
            // column a label would either clip or shrink the bar to nothing, and
            // an unlabelled bar is worse than a bar with no name at all.
            void paintVertical (juce::Graphics& g, juce::Rectangle<float> r,
                                const errasynth::UserMeterInfo& m, float t)
            {
                auto bar = r.reduced (4.0f, 4.0f);

                if (bar.getHeight() > 40.0f && bar.getWidth() > 26.0f)
                {
                    auto nameRow = bar.removeFromTop (11.0f);
                    //  The narrow variant of the label above: same word, same
                    //  job, so it takes the same ink rather than a third weight.
                    g.setColour (osui::kBodyText);
                    g.setFont (osui::labelFont (8.5f));
                    g.drawText (caption (m), nameRow.toNearestInt(),
                                juce::Justification::centred, false);
                    bar.removeFromTop (2.0f);
                }

                //  The number needs room as well as height.  This used to test the
                //  height alone, which was right when a meter was always a wide
                //  level bar - a 60-band spectrum puts 16px-wide meters on screen,
                //  and a nine-point number drawn into the 6px strip that survives
                //  `reduced (4, 4)` is a smudge at the foot of every bar, not a
                //  readout.  Below ~30px the bar is the whole message; naming it
                //  only hides it.
                if (bar.getHeight() > 18.0f && bar.getWidth() > 30.0f)
                {
                    auto numRow = bar.removeFromBottom (12.0f);
                    g.setColour (osui::kHeadingText);
                    osui::drawTabular (g, readoutText (m), numRow.toNearestInt(),
                                       osui::valueFont (9.0f),
                                       juce::Justification::centred);
                }

                if (bar.getWidth() < 2.0f || bar.getHeight() < 4.0f)
                    return;

                const float h = bar.getHeight() * t;
                const auto fill = bar.withTop (bar.getBottom() - juce::jmax (1.0f, h));
                const auto base = (juce::Colour) osui::kAccentVoice.base;
                const auto tip  = (juce::Colour) osui::kAccentVoice.tip;
                g.setGradientFill (juce::ColourGradient (base, bar.getCentreX(), bar.getBottom(),
                                                         tip, bar.getCentreX(), bar.getY(),
                                                         false));
                g.fillRoundedRectangle (fill, 2.0f);
            }

            // One decimal is enough to read a level and cheap enough to draw at
            // 12 Hz; a whole-number format would hide everything below 1 dB.
            juce::String readoutText (const errasynth::UserMeterInfo& m) const
            {
                const float v = host_.meterReadout (index_);
                juce::String s = juce::String (v, std::abs (v) >= 100.0f ? 0 : 1);
                if (! m.unit.empty())
                    s += " " + juce::String (m.unit);
                return s;
            }

            errasynth::UserModuleHost& host_;
            int   index_  = -1;
            float shown_  = 0.0f;

            //  Per tick of the 12 Hz timer: ~4 ticks to fall two thirds of the
            //  way, which reads as a decay rather than as a snap.
            static constexpr float kRelease = 0.32f;

            //  ★ Below this width a horizontal meter stacks its three parts
            //    instead of placing them in three zones (see paintHorizontal).
            //    The number that forced it: a band of nine meters across a
            //    1032px card leaves each cell ~114px, where side by side leaves
            //    the name 20px and the number 24px - the sliver the old
            //    two-column band was invented to avoid.  At 170 the zones still
            //    clear their own minimums and the bar keeps over half the cell.
            static constexpr float kStackBelow = 170.0f;

            static constexpr int kTraceBudget = 6;
            int   traced_      = 0;
            float tracedValue_ = -1.0f;
        };

        // ---- one loaded module -------------------------------------------------
        // The module parameter is bypass (1 = dry). The UI shows processing state.
        class ModulePower final : public juce::Button
        {
        public:
            explicit ModulePower (const juce::String& name) : juce::Button (name + " power")
            {
                setClickingTogglesState (true);
                setTooltip ("Enable or bypass " + name);
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }

            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                ostheme::SectionScope scope (*this);
                const bool on = getToggleState();
                auto track = getLocalBounds().toFloat().reduced (1.0f, 1.5f);
                const auto ink = juce::Colour (kHeadingText);
                const auto bg = on ? juce::Colour (kAccentMatrix.base)
                                   : juce::Colour (kWidgetBg).overlaidWith (ink.withAlpha (0.10f));
                g.setColour (bg);
                g.fillRoundedRectangle (track, 9.0f);
                if (over || down || hasKeyboardFocus (true))
                {
                    g.setColour (ink.withAlpha (down ? 1.0f : 0.6f));
                    g.drawRoundedRectangle (track, 9.0f, 1.2f);
                }
                g.setColour (on ? ostheme::inkOn (bg, juce::Colours::white) : ink);
                const auto dot = track.reduced (3.0f);
                const float d = dot.getHeight();
                g.fillEllipse (on ? dot.getRight() - d : dot.getX(), dot.getY(), d, d);
                g.setFont (valueFont (11.0f));
                g.drawText (on ? "ON" : "OFF", track.translated (on ? -7.0f : 7.0f, 0),
                            juce::Justification::centred, false);
            }
        };

        class RackAction final : public juce::TextButton
        {
        public:
            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                ostheme::SectionScope scope (*this);
                const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
                const bool enabled = isEnabled();
                const bool lit = enabled && (over || down || hasKeyboardFocus (true));
                const auto text = getButtonText();
                const bool arrow = text.length() == 1;
                const bool destructive = text == "REMOVE" || text == "DISCARD";
                const juce::Colour ink = kHeadingText;
                const auto accent = destructive ? juce::Colour (kRemove) : juce::Colour (kAccentMatrix.base);
                g.setColour (lit ? accent.withAlpha (down ? 0.25f : 0.14f)
                                 : ink.withAlpha (enabled ? 0.065f : 0.024f));
                g.fillRoundedRectangle (bounds, 4.f);
                if (enabled && hasKeyboardFocus (true))
                {
                    g.setColour (accent);
                    g.drawRoundedRectangle (bounds, 4.f, 1.f);
                }
                g.setColour (ink.withAlpha (enabled || text == "REMOVING" ? 0.96f : 0.32f));
                if (arrow)
                {
                    const float x = bounds.getCentreX(), y = bounds.getCentreY();
                    const float dy = text[0] == 0x25b2 ? 1.65f : -1.65f;
                    juce::Path chevron;
                    chevron.startNewSubPath (x - 3.6f, y + dy);
                    chevron.lineTo (x, y - dy);
                    chevron.lineTo (x + 3.6f, y + dy);
                    g.strokePath (chevron, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                                juce::PathStrokeType::rounded));
                    return;
                }
                g.setFont (valueFont (11.f));
                g.drawText (text, getLocalBounds(), juce::Justification::centred, false);
            }
        };

        class ModuleCard : public juce::Component
        {
        public:
            ModuleCard (ErraSynthAudioProcessor& proc,
                        errasynth::UserModuleHost& host, int position, int chainSize, bool initialiseBases,
                        std::function<void (int)> onRemove,
                        std::function<void (int, int)> onNudge)
                : proc_ (proc),
                  host_ (host),
                  onRemove_ (std::move (onRemove)),
                  onNudge_ (std::move (onNudge)),
                  id_ (host.id()), initialiseBases_ (initialiseBases)
            {
                // Behind everything: the picture slot is the card's background
                // panel, and the header and the dials sit on top of it.
                addAndMakeVisible (art_);

                // The picture beside the dials, if this module ships one. Named
                // after the .wasm in the same folder, so the same rule that finds
                // the .json finds this - and a module without one is not a
                // special case, it is a slot that draws its dot field.
                art_.setArtFile (juce::File (juce::String (host_.sourcePath()))
                                     .withFileExtension ("png"));

                // ★ The card's own backdrop - a second, optional picture, and a
                //   different thing from the artwork above: <name>.back.png
                //   beside the .wasm, the same naming rule the sidecar .json
                //   already follows.
                //
                //   The slot is a picture *on* the card; the backdrop *is* the
                //   card.  A module that ships one does not get both - the slot
                //   stops drawing entirely, because two pictures stacked in the
                //   same rectangle is the one arrangement neither of them can be
                //   read in, and the frame the slot draws would be a border
                //   drawn around the backdrop it is already sitting inside of.
                //   The one thing that does change is *where the dials centre*:
                //   the slot is not drawn, so its width goes back to the dials
                //   rather than staying reserved as blank card (see resized()).
                //   Cells, dials and height are untouched (see kCellW /
                //   cardRows), so a backdrop is still a skin rather than a
                //   different module - it just stops being a skin with a hole
                //   in it.
                const juce::File backdropFile = juce::File (juce::String (host_.sourcePath()))
                                                    .withFileExtension ("back.png");
                if (backdropFile.existsAsFile())
                {
                    backdrop_ = juce::ImageFileFormat::loadFrom (backdropFile);
                    backdropName_ = backdropFile.getFileName();
                }

                art_.setVisible (! backdrop_.isValid());

                // ---- the header: a name, then the numbers --------------------
                //  It used to be one string - "ScaleLock   #0   17 params   (1 of
                //  1)" - in one weight and one colour: four facts of three
                //  different ranks, set as though they were one fact.  The name
                //  is the only one anybody reads twice, so it gets the header to
                //  itself, in the same bold kFontTitle the native panel titles
                //  use - which is the language this card was the one exception
                //  to (OSC / FILTER / ENV all head with a bold name and nothing
                //  else).  The rest is what you go looking for rather than what
                //  you scan, so it is small, grey, and on the far side of the
                //  row.
                const auto& info = host_.info();
                const juce::String name (info.name.empty() ? "user module" : info.name);

                title_.setText (name, juce::dontSendNotification);
                title_.setFont (osui::uifont::font (osui::metrics::kFontTitle, true));
                ostheme::skinColour (title_, juce::Label::textColourId, osui::kHeadingText);
                title_.setJustificationType (juce::Justification::centredLeft);
                title_.setTooltip (name
                                   + (chainSize > 1
                                          ? "\nposition " + juce::String (position + 1)
                                                + " of " + juce::String (chainSize)
                                          : juce::String())
                                   + "\n" + juce::String (host_.sourcePath()));
                addAndMakeVisible (title_);

                //  Only the chain position earns a place in the header now, and
                //  only when there is a chain to be a position in.
                //
                //  It used to read "#0  ·  19 params  ·  1/1": three numbers
                //  behind two dots, set as though they were one fact. They are
                //  not. "19 params" is true of every copy of a module and says
                //  nothing about what this copy does, and "#0" is an allocator's
                //  number - nothing on screen is spelled in it, so there is
                //  nothing to compare it against, and the card is already
                //  identified by the name above it and by hand on the grid. The
                //  position is the one that moves, and the one the user can act
                //  on: drag a card and the numbers follow. On a one-module rack
                //  it can only ever read 1 of 1 - a constant, and exactly the
                //  kind of thing a header should not be spending pixels on.
                juce::String meta;
                if (chainSize > 1)
                    meta << juce::String (position + 1) << "/" << juce::String (chainSize);

                meta_.setText (meta, juce::dontSendNotification);
                meta_.setFont (osui::valueFont (11.5f));
                ostheme::skinColour (meta_, juce::Label::textColourId, osui::kOffText);
                meta_.setJustificationType (juce::Justification::centred);
                addAndMakeVisible (meta_);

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
                    ostheme::skinColour (warning_, juce::Label::textColourId, osui::kWarning);
                    warning_.setJustificationType (juce::Justification::centredLeft);
                    warning_.setTooltip (text);   // the label truncates; the tooltip does not
                    addAndMakeVisible (warning_);
                    hasWarnings_ = true;
                }

                remove_.setButtonText (host_.isRemoveRequested() ? "REMOVING" : "REMOVE");
                remove_.setTooltip ("Remove " + name + " from the chain");
                if (host_.isRemoveRequested())
                {
                    setEnabled (false);
                    setAlpha (0.55f);
                }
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
                    b.setTooltip (delta < 0 ? "Move earlier in the chain" : "Move later in the chain");
                    b.onClick = [this, delta] { if (onNudge_) onNudge_ (id_, delta); };
                    addAndMakeVisible (b);
                };
                makeArrow (up_,   "\xe2\x96\xb2", -1, position > 0);
                makeArrow (down_, "\xe2\x96\xbc", +1, position + 1 < chainSize);

                // ★ bypass is a switch, not a dial - and on every module that
                //   ships one it used to be the FIRST dial, which also made it
                //   the first modulation slot (user_mod_<k>_param_1).  A
                //   modulator dropped there bypasses the module the moment it
                //   moves, which is never what that gesture meant.  It comes out
                //   of the grid and goes to the header, where a two-state
                //   parameter belongs, and the grid is left as eight dials.
                // Resolve once: allocation, meter ownership and layout must all
                // see the same sidecar, even during a disk refresh.
                const auto layout = readLayout();
                bypassParam_ = tide_ ? -1 : findBypassParameter();

                //  ★ 必须在建旋钮**之前**：sidecar 里声明成琴键的参数不能再占一个
                //    旋钮格位，否则同一批参数会以两种样子同时出现在卡片上。
                preScanWidgets (layout);

                if (bypassParam_ >= 0)
                {
                    const auto& bp = host_.parameterInfo (bypassParam_);
                    bypass_ = std::make_unique<ModulePower> (name);
                    bypass_->onClick = [this, bp]
                    {
                        const bool on = bypass_->getToggleState();
                        const float v = on ? bp.min : bp.max;

                        host_.setParameter (bypassParam_, v);
                        proc_.setControlValue (userModSlotName (host_.slot(), bypassParam_),
                                               (vital::mono_float) bp.toNormalized (v));
                    };
                    bypass_->setToggleState (host_.pendingValue (bypassParam_) < 0.5f,
                                             juce::dontSendNotification);
                    addChildComponent (*bypass_);
                    bypass_->setVisible (! host_.isRemoveRequested());

                }

                // One rotary per Faust UI parameter.  The dial itself is left at
                // the LookAndFeel's colours; this page has no accent of its own
                // and inventing one would imply a category the module does not
                // have.  The accent passed in is only ever drawn as the drop
                // ring, so it says "modulation", which is true of every dial
                // here, rather than "category", which is true of none.
                for (int i = 0; i < host_.numParameters(); ++i)
                {
                    if (i == bypassParam_)
                        continue;   // it is in the header now, above

                    if (isWidgetParam (i))
                        continue;   // 画成琴键 / 范围轴了，见 PianoKeys、RangeAxis

                    const auto& p = host_.parameterInfo (i);

                    auto knob = std::make_unique<SlotKnob> (proc_, userModSlotName (host_.slot(), i),
                                                            osui::kAccentMatrix.base,
                                                            osui::kAccentMatrix.tip);
                    configureSlotKnob (*knob, i);

                    addAndMakeVisible (*knob);
                    knobs_.push_back (std::move (knob));

                    // Which parameter this cell drives.  Not the same as the
                    // cell's own index any more: bypass was taken out above, so
                    // every cell after it is one parameter further along.  Both
                    // the readback and the "pull it back when the connection
                    // goes" code below go through this, which is why it exists
                    // rather than being recomputed at each use.
                    cellParams_.push_back (i);

                    auto caption = std::make_unique<juce::Label>();
                    caption->setText (juce::String (p.label.empty() ? p.address : p.label), juce::dontSendNotification);
                    caption->setFont (osui::labelFont (11.5f));
                    //  Recorded, not set. This card is rebuilt whenever the user
                    //  picks a module, and a raw setColour freezes the caption at
                    //  the skin that was loaded when the card was built - which
                    //  is why the whole knob row went dim on a live NeuLight ->
                    //  stock switch (2 402 px on MODULES, every one of them a
                    //  caption glyph under a knob that had already re-coloured
                    //  correctly).
                    ostheme::skinColour (*caption, juce::Label::textColourId,
                                         osui::kBodyText, 0.8f);
                    caption->setJustificationType (juce::Justification::centred);
                    addAndMakeVisible (*caption);
                    captions_.push_back (std::move (caption));
                }

                // One flag per parameter: whether its slot had a modulation
                // connection as of the last timer tick.  See syncFromEngine().
                slotWasConnected_.assign (knobs_.size(), false);

                // ---- the module's own bargraphs ----
                //  One per meter the module declares, whether or not the layout
                //  places it: the band at the bottom is the default, and a
                //  sidecar that names a meter only moves it.  Built here rather
                //  than in loadCanvasLayout() because a module with meters and
                //  no sidecar must still show them - otherwise adding a
                //  `vbargraph` to a .dsp would change nothing on screen, which
                //  is exactly the surprise this feature exists to remove.
                //
                //  ★★ 2026-11-21（用户看截图："这个不需要" —— 卡片底部一根
                //    PHASE 读数条）。这条表头是**给窗用的**，不是给人读的：
                //    duck 窗拿它把实测波形摊到横轴上，那个数已经变成图上的
                //    一条线了，再在卡上摆一根 0..1 的条是同一件事说两遍。
                //    所以 sidecar 里 `viz` 条目写了 `"reads": "phase"` 以后，
                //    这条表头就不再有自己的控件（槽位留 nullptr，下标仍等于
                //    表头序号 —— sidecar 按名字摆位的映射一位不动）。
                {
                    const int meterCount = (int) host_.meters().size();
                    const auto taken = vizMeterNames (layout);

                    meterWidgets_.reserve ((size_t) meterCount);
                    for (int i = 0; i < meterCount; ++i)
                    {
                        const auto& m = host_.meters()[(size_t) i];

                        if (tide_ || taken.contains (juce::String (m.label))
                            || taken.contains (juce::String (m.address)))
                        {
                            meterWidgets_.push_back (nullptr);
                            continue;
                        }

                        auto w = std::make_unique<MeterWidget> (host_, i);
                        addAndMakeVisible (*w);
                        meterWidgets_.push_back (std::move (w));
                    }
                    //  One slot per meter, empty until a sidecar fills it in.
                    //  Assigning rather than push_back keeps the vector indexed
                    //  by meter number, which is how the sidecar names them.
                    canvasMeterRects_.assign ((size_t) meterCount, {});
                }

                // Last, and only when the module ships one: a canvas maps
                // parameter names to cells, so every cell has to exist first.
                // No `<name>.ui.json` = this returns immediately and the card
                // is the card it was built as.
                loadCanvasLayout (layout);
            }

            // ---- the frame --------------------------------------------------------
            //
            //  Where a dial sits is a property of the module, not of how many
            //  dials it happens to have: cell 0 is the top-left corner of every
            //  card, cell 4 is the fifth column, and a module with five
            //  parameters leaves the cells past its own count empty rather than
            //  stretching its five dials across the whole width.  That is what
            //  makes two modules readable against each other, and what makes
            //  "the third dial" a place a modulator can be aimed at without
            //  counting.
            //
            //  Eight to a row is not a taste either: the engine gives a chain
            //  position eight modulation slots (user_mod_<k>_param_1..8, from
            //  D:/vital/src/common/synth_parameters.cpp), so eight cells in one
            //  row is the shape of the contract, drawn as it is held.  A ninth
            //  parameter would be a dial that turns and can never be modulated,
            //  which is why there is no ninth cell rather than no room for one.
            void resized() override
            {
                auto area = getLocalBounds().reduced (osui::metrics::kPageEdgeX,
                                                      tide_ ? kPanelInset : osui::metrics::kPageEdgeY);

                auto header = area.removeFromTop (kHeaderH);
                remove_.setBounds (header.removeFromRight (72).reduced (0, 1));
                header.removeFromRight (osui::metrics::kGap);
                down_.setBounds (header.removeFromRight (24).reduced (0, 1));
                header.removeFromRight (osui::metrics::kGapHair);
                up_.setBounds (header.removeFromRight (24).reduced (0, 1));

                if (bypass_ != nullptr)
                {
                    header.removeFromRight (osui::metrics::kGapRow);
                    bypass_->setBounds (header.removeFromRight (52));
                }

                if (meta_.getText().isNotEmpty())
                    meta_.setBounds (header.removeFromLeft (40));

                title_.setBounds (header);

                if (hasWarnings_)
                {
                    area.removeFromBottom (kWarnGap);
                    warning_.setBounds (area.removeFromBottom (kWarnH));
                }

                area.removeFromTop (tide_ ? kPanelInset : kHeaderGap);

                // ★ The meter band comes off the bottom of the content area
                //   *before* anything else is laid out, so the dials and the
                //   canvas share one coordinate system either way: with the
                //   band present it is "the content area above the band", with
                //   it absent it is the whole content area.  Zero rows whenever
                //   the sidecar placed every meter itself - which is why a
                //   canvas that does declare its meters lays out exactly as it
                //   did before this existed.
                juce::Rectangle<int> meterBand;
                if (const int br = meterBandRows(); br > 0)
                    meterBand = area.removeFromBottom (br * kCellH).reduced (kCellPad, 3);

                // The dials sit in the middle of the full grid rather than hard
                // against its left edge, so a two-dial module reads as a
                // complete face with room either side instead of as a card that
                // ran out of dials.  A module with all eight fills the grid and
                // this offset is zero - which is the case that must not move,
                // and does not.
                const int cells   = (int) cellParams_.size();
                const int gridW   = kGridCols * kCellW;
                const int usedW   = juce::jmin (kGridCols, juce::jmax (1, cells)) * kCellW;
                // ★ The dials centre in the width the card actually has, and on a
                //   card with a backdrop that is the whole card: the slot is not
                //   drawn then (see the constructor — a backdrop is the card, not
                //   a picture on it), so keeping its 334px reserved left a third
                //   of a 1032px card holding picture and nothing to look at
                //   (measured 10-16: dials ended at 638, `slot off` past 690).
                //   A card that does draw its slot is unchanged - fixed 672 grid,
                //   dials centred inside it, picture taking the remainder.
                //   `jmax(usedW, …)` only guards the degenerate 0x0 first
                //   layout, so the offset can never go negative.
                const int cellAreaW = juce::jmax (usedW, art_.isVisible() ? gridW
                                                                         : area.getWidth());
                const int gridX   = area.getX() + (cellAreaW - usedW) / 2;
                // Vertically too: a one-row module sits in the middle of the two
                // rows' worth of height the card keeps for its picture, rather
                // than at the top with a hole underneath it.
                //
                // A canvas overrides that two-row floor, so the fallback cell
                // this centres has to be measured against the height the card
                // actually has - otherwise a rows:1 canvas that declares only
                // some of its dials pushes the rest below the card's bottom
                // edge, where they are clipped and look like missing dials.
                // spare is floored at zero for the opposite case (rows fewer
                // than the dial count needs): a fallback cell may then sit
                // partly outside, but centring cannot push it further out.
                const int spare = juce::jmax (0, (canvasActive_ ? canvasRows_ : cardRows()) - gridRows());
                const int gridY   = area.getY() + spare * kCellH / 2;

                // A module with a `<name>.ui.json` places its own dials.  The
                // grid above is what everything without one uses, and it is
                // unchanged to the pixel.
                if (canvasActive_)
                {
                    rebuildCanvasCells (area);
                    if (tide_)
                        tide_->setBounds (canvasRectOf (area, tideRect_));

                    //  Pictures take their rectangles from the same conversion
                    //  the dials use, so a logo declared at 0.67..1.00 lines up
                    //  with a dial declared at the same fractions.
                    const auto count = juce::jmin (canvasImages_.size(),
                                                   canvasImageRects_.size());
                    for (size_t i = 0; i < count; ++i)
                        canvasImages_[i]->setBounds (canvasRectOf (area, canvasImageRects_[i]));

                    //  Blocks follow the same fraction -> pixel conversion, so a
                    //  block and the dial it belongs to line up at any width.
                    const auto vizCount = juce::jmin (canvasViz_.size(),
                                                      canvasVizRects_.size());
                    for (size_t i = 0; i < vizCount; ++i)
                        canvasViz_[i]->setBounds (canvasRectOf (area, canvasVizRects_[i]));

                    //  档位按钮行走同一套换算，所以点选行和它上面那块窗在
                    //  任何卡宽下都左右对齐。
                    const auto chipCount = juce::jmin (canvasChips_.size(),
                                                       canvasChipRects_.size());
                    for (size_t i = 0; i < chipCount; ++i)
                        canvasChips_[i]->setBounds (canvasRectOf (area, canvasChipRects_[i]));

                    //  钢琴键和图片同一套分数 → 像素转换，所以两者在任何窗口宽度下
                    //  都对齐。它不在 canvasCells_ 里：那不是旋钮格位。
                    if (keys_ != nullptr)
                        keys_->setBounds (canvasRectOf (area, keysRect_));

                    if (range_ != nullptr)
                        range_->setBounds (canvasRectOf (area, rangeRect_));

                    //  谱窗下面那行旋钮（sidecar 的 `knobs`）。
                    layoutCanvasSlotKnobs (area);

                    //  ---- 谱窗 + 那行旋钮 = 一块板 ---------------------------
                    //  ★ 2026-11-11（用户："五个旋钮和那个图像能不能做成更一体
                    //    的啊"）：这两块原来各画各的 —— 谱窗一个圆角凹槽、旋钮
                    //    行直接坐在卡片底色上，中间隔 4 px 卡片色，读起来是
                    //    "一个显示窗"加"一排控件"。合并成一块之后它们共用一层
                    //    底色和一圈圆角，旋钮就在窗里。
                    //
                    //    板由卡片画（paintCanvasPanel），因为要跨越两个子组件；
                    //    谱窗因此把自己的那层填色关掉（RangeAxis::ownPlate_）。
                    canvasEqPanel_ = {};

                    if (range_ != nullptr)
                    {
                        if (! canvasSlotKnobs_.empty())
                        {
                            auto pr = canvasRectOf (area, canvasSlotKnobRect_);
                            pr = pr.getUnion (range_->getBounds());

                            //  横向只放 4 px：右边 depth 就在 8 px 外，多一点
                            //  两块就亲在一起了。
                            //
                            //  ★ 2026-11-12 晚（用户："这两个要上下平齐的，
                            //    就是钢琴块和频率范围的"）：纵向那 5 px 现在是 0。
                            //    它原来是给读数行和旋钮名字留的呼吸，代价是板比
                            //    左边琴键各冒出去 5 px —— 顶边高 5、底边低 5，
                            //    两块并排读起来就是"一个高一个矮"。
                            //    侧车那边已经把 `range` 的 y 提到与琴键同顶、
                            //    `knobs` 的高度解到"恰好够到琴键底"（126 + 61 =
                            //    18 + 169），所以这里不再外扩：板就是那一圈的
                            //    并集，和琴键块同顶同底。
                            //    横向 4 px 保留 —— 那是左右两侧的收边，与对齐无关。
                            canvasEqPanel_ = pr.expanded (4, 0).toFloat();
                        }

                        range_->ownPlate_ = canvasEqPanel_.isEmpty();
                    }
                }

                for (int c = 0; c < cells; ++c)
                {
                    auto cell = juce::Rectangle<int> (gridX + (c % kGridCols) * kCellW,
                                                      gridY + (c / kGridCols) * kCellH,
                                                      kCellW, kCellH);

                    // A canvas rect wins where it exists.  A cell the sidecar
                    // does not mention keeps its grid position, so a module may
                    // declare two dials out of five and still lay out - it just
                    // reads as "two moved, three did not", which is a typo the
                    // author can see rather than a card that half-loads.
                    if (canvasActive_ && c < (int) canvasCells_.size()
                        && ! canvasCells_[(size_t) c].isEmpty())
                        cell = canvasCells_[(size_t) c];

                    // The dial takes the cell less its caption line.  The
                    // caption keeps the full cell width, so a long parameter
                    // name still centres under the dial it belongs to - and it
                    // keeps kCaptionH whatever the cell's height is, because a
                    // canvas may hand a dial a taller cell and the name must
                    // not grow with it.
                    // Avoid turning wide blank margins into modulation targets.
                    if (tide_ && cell.getWidth() > cell.getHeight() + 24)
                        cell = cell.withSizeKeepingCentre (cell.getHeight() + 24, cell.getHeight());
                    const int capH = juce::jmin (kCaptionH, juce::jmax (0, cell.getHeight() - 8));
                    knobs_[(size_t) c]->setBounds (cell.removeFromTop (cell.getHeight() - capH)
                                                       .reduced (kCellPad, tide_ ? 1 : 2));
                    captions_[(size_t) c]->setBounds (cell);
                }

                // The artwork slot starts where the full grid ends, never where
                // the last dial happened to end - so the picture lines up down
                // the page even when the modules above it have different
                // parameter counts.  Its width is the remainder: the card is
                // as wide as the page, and the grid and the gap are fixed, so
                // whatever width the window has past the dials is what the
                // picture gets (338 of 1036 at the default window - it used to
                // be capped at 260 and the rest of the page went unused).
                // The 0 is for the degenerate first layout (the page is a tab
                // and is resized at 0x0 once), where there is no width to
                // divide.
                const int artX = area.getX() + gridW + kArtGap;
                art_.setBounds (juce::Rectangle<int> (artX, area.getY(),
                                                      juce::jmax (0, area.getRight() - artX),
                                                      area.getHeight()));

                placeMeters (area, meterBand);
            }

            //  Meters: the ones the sidecar placed go exactly where it said, the
            //  rest share one band row, one column each.  Both paths end in
            //  setBounds on the same component, so a meter moved by editing the
            //  sidecar and a meter left on the band are the same widget with a
            //  different rectangle - there is no second implementation to keep
            //  in step.
            //
            //  ★ The band is divided by the count rather than by a fixed number
            //    of columns: nine meters are nine columns of ~114px, not five
            //    rows of two.  Height stays kCellH for any count (see
            //    meterBandRows()), and a narrow column is the meter's problem to
            //    draw well, not the card's to grow for.
            void placeMeters (juce::Rectangle<int> contentArea, juce::Rectangle<int> band)
            {
                if (meterWidgets_.empty())
                    return;

                //  ★ 被 viz 接管的表头没有控件（槽位是 nullptr）—— 先剔掉，
                //    后面所有 setBounds / setVisible 只碰活着的那些。
                std::vector<int> live;
                for (size_t i = 0; i < meterWidgets_.size(); ++i)
                    if (meterWidgets_[i] != nullptr)
                        live.push_back ((int) i);

                if (live.empty())
                    return;

                auto isPlaced = [this] (size_t i)
                {
                    //  No sidecar at all leaves every slot empty, so this needs
                    //  no `canvasActive_` guard - "empty" already means "not
                    //  placed", on every card.
                    return i < canvasMeterRects_.size() && ! canvasMeterRects_[i].isEmpty();
                };

                std::vector<int> onBand;
                for (int i : live)
                {
                    if (isPlaced ((size_t) i))
                    {
                        meterWidgets_[(size_t) i]->setVisible (true);
                        meterWidgets_[(size_t) i]->setBounds (
                            canvasRectOf (contentArea, canvasMeterRects_[(size_t) i]));
                    }
                    else
                    {
                        onBand.push_back (i);
                    }
                }

                if (band.isEmpty() || onBand.empty())
                {
                    for (int i : onBand)
                        meterWidgets_[(size_t) i]->setVisible (false);
                    return;
                }

                const int cols = juce::jmax (1, (int) onBand.size());
                const int cellW = band.getWidth() / cols;

                for (int k = 0; k < (int) onBand.size(); ++k)
                {
                    auto cell = juce::Rectangle<int> (band.getX() + k * cellW,
                                                      band.getY(),
                                                      cellW, band.getHeight())
                                    .reduced (3, 2);
                    meterWidgets_[(size_t) onBand[(size_t) k]]->setVisible (true);
                    meterWidgets_[(size_t) onBand[(size_t) k]]->setBounds (cell);
                }
            }

            //  The module's own picture, over whatever fill the card drew first -
            //  that fill is the backdrop's backing, so the rounded corners and the
            //  1px frame always have something opaque to sit on and a card is never
            //  a picture bleeding into the page.  Clipped to the same rounded
            //  rectangle the frame draws, or the picture puts four square corners
            //  back on a card that has none.
            //
            //  The scrim is not decoration.  Eight dials, eight captions, the
            //  module's name and its REMOVE button are drawn on top of this, in a
            //  palette chosen against kWidgetBg - put a photograph behind them
            //  unchanged and the contrast is whatever the picture happens to be,
            //  which on a light one is nothing.  kScrim is the page colour laid
            //  over the picture at the strength where a photograph still reads as
            //  a photograph and a 9.5px caption still reads as text.  Both halves
            //  of that are requirements, so the number is a compromise rather than
            //  a taste.
            //
            //  Two call sites, one rule, and `corner` is the whole reason this
            //  takes a parameter: a neumorphic card resolves a larger radius than
            //  the flat 5px, and a picture clipped to the flat one leaves four
            //  square corners showing outside the frame the card actually draws.
            void paintBackdrop (juce::Graphics& g, juce::Rectangle<float> r,
                                float corner) const
            {
                if (! backdrop_.isValid())
                    return;

                juce::Path clip;
                clip.addRoundedRectangle (r, corner);

                juce::Graphics::ScopedSaveState save (g);
                g.reduceClipRegion (clip);
                ArtSlot::drawCover (g, backdrop_, r);

                g.setColour (osui::kPageBg.withAlpha (kScrim));
                g.fillRect (r);
            }

            //  谱窗和它下面那行旋钮的公用底板。一块圆角矩形，颜色 = 谱窗原来那层
            //  （kPlotBg 再压 12%），于是"窗"长到了旋钮上，而不是旋钮贴在窗外面。
            //
            //  ★ 只画一次，在 paint() 里、所有子组件之下；子组件自己不透明，所以
            //    板只需要管到自己那一层。矩形空 = 这个模块没有可合并的两块（比如
            //    只有谱窗、没有 `knobs`），那就什么都不画，旧样子不变。
            void paintCanvasPanel (juce::Graphics& g) const
            {
                if (canvasEqPanel_.isEmpty())
                    return;

                juce::Path p;
                p.addRoundedRectangle (canvasEqPanel_, 6.0f);

                g.setColour (juce::Colour (osui::kPlotBg));
                g.fillPath (p);
                g.setColour (juce::Colour (osui::kBodyText).withAlpha (0.13f));
                g.strokePath (p, juce::PathStrokeType (1.0f));
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
                auto r = getLocalBounds().toFloat().reduced (0.5f);

                // Two states, one shape. A draining card keeps the old outline
                // because the outline is the only thing that can say "this one is
                // on its way out" without also reading as a different kind of
                // card - a danger-tinted fill would compete with the raise, which
                // is what every card has.
                if (neu::on())
                {
                    // One corner for the raise, the backdrop and the frame: a
                    // picture must not round the card differently from the shape
                    // under it.
                    const float corner = neu::resolveCorner (5.0f, r);

                    neu::raised (g, r, 5.0f, osui::kWidgetBg, 0.85f);

                    // Over the raise's own fill, and it costs the raise nothing:
                    // both halves of its shading fall *outside* this rectangle,
                    // so a card with a picture is still the same raised shape as
                    // a card without one, which is what keeps a row of cards
                    // reading as a row.
                    paintBackdrop (g, r, corner);
                    paintCanvasPanel (g);

                    if (! isEnabled())
                    {
                        g.setColour (osui::kRemove);
                        g.drawRoundedRectangle (r, corner, 1.0f);
                    }
                    return;
                }

                g.setColour (osui::kWidgetBg);
                g.fillRoundedRectangle (r, 5.0f);

                // ★ The backdrop, under everything the card owns and over the
                //   plain fill above.  The same call the neumorphic branch makes,
                //   so the two skins cannot come to disagree about what a card's
                //   picture is - see paintBackdrop() for the scrim's argument.
                paintBackdrop (g, r, 5.0f);
                paintCanvasPanel (g);

                // A removed module is still draining its fade, so say so rather
                // than leaving a card that looks live but is silent.
                g.setColour (! isEnabled() ? osui::kRemove
                                                       : osui::kBody.withAlpha (0.35f));
                g.drawRoundedRectangle (r, 5.0f, 1.0f);
            }

            //  一颗槽旋钮怎么接上模块：范围、初始值、双击复位、工具提示，以及
            //  改值时**同时**写模块参数和槽基值。
            //
            //  ★ 最后那一句是"能挂调制"和"挂了就废"之间的分界线：槽里存的是
            //    基值，模块拿到的是 base + sum（UserModuleRack::pushSlotValues）。
            //    只写模块不写槽，挂上 LFO 之后下一次推值就把旋钮拽回旧位置。
            //    谱窗那条路为漏这一句付过一次代价（见 RangeAxis::seedBases 的
            //    注释），所以这里由**一个函数**负责，别处只调用、不复制。
            void configureSlotKnob (SlotKnob& knob, int param)
            {
                const auto& p = host_.parameterInfo (param);
                const std::string slotName = userModSlotName (host_.slot(), param);

                knob.setRange ((double) p.min, (double) p.max,
                               (double) juce::jmax (1e-6f, p.step));
                knob.setValue ((double) host_.pendingValue (param), juce::dontSendNotification);
                knob.bindEntry (p, [this, param] (float v) { writeModuleParam (proc_, host_, param, v); });
                //  Same as the bypass switch above: no slot name.  A number
                //  that no longer matches the card's position is noise, and the
                //  user never typed it anywhere.
                knob.setTooltip (juce::String (p.label.empty() ? p.address : p.label)
                                     + "   [" + juce::String (p.min, 3) + " .. "
                                     + juce::String (p.max, 3) + "]"
                                     + "   -   drag a modulator onto it");

                knob.onValueChange = [this, param, slotName, info = p, ptr = &knob]
                {
                    const float value = (float) ptr->getValue();
                    host_.setParameter (param, value);

                    //  The slot's BASE is the knob's position, not the other way
                    //  round: without this a drop would modulate from 0 and throw
                    //  the dial's setting away the moment a source landed on it.
                    //  The slot is a 0..1 parameter (synth_parameters.cpp), so the
                    //  normalised value is what setControlValue wants.
                    proc_.setControlValue (slotName,
                                           (vital::mono_float) info.toNormalized (value));
                };

                if (initialiseBases_)
                    seedModuleBase (proc_, host_, param);
            }

            // The editor lights every reachable drop target for the duration of a
            // drag - that is how a user sees where a source can land before
            // letting go.  It reaches these dials the same way it reaches the
            // native ones, one level down: card by card.
            void setDropHintVisible (bool on)
            {
                const auto light = [on] (juce::Component& c)
                {
                    if (auto* target = dynamic_cast<moddrag::ModDropTarget*> (&c))
                    {
                        if (on)
                            target->beginDragHint();
                        else
                            target->endDragHint();
                    }
                };

                for (auto& k : knobs_)
                    light (*k);

                //  谱窗下面那行也是落点，而且现在**只有**它是 —— 不亮就等于
                //  "这一页没有地方能落"。
                for (auto& k : canvasSlotKnobs_)
                    light (*k);
            }

            // Called on the page's timer.  dontSendNotification, or every tick
            // would look like the user turning a knob.
            void syncFromEngine()
            {
                dumpDestsOnce();

                //  钢琴键和旋钮同一条刷新通路（卡片的 12 Hz timer）：工程载入、
                //  撤销、以及别的界面改了参数，都会让点亮的键跟着走。
                if (keys_ != nullptr)
                    keys_->syncFromEngine ();

                //  范围轴也一样。它自己带 lo / hi 两个数，所以拖线、宿主改参、
                //  工程恢复三条路都会落到同一个 repaint 上。
                //  ★ 但**顺序**现在有要求：它读的是 slotValueOf()，而那张
                //    driven 表是下面旋钮循环写出来的。放在旋钮之前就等于永远
                //    晚一拍 —— 关掉调制时肉眼看得见的那一帧"图还停在原地"。
                //    所以它挪到两个旋钮循环之后（见下面），这里不再调用。

                // The header switch is fed the way the dials are - from the
                // module, not from the engine - so a bypass restored with a
                // project reads as on before anyone touches it.
                if (bypass_ != nullptr)
                    bypass_->setToggleState (host_.pendingValue (bypassParam_) < 0.5f,
                                             juce::dontSendNotification);

                // What each dial draws a band from.  Read before the values are
                // synced below, so the bands and the numbers they are measured
                // against come from the same tick.
                for (auto& k : knobs_)
                    if (auto* slot = dynamic_cast<SlotKnob*> (k.get()))
                        slot->refreshConnections();
                for (auto& knob : canvasSlotKnobs_)
                    knob->refreshConnections();

                // ★★ 每个旋钮这一拍显示什么、要不要把 base 推回模块。
                //
                //   两件事叠在一起，缺一个就会出现"旋钮停在某个值上回不去"：
                //
                //   ① 槽里的数是从引擎的 mono 调制求和缓冲读的。**没有声部在跑的
                //      时候那张缓冲不重算**，读到的是最后一个音释放那一瞬的残值 ——
                //      PluginProcessor.cpp 的 drivenControlValue() 为同一件事写过
                //      注释（实测 distortion_drive 在最后一个音释放 8 秒后仍读
                //      32.77）。Vital 自己的编辑器遇到这个条件时回落到旋钮自己存的
                //      值，这里照抄同一条规则。
                //   ② 一条连接被 **bypass** 之后仍然挂在调制表上，于是
                //      SynthModule::updateAllModulationSwitches() 的
                //      `connectedInputs() > 1` 依然成立、开关仍然是 1，
                //      UserModuleRack 就一直认为这个槽"被调制着"，每块把冻结的求和
                //      值再写一次。先前这里用的是 getNumModulations() > 0 —— 它数的
                //      正是"挂在表上的连接数"，旁路的那条也占一个 —— 所以旁路之后
                //      这条回落路径从来没执行过。
                //      实测（装机版，22:57 构建）：挂 LFO 指针动 32 px，旁路后
                //      0 px 不动，断开后才动 32 px 回到原位。
                const bool voices = proc_.voicesActive();

                for (int i = 0; i < (int) knobs_.size(); ++i)
                {
                    if (auto* slot = dynamic_cast<SlotKnob*> (knobs_[(size_t) i].get()))
                        slotWasConnected_[(size_t) i] =
                            tickSlotKnob (*slot, paramOfCell (i), voices,
                                          slotWasConnected_[(size_t) i]);
                }

                //  谱窗下面那行走**同一条**路（同一个函数、同一个 voices）。
                //  这一行是这一轮新加的落点，漏掉它等于漏掉落点。
                for (int i = 0; i < (int) canvasSlotKnobs_.size(); ++i)
                    canvasSlotDriven_[(size_t) i] =
                        tickSlotKnob (*canvasSlotKnobs_[(size_t) i],
                                      canvasSlotParams_[(size_t) i], voices,
                                      canvasSlotDriven_[(size_t) i]);

                //  范围轴（琴键、EQ 曲线）在**旋钮之后**同步：它读 slotValueOf()，
                //  而 driven 表是上面两个循环刚写好的。顺序反了就是"旋钮回了、
                //  图晚 80 ms 才回"，正是用户报的那一帧。
                if (range_ != nullptr)
                    range_->syncFromEngine ();

                // The meters, on the same tick as the dials: a level that
                // updates at a different rate from the knob it sits beside
                // reads as lag, even when both are correct.
                for (auto& m : meterWidgets_)
                    if (m != nullptr && m->isVisible())
                        m->sync();

                // The live blocks read the same pendingValue() the dials above
                // were just given, on the same tick - a block that lagged its own
                // dial by one tick would look like a knob that does not work.
                for (auto& v : canvasViz_)
                    if (v->isVisible())
                        v->sync();

                //  档位行同理：它在别处被写（DAW 自动化、另一张卡的同一个
                //  参数、chips 自己的点击），所以高亮必须从参数读，不能靠
                //  "点了才亮"。
                for (auto& c : canvasChips_)
                    if (c->isVisible())
                        c->sync();
            }

            //  ★★ 一颗槽旋钮这一拍显示什么、要不要把 base 推回模块。
            //
            //   两件事叠在一起，缺一个就会出现"旋钮停在某个值上回不去"：
            //
            //   ① 槽里的数是从引擎的 mono 调制求和缓冲读的。**没有声部在跑的
            //      时候那张缓冲不重算**，读到的是最后一个音释放那一瞬的残值 ——
            //      PluginProcessor.cpp 的 drivenControlValue() 为同一件事写过
            //      注释（实测 distortion_drive 在最后一个音释放 8 秒后仍读
            //      32.77）。Vital 自己的编辑器遇到这个条件时回落到旋钮自己存的
            //      值，这里照抄同一条规则。
            //   ② 一条连接被 **bypass** 之后仍然挂在调制表上，于是
            //      SynthModule::updateAllModulationSwitches() 的
            //      `connectedInputs() > 1` 依然成立、开关仍然是 1，
            //      UserModuleRack 就一直认为这个槽"被调制着"，每块把冻结的求和
            //      值再写一次。先前这里用的是 getNumModulations() > 0 —— 它数的
            //      正是"挂在表上的连接数"，旁路的那条也占一个 —— 所以旁路之后
            //      这条回落路径从来没执行过。
            //      实测（装机版，22:57 构建）：挂 LFO 指针动 32 px，旁路后
            //      0 px 不动，断开后才动 32 px 回到原位。
            //
            //  ★ 抽成一个函数而不是在两处各写一遍：格位旋钮和谱窗下面那行
            //    走的是同一个引擎槽，差一个字就会出现"上面那颗回得去、下面
            //    这颗回不来"这种极难查的错。
            //  ★ 返回"这一拍它是不是真的被推着"，由调用方存进自己的下降沿表。
            //    不用 bool& 出参：调用方存在 std::vector<bool> 里，`operator[]`
            //    返回的是代理对象，绑不到 bool& 上（这里已经编译错过一次）。
            bool tickSlotKnob (SlotKnob& slot, int param, bool voices, bool wasDriven)
            {
                const bool  driven = voices && slot.hasActiveModulation();
                const float base   = slot.baseValue();

                slot.syncFromEngine (driven ? host_.pendingValue (param) : base);

                //  下降沿（调制真的不再起作用了）把 base 推回模块一次。
                //  ★ 推 base 而不是旋钮此刻显示的数：后者正是被冻结的那一个，
                //    把它写回去等于把要撤销的东西再确认一遍。
                if (wasDriven && ! driven)
                    host_.setParameter (param, base);

                return driven;
            }

            //  ★★ 一个参数这一拍"该显示什么"—— 谱窗和槽旋钮共用的唯一答案。
            //
            //  2026-11-11（用户："lfo 停下来旋钮回初始值，图没回"）：旋钮那条
            //  路早就按"真的被推着 ? 引擎实时值 : 槽基值"在走了，谱窗却直接读
            //  host_.pendingValue()。而模块参数是每块被 pushSlotValues 写成
            //  base + sum 的那个数 —— 求和缓冲一旦冻结（没有声部、或调制器被
            //  关掉），它就把冻结值一遍遍写回去，谱窗于是停在 LFO 死掉的地方。
            //
            //  现在两边问同一个函数，就没有"一边回一边不回"的空间了。判据用
            //  的是这一拍 tickSlotKnob 刚算出来的 driven 表，所以旋钮和图永远
            //  说的是同一个时刻的话。
            //
            //  没有槽旋钮的参数（老 sidecar 只声明了 range，或者第 9 个往后
            //  没有引擎槽的参数）只能读模块值 —— 那和改动前一样，不是退步。
            float slotValueOf (int param) const
            {
                const auto n = juce::jmin (canvasSlotParams_.size(),
                                           juce::jmin (canvasSlotKnobs_.size(),
                                                       canvasSlotDriven_.size()));

                for (size_t i = 0; i < n; ++i)
                    if (canvasSlotParams_[i] == param)
                        return canvasSlotDriven_[i]
                                   ? host_.pendingValue (param)
                                   : canvasSlotKnobs_[i]->baseValue();

                return host_.pendingValue (param);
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

                //  ★ 诊断：把窗口的屏幕矩形与显示器缩放写进 trace。
                //    下面那些 "screen" 数字是 JUCE 的坐标，而自动化脚本用
                //    SetCursorPos 走的是物理像素，两者差一个缩放。写一行下来，
                //    脚本就不必去猜"这次是 1.0 还是 1.5"（实测同一天里出现过
                //    两种，取决于窗口显示时 JUCE 对 DPI 的识别时机）。
                if (auto* top = getTopLevelComponent())
                {
                    const auto sr = top->getScreenBounds();
                    const auto* disp = juce::Desktop::getInstance().getDisplays()
                                           .getDisplayForRect (sr);
                    moddrag::trace ("window      screen " + sr.toString()
                                    + "  scale " + juce::String (disp != nullptr ? disp->scale
                                                                                : -1.0f, 3));
                }
                for (auto& k : knobs_)
                    if (auto* target = dynamic_cast<moddrag::ModDropTarget*> (k.get()))
                        if (target->acceptsDrop())
                            moddrag::trace ("dest        "
                                            + juce::String (target->destination())
                                            + "  screen " + k->getScreenBounds().toString());

                //  谱窗下面那行现在是**唯一**的落点，测试靠这段矩形找它。
                for (auto& k : canvasSlotKnobs_)
                    if (auto* target = dynamic_cast<moddrag::ModDropTarget*> (k.get()))
                        if (target->acceptsDrop())
                            moddrag::trace ("dest        "
                                            + juce::String (target->destination())
                                            + "  screen " + k->getScreenBounds().toString());
            }

            // Where this card's parts actually landed, once, into the drag
            // trace.  The caption is the last thing in a cell, so a card whose
            // height and a cell's height disagree shows up here as a caption
            // whose bottom is past the card's - before anyone crops a
            // screenshot to look for it.
            void traceLayout()
            {
                if (tracedLayout_ || ! moddrag::traceEnabled() || getWidth() < 100)
                    return;

                tracedLayout_ = true;
                const juce::String tag = title_.getText().upToFirstOccurrenceOf (" ", false, false);

                moddrag::trace ("card        " + tag
                                + "  bounds " + getLocalBounds().toString()
                                + "  wantH " + juce::String (getCardHeight())
                                + "  cells " + juce::String (cellCount())
                                + "  rows " + juce::String (gridRows()));

                for (size_t i = 0; i < captions_.size(); ++i)
                    moddrag::trace ("cardcap     " + tag + "  #" + juce::String ((int) i)
                                    + "  " + captions_[i]->getBounds().toString()
                                    + "  \"" + captions_[i]->getText() + "\"");

                moddrag::trace ("cardart     " + tag + "  " + art_.getBounds().toString()
                                + "  art " + (art_.hasArtwork()
                                                  ? art_.artFile().getFileName()
                                                        + " "
                                                        + art_.getArtworkSize().toString()
                                                  : juce::String ("none"))
                                + (bypass_ != nullptr
                                       ? "  bypass " + bypass_->getBounds().toString()
                                       : juce::String()));

                // The backdrop line answers three separate questions that a
                // screenshot cannot: whether a <name>.back.png was found at all,
                // whether it decoded, and whether the slot stood down for it.
                // "slot off" with a valid backdrop is the design; "slot on" with
                // one is the two-pictures bug, and "none" means the file was not
                // where the naming rule says it should be.
                moddrag::trace ("cardback    " + tag + "  "
                                + (backdrop_.isValid()
                                       ? backdropName_ + " "
                                             + juce::String (backdrop_.getWidth()) + "x"
                                             + juce::String (backdrop_.getHeight())
                                       : juce::String ("none"))
                                + "  scrim " + juce::String (kScrim, 2)
                                + "  slot " + (art_.isVisible() ? "on" : "off"));

                // The canvas line is the only place the fractions a sidecar
                // wrote and the pixels they became can be read side by side -
                // which is the whole of what "the layout did what I asked"
                // means. Printed only when a canvas is in play.
                if (canvasActive_)
                {
                    juce::String line = "canvas      " + tag + "  rows " + juce::String (canvasRows_)
                                          + "  h " + juce::String (getCardHeight());
                    for (size_t c = 0; c < canvasCells_.size(); ++c)
                        if (! canvasCells_[c].isEmpty())
                            line += "  c" + juce::String ((int) c) + " "
                                      + canvasCells_[c].toString();
                    for (size_t i = 0; i < canvasImages_.size(); ++i)
                        line += "  img" + juce::String ((int) i) + " "
                                  + canvasImages_[i]->getBounds().toString();
                    for (size_t i = 0; i < meterWidgets_.size(); ++i)
                        if (meterWidgets_[i] != nullptr && meterWidgets_[i]->isVisible())
                            line += "  m" + juce::String ((int) i) + " "
                                      + meterWidgets_[i]->getBounds().toString();
                    moddrag::trace (line);
                }
                else if (! meterWidgets_.empty())
                {
                    // No sidecar, but the module ships meters: they are on the
                    // band, and the card is one row taller than its dials alone
                    // would make it.  Both numbers are here so "why is this card
                    // the wrong height" has an answer that is not a guess.
                    juce::String line = "meterband   " + tag
                                          + "  band " + juce::String (meterBandRows())
                                          + "  h " + juce::String (getCardHeight());
                    for (size_t i = 0; i < meterWidgets_.size(); ++i)
                        if (meterWidgets_[i] != nullptr && meterWidgets_[i]->isVisible())
                            line += "  m" + juce::String ((int) i) + " "
                                      + meterWidgets_[i]->getBounds().toString();
                    moddrag::trace (line);
                }
            }

            int moduleId() const { return id_; }

            void disablePendingMoves (bool previousPending, bool nextPending)
            {
                if (previousPending) up_.setEnabled (false);
                if (nextPending) down_.setEnabled (false);
            }

            // ---- the fixed frame (see resized) ----------------------------------
            //  Every number a dial's position depends on is here, so the slot
            //  the artwork goes in and the cells the dials sit in cannot drift
            //  apart: resized() reads these and getCardHeight() is arithmetic
            //  on them, rather than the two being independent guesses.
            //
            //  They are also sized against the window the page actually hands a
            //  card, which was measured rather than assumed.  Read off a living
            //  build, that window is 1060x173, so the card is
            //  4 + 16 + 4 + 2 * 68 = 164 and the 6px gap between cards still
            //  fits - a module is never a module whose second row of dials sits
            //  under the viewport edge, which is what the first cut of this
            //  frame did at 188.  The dial keeps 68 - 12 - 4 = 52 of its cell,
            //  against 44 for a native knob cell: a module's face is the thing
            //  being looked at, so it gets the larger dial and the page keeps
            //  the height.
            //
            //  ★ The page has to hand a card exactly this height, and the gap
            //  has to be taken out of the slot rather than out of the card.
            //  It used to do `removeFromTop (card->getHeight())
            //  .withTrimmedBottom (kPanelGap)` - the live height, minus the
            //  gap - so every resized() call took another 6px off, 164 -> 158
            //  -> 152, and contentHeight() read the shrunken height back so
            //  the two errors agreed and it never recovered.  At 152 the
            //  second row's captions, which end at 160, are clipped by the
            //  card's own edge and the artwork slot loses the same 12px.  The
            //  arithmetic below is the height; nothing downstream may re-derive
            //  it from a live rectangle.
            static constexpr int kGridCols   = 8;    // dials across - the engine's
                                                     // eight slots, one to a column
            static constexpr int kCellW      = 84;   // one cell, the same size on
            static constexpr int kCellH      = 68;   // every card, always
            static constexpr int kCaptionH   = 12;   // the name under a dial
            static constexpr int kCellPad    = 5;

            static constexpr int kHeaderH    = 22;
            static constexpr int kHeaderGap  = 4;
            static constexpr int kWarnH      = 13;
            static constexpr int kWarnGap    = 2;
            static constexpr int kArtGap     = 10;   // grid | artwork slot

            //  ★ There is no kMeterCols any more (2026-11-22).  The band used to
            //    be a fixed two columns, and the reason written here was sound at
            //    the time: a meter carries a name and a number, and at a ninth of
            //    1032px the three zones leave the name a sliver.  The conclusion
            //    drawn from it - wrap into rows - was the wrong half: nine rows
            //    of two is 340px of card.  The response was to teach the meter a
            //    second layout for the narrow column (MeterWidget::
            //    kStackBelow), where the name and the number share one line and
            //    the bar keeps the full width.

            //  How much of the page colour lies between a card's backdrop and
            //  everything drawn on it.  See paint(): a readable dial and a
            //  visible picture are both requirements, and this is where they
            //  meet.  Measured against the worst case rather than a nice one -
            //  a light backdrop, where an unchanged photograph leaves a 9.5px
            //  caption at about 115/255 behind the text and takes the BYPASS
            //  label with it.  At 0.65 that is 105 and the caption stays legible;
            //  past 0.70 the picture stops reading as a picture and might as
            //  well not be there, which is the other half of the requirement.
            static constexpr float kScrim    = 0.65f;

            // ★ There is no kCardW and no kArtW: the card is as wide as the
            // page hands it and the picture slot takes the remainder, because
            // the dial grid and the gap are fixed and the slot is the only
            // elastic part.  A fixed-width card was tried first and it left
            // 414 pixels of a 1036-wide page doing nothing, every one of them
            // down the right-hand side - a card that only reads as a card if
            // you crop the screenshot down to it.
            //
            // What must not vary is kCellW/kCellH: where a dial sits is a
            // property of the module (cell 0 top-left, cell 8 the ninth
            // column), so two cards read column-for-column against each other
            // whatever the window is.  The card's own width is not part of
            // that promise and never was.

            // ---- free canvas -----------------------------------------------------
            //  A module may ship a `<name>.ui.json` beside its .wasm saying
            //  where its dials go, instead of taking the 8-cell grid.  The grid
            //  stays the default - no file, no change - because it is what
            //  makes two modules readable against each other (cell 0 is the
            //  top-left corner of every card, and "the third dial" is a place a
            //  modulator can be aimed at without counting).  A module that
            //  ships a canvas is opting out of that promise; the file is the
            //  only place the promise can be re-made, which is why it exists at
            //  all rather than being folded into the dial count.
            //
            //  Why a sidecar and not a key in the Faust JSON: that file is
            //  regenerated on every `build.mjs` run, so anything hand-written
            //  into it is lost at the next compile.  A separate file also
            //  leaves the loader's JSON contract untouched - a build that has
            //  never heard of `canvas` reads a module that has one exactly as
            //  it always did.
            //
            //  Coordinates are 0..1 of the card's content rect, not pixels: the
            //  card is as wide as the page hands it, the editor scales as a
            //  whole (1.5028 at 150%), and a layout pinned to pixels would
            //  break on both.  A minimum is enforced when the rects are turned
            //  into pixels, because a dial given 2% of a narrow window is a
            //  dial nobody can grab - and the collar has its own floor below
            //  that (moddrag::kCollarMinDialSize).
            // ---- 12 个音级开关，画成一行钢琴键 ------------------------------------
            //
            //  这个模块的音阶不是"从 3 个预设里挑一个"，而是 12 个音级各自开关。
            //  12 个旋钮读不出"这是个大调"；一行琴键可以 —— 7 白 5 黑，点亮的发紫，
            //  一眼就是"我选了哪些音"。
            //
            //  ★ 不接调制（2026-11-08 定）：左键切换、拖过去连续涂，仅此而已。
            //    琴键不挂调制环，也不抢拖拽 —— 这 12 个参数本来就不该被 LFO 驱动。
            //  ★ 参数是 `nentry` 的 0/1，判定按 >= 0.5。读写都走宿主的
            //    setParameter / pendingValue，模块里没有第二套状态。
            //  ★ 白键/黑键的排列按钢琴的实际形状：黑键挂在第 0/1/3/4/5 号白键的
            //    右边界上（C# D# F# G# A#），不是"每隔一个"。
            class PianoKeys : public juce::Component,
                              public juce::SettableTooltipClient
            {
            public:
                PianoKeys (errasynth::UserModuleHost& host, std::vector<int> params)
                    : host_ (host), params_ (std::move (params))
                {
                    setTooltip ("click a key to put that pitch class in the scale");
                    setMouseCursor (juce::MouseCursor::PointingHandCursor);
                    lit_.assign (params_.size(), false);
                }

                // 每 80 ms 由卡片的 timer 调一次（和旋钮同一条 syncFromEngine 通路）
                void syncFromEngine()
                {
                    bool changed = false;

                    for (size_t i = 0; i < params_.size(); ++i)
                    {
                        const bool on = host_.pendingValue (params_[i]) >= 0.5f;
                        if (on != lit_[i]) { lit_[i] = on; changed = true; }
                    }

                    if (changed)
                        repaint();
                }

                void paint (juce::Graphics& g) override
                {
                    ostheme::SectionScope scope (*this);
                    auto r = getLocalBounds().toFloat();

                    if (r.getWidth() < 28.0f || r.getHeight() < 24.0f)
                        return;

                    const float whiteW = r.getWidth() / 7.0f;
                    const float blackW = whiteW * 0.58f;
                    const float blackH = r.getHeight() * 0.62f;

                    //  键床：整排裁成一块圆角的琴面。7 个白键各自画圆角会是
                    //  一排"胶囊"，而且角上一缺就露出卡片底色；裁一次边，
                    //  外角是圆的、内角是方的、缝还是缝 —— 才像一台琴。
                    //  ★ 下面那圈外框描边必须用同一个圆角，否则填充与描边错开
                    //    半像素，边缘会浮出一条灰线。两处一起读 r_chip。
                    juce::Path bed;
                    bed.addRoundedRectangle (r, osui::shapes::r_chip);

                    {
                        juce::Graphics::ScopedSaveState clip (g);
                        g.reduceClipRegion (bed);

                        for (int i = 0; i < 7; ++i)
                            paintWhiteKey (g, juce::Rectangle<float> (r.getX() + (float) i * whiteW,
                                                                      r.getY(), whiteW,
                                                                      r.getHeight()),
                                           kWhitePc[i]);

                        //  键缝。只在键之间，不画在键面上。
                        //  ★ 没有这一笔，7 个点亮的白键连成一整块紫板 —— 分界
                        //    被黑键挡掉两处之后，剩下的也只有相邻键自己的圆角。
                        g.setColour (juce::Colours::black.withAlpha (0.20f));

                        for (int i = 1; i < 7; ++i)
                            g.fillRect (juce::Rectangle<float> (r.getX() + (float) i * whiteW - 0.5f,
                                                                r.getY(), 1.0f, r.getHeight()));

                        for (int j = 0; j < 5; ++j)
                        {
                            const float cx = r.getX()
                                           + (float) (kBlackAfterWhite[j] + 1) * whiteW;
                            paintBlackKey (g, juce::Rectangle<float> (cx - blackW * 0.5f,
                                                                      r.getY(), blackW, blackH),
                                           kBlackPc[j]);
                        }
                    }

                    //  外框：一圈极淡的暗线，把键盘和卡片分开。用 drawRounded 而
                    //  不是描每一块键，所以只有最外面一圈，缝里没有双线。
                    g.setColour (juce::Colours::black.withAlpha (0.10f));
                    g.drawRoundedRectangle (r.reduced (0.5f), osui::shapes::r_chip, 1.0f);
                }

                void mouseDown (const juce::MouseEvent& e) override
                {
                    const int pc = keyAt (e.position);

                    if (pc < 0)
                        return;

                    // 涂色的目标状态由**第一下**决定：按住拖过去是"全部点亮"或
                    // "全部熄掉"，而不是把路过的每一个都反一次。
                    paintState_ = ! isLit (pc);
                    lastPainted_ = pc;
                    apply (pc, paintState_);
                }

                void mouseDrag (const juce::MouseEvent& e) override
                {
                    const int pc = keyAt (e.position);

                    if (pc < 0 || pc == lastPainted_)
                        return;

                    lastPainted_ = pc;
                    apply (pc, paintState_);
                }

            private:
                static constexpr int kWhitePc[7]        { 0, 2, 4, 5, 7, 9, 11 };
                static constexpr int kBlackPc[5]        { 1, 3, 6, 8, 10 };
                static constexpr int kBlackAfterWhite[5]{ 0, 1, 3, 4, 5 };
                static constexpr const char* kNoteName[12]
                {
                    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
                };

                //  黑键在上层，先判它：琴键下半截才是白键。
                //  ★ 名字不叫 hitTest：juce::Component 有个同名的虚函数（int,int），
                //   重载在一起容易看错，也容易在某天不小心遮蔽它。
                int keyAt (juce::Point<float> p) const
                {
                    //  ★ 必须和 paint() 用同一块矩形，否则最左/最右两键会有一
                    //    部分点不到。
                    const auto r = getLocalBounds().toFloat();
                    const float whiteW = r.getWidth() / 7.0f;
                    const float blackW = whiteW * 0.58f;
                    const float blackH = r.getHeight() * 0.62f;

                    for (int j = 0; j < 5; ++j)
                    {
                        const float cx = r.getX() + (float) (kBlackAfterWhite[j] + 1) * whiteW;

                        if (juce::Rectangle<float> (cx - blackW * 0.5f, r.getY(), blackW, blackH)
                                .contains (p))
                            return kBlackPc[j];
                    }

                    if (p.x < r.getX() || p.x >= r.getRight())
                        return -1;

                    const int wi = juce::jlimit (0, 6, (int) ((p.x - r.getX()) / whiteW));
                    return kWhitePc[wi];
                }

                void apply (int pc, bool on)
                {
                    if (pc < 0 || (size_t) pc >= params_.size())
                        return;

                    lit_[(size_t) pc] = on;
                    host_.setParameter (params_[(size_t) pc], on ? 1.0f : 0.0f);
                    repaint();
                }

                void paintWhiteKey (juce::Graphics& g, juce::Rectangle<float> key, int pc)
                {
                    const bool on = isLit (pc);
                    const juce::Colour ivory = kKeyWhite;
                    const juce::Colour accent = kAccentMatrix.base;
                    const auto fill = ivory.interpolatedWith (accent, on ? 0.17f : 0.0f);
                    g.setColour (fill);
                    g.fillRect (key);
                    if (on)
                    {
                        g.setColour (accent);
                        g.fillRect (key.removeFromBottom (3.0f).reduced (1.0f, 0.0f));
                    }
                    const auto ink = ostheme::inkOn (fill, kKeyLabel);
                    g.setColour (ink.withAlpha (on ? 1.0f : 0.78f));
                    const auto size = juce::jmin (13.0f, key.getWidth() * 0.55f);
                    g.setFont (on ? valueFont (size) : labelFont (size));
                    const float height = juce::jmin (22.0f, getHeight() * 0.30f);
                    g.drawText (kNoteName[pc], key.withBottom ((float) getHeight() - 4.0f)
                                                  .removeFromBottom (height),
                                juce::Justification::centred, false);
                }

                void paintBlackKey (juce::Graphics& g, juce::Rectangle<float> key, int pc)
                {
                    const juce::Colour black = kKeyBlack;
                    const juce::Colour accent = kAccentMatrix.base;
                    const auto face = isLit (pc) ? black.interpolatedWith (accent, 0.80f) : black;
                    g.setColour (face);
                    g.fillRoundedRectangle (key, 3.0f);
                    g.fillRect (key.withHeight (3.0f));
                    if (isLit (pc))
                    {
                        g.setColour (ostheme::inkOn (face, kKeyWhite));
                        g.fillRoundedRectangle (key.removeFromBottom (7.0f).reduced (4.0f, 2.0f), 1.0f);
                    }
                }

                bool isLit (int pc) const
                {
                    return (size_t) pc < lit_.size() && lit_[(size_t) pc];
                }

                errasynth::UserModuleHost& host_;
                std::vector<int>           params_;   // 12 个，按 pc01..pc12 排
                std::vector<bool>          lit_;
                bool                       paintState_  = true;
                int                        lastPainted_ = -1;
            };

            //  ------------------------------------------------------------------
            //  处理范围：一条细轨 + 两个把手
            //
            //  卡片上没有 lo / hi 两个旋钮。两个圆盘说不出"从这一头到那一头"
            //  这件事；而且 65 Hz → 1956 Hz 在旋钮上是线性刻度，低音区被挤成
            //  3% 的行程，正好是最该细看的那一段。对数轨把每个八度给成等宽。
            //
            //  ★ 这里刻意只留三样东西：一条底轨、一段加粗的选中区、两个把手，
            //    连刻度都不画。上一版在轨上铺了 60 根半音柱（想说"哪些谐波在
            //    处理"），信息是对的，但 60 根等距竖条读起来是条形码 —— erra
            //    的原话是"线不需要那么密，也不需要宽度挤满，极简即可"。要密度
            //    把 lo / hi 收紧就行，不用柱子替用户表达。
            //
            //  轴的左右端不写死，取**参数自己的范围**：.dsp 里 HI_MAX 一改，
            //  这里跟着变，不会出现"图上画到 1956、引擎只到 1200"的错位。
            class RangeAxis : public juce::Component,
                              public moddrag::ModDropTarget,
                              public juce::SettableTooltipClient
            {
            public:
                //  ★ 2026-11-09 晚（用户："那个 eq 怎么没在图形里显示啊，而且是要能
                //    可视拖动的那个旋钮"）：EQ 现在画在同一个窗口里 —— 一条响应曲线
                //    + 一个可拖的节点。三个参数从 sidecar 的 `eq` 数组传进来，
                //    缺一个就整块不画（和 range 一样的规则：只有三个都在才成立）。
                //
                //  ★ 2026-11-10 晚（用户："5 颗旋钮嵌在谱窗底部…开干吧"）：这块
                //    谱窗**不接**调制拖动了。挂调制走 sidecar `knobs` 声明的那行
                //    旋钮（每颗都是 SlotKnob，落点零歧义）；这里只剩拖值，也就是
                //    粗调：横=频率、竖=增益、滚轮=Q、双击归零。
                //
                //    上一版这里自己是落点（一个组件对五个目标，靠三颗牌二次选择），
                //    实测手感不好 —— 节点直径 12 px，两条线只有 1 px，而挂调制在
                //    这个 App 里处处都是"拖到旋钮上"的零决策动作。留着 proc 是因为
                //    右键菜单和基值回写仍然要拼槽名，而槽名取自 host_.slot()。
                RangeAxis (ErraSynthAudioProcessor& proc,
                           errasynth::UserModuleHost& host, bool initialiseBases, int loParam, int hiParam,
                           int eqFreqParam = -1, int eqGainParam = -1, int eqQParam = -1)
                    : ModDropTarget (proc, *this, std::string(), osui::kAccentEq.base),
                      host_ (host),
                      loParam_ (loParam), hiParam_ (hiParam),
                      eqFreqParam_ (eqFreqParam), eqGainParam_ (eqGainParam),
                      eqQParam_ (eqQParam)
                {
                    //  ★ 不设 tooltip：JUCE 的 TooltipWindow 跟在光标旁边，正好糊在
                    //    谱窗上（实测拖动时它盖掉左半边曲线）。发现性交给节点自己 ——
                    //    指针一停就弹出"1.3 kHz +12.3 dB Q 2.32"那张读数卡，
                    //    它同时也是"这里可以拖"的提示。
                    setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);

                    const auto& lp = host_.parameterInfo (loParam_);
                    const auto& hp = host_.parameterInfo (hiParam_);

                    hzMin_ = juce::jmax (20.0f, juce::jmin (lp.min, hp.min));
                    hzMax_ = juce::jmax (hzMin_ * 2.0f, juce::jmax (lp.max, hp.max));
                    lo_    = host_.pendingValue (loParam_);
                    hi_    = host_.pendingValue (hiParam_);

                    if (hasEq())
                    {
                        eqFreq_ = host_.pendingValue (eqFreqParam_);
                        eqGain_ = host_.pendingValue (eqGainParam_);
                        eqQ_    = host_.pendingValue (eqQParam_);
                    }

                    scope_.assign ((size_t) errasynth::UserModuleHost::kScopeSize, 0.0f);
                    window_.resize (scope_.size());

                    //  Hann，一次算好：12 Hz 下每帧要用 56000 次，现算浪费。
                    const float denom = juce::jmax (1.0f, (float) scope_.size() - 1.0f);
                    for (size_t i = 0; i < window_.size(); ++i)
                        window_[i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi
                                                             * (float) i / denom);

                    for (auto& b : bins_)
                        b = 0.0f;

                    //  ---- 把这五个参数的"基值"种进调制槽 ------------------
                    //  ★ 旋钮那一路在建旋钮时写了一次（见 ModuleCard 的 knob
                    //    循环），这里必须补同样的一次，否则槽基值停在参数表的
                    //    出厂值 0 上：EQ 的位置默认是 0.537，槽里却是 0，一旦挂上
                    //    LFO，base + sum 从 0 起算，节点会被一把拽到 40 Hz 那头
                    //    再也回不来（实测截图：节点钉在谱窗最左端）。
                    if (initialiseBases) seedBases();

                    //  ★ 2026-11-10 晚（用户："5 颗旋钮嵌在谱窗底部…开干吧"）：
                    //    落点交回给旋钮。谱窗下面那行（sidecar 的 `knobs`）每颗都是
                    //    SlotKnob，自带调制环、右键、双击归零和"还剩多少行程"的深度；
                    //    这里只保留**拖值**那套手势（横=频率、纵=增益、滚轮=Q），
                    //    也就是"粗调"。理由不再重述：一个圆点压着三个参数，距离
                    //    分不开，只能靠三颗牌二次选择 —— 而挂调制本该是零决策动作。
                    setChangeHandler ([this] { refreshMods(); repaint(); });
                }

                //  ---- 这张图的实时值从哪儿来 --------------------------------
                //  ★ 2026-11-11（用户实测："我用 lfo 控制旋钮的时候，停下来，
                //    旋钮会回到初始值，但是图没回"）。
                //
                //    两处读的是**两个不同的数**，这就是差别的全部来源：
                //      · 旋钮 → tickSlotKnob()：真的被推着才读引擎的实时值，
                //        否则读槽基值。这是 11-09 那轮定的规则（没有声部在跑
                //        时求和缓冲不重算，读到的是最后一个音释放那一瞬的残值）。
                //      · 这张图 → host_.pendingValue()：那是**模块参数**，
                //        而 UserModuleRack::pushSlotValues 每个音频块都会把
                //        base + sum 写进去（WasmModuleChain::setParameter →
                //        UserModuleHost::setParameterNormalized），求和缓冲一
                //        冻结，它就把那个冻结值一遍遍写回来。于是旋钮回了基值、
                //        图钉在 LFO 死掉的位置上，两边永远对不上。
                //
                //    所以这里不再自己决定读什么：由卡片挂进来的这个回调按
                //    **旋钮那条判据**回答（见 ModuleCard::slotValueOf）。没挂
                //    回调（老路径）就维持原样，读模块参数。
                std::function<float (int)> liveValue;

                //  ★ 2026-11-11：这块图底下有没有别人画的板。默认有 —— 一个
                //    自己站着的谱窗必须自己填底色，否则它就是一串浮在卡片上的
                //    曲线。卡片把谱窗和旋钮行合并成一块时（scale_lock 的
                //    `knobs` 就在它下面）把它拨成 false，于是两张皮变一张。
                bool ownPlate_ = true;

                float valueOf (int param) const
                {
                    return (liveValue && param >= 0) ? liveValue (param)
                                                     : host_.pendingValue (param);
                }

                //  ---- 这里不再是落点 -------------------------------------------
                //  2026-11-10 晚（用户："5 颗旋钮嵌在谱窗底部…开干吧"）：挂调制
                //  这条路整个交给下面那行旋钮 —— 每颗都是 SlotKnob，落点零歧义，
                //  还自带调制环、右键和"还剩多少行程"的深度。谱窗只留**拖值**
                //  （横=频率、纵=增益、滚轮=Q），也就是粗调。
                //
                //  保留继承而不是拔掉 ModDropTarget：右键菜单还要用它
                //  （mouseDown 里 setDestination + showMenu）。"不接受拖动"和
                //  "不能改量"是两件事，前者是这一轮要的，后者不是。
                bool wantsDragAt (juce::Point<int>) override { return false; }

                //  接受了才该亮；这里一律不接受，所以也不留任何提示。
                void itemDragEnter (const SourceDetails&) override {}
                void itemDragExit  (const SourceDetails&) override {}

                //  和旋钮同一条 80 ms 通路（卡片 timer → syncFromEngine）。
                //  ★ 频谱每帧都在动，所以这一路不能只看 lo/hi 变没变：它是这张
                //    卡上唯一会自己变的东西。
                void syncFromEngine()
                {
                    //  ★ 2026-11-11（用户："我在图式上调节的时候好像会跳"）：
                    //    正在被拖的那个参数不回读。挂着调制时 valueOf() 给的是
                    //    base + sum（模块参数），而 apply() 刚写进去的是基值 ——
                    //    每 80 ms 被实时值覆盖一次，手感就是"一边拖一边被弹开"。
                    //    松手后下一拍自然接回来，不用特殊处理。
                    const bool dragLo = (dragging_ == kLo);
                    const bool dragHi = (dragging_ == kHi);
                    const bool dragEq = (dragging_ == kEq);

                    const float lo = dragLo ? lo_ : valueOf (loParam_);
                    const float hi = dragHi ? hi_ : valueOf (hiParam_);

                    if (std::abs (lo - lo_) >= 1e-3f || std::abs (hi - hi_) >= 1e-3f)
                    {
                        lo_ = lo;
                        hi_ = hi;
                        repaint();
                    }

                    //  ★ EQ 三个也要同步：它们有**两个**入口（右边的旋钮、这里的
                    //    节点），不管从哪边改，曲线都得跟着动。阈值取得比 lo/hi
                    //    细一档 —— eqGain 的步长是 0.1 dB，用 1e-3 才抓得住。
                    if (hasEq() && ! dragEq)
                    {
                        const float ef = valueOf (eqFreqParam_);
                        const float eg = valueOf (eqGainParam_);
                        const float eq = valueOf (eqQParam_);

                        if (std::abs (ef - eqFreq_) >= 1e-4f
                            || std::abs (eg - eqGain_) >= 1e-3f
                            || std::abs (eq - eqQ_)    >= 1e-4f)
                        {
                            eqFreq_  = ef;
                            eqGain_  = eg;
                            eqQ_     = eq;
                            eqDirty_ = true;
                            repaint();
                        }
                    }

                    updateSpectrum();

                    //  ★ 连线表也要每拍看一眼：连接可以从别处建/拆（矩阵页、
                    //    控制台、拖动），这里只是把它画出来，所以没有"我建的
                    //    我记住"这条捷径 —— 那会漏掉别的入口。
                    refreshMods();
                }

                void paint (juce::Graphics& g) override
                {
                    ostheme::SectionScope scope (*this);
                    const auto bounds = getLocalBounds().toFloat();

                    if (bounds.getWidth() < 60.0f || bounds.getHeight() < 34.0f)
                        return;

                    const auto accent = (juce::Colour) osui::kAccentMatrix.base;
                    const auto ink    = (juce::Colour) osui::kBodyText;
                    const auto plate  = (juce::Colour) osui::kPlotBg;
                    //  ★ EQ 用 kAccentEq 而不是和频谱同一个 accent：两条曲线叠在
                    //    一起，颜色一样就分不出"这是输入"还是"这是我加的"。
                    const auto eqCol  = (juce::Colour) osui::kAccentEq.base;

                    //  上：显示窗口。下：一行读数。
                    auto readout = bounds;
                    auto win     = readout.removeFromTop (bounds.getHeight() - 13.0f);

                    //  ---- 凹槽 ----
                    //  一个圆角矩形，不画内阴影、不画刻度线：这一块的全部内容就是
                    //  输入谱和两条线，多画一笔都是在跟数据抢注意力。
                    juce::Path windowPath;
                    windowPath.addRoundedRectangle (win, 4.0f);

                    //  ★ 一定要比卡片**明显**深：kPlotBg 和 cardBg 只差 6 级灰度，
                    //    原样填进去这块窗口几乎看不见（实测 226,231,240 对
                    //    232,236,244），"一块显示窗"就退化成了"一块略深的地方"。
                    //    再压 12% 才拉开到 25 级，够看出这是个窗口，又不至于
                    //    在浅色皮肤上砸出一个黑洞。
                    //
                    //  ★ 2026-11-11（用户："五个旋钮和那个图像能不能做成更一体
                    //    的啊"）：卡片把谱窗和下面那行旋钮画成**一块板**时
                    //    （ModuleCard::paintCanvasPanel），这一层就不填了。
                    //    填了就退化成"窗中窗"：两块同色但各自带圆角和描边的
                    //    矩形叠在一起，交界那两道线比不画还显眼 —— 而这一轮
                    //    要的恰恰是"图和旋钮是同一件事"。
                    if (ownPlate_)
                    {
                        g.setColour (plate);
                        g.fillPath (windowPath);
                        g.setColour (ink.withAlpha (0.15f));
                        g.strokePath (windowPath, juce::PathStrokeType (1.0f));
                    }

                    const float loX = xOf (lo_);
                    const float hiX = xOf (hi_);

                    //  ---- 输入谱 ----
                    {
                        juce::Graphics::ScopedSaveState clip (g);
                        g.reduceClipRegion (windowPath);

                        const auto axis = axisBounds();
                        for (const float hz : { 250.f, 500.f, 1000.f, 2000.f, 4000.f, 8000.f })
                        {
                            if (hz <= hzMin_ || hz >= hzMax_) continue;
                            g.setColour (ink.withAlpha (hz == 1000.f ? 0.14f : 0.085f));
                            g.drawVerticalLine (juce::roundToInt (xOf (hz)), win.getY(), win.getBottom());
                        }
                        if (hasEq())
                        {
                            g.setColour (ink.withAlpha (0.075f));
                            for (const float db : { -12.f, -6.f, 6.f, 12.f })
                                g.drawHorizontalLine (juce::roundToInt (yOfGain (db, win)),
                                                      axis.getX(), axis.getRight());
                        }
                        const float baseY = win.getBottom() - 1.0f;
                        const float ampH  = win.getHeight() - 3.0f;

                        // Stroke only the spectrum, never the fill's closing edge.
                        juce::Path spectrum;
                        float peak = 0.0f;
                        for (int b = 0; b < kBins; ++b)
                        {
                            const float t = (float) b / (float) (kBins - 1);
                            const float x = axis.getX() + t * axis.getWidth();
                            const float y = baseY - bins_[b] * ampH;
                            if (b == 0) spectrum.startNewSubPath (x, y);
                            else        spectrum.lineTo (x, y);
                            peak = juce::jmax (peak, bins_[b]);
                        }
                        if (peak * ampH > 0.5f)
                        {
                            g.setColour (accent.withAlpha (0.62f));
                            g.strokePath (spectrum, juce::PathStrokeType (1.25f));
                            spectrum.lineTo (axis.getRight(), baseY);
                            spectrum.lineTo (axis.getX(), baseY);
                            spectrum.closeSubPath();
                            g.setColour (accent.withAlpha (0.17f));
                            g.fillPath (spectrum);
                        }

                        g.setColour (ink.withAlpha (0.065f));
                        if (loX > win.getX() + 1.0f)
                            g.fillRect (win.withWidth (loX - win.getX()));
                        if (hiX < win.getRight() - 1.0f)
                            g.fillRect (win.withTrimmedLeft (hiX - win.getX()));
                    }

                    //  ★ 2026-11-11（用户："我觉得不需要有虚影，就是调制范围和最大
                    //    距离位置这种，看着太乱了"）：这里原本还画两样东西 ——
                    //    被调制把手会扫过的那条**色带**（含两端短标）、以及一条用
                    //    基值画到极值的**影子曲线**。两样都删了。
                    //
                    //    删得掉的理由是它们想说的那句话已经有别的说法：节点外面
                    //    那圈源色（见下面"被调制的节点"）、旋钮上的调制环、以及
                    //    曲线本身跟着实时值在摆。多出来的这两层是在同一块几十像素
                    //    高的窗口里再讲一遍同一句话，代价是把频谱盖掉一大块 ——
                    //    三条连接一起挂上时（实测）窗口基本看不见了。

                    //  ---- EQ 响应曲线 + 可拖节点 ----
                    //  ★ 画在压暗层**之上**：EQ 挂在 wet + lowSig + highSig 之后，
                    //    是**全频段**的，lo/hi 压暗区里它也照样生效 —— 被压暗层
                    //    盖住就会读成"这一段 EQ 不管"。
                    //  ★ 0 dB 用窗口的**中线**，不用频谱那条 −66..0 dB 的标度：
                    //    频谱的 0 dB 在顶边，EQ 的 +18 dB 会直接顶出窗口；而
                    //    "中线 = 0 dB、上下各占 42% 高度" 是图形 EQ 的惯例，
                    //    ±18 dB 正好都放得下。
                    for (const float x : { loX, hiX })
                    {
                        const bool hot = (dragging_ == kLo && x == loX)
                                          || (dragging_ == kHi && x == hiX);
                        g.setColour (accent.withAlpha (hot ? 1.0f : 0.64f));
                        g.fillRect (juce::Rectangle<float> (x - 0.8f, win.getY(),
                                                            1.6f, win.getHeight()));
                    }

                    if (hasEq())
                    {
                        juce::Graphics::ScopedSaveState clip (g);
                        g.reduceClipRegion (windowPath);

                        const float zeroY = win.getCentreY();

                        g.setColour (ink.withAlpha (0.10f));
                        g.fillRect (juce::Rectangle<float> (win.getX(), zeroY - 0.5f,
                                                            win.getWidth(), 1.0f));

                        if (eqDirty_
                            || std::abs (eqCachedW_ - win.getWidth())  > 0.5f
                            || std::abs (eqCachedH_ - win.getHeight()) > 0.5f)
                            rebuildEqCurve (win);

                        //  增益区做成一层很淡的底：曲线本身较细，
                        //  在频谱的花纹上容易看丢，垫一层色块之后"提升了多少"
                        //  是一眼能量出来的面积。
                        juce::Path eqFill (eqPath_);
                        //  ★ 基线端点用 axisBounds，不用窗口全宽：曲线本身只画在
                        //    axisBounds 里（和两条竖线同一套 x 映射），用全宽收口
                        //    会在两端各多出一个小三角。
                        eqFill.lineTo (axisBounds().getRight(), zeroY);
                        eqFill.lineTo (axisBounds().getX(),     zeroY);
                        eqFill.closeSubPath();

                        g.setColour (eqCol.withAlpha (0.14f));
                        g.fillPath (eqFill);
                        g.setColour (eqCol);
                        g.strokePath (eqPath_, juce::PathStrokeType (1.85f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                        //  ★ 影子曲线（用基值画到 ±amount 的极值）已经删掉，同上面
                        //    那条色带：它和"节点外套一圈源色"说的是同一件事，而
                        //    曲线本体会跟着实时值摆，极值那一眼不如把频谱让出来。
                        //    节点仍然是最清楚的那一笔 —— 位置和高度都是实时值。

                        //  ---- 节点：先垫一个底色圆当描边 ----
                        //  ★ 不能靠"给圆描个白边"：这颗点会横穿频谱的亮色区，
                        //    单一描边色总有一段看不见。底色圆 + 实心圆两笔，
                        //    在任何背景上都留得出一圈对比。
                        const auto  node = eqNode (win);
                        const float r    = 4.5f;
                        const auto  dot  = juce::Rectangle<float> (r * 2.0f, r * 2.0f)
                                               .withCentre (node);

                        //  ★ 位置在视图之外（轴是 lo/hi 的 240..5000，EQ 本身是
                        //    40..16k，旋钮能把位置拧到轴外）时画成空心环：
                        //    否则节点贴在边上，读起来像"就到了 240 Hz"。
                        const float eqHz    = eqHzOf (eqFreq_);
                        const bool  offView = eqHz < hzMin_ * 1.001f || eqHz > hzMax_ * 0.999f;

                        if (dragging_ == kEq || hoverEq_)
                        {
                            g.setColour (eqCol.withAlpha (0.20f));
                            g.fillEllipse (dot.expanded (3.0f));
                        }
                        g.setColour (plate);
                        g.fillEllipse (dot.expanded (1.6f));

                        if (offView)
                        {
                            g.setColour (plate);
                            g.fillEllipse (dot);
                            g.setColour (eqCol.withAlpha (0.65f));
                            g.drawEllipse (dot.reduced (0.5f), 1.8f);
                        }
                        else
                        {
                            g.setColour (eqCol);
                            g.fillEllipse (dot);

                        }

                        //  ---- 被调制的节点：外面套一圈源色 ----
                        //  和旋钮上那道调制环是同一句话："这个参数现在有人在推"。
                        //  被旁路的连接不套 —— 它不再改变声音，就不该像是活的。
                        for (const auto& m : mods_)
                        {
                            if (m.bypassed)
                                continue;
                            if (m.param != eqFreqParam_ && m.param != eqGainParam_
                                && m.param != eqQParam_)
                                continue;

                            g.setColour (m.colour.withAlpha (0.85f));
                            g.drawEllipse (dot.expanded (3.4f), 1.4f);
                            break;
                        }

                        //  ---- 拖动 / 悬停时的读数 ----
                        if (dragging_ == kEq || hoverEq_)
                        {
                            const juce::String txt =
                                hzText (eqHzOf (eqFreq_)) + "   "
                                + (eqGain_ >= 0.05f ? "+" : "") + juce::String (eqGain_, 1)
                                + " dB   Q " + juce::String (eqQOf (eqQ_), 2);

                            g.setFont (osui::valueFont (11.5f));

                            const float tw = juce::jmin (win.getWidth() - 8.0f,
                                                         g.getCurrentFont().getStringWidthFloat (txt) + 10.0f);
                            const float th = juce::jmin (18.0f, win.getHeight() - 2.0f);

                            //  ★ 贴在节点**右侧**、垂直居中，放不下就翻到左侧。
                            //    上下贴那版在节点接近顶部时会掉到曲线里面
                            //    （+14 dB 时正好压住峰顶，读数压在线上看不清）。
                            //    曲线的两侧总是往下走的，横向偏移最省地方。
                            juce::Rectangle<float> tag (node.x + 11.0f, node.y - th * 0.5f, tw, th);

                            if (tag.getRight() > win.getRight() - 2.0f)
                                tag.setX (node.x - 11.0f - tw);

                            tag.setX (juce::jlimit (win.getX() + 2.0f,
                                                    win.getRight() - tw - 2.0f, tag.getX()));
                            tag.setY (juce::jlimit (win.getY() + 1.0f,
                                                    win.getBottom() - th - 1.0f, tag.getY()));

                            g.setColour (juce::Colour (kWidgetBg).withAlpha (0.98f));
                            g.fillRoundedRectangle (tag, 3.0f);
                            g.setColour (kHeadingText);
                            g.drawText (txt, tag, juce::Justification::centred, false);
                        }
                    }

                    //  ---- 两条竖线 ----
                    //  ---- 读数 ----
                    //  ★ 贴着各自的线，不是居中对齐到线上。居中那版在默认 240 / 2.4k
                    //    时看着没问题，一旦把范围收窄（实测拖到 240~504 Hz）两串
                    //    数字就叠成 "240 Hz504 Hz"。贴线 + 互相避让在任何间距下都
                    //    读得出来：lo 优先占线的左边，放不下就翻到右边；hi 反过来。
                    g.setFont (osui::labelFont (11.0f));

                    const float rw = 78.0f;
                    const float rg = 6.0f;

                    juce::Rectangle<float> rLo (loX - rg - rw, readout.getY(), rw,
                                                readout.getHeight());
                    bool loFlipped = false;
                    if (rLo.getX() < bounds.getX())
                    {
                        rLo.setX (juce::jmin (loX + rg, bounds.getRight() - rw));
                        loFlipped = true;
                    }

                    juce::Rectangle<float> rHi (hiX + rg, readout.getY(), rw,
                                                readout.getHeight());
                    bool hiFlipped = false;
                    if (rHi.getRight() > bounds.getRight())
                    {
                        rHi.setX (juce::jmax (bounds.getX(), hiX - rg - rw));
                        hiFlipped = true;
                    }

                    if (rHi.getX() < rLo.getRight() + 4.0f)
                        rHi.setX (juce::jmin (rLo.getRight() + 4.0f, bounds.getRight() - rw));

                    //  翻到哪一侧，就朝那一侧对齐：不跟着翻的话，翻过去的那个
                    //  读数里线还有 78 px 的空位，看着像是忘了贴上去。
                    g.setColour (ink.withAlpha (0.92f));
                    g.drawText (hzText (lo_), rLo,
                                loFlipped ? juce::Justification::centredLeft
                                          : juce::Justification::centredRight, false);

                    g.setColour (ink.withAlpha (0.92f));
                    g.drawText (hzText (hi_), rHi,
                                hiFlipped ? juce::Justification::centredRight
                                          : juce::Justification::centredLeft, false);
                }

                void mouseDown (const juce::MouseEvent& e) override
                {
                    //  ---- 右键 = 这颗把手上那条连接 ----
                    //  和旋钮同一个菜单（ModDropTarget::showMenu）：改量、双极、
                    //  旁路、拆掉。图形里本来没有这个东西，于是"我怎么把这根线
                    //  去掉"唯一的答案是去矩阵页找 —— 那不是一个能用的答案。
                    if (e.mods.isPopupMenu())
                    {
                        const int param = paramAt (e.position);

                        if (param >= 0)
                        {
                            setDestination (slotFor (param));
                            showMenu (this);
                        }

                        return;
                    }

                    dragging_ = pickTarget (e.position);

                    //  ★ 2026-11-11（用户："我在图式上调节的时候好像会跳"）：
                    //    apply() 以前直接拿光标位置当真值（hzOf(p.x)），于是按下
                    //    那一瞬就跳——节点半径 12 px 的命中圈里，你几乎不可能正好
                    //    点在圆心，差 8 px 就等于先把节点瞬移 8 px 到光标底下；
                    //    纵向更糟，±18 dB 只有 ±22 px 的行程，差 8 px 就是 6.5 dB。
                    //
                    //    现在记下"按下时目标在哪"（dragOrigin_），拖动一律按**差量**
                    //    走：光标移多少，目标移多少。点偏了也一步不跳。
                    if (dragging_ != kNone)
                    {
                        dragFrom_   = e.position;
                        dragOrigin_ = originOf (dragging_);
                    }
                }

                void mouseDrag (const juce::MouseEvent& e) override { apply (e.position); }

                void mouseUp (const juce::MouseEvent&) override
                {
                    dragging_ = kNone;
                    repaint();
                }

                void mouseMove (const juce::MouseEvent& e) override
                {
                    const bool hot = hasEq() && nodeHit (e.position);

                    if (hot != hoverEq_)
                    {
                        hoverEq_ = hot;
                        //  指针形状跟着命中目标走：节点上是手，线上是左右箭头。
                        setMouseCursor (hot ? juce::MouseCursor::PointingHandCursor
                                            : juce::MouseCursor::LeftRightResizeCursor);
                        repaint();
                    }
                }

                //  双击节点 = 增益归零（图形 EQ 的惯例）。位置和 Q 留着 ——
                //  "我不想要这个提升了"和"我要换个地方提"是两件事。
                //  ★ 位置和 Q 从 eqBase() 取：挂着调制时 eqFreq_ / eqQ_ 是实时值，
                //    拿它写回去等于一次双击顺手把 LFO 的瞬时偏移定成基值。
                void mouseDoubleClick (const juce::MouseEvent& e) override
                {
                    if (hasEq() && nodeHit (e.position))
                    {
                        const auto b = eqBase();
                        setEq (b.f01, 0.0f, b.q01);
                    }
                }

                void mouseExit (const juce::MouseEvent&) override
                {
                    if (hoverEq_)
                    {
                        hoverEq_ = false;
                        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
                        repaint();
                    }
                }

                //  ---- 滚轮改 Q ----
                //  ★ 一个二维平面只放得下两个自由度（位置、增益），Q 是第三个。
                //    选项有三：再挂一个旋钮（已经有了）、用右键拖、用滚轮。
                //    滚轮最不容易误触 —— 它只在指针压在节点上时才接管，别处照旧
                //    滚卡片。旋钮仍然在，两种入口写的是同一个参数。
                void mouseWheelMove (const juce::MouseEvent& e,
                                     const juce::MouseWheelDetails& wheel) override
                {
                    if (hasEq() && (nodeHit (e.position) || dragging_ == kEq))
                    {
                        //  ★ 按 deltaY 缩放，不要"有符号就加一格"：Windows 触摸板
                        //    和一次快速滚动会给一个大的 deltaY，按格子算的话
                        //    滚十格和滚一格效果一样（实测 delta 1440 只动了 0.02）。
                        const float step = juce::jlimit (-0.06f, 0.06f,
                                                         wheel.deltaY * 0.45f
                                                             * (wheel.isReversed ? -1.0f : 1.0f));

                        if (std::abs (step) > 1e-4f)
                        {
                            //  ★ 三个数都从 eqBase() 起算，理由同双击：eqQ_ 挂着
                            //    调制时是实时值，"在实时值上加一格"会让整条曲线
                            //    跟着那一下跳 —— 而滚轮改的只是 Q。
                            const auto b = eqBase();
                            setEq (b.f01, b.gainDb, b.q01 + step);
                        }

                        return;
                    }

                    juce::Component::mouseWheelMove (e, wheel);
                }

            private:
                // ---- 五个目标的名字 ------------------------------------------
                //  槽名的拼法只有一处（osui::userModSlotName）。这里再写一遍，
                //  就会出现"拖得动但拖错参数"这种静默错位。
                std::string slotFor (int param) const
                {
                    return param < 0 ? std::string()
                                     : osui::userModSlotName (host_.slot(), param);
                }

                std::array<int, 5> targets() const
                {
                    return { loParam_, hiParam_, eqFreqParam_, eqGainParam_, eqQParam_ };
                }

                //  这个位置压的是哪个参数：节点（频率）或两条边界线之一。
                //  右键菜单用它决定"这一下弹的是哪条连接"。
                int paramAt (juce::Point<float> f) const
                {
                    if (hasEq() && nodeHit (f))
                        return eqFreqParam_;

                    const float dLo = std::abs (f.x - xOf (lo_));
                    const float dHi = std::abs (f.x - xOf (hi_));

                    if (dLo < 12.0f && dLo <= dHi) return loParam_;
                    if (dHi < 12.0f)               return hiParam_;
                    return -1;
                }

                //  引擎给每个模块注册的是固定 8 个槽（kUserModSlotsPerModule，
                //  见 D:/vital 的 UserModuleRack::buildParameterSlots）。第 9 个
                //  参数往后没有槽 —— 能拖、能画、但没有地方存基值，所以两条路
                //  都要先问这一句，否则影子会拿一个不存在的 0 当基值画。
                static bool hasSlot (int param)
                {
                    return param >= 0 && param < osui::kUserModSlotsPerModule;
                }

                //  槽里的**基值**（0..1）。和旋钮读的是同一个数（engineRawValue），
                //  绝不能用 lo_ / eqFreq_ —— 那两个是加过调制的实时值，拿它当
                //  基准往下推一格，等于把 LFO 那一瞬间的偏移吃了进去（滚轮改 Q
                //  时就是"一转就把整个曲线跳一下"）。
                float base01 (int param) const
                {
                    if (param < 0)
                        return 0.0f;

                    if (! hasSlot (param))
                        return host_.parameterInfo (param).toNormalized (host_.pendingValue (param));

                    return osui::engineRawValue (processor(), slotFor (param));
                }

                // ---- 基值回写 -------------------------------------------------
                //  ★ "能挂调制"和"挂了就废"之间的那条线。槽里存的是基值，模块
                //    拿到的是 base + sum（UserModuleRack::pushSlotValues）。图形
                //    参数改了基值却不写槽，下一次推值就把它拖回旧位置 —— 表现
                //    为"挂上 LFO 以后节点拖不动"。旋钮那一路一直有这一句，图形
                //    这一路从来没过，所以这五个参数此前只能靠控制台连线才会动。
                void writeBase (int param, float value)
                {
                    if (param < 0)
                        return;

                    processor().setControlValue (
                        slotFor (param),
                        (vital::mono_float) host_.parameterInfo (param).toNormalized (value));
                }

                void seedBases()
                {
                    for (const int param : targets())
                        if (param >= 0)
                            seedModuleBase (processor(), host_, param);
                }

                // ---- EQ 三个参数的**基值** -----------------------------------
                //  ★ 成员 eqFreq_ / eqGain_ / eqQ_ 是"现在画在哪儿"（挂着调制时是
                //    实时值），而任何**写回**都要从基值起算：拿实时值当底，等于把
                //    LFO 那一瞬间的偏移腌进基值 —— 表现是一次滚轮/双击/拖动之后
                //    整条曲线跳一下，而且再也回不到原来的位置。
                struct EqBase { float f01 = 0.537f; float gainDb = 0.0f; float q01 = 0.343f; };

                EqBase eqBase() const
                {
                    EqBase b;

                    b.f01    = hasSlot (eqFreqParam_) ? base01 (eqFreqParam_) : eqFreq_;
                    b.q01    = hasSlot (eqQParam_)    ? base01 (eqQParam_)    : eqQ_;
                    b.gainDb = hasSlot (eqGainParam_)
                                   ? host_.parameterInfo (eqGainParam_)
                                         .fromNormalized (base01 (eqGainParam_))
                                   : eqGain_;
                    return b;
                }

                // ---- 现在都有谁挂在这五个参数上（画用） ----------------------
                struct Mark
                {
                    int          param    = -1;
                    int          slot     = 0;
                    std::string  source;
                    juce::Colour colour;
                    float        amount   = 0.0f;
                    bool         bipolar  = false;
                    bool         bypassed = false;

                    bool operator== (const Mark& o) const
                    {
                        return param == o.param && slot == o.slot && source == o.source
                            && colour == o.colour && amount == o.amount
                            && bipolar == o.bipolar && bypassed == o.bypassed;
                    }
                };

                void refreshMods()
                {
                    std::vector<Mark> next;
                    const auto names = targets();

                    for (const auto& link : processor().modulationLinks())
                        for (const int param : names)
                        {
                            if (param < 0 || link.destination != slotFor (param))
                                continue;

                            Mark m;
                            m.param    = param;
                            m.slot     = link.slot;
                            m.source   = link.source;
                            m.colour   = moddrag::colourForSource (link.source);
                            m.amount   = link.amount;
                            m.bipolar  = link.bipolar;
                            m.bypassed = link.bypassed;
                            next.push_back (std::move (m));
                            break;
                        }

                    if (next.size() == mods_.size()
                        && std::equal (next.begin(), next.end(), mods_.begin()))
                        return;

                    mods_ = std::move (next);
                    repaint();
                }

                //  ★ 必须和 paint() 用同一块矩形，否则线画在一处、命中区在另一处。
                //  两端各留 6 px：lo 默认离左端很近，线画在真正的边上是贴边的，
                //  拖动命中区会有一半在组件之外。
                juce::Rectangle<float> axisBounds() const
                {
                    return getLocalBounds().toFloat().reduced (6.0f, 0.0f);
                }

                float xOf (float hz) const
                {
                    const auto t = axisBounds();
                    const float f = std::log (juce::jmax (hzMin_, hz) / hzMin_)
                                        / std::log (hzMax_ / hzMin_);
                    return t.getX() + juce::jlimit (0.0f, 1.0f, f) * t.getWidth();
                }

                float hzOf (float x) const
                {
                    const auto t = axisBounds();
                    const float f = juce::jlimit (0.0f, 1.0f,
                                                  (x - t.getX()) / juce::jmax (1.0f, t.getWidth()));
                    return hzMin_ * std::pow (hzMax_ / hzMin_, f);
                }

                int pickTarget (juce::Point<float> p) const
                {
                    //  ★ 节点优先于两条线。EQ 的默认位置 1 kHz 正好落在默认
                    //    范围的几何中间（240 / 2.4k 的算术中点），和 hi 那条线
                    //    的命中圈经常重叠 —— 谁先判决定"点这里到底在拖什么"。
                    if (hasEq() && nodeHit (p))
                        return kEq;

                    const float dLo = std::abs (p.x - xOf (lo_));
                    const float dHi = std::abs (p.x - xOf (hi_));

                    //  两条线重合时往右拖应该是 hi、往左是 lo —— 否则把范围
                    //  拖成一条线之后就再也分不开了。
                    if (dLo < kLineGrab && dHi < kLineGrab)
                        return p.x < xOf (lo_) ? kLo : kHi;

                    if (dLo < kLineGrab) return kLo;
                    if (dHi < kLineGrab) return kHi;

                    //  ★ 2026-11-11（"我在图式上调节的时候好像会跳"）：原来这里是
                    //    `dLo <= dHi ? kLo : kHi` —— 点在窗口正中间也会去抓最近的那
                    //    条线，一按就把线拽到光标底下（那一下能跨半个八度）。空白处
                    //    现在什么都不抓：这块窗口本来就不是"点哪拖哪"的控件。
                    return kNone;
                }

                //  拖动开始时目标在屏幕上的位置。EQ 要两个坐标，两条线只要 x。
                juce::Point<float> originOf (int target) const
                {
                    if (target == kEq)
                        return eqNode (eqWin());

                    return { xOf (target == kLo ? lo_ : hi_), eqWin().getCentreY() };
                }

                void apply (juce::Point<float> p)
                {
                    if (dragging_ == kNone)
                        return;

                    //  ★ 一律按**差量**走（鼠标移多少，目标移多少），不按绝对位置。
                    //    绝对位置在按下的那一刻就跳：命中圈 12 px、纵向 ±22 px 行程，
                    //    几乎不可能正中，差的那些像素会立刻算进值里。
                    const juce::Point<float> at { dragOrigin_.x + (p.x - dragFrom_.x),
                                                  dragOrigin_.y + (p.y - dragFrom_.y) };

                    if (dragging_ == kEq)
                    {
                        //  横 = 位置，纵 = 增益。**同一个拖动里两个都写**，
                        //  这样一颗点就是完整的"往上提到哪儿、在哪提"。
                        //  ★ 位置要走 hzOf（轴是 lo/hi 的 240..5000），
                        //    再换成 DSP 的归一化 0..1。轴上拖不出去的地方
                        //    参数也就到不了 —— 所见即所得。
                        //
                        //  ★ Q 从 eqBase() 取，不用 eqQ_（见 EqBase 的注释）。
                        const auto b = eqBase();
                        setEq (eqPOfHz (hzOf (at.x)), gainOfY (at.y, eqWin()), b.q01);
                        return;
                    }

                    const float hz = hzOf (at.x);

                    if (dragging_ == kLo)
                    {
                        lo_ = juce::jmin (hz, hi_);
                        host_.setParameter (loParam_, lo_);
                        writeBase (loParam_, lo_);
                    }
                    else
                    {
                        hi_ = juce::jmax (hz, lo_);
                        host_.setParameter (hiParam_, hi_);
                        writeBase (hiParam_, hi_);
                    }

                    repaint();
                }

                //  ★ 三个一起写、一起回读：分开写会让曲线在拖动时抖一帧
                //    （先改位置再改增益，中间那一帧画的是半新半旧的状态）。
                void setEq (float p, float g, float q)
                {
                    eqFreq_ = juce::jlimit (0.0f, 1.0f, p);
                    eqGain_ = juce::jlimit (-kEqGainMax, kEqGainMax, g);
                    eqQ_    = juce::jlimit (0.0f, 1.0f, q);

                    host_.setParameter (eqFreqParam_, eqFreq_);
                    host_.setParameter (eqGainParam_, eqGain_);
                    host_.setParameter (eqQParam_,    eqQ_);

                    //  ★ 基值必须同时写进三个调制槽：模块拿到的不是参数本身，
                    //    而是槽里的 base + sum。少这三行，挂上调制之后手就拖不动了
                    //    （下一拍 pushSlotValues 用槽里的旧基值把模块拽回去）。
                    writeBase (eqFreqParam_, eqFreq_);
                    writeBase (eqGainParam_, eqGain_);
                    writeBase (eqQParam_,    eqQ_);

                    eqDirty_ = true;
                    repaint();
                }

                //  ---- 输入谱：宿主侧快照 + 56 个 Goertzel ----
                //  ★ 为什么不用 .dsp 的 bargraph：那要给 DSP 加 65 条 attach 支路，
                //    实测值 1.2 pp；而"进来的是什么"宿主本来就有，拷 4 KB 是零成本，
                //    而且这条通路对每个用户模块都通用，作者不用自己搭可视化。
                //  ★ 为什么用 Goertzel 而不是 FFT：我们要的正好是 56 个**对数**
                //    频点，FFT 会在等间距的 1024 个点上算完再插值 —— 多算 18 倍，
                //    而这里每次只算一个点，代码也只有十几行，不需要 juce_dsp。
                void updateSpectrum()
                {
                    if (! isShowing())
                        return;

                    const uint32_t gen = host_.scopeGeneration();

                    if (gen == lastGen_)
                        return;

                    lastGen_ = gen;

                    const int n = host_.readScope (scope_.data(), (int) scope_.size());

                    if (n < 64)
                        return;

                    //  快照是**模块的输入**，采样率就是喂给 DSP 的那个（含过采样）。
                    const double fs = host_.info().sample_rate;

                    if (fs < 1000.0)
                        return;

                    //  单频正弦 x[i] = A·sin 时 Goertzel 给出 mag ≈ n·A·0.25
                    //  （n/2 来自求和、0.5 是 Hann 的相干增益）⇒ 除回去就是幅度。
                    const double gain = (double) n * 0.25;

                    for (int b = 0; b < kBins; ++b)
                    {
                        const float t  = (float) b / (float) (kBins - 1);
                        const float hz = hzMin_ * std::pow (hzMax_ / hzMin_, t);

                        if ((double) hz > fs * 0.46)
                        {
                            bins_[b] = 0.0f;
                            continue;
                        }

                        const double w     = juce::MathConstants<double>::twoPi * (double) hz / fs;
                        const double coeff = 2.0 * std::cos (w);
                        double s1 = 0.0, s2 = 0.0;

                        for (int i = 0; i < n; ++i)
                        {
                            const double s0 = (double) scope_[(size_t) i]
                                                  * (double) window_[(size_t) i]
                                                  + coeff * s1 - s2;
                            s2 = s1;
                            s1 = s0;
                        }

                        const double mag = std::sqrt (juce::jmax (0.0, s1 * s1 + s2 * s2
                                                                       - coeff * s1 * s2));
                        const double db  = 20.0 * std::log10 (mag / gain + 1e-9);
                        const float  h   = juce::jlimit (0.0f, 1.0f,
                                                         (float) ((db + 66.0) / 66.0));

                        //  落得快、涨得快，恢复慢：和表头同一套弹道，读数才不闪。
                        bins_[b] = h > bins_[b] ? h : bins_[b] * 0.72f;
                    }

                    repaint();
                }

                //  ---- EQ：参数映射 / 响应 / 曲线 ----
                //  ★ 这三个常量和 .dsp 里必须**逐字一致**（eqHz/eQv/kEqGainMax）。
                //    不一致的后果不是图画错，是"图上 1 kHz、听感在别的频率"，
                //    而且两边各自都"正常"。
                static constexpr float kEqHzMin   = 40.0f;
                static constexpr float kEqHzSpan  = 400.0f;      // 40 × 400 = 16 kHz
                static constexpr float kEqQMin    = 0.3f;
                static constexpr float kEqQSpan   = 33.3333f;    // 0.3 × 33.33 = 10
                static constexpr float kEqGainMax = 18.0f;
                static constexpr float kEqHeight  = 0.42f;       // ±18 dB = ±42% 窗高

                bool hasEq() const
                {
                    return eqFreqParam_ >= 0 && eqGainParam_ >= 0 && eqQParam_ >= 0;
                }

                static float eqHzOf (float p)
                {
                    return kEqHzMin * std::pow (kEqHzSpan, juce::jlimit (0.0f, 1.0f, p));
                }

                static float eqQOf (float p)
                {
                    return kEqQMin * std::pow (kEqQSpan, juce::jlimit (0.0f, 1.0f, p));
                }

                static float eqPOfHz (float hz)
                {
                    return std::log (juce::jmax (kEqHzMin, hz) / kEqHzMin) / std::log (kEqHzSpan);
                }

                //  显示窗口（去掉底部 13 px 的读数行）。必须和 paint 里那块**完全相同**。
                juce::Rectangle<float> eqWin() const
                {
                    return getLocalBounds().toFloat().withTrimmedBottom (13.0f);
                }

                float yOfGain (float db, juce::Rectangle<float> win) const
                {
                    return win.getCentreY()
                               - juce::jlimit (-1.6f, 1.6f, db / kEqGainMax)
                                     * win.getHeight() * kEqHeight;
                }

                float gainOfY (float y, juce::Rectangle<float> win) const
                {
                    const float half = juce::jmax (1.0f, win.getHeight() * kEqHeight);
                    return juce::jlimit (-kEqGainMax, kEqGainMax,
                                         (win.getCentreY() - y) / half * kEqGainMax);
                }

                juce::Point<float> eqNode (juce::Rectangle<float> win) const
                {
                    return { xOf (eqHzOf (eqFreq_)), yOfGain (eqGain_, win) };
                }

                bool nodeHit (juce::Point<float> p) const
                {
                    return hasEq() && p.getDistanceFrom (eqNode (eqWin())) < 12.0f;
                }

                //  模拟域 peaking 的模：
                //      H(s) = (s² + (A/Q)·s + 1) / (s² + s/(A·Q) + 1)，s = j·(f/fc)
                //  ★ 用模拟原型而不是数字 RBJ：这里只要形状，而模拟式在 fc 处
                //    **精确**等于设定增益（分子 jA/Q、分母 j/(AQ)，比值 A²），
                //    也不依赖采样率。DSP 那边是 Zölzer 型（参数是带宽），中心和
                //    −3 dB 宽度的定义一样，低 Q 时形状才有一点差别 —— 画不出那个差别。
                double eqResponseDb (double hz) const
                {
                    return eqResponseDbAt (hz, (double) eqHzOf (eqFreq_),
                                           (double) eqQOf (eqQ_), (double) eqGain_);
                }

                //  ★ 参数化版本：调制影子要拿"基值 + 摆幅"重画同一条曲线，
                //    和实时曲线必须是**同一个函数**，否则影子和本体形状对不上，
                //    看起来就像两个不同的 EQ。
                static double eqResponseDbAt (double hz, double fc, double q, double gainDb)
                {
                    const double A  = std::pow (10.0, gainDb / 40.0);
                    const double x  = hz / fc;
                    const double re = 1.0 - x * x;
                    const double nu = A / q * x;
                    const double de = x / (A * q);

                    return 10.0 * std::log10 ((re * re + nu * nu)
                                                  / juce::jmax (1e-30, re * re + de * de));
                }

                //  一条响应曲线，参数显式给出（f01 是 0..1 的位置、q01 是 0..1
                //  的 Q、gainDb 是 dB）。
                juce::Path eqPathFor (juce::Rectangle<float> win, float f01,
                                      float gainDb, float q01) const
                {
                    juce::Path path;

                    const auto t     = axisBounds();
                    const int  steps = juce::jmax (2, (int) std::ceil (t.getWidth()));
                    const double fc  = (double) eqHzOf (f01);
                    const double q   = (double) eqQOf (q01);

                    for (int i = 0; i < steps; ++i)
                    {
                        const float x = t.getX() + (float) i / (float) (steps - 1) * t.getWidth();
                        const float y = yOfGain ((float) eqResponseDbAt ((double) hzOf (x), fc, q,
                                                                         (double) gainDb), win);

                        if (i == 0) path.startNewSubPath (x, y);
                        else        path.lineTo (x, y);
                    }

                    return path;
                }

                void rebuildEqCurve (juce::Rectangle<float> win)
                {
                    eqPath_ = eqPathFor (win, eqFreq_, eqGain_, eqQ_);

                    eqDirty_   = false;
                    eqCachedW_ = win.getWidth();
                    eqCachedH_ = win.getHeight();
                }

                static juce::String hzText (float hz)
                {
                    if (hz >= 1000.0f)
                        return juce::String (hz / 1000.0f, hz >= 10000.0f ? 0 : 1) + " kHz";

                    return juce::String (juce::roundToInt (hz)) + " Hz";
                }

                errasynth::UserModuleHost& host_;
                //  没有 position 成员：槽名一律取自 host_.slot()，见 slotFor()。
                int   loParam_ = -1;
                int   hiParam_ = -1;
                int   eqFreqParam_ = -1;
                int   eqGainParam_ = -1;
                int   eqQParam_    = -1;
                float hzMin_   = 240.0f;
                float hzMax_   = 5000.0f;
                float lo_      = 240.0f;
                float hi_      = 2400.0f;

                //  ★ 拖动目标用枚举而不是 0/1/2 的魔数：paint 里要判"哪一条线在
                //    被拖"，读代码的人不该记住 2 是 EQ。
                enum Target { kNone = -1, kLo = 0, kHi = 1, kEq = 2 };
                int   dragging_ = kNone;
                bool  hoverEq_  = false;

                //  ★ 2026-11-11：拖动锚点。dragFrom_ 是按下时光标的位置，
                //  dragOrigin_ 是那一刻目标的位置；apply() 只消费两者的**差**。
                //  两个都在 mouseDown 里写，mouseUp 不需要清（下一次按下覆盖）。
                juce::Point<float> dragFrom_   { 0.0f, 0.0f };
                juce::Point<float> dragOrigin_ { 0.0f, 0.0f };

                //  两条边界线的抓取半径。原来是 10，现在 14：不再有"点空白兜底
                //  抓最近那条"之后，这个数就是唯一的可达范围，太窄会显得拖不动。
                static constexpr float kLineGrab = 14.0f;

                float eqFreq_ = 0.537f;        // 0..1（DSP 里指数映射成 40..16k）
                float eqGain_ = 0.0f;          // dB
                float eqQ_    = 0.343f;        // 0..1（DSP 里指数映射成 0.3..10）
                juce::Path eqPath_;
                bool  eqDirty_   = true;
                float eqCachedW_ = -1.0f;
                float eqCachedH_ = -1.0f;

                static constexpr int kBins = 64;   // ≈ 19 个/八度，低频段才不用一块糊成平直线
                std::vector<float> scope_;
                std::vector<float> window_;
                float    bins_[kBins] {};
                uint32_t lastGen_ = 0;

                std::vector<Mark> mods_;       // 挂在这五个参数上的连线，见 refreshMods()
            };

            //  参数名 → 参数下标。和 cellForParam 同一套宽松匹配（label / address /
            //  address 末段 / shortname），但作用在**全部**参数上 —— sidecar 在旋钮
            //  网格建好之前就要读一遍，那时 cellParams_ 还不存在。
            int paramIndexByName (const juce::String& want) const
            {
                const auto normalise = [] (juce::String s)
                {
                    return s.trim().toLowerCase().replaceCharacter (' ', '_');
                };
                const auto w = normalise (want);

                for (int i = 0; i < (int) host_.numParameters(); ++i)
                {
                    const auto& p = host_.parameterInfo (i);
                    const juce::String address (p.address);
                    const juce::String tail = address.fromLastOccurrenceOf ("/", false, false);

                    if (normalise (juce::String (p.label)) == w || normalise (address) == w
                        || normalise (tail) == w || normalise (juce::String (p.shortname)) == w)
                        return i;
                }
                return -1;
            }

            //  在建旋钮**之前**读一遍 sidecar，把声明成自绘控件的参数挑出来 ——
            //  它们不该再占一个旋钮格位。目前三类：`keys`（一个八度的 12 个琴键）、
            //  `range`（lo / hi 两条线）和 `eq`（范围轴上那个节点的位置 / 增益 / Q）。
            //  读不到文件就什么也不做（没有 sidecar 的模块行为完全不变）。
            //
            //  ★★ 这个函数是**唯一**能让一个参数不建旋钮的地方。宿主先给每个参数
            //    建旋钮、再由 sidecar 挪位；`param` 条目只负责给坐标，删掉它不会
            //    删掉旋钮，那颗旋钮只是留在默认格位上(layoutFromSidecar 末尾：
            //    "a cell the sidecar does not mention keeps its grid position"）。
            //    所以把 eqFreq / eqGain / eqQ 的 `param` 条目撤掉之后，它们必须
            //    继续留在 `eq` 数组里，否则三颗旋钮会掉回网格、压到琴键上。
            //
            //  ★ 2026-11-09：`range` / `eq` 里的参数**只在没有被 `param` 显式声明时
            //    才摘**。原因：scale_lock 曾把 lo / hi 同时放到两个地方 —— 谱窗里
            //    能拖两根线，右边另有两个旋钮做精调。起初无条件摘，于是那两个旋钮
            //    根本不会被创建（cellForParam 找不到，静默丢弃），而 sidecar 里
            //    明明写着它们。现在"显式声明"赢过"默认摘除" —— 这也让"图上拖 + 旋钮
            //    精调"和"只有图上拖"两种模块用同一套规则，不必再分叉。
            //  sidecar 里被 `viz` 接管的表头名字（`"reads": "phase"`）。
            //
            //  ★ 为什么要在建 meter 控件**之前**读一遍：控件是先建的，canvas
            //    布局是后读的（loadCanvasLayout 要按格位摆旋钮，所以必须等
            //    旋钮都存在）。而"这条表头不该有控件"这件事只写在 sidecar 里，
            //    所以只能在这里单独扫一次。一次文件读，卡片重建时才发生。
            //
            //  ★ 键叫 `reads` 而不是 `meter`：`meter` 在 canvas 里已经是
            //    "把某条表头摆到某个矩形"（见 loadCanvasLayout 里那段），
            //    一个名字两种含义迟早出事。
            juce::var readLayout()
            {
                const auto file = juce::File (juce::String (host_.sourcePath())).withFileExtension ("ui.json");
                if (! file.existsAsFile())
                    return {};
                juce::var root;
                const auto err = juce::JSON::parse (file.loadFileAsString(), root);
                if (err.failed())
                {
                    moddrag::trace ("canvas      " + file.getFileName()
                                        + " parse failed: " + err.getErrorMessage());
                    return {};
                }
                const auto panel = root.getProperty ("erraPanel", juce::var());
                tide_ = TidePanel::create (proc_, host_, panel);
                if (! tide_)
                    return root;

                auto title = panel["title"].toString().trim();
                if (title.isEmpty()) title = root["displayName"].toString().trim();
                if (title.isNotEmpty()) title_.setText (title, juce::dontSendNotification);
                return panel;
            }

            juce::StringArray vizMeterNames (const juce::var& root) const
            {
                juce::StringArray names;
                const auto itemsVar = root.getProperty ("canvas", juce::var())
                                          .getProperty ("items", juce::var());
                if (! itemsVar.isArray())
                    return names;

                for (const auto& itemVar : *itemsVar.getArray())
                {
                    const auto name = itemVar.getProperty ("reads", juce::var())
                                          .toString().trim();
                    if (name.isNotEmpty())
                        names.addIfNotAlreadyThere (name);
                }

                return names;
            }

            void preScanWidgets (const juce::var& root)
            {
                widgetParams_.clear();
                const auto itemsVar = root.getProperty ("canvas", juce::var())
                                          .getProperty ("items", juce::var());
                if (! itemsVar.isArray())
                    return;

                //  先收"被显式声明成旋钮"的参数，再决定 range 要摘谁。
                std::vector<int> knobParams;
                for (const auto& itemVar : *itemsVar.getArray())
                {
                    if (! itemVar.hasProperty ("param"))
                        continue;

                    const int idx = paramIndexByName (
                        itemVar.getProperty ("param", juce::var()).toString());
                    if (idx >= 0)
                        knobParams.push_back (idx);
                }

                //  `hidden`：**宿主每块重写**的参数（duck 的 `tempo`）。
                //
                //  ★ 2026-11-16（用户："我在 daw 里应该是可以取到宿主的 tempo 的…
                //    这样其实那个 rate 就没必要了"）：速度由宿主喂进来以后，`tempo`
                //    就是一个"自己会动的数"—— 它每块被写一次，界面上一颗
                //    tempo 旋钮会立刻被覆盖回去。摆一颗拧不动的旋钮就是骗人，
                //    所以它连格位都不该有。
                //
                //  ★ 这一条**不被** `param` 声明顶替（与 range / eq / chips 相反）：
                //    其余几条是"换个地方操作同一个值"，而这里根本没有可操作的
                //    东西 —— 值是宿主写的，人能做的只有别去动它。
                if (const auto arr = root.getProperty ("canvas", juce::var())
                                         .getProperty ("hidden", juce::var());
                    arr.isArray())
                {
                    for (const auto& nameVar : *arr.getArray())
                        if (const int idx = paramIndexByName (nameVar.toString()); idx >= 0)
                            widgetParams_.push_back (idx);
                }

                for (const auto& itemVar : *itemsVar.getArray())
                {
                    //  `keys`：12 个音级永远不建旋钮，它们只有琴键一种样子。
                    if (const auto arr = itemVar.getProperty ("keys", juce::var()); arr.isArray())
                    {
                        for (const auto& nameVar : *arr.getArray())
                            if (const int idx = paramIndexByName (nameVar.toString()); idx >= 0)
                                widgetParams_.push_back (idx);
                    }

                    //  `range`：只有没被 param 条目认领的参数才摘。
                    if (const auto arr = itemVar.getProperty ("range", juce::var()); arr.isArray())
                    {
                        for (const auto& nameVar : *arr.getArray())
                        {
                            const int idx = paramIndexByName (nameVar.toString());
                            if (idx >= 0
                                && std::find (knobParams.begin(), knobParams.end(), idx)
                                       == knobParams.end())
                                widgetParams_.push_back (idx);
                        }
                    }

                    //  `eq`：范围轴上那个可拖节点的三个参数（位置 / 增益 / Q）。
                    //  ★ 这段是后补的，而且**不补就是一个看得见的 bug**：宿主是先给
                    //    每个参数建旋钮、再由 sidecar 挪位（见 layoutFromSidecar 末尾
                    //    "a cell the sidecar does not mention keeps its grid position"）。
                    //    所以删掉某参数的 `param` 条目**不等于**删掉它的旋钮 —— 那颗旋钮
                    //    会留在一个默认格位上，压到琴键左边去。eq 三个参数只在 `eq`
                    //    数组里出现，之前没人扫，正是这个坑。
                    if (const auto arr = itemVar.getProperty ("eq", juce::var()); arr.isArray())
                    {
                        for (const auto& nameVar : *arr.getArray())
                        {
                            const int idx = paramIndexByName (nameVar.toString());
                            if (idx >= 0
                                && std::find (knobParams.begin(), knobParams.end(), idx)
                                       == knobParams.end())
                                widgetParams_.push_back (idx);
                        }
                    }
                    //  `knobs`：谱窗下面那行显式摆放的旋钮。它们当然不是格位旋钮
                    //  —— 摘掉格位版本正是这一项存在的前提，否则同一参数会有两颗
                    //  旋钮画在同一张卡上（格位那颗留在默认格子，压住琴键）。
                    if (const auto arr = itemVar.getProperty ("knobs", juce::var()); arr.isArray())
                    {
                        for (const auto& nameVar : *arr.getArray())
                        {
                            const int idx = paramIndexByName (nameVar.toString());
                            if (idx >= 0
                                && std::find (knobParams.begin(), knobParams.end(), idx)
                                       == knobParams.end())
                                widgetParams_.push_back (idx);
                        }
                    }
                    //  `chips`：一个档位参数画成一排可点的格，点一下写值 ——
                    //  它当然不再需要旋钮。同一条规则：显式 `param` 声明赢过这里。
                    if (itemVar.hasProperty ("chips"))
                    {
                        const int idx = paramIndexByName (
                            itemVar.getProperty ("chips", juce::var()).toString());
                        if (idx >= 0
                            && std::find (knobParams.begin(), knobParams.end(), idx)
                                   == knobParams.end())
                            widgetParams_.push_back (idx);
                    }

                    //  `owns`：`viz` 窗口自己接管的参数（duck 的 depth / shift
                    //  靠拖动）。★ 这一项是**显式**的，不从 style 推：glitch_crush
                    //  的 bits / fold 窗是纯装饰，旁边的旋钮必须留着；而 duck 窗
                    //  拖的就是那两个数，再摆一颗旋钮等于两个控件抢同一个值 ——
                    //  拖完窗口，下一拍旋钮把值读回去。
                    if (const auto arr = itemVar.getProperty ("owns", juce::var());
                        arr.isArray())
                    {
                        for (const auto& nameVar : *arr.getArray())
                        {
                            const int idx = paramIndexByName (nameVar.toString());
                            if (idx >= 0
                                && std::find (knobParams.begin(), knobParams.end(), idx)
                                       == knobParams.end())
                                widgetParams_.push_back (idx);
                        }
                    }
                }
            }

            bool isWidgetParam (int param) const
            {
                return std::find (widgetParams_.begin(), widgetParams_.end(), param)
                           != widgetParams_.end();
            }

            struct CanvasItem
            {
                int                   cell = -1;   // index into knobs_ / cellParams_
                juce::Rectangle<float> rect;       // 0..1 of the content area
            };

            void loadCanvasLayout (const juce::var& root)
            {
                const auto file = juce::File (juce::String (host_.sourcePath())).withFileExtension ("ui.json");

                // Optional UI-only aliases. Keep discovery, lookup, routing and
                // state tied to the original module and meter identifiers.
                auto alias = [] (const juce::var& obj)
                {
                    const auto v = obj.getProperty ("displayName", juce::var());
                    return v.isString() ? v.toString().trim() : juce::String();
                };
                if (auto name = alias (root); name.isNotEmpty())
                    title_.setText (name, juce::dontSendNotification);

                const auto canvasVar = root.getProperty ("canvas", juce::var());
                if (! canvasVar.isObject())
                    return;

                const int  rowsWanted = (int) canvasVar.getProperty ("rows", 0);
                const auto itemsVar   = canvasVar.getProperty ("items", juce::var());
                if (! itemsVar.isArray())
                    return;

                for (const auto& itemVar : *itemsVar.getArray())
                {
                    if (! itemVar.isObject())
                        continue;

                    const auto rectVar = itemVar.getProperty ("rect", juce::var());
                    if (! rectVar.isArray() || rectVar.size() < 4)
                    {
                        moddrag::trace ("canvas      " + file.getFileName()
                                            + " item without a usable rect");
                        continue;
                    }

                    const juce::Rectangle<float> frac { (float) (double) rectVar[0],
                                                        (float) (double) rectVar[1],
                                                        (float) (double) rectVar[2],
                                                        (float) (double) rectVar[3] };

                    //  ---- 12 个音级开关，画成一行钢琴键 ----
                    //  `keys` 是参数名的数组（pc01..pc12），按顺序画成一个八度。
                    //  名字要写全：这里不假设"下标连续"，因为 Faust 把参数排成
                    //  什么顺序是它的事，sidecar 说了算。
                    if (itemVar.hasProperty ("keys"))
                    {
                        const auto keysVar = itemVar.getProperty ("keys", juce::var());
                        if (! keysVar.isArray())
                            continue;

                        std::vector<int> keyIdx;
                        for (const auto& nameVar : *keysVar.getArray())
                        {
                            const int idx = paramIndexByName (nameVar.toString());
                            if (idx < 0)
                            {
                                moddrag::trace ("canvas      " + file.getFileName()
                                                    + " no such key param: " + nameVar.toString());
                                continue;
                            }
                            keyIdx.push_back (idx);
                        }

                        if (keyIdx.size () != 12)
                        {
                            moddrag::trace ("canvas      " + file.getFileName()
                                                + " keys item needs 12 resolvable params, got "
                                                + juce::String ((int) keyIdx.size ()));
                            continue;
                        }

                        keys_ = std::make_unique<PianoKeys> (host_, keyIdx);
                        addAndMakeVisible (*keys_);
                        keys_->syncFromEngine ();
                        keysRect_ = frac;
                        continue;
                    }

                    //  ---- lo / hi 画成对数 Hz 轴上的两条线 ----
                    //  `range` 是 [lo 名, hi 名]。两个名字都要能解析，少一个就
                    //  整条丢 —— 只有一条线的范围轴没有意义，还会把那个参数
                    //  从旋钮网格里摘掉却又不给用户任何操作入口。
                    if (itemVar.hasProperty ("range"))
                    {
                        const auto rangeVar = itemVar.getProperty ("range", juce::var());
                        if (! rangeVar.isArray() || rangeVar.size() < 2)
                            continue;

                        const int loIdx = paramIndexByName (rangeVar[0].toString());
                        const int hiIdx = paramIndexByName (rangeVar[1].toString());

                        if (loIdx < 0 || hiIdx < 0 || loIdx == hiIdx)
                        {
                            moddrag::trace ("canvas      " + file.getFileName()
                                                + " range item needs two resolvable params");
                            continue;
                        }

                        //  ---- 可选的 `eq`：曲线 + 可拖节点 ----
                        //  `eq` 是 [位置, 增益, Q] 三个参数名（顺序由 DSP 决定：
                        //  eqFreq 是 0..1 的归一化位置、eqGain 是 dB、eqQ 是 0..1）。
                        //  ★ 三个都要能解析 —— 少一个就当作没有 EQ：只画两条边界线，
                        //    行为和上一版完全一样。**不能**画半条曲线，那种状态下
                        //    节点拖的是哪个参数是说不清的。
                        int eqF = -1, eqG = -1, eqQ = -1;
                        if (const auto eqVar = itemVar.getProperty ("eq", juce::var());
                            eqVar.isArray() && eqVar.size() >= 3)
                        {
                            eqF = paramIndexByName (eqVar[0].toString());
                            eqG = paramIndexByName (eqVar[1].toString());
                            eqQ = paramIndexByName (eqVar[2].toString());

                            if (eqF < 0 || eqG < 0 || eqQ < 0)
                            {
                                moddrag::trace ("canvas      " + file.getFileName()
                                                    + " eq needs three resolvable params");
                                eqF = eqG = eqQ = -1;
                            }
                        }

                        range_ = std::make_unique<RangeAxis> (proc_,
                                                              host_, initialiseBases_, loIdx, hiIdx,
                                                              eqF, eqG, eqQ);

                        //  ★ 2026-11-11：图的实时值交给卡片按**旋钮那条判据**
                        //    回答。放在这里而不是构造函数参数里，是因为 `knobs`
                        //    那一项在这段之后才解析 —— 回调要到第一次 sync
                        //    才有内容可查，此时旋钮已经建好了。
                        range_->liveValue = [this] (int p) { return slotValueOf (p); };

                        addAndMakeVisible (*range_);
                        range_->syncFromEngine();
                        rangeRect_    = frac;
                        rangeLoParam_ = loIdx;
                        rangeHiParam_ = hiIdx;
                        continue;
                    }

                    //  ---- `knobs`：一行显式摆放的旋钮 ------------------------
                    //  ★ 2026-11-10 晚（用户："5 颗旋钮嵌在谱窗底部…开干吧"）：
                    //    挂调制从图形的二次选择（拖进谱窗 → 再挑 FREQ/GAIN/Q）
                    //    换回全 App 通用的那个动作 —— 拖到旋钮上。旋钮本身是
                    //    SlotKnob，调制环、右键菜单、双击复位、落点深度全是现成的。
                    //
                    //  ★ 声明式，不写死"有 eq 就长 5 颗"：sidecar 说摆哪几个参数、
                    //    占哪块矩形，宿主把这块矩形等分成 N 份。这样换个模块（或者
                    //    以后想摆 3 颗）不用改宿主。可选的 `labels` 覆盖显示名 ——
                    //    参数带的是 `eqFreq` 这种技术名，一格只有 61 px，`FREQ`
                    //    更合适；没写就退回技术名，不报错。
                    //  ★ 这些参数必须同时出现在 preScanWidgets 的扫描里，否则宿主
                    //    先给它们建的那颗格位旋钮会留在默认位置压住琴键 ——
                    //    见 preScanWidgets 里 `knobs` 那一段。
                    if (const auto arr = itemVar.getProperty ("knobs", juce::var()); arr.isArray())
                    {
                        const auto labels = itemVar.getProperty ("labels", juce::var());

                        for (const auto& nameVar : *arr.getArray())
                        {
                            const int idx = paramIndexByName (nameVar.toString());
                            if (idx < 0)
                            {
                                moddrag::trace ("canvas      " + file.getFileName()
                                                    + " knobs item: unresolved " + nameVar.toString());
                                continue;
                            }

                            auto knob = std::make_unique<SlotKnob> (
                                proc_, userModSlotName (host_.slot(), idx),
                                osui::kAccentMatrix.base, osui::kAccentMatrix.tip);
                            configureSlotKnob (*knob, idx);
                            addAndMakeVisible (*knob);

                            const auto& p = host_.parameterInfo (idx);
                            juce::String text (p.label.empty() ? p.address : p.label);

                            if (const auto over = labels.getProperty (nameVar.toString(), juce::var());
                                over.isString() && over.toString().isNotEmpty())
                                text = over.toString();

                            knob->setName (text);
                            auto caption = std::make_unique<juce::Label>();
                            caption->setText (text, juce::dontSendNotification);
                            caption->setFont (osui::labelFont (11.5f));
                            //  ★ 0.95 而不是 0.8：这行名字现在坐在深色板上
                            //    （不再是卡片底色），同样的 alpha 会淡掉一档。
                            ostheme::skinColour (*caption, juce::Label::textColourId,
                                                 osui::kBodyText, 0.95f);
                            caption->setJustificationType (juce::Justification::centred);
                            addAndMakeVisible (*caption);

                            canvasSlotKnobs_.push_back (std::move (knob));
                            canvasSlotCaptions_.push_back (std::move (caption));
                            canvasSlotParams_.push_back (idx);
                        }

                        canvasSlotKnobRect_ = frac;
                        canvasSlotDriven_.assign (canvasSlotKnobs_.size(), false);
                        continue;
                    }

                    //  `image` is answered before `param`: the two keys mean
                    //  different things and an item carrying both is a mistake
                    //  the picture wins, because a dial with no cell is a dial
                    //  drawn somewhere the author did not ask for.
                    if (itemVar.hasProperty ("image"))
                    {
                        const juce::String src =
                            itemVar.getProperty ("image", juce::var()).toString().trim();

                        //  Empty string = the same file the slot would have
                        //  used, so re-adding a face to a canvas is one line
                        //  and no path to get wrong.  Anything else is read
                        //  relative to the module's own folder, which is where
                        //  the .wasm, the .json and the .png already live.
                        const juce::File moduleFile (juce::String (host_.sourcePath()));
                        const juce::File imgFile =
                            src.isEmpty() ? moduleFile.withFileExtension ("png")
                                          : (juce::File::isAbsolutePath (src)
                                                 ? juce::File (src)
                                                 : moduleFile.getParentDirectory().getChildFile (src));

                        if (! imgFile.existsAsFile())
                        {
                            moddrag::trace ("canvas      " + file.getFileName()
                                                + " no such image: " + src);
                            continue;
                        }

                        auto picture = juce::ImageFileFormat::loadFrom (imgFile);
                        if (! picture.isValid())
                        {
                            moddrag::trace ("canvas      " + file.getFileName()
                                                + " image not decodable: " + src);
                            continue;
                        }

                        auto* image = canvasImages_.emplace_back (std::make_unique<CanvasImage>()).get();
                        image->setImage (picture);
                        addChildComponent (*image);
                        image->setVisible (true);

                        canvasImageRects_.push_back (frac);
                        continue;
                    }

                    //  ---- a block that follows a parameter ----
                    //  Answered before `param` for the same reason `image` is: an
                    //  item carrying both is a mistake, and the block wins because
                    //  a dial with no cell would be drawn somewhere the author did
                    //  not ask for.
                    //
                    //  `viz` is the parameter name; `style` is "bits" (quantisation
                    //  grid), "fold" (wavefolding curve) or "duck" (periodic gain
                    //  envelope) and defaults to bits.
                    //  The two retired names are still accepted so a sidecar
                    //  written before the rename keeps drawing instead of
                    //  silently falling back: "stripes" → bits, "gradient" → fold.
                    //  An unknown parameter is a typo, so it is traced and dropped
                    //  - the same rule the dial branch uses.
                    //
                    //  ★★ 2026-11-16：`duck` 是唯一一条画**多条参数**的样式，
                    //    所以它不看 `viz` 的那个名字，而是按名字去取
                    //    shape / depth / shift 三条（顺序在这里定死，索引 0/1/2
                    //    一路传到 paintDuck）。缺一条就整块丢掉并 trace，
                    //    不画半条曲线 —— 那样看着像"模块坏了"。
                    if (itemVar.hasProperty ("viz"))
                    {
                        if (tide_)
                        {
                            tideRect_ = frac;
                            addAndMakeVisible (*tide_);
                            tide_->toBack();
                            continue;
                        }
                        const juce::String styleName =
                            itemVar.getProperty ("style", juce::var()).toString().trim();
                        const juce::String want =
                            itemVar.getProperty ("viz", juce::var()).toString().trim();

                        const bool wantDuck = styleName.equalsIgnoreCase ("duck");

                        std::vector<std::pair<int, std::string>> inputs;

                        if (wantDuck)
                        {
                            //  ★ 顺序定死：0=shape 1=depth 2=shift 3=mix。
                            //    前三条是"能拖的东西"（drag 用 1 / 2），第四条
                            //    只是画曲线时要乘上去（2026-11-16 起 mix 回到
                            //    卡片上，见 paintDuck 里的"听到的 vs 在拖的"）。
                            for (const char* name : { "shape", "depth", "shift", "mix" })
                            {
                                const int pi = host_.findParameter (name);
                                if (pi < 0)
                                {
                                    moddrag::trace ("canvas      " + file.getFileName()
                                                    + " duck viz needs a param named: " + name);
                                    inputs.clear();
                                    break;
                                }

                                inputs.emplace_back (pi, userModSlotName (host_.slot(), pi));
                            }

                            if (inputs.size() != 4)
                                continue;
                        }
                        else
                        {
                            const int vi = host_.findParameter (want.toStdString());

                            if (vi < 0)
                            {
                                moddrag::trace ("canvas      " + file.getFileName()
                                                    + " no such param for viz: " + want);
                                continue;
                            }

                            inputs.emplace_back (vi, userModSlotName (host_.slot(), vi));
                        }

                        const bool rate = styleName.equalsIgnoreCase ("sampleRate");
                        const bool transfer = styleName.equalsIgnoreCase ("waveFold");
                        if (rate || transfer)
                        {
                            const int mix = host_.findParameter ("mix");
                            if (mix >= 0)
                                inputs.emplace_back (mix, userModSlotName (host_.slot(), mix));
                        }
                        const auto style = rate ? VizBlock::Style::sampleRate
                                               : transfer ? VizBlock::Style::waveFold
                                               : styleName.equalsIgnoreCase ("tape") ? VizBlock::Style::tape : wantDuck
                                               ? VizBlock::Style::duck
                                               : ((styleName.equalsIgnoreCase ("fold")
                                                   || styleName.equalsIgnoreCase ("gradient"))
                                                      ? VizBlock::Style::fold
                                                      : VizBlock::Style::bits);

                        //  ★ 可拖与否只看 `owns` 声明过没有，不看 style：
                        //    声明了 owns 就意味着那几条参数**没有旋钮**，
                        //    窗口是它们唯一的入口（见 preScanWidgets）。
                        const auto ownsVar = itemVar.getProperty ("owns", juce::var());
                        const bool draggable = ownsVar.isArray()
                                                   && ! ownsVar.getArray()->isEmpty();

                        auto* viz = canvasViz_.emplace_back (
                                        std::make_unique<VizBlock> (
                                            proc_, host_, std::move (inputs),
                                            style, draggable)).get();
                        addChildComponent (*viz);
                        viz->setVisible (true);

                        //  `reads`：这块窗读哪一条表头（duck 缺省 `phase`）。
                        //  声明过它的表头不再单独摆一根读数条 —— 见 vizMeterNames()。
                        if (const auto mn = itemVar.getProperty ("reads", juce::var())
                                                .toString().trim();
                            mn.isNotEmpty())
                            viz->setMeterName (mn);

                        canvasVizRects_.push_back (frac);
                        continue;
                    }

                    //  ---- a row of selectable steps ----
                    //  `chips` 是一个参数名：它被画成 N 格（N 由 min/step/max 推
                    //  出来），点哪一格就写哪个档。★ 名字解析必须和
                    //  preScanWidgets 用同一套（paramIndexByName）：两处不一致的
                    //  话，摘掉旋钮的那个参数和建 chips 的那个参数会是两个不同的
                    //  下标，表现是一条参数凭空消失。
                    if (itemVar.hasProperty ("chips"))
                    {
                        const juce::String want =
                            itemVar.getProperty ("chips", juce::var()).toString().trim();
                        const int ci = paramIndexByName (want);

                        if (ci < 0)
                        {
                            moddrag::trace ("canvas      " + file.getFileName()
                                                + " no such param for chips: " + want);
                            continue;
                        }

                        //  `icons` 只在 "duck" 时画曲线缩略图；其余（或缺失）画
                        //  文字标签。标签优先取 sidecar 给的 `labels` 数组，
                        //  没有就是格的序号 —— 前者是给作者的，后者是兜底。
                        const bool curveIcons =
                            itemVar.getProperty ("icons", juce::var()).toString()
                                .trim().equalsIgnoreCase ("duck");

                        juce::StringArray labels;
                        if (const auto arr = itemVar.getProperty ("labels", juce::var());
                            arr.isArray())
                            for (const auto& l : *arr.getArray())
                                labels.add (l.toString());

                        auto* chips = canvasChips_.emplace_back (
                                          std::make_unique<ShapeChips> (
                                              proc_, host_, ci, curveIcons,
                                              std::move (labels))).get();
                        addChildComponent (*chips);
                        chips->setVisible (true);
                        chips->sync();

                        canvasChipRects_.push_back (frac);
                        continue;
                    }

                    //  ---- a bargraph the module declares ----
                    //  Named like every other item: by the .dsp author's own
                    //  spelling.  Matched against meters_, not params_ - the two
                    //  tables are separate and a name that exists in one is not
                    //  valid in the other.
                    if (itemVar.hasProperty ("meter"))
                    {
                        const juce::String want =
                            itemVar.getProperty ("meter", juce::var()).toString().trim();
                        if (want.isEmpty())
                            continue;

                        const int mi = host_.findMeter (want.toStdString());
                        if (mi < 0)
                        {
                            moddrag::trace ("canvas      " + file.getFileName()
                                                + " no such meter: " + want);
                            continue;
                        }

                        canvasMeterRects_[(size_t) mi] = frac;
                        if (auto* widget = meterWidgets_[(size_t) mi].get())
                            widget->setDisplayName (alias (itemVar));
                        continue;
                    }

                    const juce::String want =
                        itemVar.getProperty ("param", juce::var()).toString().trim();
                    if (want.isEmpty())
                        continue;

                    const int c = cellForParam (want);
                    if (c < 0)
                    {
                        // A layout that names a parameter the module does not
                        // have is a typo, not a feature: say so and drop the
                        // item rather than silently parking a dial at 0,0.
                        moddrag::trace ("canvas      " + file.getFileName()
                                            + " no such param: " + want);
                        continue;
                    }

                    if (tide_)
                    {
                        const auto text = tide_->caption (want);
                        captions_[(size_t) c]->setText (text, juce::dontSendNotification);
                        knobs_[(size_t) c]->setName (text);
                    }
                    CanvasItem it;
                    it.cell = c;
                    it.rect = frac;
                    canvasItems_.push_back (it);
                }

                //  Later items sit on top of earlier ones.  toBack() reverses on
                //  its own (the newest call wins the bottom), so the walk runs
                //  backwards to leave the declaration order intact.
                for (auto it = canvasImages_.rbegin(); it != canvasImages_.rend(); ++it)
                    (*it)->toBack();

                //  Blocks go behind the dials too, and after the images so a
                //  module that ships both gets its picture at the very bottom and
                //  its live blocks over it.  Neither overlaps a dial in practice,
                //  but the order has to be *stated* or it depends on which file
                //  the author happened to list first.
                for (auto it = canvasViz_.rbegin(); it != canvasViz_.rend(); ++it)
                    (*it)->toBack();

                //  A sidecar that only places meters is still a sidecar: it has
                //  nothing to put in the dial grid, but "canvas is active" is
                //  what makes the artwork slot give up its 334px - and a meter
                //  declared at 0.67..1.00 would otherwise land underneath the
                //  picture.  So the test is "did this file place anything",
                //  not "did it place any dials".
                const bool placedAnyMeter = std::any_of (canvasMeterRects_.begin(),
                                                         canvasMeterRects_.end(),
                                                         [] (const juce::Rectangle<float>& r)
                                                         { return ! r.isEmpty(); });

                if (canvasItems_.empty() && canvasImageRects_.empty()
                    && canvasVizRects_.empty() && canvasChipRects_.empty()
                    && ! placedAnyMeter
                    && keys_ == nullptr && range_ == nullptr
                    && canvasSlotKnobs_.empty())
                    return;

                canvasActive_ = true;
                canvasRows_   = juce::jlimit (1, 4, rowsWanted > 0 ? rowsWanted : cardRows());

                // The slot reserves a fixed 334px of the card's width and a
                // free canvas is the one layout that cannot spare it: an item
                // declared at 0.67..1.00 would land underneath the picture.
                // A module that wants its face back puts it in the canvas as an
                // `image` item - which is the same file, drawn where it was
                // asked for.
                art_.setVisible (false);
            }

            //  Which cell drives the parameter called `want`.  Matched against
            //  the names a .dsp author actually writes - the label first, then
            //  the address, then its last path segment (`/user_fx/drive` ->
            //  `drive`), then the shortname - because a canvas written by hand
            //  will not always spell it the way the JSON does, and a layout
            //  that silently fails to load is worse than one that does not
            //  exist.
            int cellForParam (const juce::String& want) const
            {
                const auto normalise = [] (juce::String s)
                {
                    return s.trim().toLowerCase().replaceCharacter (' ', '_');
                };
                const auto w = normalise (want);

                for (int c = 0; c < (int) cellParams_.size(); ++c)
                {
                    const auto& p = host_.parameterInfo (cellParams_[(size_t) c]);
                    const juce::String label     (p.label);
                    const juce::String address   (p.address);
                    const juce::String shortname (p.shortname);
                    const juce::String tail = address.fromLastOccurrenceOf ("/", false, false);

                    if (normalise (label) == w || normalise (address) == w
                        || normalise (tail) == w || normalise (shortname) == w)
                        return c;
                }
                return -1;
            }

            //  Fractions become pixels here, and only here: `area` is the card's
            // content rect and it does not exist until resized() runs, so the
            // conversion cannot happen at load time.
            juce::Rectangle<int> canvasRectOf (juce::Rectangle<int> area,
                                               juce::Rectangle<float> frac) const
            {
                const auto r = juce::Rectangle<int> (
                    area.getX() + juce::roundToInt (frac.getX() * (float) area.getWidth()),
                    area.getY() + juce::roundToInt (frac.getY() * (float) area.getHeight()),
                    juce::roundToInt (frac.getWidth()  * (float) area.getWidth()),
                    juce::roundToInt (frac.getHeight() * (float) area.getHeight()));

                //  A rect that runs off the card is clamped rather than
                //  rejected: half a dial is still a dial the author can grab,
                //  and the alternative - a layout that loads on one window size
                //  and not another - is the failure mode this format exists to
                //  avoid.
                return r.constrainedWithin (area);
            }

            //  谱窗下面那行：一块矩形等分成 N 份，每份"旋钮在上、名字在下"。
            //  切法和格位旋钮一致（kCaptionH 是那条名字的高度），但垂直方向
            //  **不留边**：一行只有 36 px，扣掉 12 px 名字就剩 24 px，而
            //  moddrag::kCollarMinDialSize 是 22 —— 再让 1 px 就没有调制环，
            //  也就没有落点了。横向照旧让 kCellPad。
            void layoutCanvasSlotKnobs (juce::Rectangle<int> area)
            {
                const int n = (int) canvasSlotKnobs_.size();
                if (n == 0)
                    return;

                const auto row = canvasRectOf (area, canvasSlotKnobRect_);

                for (int i = 0; i < n; ++i)
                {
                    //  用整数边界切，最后一颗吃掉舍入余数：浮点累加会让最右边
                    //  多出或少掉 1 px，五颗排在一起看得出来。
                    const int x0 = row.getX() + row.getWidth() * i / n;
                    const int x1 = row.getX() + row.getWidth() * (i + 1) / n;

                    auto cell = juce::Rectangle<int> (x0, row.getY(),
                                                      x1 - x0, row.getHeight());
                    const int capH = juce::jmin (kCaptionH,
                                                 juce::jmax (0, cell.getHeight() - 8));

                    canvasSlotKnobs_[(size_t) i]->setBounds (
                        cell.removeFromTop (cell.getHeight() - capH).reduced (kCellPad, 0));
                    canvasSlotCaptions_[(size_t) i]->setBounds (cell);
                }
            }

            void rebuildCanvasCells (juce::Rectangle<int> area)
            {
                canvasCells_.assign (cellParams_.size(), {});

                //  A declared rect is grown to a usable minimum rather than
                //  honoured into unusability, then kept inside the card.  Half a
                //  cell is the floor because that is where the caption still
                //  fits under the dial and the collar still has room to be
                //  grabbed.
                const int minW = kCellW / 2;
                const int minH = kCellH / 2;

                for (const auto& it : canvasItems_)
                {
                    if (it.cell < 0 || (size_t) it.cell >= canvasCells_.size())
                        continue;

                    auto r = canvasRectOf (area, it.rect);
                    r = r.withWidth  (juce::jmax (minW, r.getWidth()))
                         .withHeight (juce::jmax (minH, r.getHeight()));

                    canvasCells_[(size_t) it.cell] = r.constrainedWithin (area);
                }
            }

            int cellCount() const { return (int) cellParams_.size(); }

            // How many rows this module's dials actually need: one for up to
            // eight parameters, two for sixteen, three for twenty-four.  This
            // is the count that gets drawn - there are no empty cells, so a
            // three-dial module is three dials rather than three dials and
            // five holes.
            int gridRows() const
            {
                return juce::jmax (1, (cellCount() + kGridCols - 1) / kGridCols);
            }

            // ...but the card is never shorter than two rows, and that floor is
            // about the picture, not the dials: kCellH * 2 is exactly the 136
            // the artwork slot needs.  A card that shrank to one row would
            // squash its picture into a letterbox strip (260x68, under 4:1),
            // and then the artwork's shape would change from module to module -
            // which is the one thing the frame exists to hold still.
            int cardRows() const { return juce::jmax (2, gridRows()); }

            //  How many extra rows the meters need. Zero unless the module ships
            //  bargraphs AND the sidecar left them unplaced: a meter the layout
            //  positioned already has its rectangle, so it costs the card no
            //  height at all.
            //
            //  ★ One row, whatever the count.  The band used to run two to a
            //    row, so `spectral_morph`'s nine headers cost the card five
            //    rows = 340px - the band taller than the card it hangs under.
            //    A meter is a glance, not a panel: more of them now narrow the
            //    columns instead of growing the card.  Read together with
            //    placeMeters() (which divides the band by the count) and
            //    MeterWidget::paintHorizontal() (which has a layout for the
            //    narrow column this creates).
            //
            //  ★ Still arithmetic, still the only source of height - a band of
            //    rows on top of cardRows(), never a rectangle read back.
            int meterBandRows() const
            {
                for (size_t i = 0; i < meterWidgets_.size(); ++i)
                {
                    if (meterWidgets_[i] == nullptr)
                        continue;      // 被 viz 接管了，没有条也就不占行

                    if (i >= canvasMeterRects_.size() || canvasMeterRects_[i].isEmpty())
                        return 1;
                }

                return 0;
            }

            // Arithmetic rather than a constant, read from cardRows() so one
            // place decides the height.  What varies between cards is the
            // dials; the frame they sit in does not.
            //
            // A canvas may ask for a taller card than its dial count needs (a
            // picture, a meter strip, room to breathe) - `rows` in the sidecar.
            // Still arithmetic: a clamped declared number, never a rectangle
            // read back from a live layout (see the ★ above).
            // Keep both ends of the scrolled rack readable. At the standard
            // 277 px viewport this leaves 265 px plus a 6 px gap per card.
            void fitPanelToViewport (int height)
            {
                if (tide_)
                    panelBodyH_ = juce::jlimit (234, 4 * kCellH, height - 2 * metrics::kPanelGap
                                                - kHeaderH - 3 * kPanelInset);
            }

            int getCardHeight() const
            {
                if (tide_)
                    return panelBodyH_ + kHeaderH + 3 * kPanelInset
                         + (hasWarnings_ ? kWarnGap + kWarnH : 0);
                const int rows = canvasActive_ ? canvasRows_ : cardRows();
                return osui::metrics::kPageEdgeY * 2 + kHeaderH + kHeaderGap
                     + rows * kCellH
                     + meterBandRows() * kCellH
                     + (hasWarnings_ ? kWarnGap + kWarnH : 0);
            }

            // Which parameter, if any, is this module's bypass.  Nothing in the
            // JSON flags it - Faust compiles a checkbox out to a plain 0..1
            // parameter and the .dsp's own label is all that survives - so the
            // name is what gets matched, and only against a parameter the loader
            // has already called a bool.
            int findBypassParameter() const
            {
                for (int i = 0; i < (int) host_.numParameters(); ++i)
                {
                    const auto& p = host_.parameterInfo (i);
                    if (! p.is_bool)
                        continue;

                    if (juce::String (p.label).toLowerCase().contains ("bypass")
                        || juce::String (p.address).toLowerCase().contains ("bypass"))
                        return i;
                }
                return -1;
            }

            // The parameter a grid cell drives.  Cells are numbered by the
            // layout and parameters are numbered by the module; the two stopped
            // being the same number the moment bypass left the grid.
            int paramOfCell (int cell) const
            {
                return juce::isPositiveAndBelow (cell, cellCount()) ? cellParams_[(size_t) cell]
                                                                    : -1;
            }

        private:
            ErraSynthAudioProcessor&    proc_;
            errasynth::UserModuleHost& host_;
            std::function<void (int)>    onRemove_;
            std::function<void (int, int)> onNudge_;
            //  No position member: the chain position is a constructor argument
            //  (the title and the up/down buttons read it there) and stops being
            //  a fact the moment a card is rebuilt.  Everything that needs to
            //  address this module's parameters asks host_.slot(), which does
            //  not move when the card does.
            int                        id_ = -1;
            const bool                 initialiseBases_;
            bool                       hasWarnings_ = false;
            bool                       dumpedDests_ = false;
            bool                       tracedLayout_ = false;
            std::vector<bool>          slotWasConnected_;   // per parameter

            RackAction remove_;
            RackAction up_, down_;      // move within the chain
            std::unique_ptr<ModulePower> bypass_;   // null when the module has none
            int              bypassParam_ = -1;
            juce::Label      title_;
            juce::Label      meta_;           // chain position ("2/3"); empty on a one-module rack
            juce::Label      warning_;
            ArtSlot          art_;            // the right-hand picture slot
            juce::Image      backdrop_;       // <name>.back.png, or invalid
            juce::String     backdropName_;   //   ...and its file name, for the trace
            std::vector<std::unique_ptr<juce::Slider>> knobs_;
            std::vector<std::unique_ptr<juce::Label>>  captions_;
            std::vector<int> cellParams_;     // grid cell -> parameter index

            //  <name>.ui.json, if the module ships one. Empty = the grid above,
            //  which is the case for every module written before this existed.
            std::vector<CanvasItem>           canvasItems_;
            std::vector<juce::Rectangle<int>> canvasCells_;   // rebuilt on every resized()

            //  `image` items, in declaration order: one component each, plus the
            //  fraction it was declared at (the pixels do not exist until
            //  resized()).
            std::vector<std::unique_ptr<CanvasImage>> canvasImages_;
            std::vector<juce::Rectangle<float>>       canvasImageRects_;

            //  `viz` items: a block drawn from a parameter's own value rather
            //  than from a picture.  Same one-component-per-item shape as the
            //  images above (including the toBack() pass, so neither can cover a
            //  dial or eat its drag).
            std::vector<std::unique_ptr<VizBlock>>    canvasViz_;
            std::vector<juce::Rectangle<float>>       canvasVizRects_;

            //  档位按钮行（sidecar 的 `chips`）。和 viz 同一套分数 → 像素换算。
            std::vector<std::unique_ptr<ShapeChips>>  canvasChips_;
            std::vector<juce::Rectangle<float>>       canvasChipRects_;

            //  12 个音级开关（sidecar 的 `keys` 项），一个八度画成一行琴键。
            std::unique_ptr<PianoKeys>        keys_;
            juce::Rectangle<float>            keysRect_;      // 声明的分数矩形

            //  处理范围（sidecar 的 `range` 项）：对数 Hz 轴 + 两条可拖竖线。
            std::unique_ptr<RangeAxis>        range_;
            juce::Rectangle<float>            rangeRect_;
            int                               rangeLoParam_ = -1;
            int                               rangeHiParam_ = -1;

            //  一行显式摆放的旋钮（sidecar 的 `knobs` 项）。
            //  ★ 和上面的 knobs_ 分开存：那一组是**格位**，下标同时是格位号
            //    （paramOfCell 靠它反查参数），塞进这行会把整个网格算错。
            //    这一组不参与格位布局，只按 canvasSlotKnobRect_ 等分摆放。
            std::vector<std::unique_ptr<SlotKnob>>    canvasSlotKnobs_;
            std::vector<std::unique_ptr<juce::Label>> canvasSlotCaptions_;
            std::vector<int>                          canvasSlotParams_;
            std::vector<bool>                         canvasSlotDriven_;   // 上一拍是否真被推着
            juce::Rectangle<float>                    canvasSlotKnobRect_;

            //  一块板：谱窗 + 它下面那行旋钮。像素矩形在 resized() 里算，
            //  paint() 里画在两者之下。空 = 这一对不存在（没有谱窗，或者没有
            //  `knobs`），那就维持旧样子，没有板要多画。
            juce::Rectangle<float>                    canvasEqPanel_;

            //  被自绘控件（琴键 / 范围轴）占用的参数下标：这些不再进旋钮网格。
            std::vector<int>                  widgetParams_;
            //  One MeterWidget per bargraph the module declares. Built for every
            //  meter at construction, but only the ones the layout places are
            //  visible - see placeMeters().
            std::vector<std::unique_ptr<MeterWidget>> meterWidgets_;
            std::vector<juce::Rectangle<float>>       canvasMeterRects_;   // empty = this meter is on the band

            static constexpr int              kPanelInset = 3;
            int                               panelBodyH_ = 234;
            std::unique_ptr<TidePanel>         tide_;
            juce::Rectangle<float>            tideRect_;
            bool                              canvasActive_ = false;
            int                               canvasRows_   = 0;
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
                ostheme::skinColour (title_, juce::Label::textColourId, osui::kBodyText);
                title_.setJustificationType (juce::Justification::centredLeft);
                addAndMakeVisible (title_);

                // The reason and the path on one line: between them they are the
                // only thing that tells the user whether to hunt for a file or
                // stop looking, and the tooltip carries them in full when the
                // label runs out of room.
                detail_.setText (info_.reason + "   " + info_.path, juce::dontSendNotification);
                detail_.setFont (osui::labelFont (9.5f));
                ostheme::skinColour (detail_, juce::Label::textColourId, osui::kOffText);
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
                auto area = getLocalBounds().reduced (osui::metrics::kPageEdgeX,
                                                      osui::metrics::kPageEdgeY);

                auto header = area.removeFromTop (18);
                discard_.setBounds (header.removeFromRight (72).reduced (0, 1));
                header.removeFromRight (osui::metrics::kGap);
                relocate_.setBounds (header.removeFromRight (84).reduced (0, 1));
                title_.setBounds (header);

                area.removeFromTop (osui::metrics::kGap);
                detail_.setBounds (area.removeFromTop (13));
            }

            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
                auto r = getLocalBounds().toFloat().reduced (0.5f);

                // Faded fill and a dashed edge: this card is a placeholder, and
                // the dashes say "something is missing here" without needing a
                // colour that would read as an error.
                //
                // Under a neu skin the placeholder is a *slot*, so it is pressed
                // into the rack instead of raised out of it: a live card comes
                // towards you, a card that is not there is a hole the same size.
                // The dashes stay - they are the part that says the hole is
                // temporary rather than a bug - but they move to the rim the
                // inset just drew, or the two edges would disagree by a pixel.
                if (neu::on())
                {
                    neu::inset (g, r, 5.0f, osui::kWidgetBg.withAlpha (0.45f), 0.60f);

                    juce::Path outline;
                    outline.addRoundedRectangle (r.reduced (1.0f), neu::resolveCorner (5.0f, r) - 1.0f);
                    const float dashNeu[] = { 4.0f, 3.0f };
                    juce::PathStrokeType (1.0f).createDashedStroke (outline, outline, dashNeu, 2);
                    g.setColour (osui::kBody.withAlpha (0.45f));
                    g.fillPath (outline);
                    return;
                }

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
            RackAction relocate_, discard_;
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

            //  At rest the line is empty, and this is the whole reason it can be.
            //  describe() is a diagnostic - measured on a two-module chain:
            //      usermod: chain=2 block<=256 ovs=2 sr=96000 active=0 owned1=0 queue=0
            //  - forty-odd characters of counters sitting in the middle of the
            //  header for as long as the synth is open.  It answers a question
            //  nobody asked while looking at this page, and the rack below it
            //  already answers the one they did (which modules are in the chain:
            //  they are on screen as cards).  The line exists for hold(), which
            //  is a *report about what just happened* - so it goes quiet when
            //  nothing just happened.  The counters stay reachable through
            //  REPORT, which is where a diagnostic belongs.
            if (status_.getText().isNotEmpty())
                status_.setText ({}, juce::dontSendNotification);
        }

        void timerCallback() override
        {
            auto* c = chain();

            // While the editor is open, only this page collects hosts.  A removed
            // module is flagged and muted by removeModule(), but the actual free
            // waits for the audio thread to confirm it detached, and only
            // collectGarbage() takes it off the chain after that.  Without the
            // call here a REMOVE leaves the module in the chain for ever: the
            // ordered module list below never changes, so the cards are never rebuilt and
            // the card sits there looking like a failed delete, while the module
            // keeps occupying one of the eight slots although it stopped
            // running.  Cheap when there is nothing to collect - one lock and a
            // size check.
            if (c != nullptr)
                c->collectGarbage();

            // Undo can replace every host while keeping the same card count.
            // Compare ordered instance IDs before dereferencing any cached host.
            const auto list = c != nullptr ? c->modules() : decltype (c->modules()) {};
            const bool sameRack = list.size() == cards_.size()
                && std::equal (list.begin(), list.end(), cards_.begin(),
                              [] (const auto& entry, const auto& card) { return entry.first == card->moduleId(); });
            if (! sameRack || (int) proc_.missingUserModules().size() != lastMissingCount_)
            {
                statusHoldUntil_ = 0;
                status_.setText ({}, juce::dontSendNotification);
                rebuild();
                return;
            }

            for (auto& card : cards_)
                card->syncFromEngine();

            statusFromChain();
        }

        void rebuild()
        {
            // A reorder or refresh only recreates the views. Existing hosts
            // may have a newer automation write than their last audio block.
            std::vector<int> previousIds;
            for (const auto& card : cards_)
                previousIds.push_back (card->moduleId());
            cards_.clear();
            missingCards_.clear();
            content_.removeAllChildren();
            content_.addAndMakeVisible (empty_);

            auto* c = chain();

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
                        std::find (previousIds.begin(), previousIds.end(), list[(size_t) i].first) == previousIds.end(),
                        [this] (int id) { removeFromRack (id); },
                        [this] (int id, int delta) { nudge (id, delta); });
                    card->disablePendingMoves (i > 0 && list[(size_t) i - 1].second->isRemoveRequested(),
                                               i + 1 < size && list[(size_t) i + 1].second->isRemoveRequested());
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
                    [this, pos = m.position] (const juce::String& path) { relocateMissing (path, pos); },
                    [this, pos = m.position] (const juce::String& path)
                    {
                        proc_.discardMissingUserModule (path, pos);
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
        void removeFromRack (int id)
        {
            auto* c = chain();
            if (c == nullptr) return;
            for (const auto& entry : c->modules())
            {
                if (entry.first != id || entry.second->isRemoveRequested()) continue;

                if (errasynth::module_edits::remove (proc_, *entry.second))
                {
                    statusHoldUntil_ = 0;
                    status_.setText ({}, juce::dontSendNotification);
                }
                else
                    hold ("Remove failed: " + juce::String (c->lastError()));
                rebuild();
                return;
            }
        }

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

            proc_.beginUndoGesture();
            const bool moved = c->moveModule (id, target);
            proc_.endUndoGesture();
            if (! moved)
                hold ("move failed: " + juce::String (c->lastError()));
            else
                hold (name + "   " + juce::String (target + 1) + "/" + juce::String ((int) list.size()));

            rebuild();
        }

        // Point a slot the project could not restore at a file that exists.  The
        // outcome is always shown, including the partial one: a replacement that
        // matched none of the saved addresses loaded fine and silently kept none
        // of the user's settings, and that is worth knowing.
        void relocateMissing (const juce::String& path, int position)
        {

            relocateChooser_ = std::make_unique<juce::FileChooser> (
                "Point this slot at a module (.wasm beside .json)",
                ErraSynthAudioProcessor::erraSynthModulesDir(),
                "*.wasm");

            relocateChooser_->launchAsync (juce::FileBrowserComponent::openMode |
                                           juce::FileBrowserComponent::canSelectFiles,
                                           [this, path, position] (const juce::FileChooser& fc)
            {
                const juce::File file = fc.getResult();
                if (file == juce::File())
                    return;

                hold (proc_.relocateMissingUserModule (path, file, position));
                rebuild();
            });
        }

        // ---- the two Modules folders -------------------------------------------
        //
        //  There are two places a module can live, and they are read as one list:
        //
        //    factory  beside the binary that is running - what this build ships
        //    user     Modules in the selected content folder
        //
        //  Both use the same layout: one folder per module, the folder named
        //  after the module, and everything the module owns inside it.
        //
        //    Modules/scale_lock/scale_lock.wasm    the DSP
        //    Modules/scale_lock/scale_lock.json    its parameters + state size
        //    Modules/scale_lock/scale_lock.png     its face, if it has one
        //
        //  Flat files directly in Modules/ are *not* read any more.  A folder is
        //  what makes a module a thing you can hand someone, copy aside, or
        //  delete without hunting for the two or three files that belonged to it.
        //
        //  Same name in both folders means the user's copy wins.  That is the
        //  whole point of shipping modules as files rather than compiling them
        //  in: a factory module is a starting point a user can replace, not a
        //  fixed part.
        //
        //  The scan is never cached: it is a handful of directory entries, and a
        //  module dropped in while the synth is open should show up.

        enum class ModuleOrigin { factory, user };

        struct AvailableModule
        {
            juce::File   wasm;
            juce::String name;
            bool         complete = true;    // a .json sits beside it
            ModuleOrigin origin   = ModuleOrigin::user;
            bool         overrides = false;  // a user module shadowing a factory one
        };

        void collectFrom (const juce::File& dir, ModuleOrigin origin)
        {
            if (! dir.isDirectory())
                return;   // an absent factory folder is normal, not an error

            // One folder per module, named after it:
            //   Modules/scale_lock/scale_lock.wasm  (+ .json, + .png)
            // The folder name *is* the module name, and the .wasm inside has to
            // carry it too.  Two things follow, and both are the point:
            //
            //  - a folder holding no wasm of its own name is not a module, so it
            //    is skipped whole.  This is what keeps a scratch folder
            //    (Modules/_wip, or a copy kept for comparison) off the list - the
            //    alternative is every directory in there becoming a permanent
            //    entry that reads as broken.
            //  - the identity is one thing (the folder) instead of two that can
            //    disagree (a folder named one thing, holding a wasm named
            //    another).
            for (const auto& entry : juce::RangedDirectoryIterator (
                                         dir, false, "*", juce::File::findDirectories))
            {
                const juce::File folder = entry.getFile();
                const juce::File wasm   = folder.getChildFile (folder.getFileName())
                                                .withFileExtension ("wasm");

                if (! wasm.existsAsFile())
                    continue;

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

            //  The button says what the folder holds, and nothing else: the list
            //  itself is the menu it opens (showAvailableMenu), which is built
            //  from available_ at the moment it is asked for - so what the user
            //  picks from cannot be a scan older than the click that opened it.
            //
            //  One word, no count.  It used to read "Available modules (2)",
            //  which is three pieces of information where the arrow already says
            //  "there is a list here" and the list itself says how many.  The
            //  empty case keeps a short sentence because a greyed-out button
            //  that still says "Available" would read as a bug rather than as
            //  "the folder is empty".
            availableButton_.setButtonText (available_.empty() ? juce::String ("Library empty")
                                                              : juce::String ("Available"));

            availableButton_.setEnabled (! available_.empty());

            //  The label's width is where REFRESH starts (see resized), so the
            //  row has to be laid out again when the count in it changes.  Guarded
            //  because the constructor scans before the page has bounds.
            if (getWidth() > 0)
                resized();
        }

        //  What the combo box used to do on onChange.  Same items, same labels,
        //  same source of truth (available_); the difference is that the menu is
        //  assembled here rather than carried around in the control, so a rescan
        //  cannot leave a stale row behind.
        void showAvailableMenu()
        {
            if (available_.empty())
                return;

            const juce::String dot (juce::CharPointer_UTF8 ("\xc2\xb7"));

            juce::PopupMenu menu;

            for (int i = 0; i < (int) available_.size(); ++i)
            {
                const auto& m = available_[(size_t) i];

                juce::String label = m.name;

                if (m.origin == ModuleOrigin::factory)
                    label << "   " + dot + " factory";
                else if (m.overrides)
                    label << "   " + dot + " user, overrides factory";

                //  A module with no .json cannot be loaded - the DSP state size
                //  lives in it - so it is listed and greyed rather than offered
                //  and refused.  That is the one thing the combo got wrong: it
                //  was selectable and answered "missing metadata".
                if (! m.complete)
                    label << "  (no .json)";

                menu.addItem (i + 1, label, m.complete);
            }

            //  Also a bare showMenuAsync before: no LookAndFeel, so this list
            //  drew in the desktop's dark V4 skin. See ui/Menu.h.
            osui::menu::show (menu, availableButton_,
                              [this] (int result)
                              {
                                  if (result > 0 && result <= (int) available_.size())
                                      loadModuleFile (available_[(size_t) (result - 1)].wasm);
                                });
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
            //  The toast names the module, not its id: "#0" is an allocator's
            //  number, and nothing the user can see or type is spelled in it.
            const juce::String addedName (host->info().name.empty()
                                              ? juce::String ("module")
                                              : juce::String (host->info().name));

            const int id = errasynth::module_edits::append (proc_, std::move (host));
            if (id < 0)
                hold ("add failed: " + juce::String (c ? c->lastError() : "no chain"));
            else
                hold ("added " + addedName);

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

        bool tracedLayout_ = false;

        //  Rank, left to right: the filled one is the action, the flat ones are
        //  the verbs nobody came here for.  See the three classes above.
        PrimaryButton   loadButton_      { "LOAD .WASM" };
        MenuButton      availableButton_ { "Available" };   // scanModulesDir() keeps it current
        FlatTextButton  refreshButton_   { "REFRESH" };
        FlatTextButton  faustGuide_      { "FAUST GUIDE" };
        FlatTextButton  collectButton_   { "COLLECT" };
        juce::Label     status_;
        juce::Label     empty_;

        std::unique_ptr<juce::FileChooser> chooser_;
        std::unique_ptr<juce::FileChooser> relocateChooser_;   // why: the two pickers answer different questions
        std::vector<std::unique_ptr<ModuleCard>>  cards_;
        std::vector<std::unique_ptr<MissingCard>> missingCards_;
        std::vector<AvailableModule> available_;   // what the Modules folders hold now
        int lastMissingCount_ = -1;
        juce::uint32 statusHoldUntil_ = 0;         // see hold() / statusFromChain()

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UserModulesPage)
    };
}
