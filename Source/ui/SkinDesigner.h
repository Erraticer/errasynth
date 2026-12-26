#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <limits>
#include <utility>
#include <vector>
#include "Theme.h"
#include "ErraSynthTheme.h"
#include "UiSettings.h"

// ============================================================================
//  The skin designer.
//
//  It is the missing half of the `.erratheme` format. The format could already
//  be read (Theme.h) and the editor could already be told a colour per region
//  (the `sections` block), but nothing in the product could *write* one: an
//  author opened Notepad, counted slots and guessed at hex, and the only way to
//  see a change was to close the window and open it again. This is the other
//  end of both - the window as it actually is, a colour picker wired to the
//  live table, and the change applied while you look at it.
//
//  Three things about the shape of it are deliberate.
//
//  1. IT EDITS THE LIVE TABLE, NOT A COPY. There is no "designer document" to
//     reconcile with what is on screen, because what is on screen reads the
//     table every frame. `ostheme::table()`, `ostheme::sections()` and
//     `ostheme::baseStyle()` *are* the state, which is why SAVE is `writeFile`
//     and nothing else - the writer was already the inverse of the reader
//     (Theme.h D6), so the designer is a third view of the same three objects
//     rather than a fourth thing that has to be kept in sync.
//
//  2. LIVE UPDATE IS A TREE WALK, NOT A REDRAW. Repainting cannot fix a widget
//     that cached its colour at construction, and neither can
//     LookAndFeel::refresh() - that is the whole reason `skinColour` records
//     the slot a widget came from. So a change calls `ostheme::refreshSkinTree`
//     over the editor's body, and the *editor* owns that call: the designer
//     knows which slot moved, the tree it has to be re-applied to is the
//     editor's, and one `onChanged` hook carries the fact between them.
//
//  3. THE PICKER IS EMBEDDED, NOT A WINDOW. A juce::ColourSelector in a
//     CallOutBox is a desktop window, and this editor scales itself with a
//     transform on the body: a popup would sit at 100% over a window at 150%
//     and the two would disagree about what a pixel is (the known, accepted
//     failure of every PopupMenu and TooltipWindow here). Embedded, it
//     inherits the transform - and it is inside the screenshot rather than in
//     a window the capture never sees.
//
//  A range of "whole window" writes the top-level table; any other range writes
//  that section's override array, where 0 means "inherit". That distinction is
//  the entire `sections` contract (Theme.h D2), and the designer is where a
//  human finally meets it: an overridden slot gets a mark, and RESET puts it
//  back to inheriting rather than to some copied value.
//
// ----------------------------------------------------------------------------
//  WHY IT IS ORGANISED BY PAGE (10-21)
//
//  The previous version was organised by *data*: five views that sliced the 59
//  slots by the format's own grouping (palette by role, accents by module,
//  sections, shape, all), one strip at the bottom holding a snapshot of the
//  whole editor. Two things were wrong with it, and the second one is fatal.
//
//  It is the wrong unit. Nobody opens this thinking "I want to change
//  rotaryBorder"; they think "the OSC page looks wrong". Grouping by the
//  format's shape answers a question the author never asks.
//
//  And the snapshot could not show the thing being edited. `body_` is
//  1060x701, but a page inside it is only 1060x311 - `kHeight` is
//  34 (bar) + 24 (tabs) + 311 (page) + 256 (dock) + 76 (keys). Squeezed into
//  the old 245x162 strip, one page occupied 245x72: fifty-six percent of that
//  picture was dock and keyboard, and the part being edited was the part with
//  no pixels in it. Making the strip bigger would not have fixed it either,
//  because the dock and the keys were in the frame as well.
//
//  So the page is the unit now:
//
//    the tabs      one per region the editor actually lays out - bar, tab
//                  strip, each page, the dock, the keys - each carrying its
//                  own SectionId, so choosing a tab *is* choosing the scope
//                  that SECTION will write to. No second control for it.
//    the picture   that region, alone, drawn at 1:1. A page is 1060 wide and
//                  so is this overlay, so nothing is scaled down at all.
//    the dock      what you clicked, its slots, and the picker.
//
//  Two measurements make the picture cheap. `Component::paintComponentAndChildren`
//  tests `child.isVisible()` and not `isShowing()`, so a page behind an unselected
//  tab still renders in full - no tab juggling, no flicker, and all ten regions
//  can be captured the moment the designer opens. And because the snapshot is
//  taken of the page rather than of `body_`, this overlay is not in the subtree
//  and does not have to hide itself first, which is what the old capture did on
//  every edit.
//
//  Which section a click belongs to is read off the tree, not guessed: every
//  region root is `tagSection`-ed (`bar_`, `tabs_`, `dock_`, `keyboard_`, each
//  page, and every EngineView with `SectionId::plots`), so walking up from the
//  component that was hit answers it exactly - including the case where a plot
//  on the OSC page belongs to `plots` and not to `osc`.
//
//  The skin folder is passed in rather than looked up here. It belongs to the
//  processor (the same Documents/ErraSynth tree that holds Presets), and a
//  designer that recomputed the path would be a second answer to a question
//  that already has one - the same reasoning `ostheme::applyByName` records.
// ============================================================================
namespace osui
{
    //  One clickable region: the name shown on a tab, and the component that
    //  draws it. The SectionId is not in here on purpose - the caller that
    //  builds the list already tagged every root, so reading the tag back is
    //  one code path instead of two that could disagree.
    struct SkinPageEntry
    {
        juce::String      name;
        juce::Component*  comp = nullptr;
        //  Whether this is the region the window is showing right now. Needed
        //  because `isShowing()` cannot answer it: bar_, tabs_, dock_ and the
        //  keys are showing too, so "first visible region" opens the designer
        //  on the toolbar.
        bool              current = false;
        //  Photograph only the top N logical pixels. For a component that owns
        //  more space than it draws in - the tab strip's button bar is 334 tall
        //  and its labels 24 - cropping is the only way to get a picture of the
        //  thing rather than a picture of the empty space below it. 0 = whole.
        int               cropHeight = 0;
    };

    // ------------------------------------------------------------------------
    //  The 59 slots, flattened.
    //
    //  `keySlots()` lists 41 entries because an accent is *one* thing in the
    //  file - a pair - but it is two independent colours on screen, and a
    //  designer that showed one swatch for "osc" would be hiding one of the two
    //  values it is holding. The pair is expanded here in the order Theme.h
    //  declares the ids, which makes `items()[i].slot == i` for every i: the
    //  index in this list and the index in the table are the same number, and no
    //  lookup can drift.
    // ------------------------------------------------------------------------
    struct SkinSlotItem
    {
        int          slot;    // ColorId as int, 0..58
        juce::String name;    // short key: "background" | "osc" | "osc2"
        juce::String use;     // what it is for, in four or five words
    };

    inline const std::vector<SkinSlotItem>& skinSlotItems()
    {
        static const std::vector<SkinSlotItem> items = []
        {
            //  The purpose text sits here rather than in Theme.h because it is
            //  interface copy, not format metadata: Theme.h has to describe the
            //  colour to a renderer, this has to describe it to someone
            //  deciding what to type into a picker.
            auto useOf = [] (const juce::String& k) -> juce::String
            {
                if (k == "background")   return "behind everything";
                if (k == "widgetBg")     return "button, combo body";
                if (k == "headingBg")    return "panel title bar";
                if (k == "body")         return "unfilled slider";
                if (k == "bodyText")     return "value readout";
                if (k == "headingText")  return "panel title";
                if (k == "border")       return "every outline";
                if (k == "textBg")       return "text field";
                if (k == "rotaryBody")   return "knob face";
                if (k == "rotaryBorder") return "knob rim";
                if (k == "hand")         return "knob pointer";
                if (k == "arcUnselect")  return "the part of a dial not yet turned";
                if (k == "pageBg")       return "behind the modules";
                if (k == "offText")      return "caption, knob label";
                if (k == "danger")       return "warning text";
                if (k == "fieldBg")      return "editor, combo";
                if (k == "fieldBgDeep")  return "editor under text";
                if (k == "plotBg")       return "under a plot";
                if (k == "cardBg")       return "module panel";
                if (k == "minor")        return "secondary accent";
                if (k == "warning")      return "switch that is on";
                if (k == "remove")       return "destructive action";
                if (k == "keyWhite")     return "white key";
                if (k == "keyBlack")     return "black key";
                if (k == "keyLabel")     return "key caption";
                if (k.startsWith ("accent"))  return "module accent";
                return {};
            };

            std::vector<SkinSlotItem> v;
            int n = 0;
            const auto* slots = ostheme::keySlots (n);

            for (int i = 0; i < n; ++i)
            {
                const auto& s = slots[i];
                const juce::String key (s.key);
                v.push_back ({ (int) s.id, key, useOf (key) });

                // The pair's second half. Its name is the file's own spelling -
                // the key plus "2", which is what the id is called in Theme.h
                // and what a hand-written file says - so the label a designer
                // shows is the key an author would type.
                if (s.isAccent)
                    v.push_back ({ (int) s.id + 1, key + "2", "accent, second stop" });
            }
            return v;
        }();
        return items;
    }

    // Short name of a slot, for a chip and the change list.
    inline juce::String skinSlotName (int slot)
    {
        const auto& v = skinSlotItems();
        if (slot >= 0 && slot < (int) v.size())
            return v[(std::size_t) slot].name;
        return {};
    }

    inline juce::String skinSlotUse (int slot)
    {
        const auto& v = skinSlotItems();
        if (slot >= 0 && slot < (int) v.size())
            return v[(std::size_t) slot].use;
        return {};
    }

    // The slot a short name addresses, or -1. One author for the lookup, so the
    // designer's grid, the launch flag (ERRA_SYNTH_SKIN_EDIT) and the control
    // port cannot end up with three spellings of "which slot is 'osc2'".
    //
    // Returns the *table index*, which is the same number as the item's `slot`
    // field by construction (see the note above), so a caller can write
    // ostheme::table()[index] with what it gets back.
    inline int skinSlotIndex (const juce::String& name)
    {
        for (const auto& item : skinSlotItems())
            if (item.name == name)
                return item.slot;
        return -1;
    }

    //  Which region a component belongs to, by walking up until a `tagSection`
    //  is found. This is the only correct answer for a component that is not a
    //  region root itself - a plot on the OSC page carries `plots`, not `osc`,
    //  because that is the ambient the plot was dressed under.
    inline ostheme::SectionId sectionOf (const juce::Component* c)
    {
        for (; c != nullptr; c = c->getParentComponent())
            if (c->getProperties().contains ("erraSection"))
                return (ostheme::SectionId) (int) c->getProperties()["erraSection"];

        return ostheme::SectionId::none;
    }

    inline juce::String sectionKey (ostheme::SectionId s)
    {
        int n = 0;
        const auto* keys = ostheme::sectionKeys (n);
        for (int i = 0; i < n; ++i)
            if (keys[i].id == s)
                return juce::String (keys[i].key);
        return "whole";
    }

    class SkinDesigner : public juce::Component,
                         private juce::Timer,
                         private juce::ChangeListener
    {
    public:
        // --------------------------------------------------------------------
        //  Metrics
        //
        //  Chosen so the four bands add up to exactly the editor's body, which
        //  is the space this overlay covers:
        //    38 head + 34 tabs + 337 picture + 250 dock + 42 foot = 701
        //  The picture band is 337 tall and 1060 wide, so a 311-tall page is
        //  drawn at 1:1 with 26px of air and a taller page (one without a dock
        //  or keys - up to 643) is scaled to fit rather than clipped.
        // --------------------------------------------------------------------
        static constexpr int kHeadH = 38;
        static constexpr int kTabH  = 34;
        static constexpr int kDockH = 250;
        static constexpr int kFootH = 42;

        static constexpr int kChipW = 212;
        static constexpr int kChipH = 44;

        static constexpr int kCloseAskW = 456;

        //  The palette under the chips: one heading line, then rows of
        //  "swatch + slot name".
        static constexpr int kPalHeadH = 16;
        static constexpr int kPalRowH  = 20;

        // --------------------------------------------------------------------
        //  Type scale
        //
        //  Three steps, and they are three of the five osui steps rather than
        //  numbers of their own. That distinction is the whole point: this panel
        //  used to call `labelFont().withHeight (8.5f)` in six places, and
        //  withHeight() sets the point size *after* snapFontSize() has run, so
        //  it bypassed the project's scale and produced a size below its own
        //  floor of 9.0. Slot names - the one thing the panel exists to show -
        //  were the smallest text in the whole window.
        //
        //    10.0  secondary: uses, counts, the change list, tab labels
        //    11.5  primary:   slot names, hex values, chip headings
        //    13.0  the picked slot's name, once, at the top of the dock
        // --------------------------------------------------------------------
        static constexpr float kFontMeta = osui::metrics::kFontCaption;   // 10.0
        static constexpr float kFontBody = osui::metrics::kFontTitle;     // 11.5
        static constexpr float kFontHead = osui::metrics::kFontEmphasis;  // 13.0

        //  The separator between name, use and count.
        //
        //  Built from a code point, not from a string literal, because a
        //  literal reaches a String through two different decoders depending on
        //  how it is combined: `s << "  ·  "` decodes the two UTF-8 bytes as one
        //  character, while `"  ·  " + someString` goes through the char* ->
        //  String constructor, which read them as two and drew "Â·" on the chip.
        //  A code point has no encoding to get wrong.
        static const juce::String& dot()
        {
            static const juce::String d (juce::String::charToString ((juce::juce_wchar) 0x00B7));
            return d;
        }

        //  The view switch's caption. "ALL 59" was typed into the paint call,
        //  so the count lived in two places - the button and the slot table -
        //  and would have disagreed with itself the first time a slot was added.
        static juce::String allLabel()
        {
            return ui ("ALL ", "全部 ") + juce::String ((int) skinSlotItems().size());
        }

        //  The one spelling of a colour on screen: "FFE0E6EF", always eight
        //  digits.
        //
        //  It used to drop the "FF" when the colour was opaque, which made the
        //  panel speak two dialects: the chip said E0E6EF and the selector
        //  beside it said FFE0E6EF, about the same colour, four lines apart.
        //  Eight always, because that is what ostheme::hexOf writes into the
        //  file, what the selector draws, and the only form in which the alpha
        //  of `border` (#33000000) is visible at all - and alpha is the one
        //  channel a skin author has to reason about without being able to see
        //  it in the swatch.
        static juce::String displayHexOf (juce::Colour c)
        {
            //  toDisplayString takes "include the alpha", not "include it when
            //  it is interesting" - so the argument is a constant true.
            return c.toDisplayString (true).toUpperCase();
        }

        // --------------------------------------------------------------------
        explicit SkinDesigner (const juce::File& dir)
        {
            skinsDir = dir;
            setOpaque (true);
            setWantsKeyboardFocus (true);

            addAndMakeVisible (picker_);
            picker_.addChangeListener (this);

            auto button = [this] (juce::TextButton& b, const char* text, const char* chinese,
                                  std::function<void()> fn)
            {
                b.setComponentID (text);
                b.setButtonText (ui (text, chinese));
                b.onClick = std::move (fn);
                addAndMakeVisible (b);
            };

            button (flat_, "FLAT", "平面", [this] { setRaised (false); });
            button (raised_, "RAISED", "立体", [this] { setRaised (true); });
            button (undoButton_, "UNDO", "撤销", [this] { stepHistory (false); });
            button (redoButton_, "REDO", "重做", [this] { stepHistory (true); });
            revert_.setTooltip (ui ("Reload the saved skin", "从文件重新载入皮肤，放弃当前修改"));
            reset_.setTooltip (ui ("Restore the stock colour or clear this section override", "恢复当前颜色的默认值，或取消本页的独立配色"));
            button (scopeAll_, "WHOLE", "整套皮肤", [this] { setScope (ostheme::SectionId::none); });
            button (scopeSec_, "SECTION", "仅此页", [this] { setScope (sectionOfPage (page_)); });
            button (copy_,     "COPY", "复制", [this] { copyCurrent(); });
            scopeAll_.setTooltip (ui ("Apply this colour across the skin", "修改整套皮肤的颜色，保留各页独立配色"));
            scopeSec_.setTooltip (ui ("Apply this colour to this section only", "只修改当前页的颜色"));
            button (paste_,    "PASTE", "粘贴", [this] { pasteIntoCurrent(); });
            button (reset_,    "RESET", "恢复默认", [this] { resetCurrent(); });

            button (save_,     "SAVE", "保存", [this] { save(); });
            save_.setTooltip (ui ("Save edits. Factory skins create a personal copy.", "保存修改。内置皮肤会自动创建副本。"));
            button (saveAs_,   "SAVE AS", "另存新皮肤", [this] { saveAs(); });
            saveAs_.setTooltip (ui ("Enter a new name to save a separate skin", "输入新名称，另存为独立皮肤"));
            button (revert_,   "REVERT", "重新载入", [this] { revert(); });
            button (folder_,   "OPEN FOLDER", "打开文件夹", [this] { openFolder(); });
            //  Closing is the one verb that can throw away work, so it asks
            //  first when there is anything to throw away. See requestClose().
            button (close_,    "CLOSE", "关闭", [this] { requestClose(); });

            //  The confirmation lives in the footer band rather than in an
            //  AlertWindow. Every popup in this editor is a desktop window at
            //  100% over a body that carries a scale transform (the known,
            //  accepted failure recorded at the top of this file) - and the
            //  question "save this skin?" appearing in the wrong place, at the
            //  wrong size, over the panel that is asking it, is not a question
            //  anyone should have to answer twice.
            button (closeSave_,    "SAVE & CLOSE", "保存并关闭", [this] { if (save()) doClose(); });
            button (closeDiscard_, "DISCARD", "放弃修改", [this] { discard(); });
            button (preview_, "KEEP PREVIEW", "保留预览", [this] { keepPreview_ = true; doClose(); });
            button (closeCancel_,  "CANCEL", "取消", [this] { cancelClose(); });

            name_.setTextToShowWhenEmpty (ui ("name for SAVE AS", "新皮肤名称"), (juce::Colour) osui::kOffText);
            name_.setJustification (juce::Justification::centredLeft);
            name_.setFont (osui::valueFont());
            addAndMakeVisible (name_);

            // First-use guidance and feedback share one footer line.
            status_.setJustificationType (juce::Justification::centredLeft);
            status_.setFont (osui::labelFont (kFontBody));
            addAndMakeVisible (status_);
        }

        ~SkinDesigner() override
        {
            picker_.removeChangeListener (this);
        }

        // --------------------------------------------------------------------
        //  Hooks into the editor
        // --------------------------------------------------------------------
        std::function<void()> onClose;
        std::function<void()> onChanged, onSaved;

        //  Every region the designer can show. Built by the editor because only
        //  it knows what the tab strip is holding this launch (the AI page only
        //  exists when a control server does).
        std::function<std::vector<SkinPageEntry>()> pageRoots;

        //  How tall this region is when it is the selected one.
        //
        //  A page that is not selected still wears the bounds the tab strip gave
        //  the *selected* page, so ROLL (643 when shown) measures 311 while OSC
        //  is in front - and a snapshot of it came back cut off at the first
        //  row. Only the editor can say, because the answer depends on whether
        //  the dock and the keys apply to that page.
        std::function<int (juce::Component*)> pageHeight;

        juce::File skinsDir;

        // --------------------------------------------------------------------
        void onShown()
        {
            pendingShot_ = false;
            buildPages();
            closeConfirm_ = false;
            if (! keepPreview_ || historyName_ != ostheme::loadedName())
            {
                name_.clear();
                range_ = ostheme::SectionId::none;
                takeBaseline();
            }
            else if (externalChange())
                syncExternal();
            keepPreview_ = false;
            refreshChanges();
            setPage (defaultPageIndex());
            status_.setText (changesPending() ? saveHint() : pickHint(), juce::dontSendNotification);

            dumpTestRects();

            if (const char* want = std::getenv ("ERRA_SYNTH_SKIN_DESIGNER_PAGE"))
            {
                const juce::String v (want);
                for (int i = 0; i < (int) pages_.size(); ++i)
                    if (pages_[(std::size_t) i].name.equalsIgnoreCase (v))
                        setPage (i);
                if (v.equalsIgnoreCase ("ALL"))
                    setAllMode (true);
            }

            //  Open with the page background selected rather than with nothing
            //  selected: an empty dock reads as "this window is broken", and
            //  pageBg is the one slot every region has.
            picked_.assign (1, (int) ostheme::ColorId::pageBg);
            active_ = (int) ostheme::ColorId::pageBg;

            picker_.setCurrentColour (valueOf (activeSlot()), juce::dontSendNotification);
            refreshSkinColours();
            resized();
            repaint();

            // The rect dump has to run again after the first paint: `drew` and
            // `scale` are only known once the page has been laid out and drawn,
            // and the test needs them to turn a click into a picture pixel.
            testDumps_ = 40;
            // The initial shot can precede the first editor tick that dims
            // inactive modules. Refresh once after their enabled state settles.
            schedulePreview();
        }

        //  ColourSelector builds its own children and none of them answer to the
        //  selector's colour ids: a ColourSpace, one hue strip per mode, and
        //  four Slider + Label pairs whose labels JUCE deliberately paints red,
        //  green, blue and black. Dressing the picker therefore means walking
        //  into it.
        //
        //  Worth doing because a skin is a palette: four fixed hues inside it
        //  are four colours the user cannot recolour, which is the one thing
        //  this whole panel exists to prevent. The same walk fixes the sliders,
        //  which were drawing as the stock black bar with a cyan handle.
        static void dressPickerTree (juce::Component& c)
        {
            for (auto* child : c.getChildren())
            {
                if (child == nullptr)
                    continue;

                if (auto* l = dynamic_cast<juce::Label*> (child))
                {
                    ostheme::skinColour (*l, juce::Label::textColourId,       osui::kBodyText);
                    ostheme::skinColour (*l, juce::Label::backgroundColourId, osui::kFieldBg);
                    ostheme::skinColour (*l, juce::Label::outlineColourId,    osui::kFieldBg);
                }
                else if (auto* s = dynamic_cast<juce::Slider*> (child))
                {
                    ostheme::skinColour (*s, juce::Slider::thumbColourId,    osui::kAccentOsc.base);
                    ostheme::skinColour (*s, juce::Slider::trackColourId,    osui::kHeadingText);
                    ostheme::skinColour (*s, juce::Slider::backgroundColourId, osui::kBorder);
                    ostheme::skinColour (*s, juce::Slider::textBoxTextColourId, osui::kHeadingText);
                    ostheme::skinColour (*s, juce::Slider::textBoxBackgroundColourId, osui::kFieldBg);
                    ostheme::skinColour (*s, juce::Slider::textBoxOutlineColourId, osui::kBorder);
                }

                dressPickerTree (*child);
            }
        }

        //  Re-dress this overlay itself whenever the skin moves, so the designer
        //  is not the one window that ignores its own edit.
        void refreshSkinColours()
        {
            ostheme::skinColour (picker_, juce::ColourSelector::backgroundColourId, osui::kFieldBg);
            ostheme::skinColour (picker_, juce::ColourSelector::labelTextColourId,  osui::kBodyText);

            //  The selector's own ids stop at its own paint(); everything the
            //  user actually clicks is a child.
            dressPickerTree (picker_);

            auto dress = [this] (juce::TextButton& b, bool primary)
            {
                if (primary)
                {
                    ostheme::skinColour (b, juce::TextButton::buttonColourId,  osui::kAccentOsc.base);
                    ostheme::skinColour (b, juce::TextButton::buttonOnColourId, osui::kAccentOsc.base);
                    b.setColour (juce::TextButton::textColourOffId, ostheme::captionOn (osui::kAccentOsc.base, osui::kHeadingText));
                    b.setColour (juce::TextButton::textColourOnId, ostheme::captionOn (osui::kAccentOsc.base, osui::kHeadingText));
                }
                else
                {
                    ostheme::skinColour (b, juce::TextButton::buttonColourId,  osui::kFieldBg);
                    ostheme::skinColour (b, juce::TextButton::buttonOnColourId, osui::kAccentOsc.base);
                    ostheme::skinColour (b, juce::TextButton::textColourOffId,  osui::kBodyText);
                    b.setColour (juce::TextButton::textColourOnId, ostheme::captionOn (osui::kAccentOsc.base, osui::kHeadingText));
                }
            };

            for (auto* b : { &flat_, &raised_, &undoButton_, &redoButton_, &preview_ })
                dress (*b, false);
            dress (copy_, false);  dress (paste_, false);  dress (reset_, false);
            dress (scopeAll_, false); dress (scopeSec_, false);
            dress (save_, true);   dress (saveAs_, false); dress (revert_, false);
            dress (folder_, false); dress (close_, false);

            //  The close answers. SAVE & CLOSE is the primary because it keeps
            //  the work; discarding is drawn in the danger ink rather than in
            //  the neutral one, because it is the only button in this panel
            //  whose consequence cannot be undone.
            dress (closeSave_, true);
            dress (closeDiscard_, false);
            dress (closeCancel_, false);
            ostheme::skinColour (closeDiscard_, juce::TextButton::textColourOffId, osui::kDanger);

            name_.setColour (juce::TextEditor::backgroundColourId,   (juce::Colour) osui::kFieldBg);
            name_.setColour (juce::TextEditor::textColourId,         (juce::Colour) osui::kBodyText);
            name_.setColour (juce::TextEditor::outlineColourId,      (juce::Colour) osui::kBorder);
            name_.setColour (juce::TextEditor::focusedOutlineColourId, (juce::Colour) osui::kAccentOsc.base);

            status_.setColour (juce::Label::textColourId, ostheme::captionOn (osui::kCardBg, osui::kBodyText));
            repaint();   // the scope mark is drawn in paintOverChildren
            repaint();
        }

        // --------------------------------------------------------------------
        //  Painting
        // --------------------------------------------------------------------
        void paint (juce::Graphics& g) override
        {
            g.fillAll ((juce::Colour) osui::kBackground);

            const auto headT = (juce::Colour) osui::kHeadingText;
            const auto bodyT = (juce::Colour) osui::kBodyText;
            const auto offT  = (juce::Colour) osui::kOffText;
            const auto field = (juce::Colour) osui::kFieldBg;
            const auto line  = (juce::Colour) osui::kBorder;

            // ---- head ----
            {
                g.setColour ((juce::Colour) osui::kCardBg);
                g.fillRect (head_);

                g.setColour (headT);
                g.setFont (osui::labelFont (kFontHead).withExtraKerningFactor (0.08f));
                g.drawText ("SKIN DESIGNER",
                            head_.reduced (14, 0).removeFromLeft (168),
                            juce::Justification::centredLeft, false);

                // the skin being edited, as a chip rather than a sentence
                const auto& nm = currentName();
                juce::Rectangle<int> chip (head_.getX() + 186, head_.getY() + 8, 0, 22);
                const auto f = osui::valueFont (kFontBody);
                //  Clamped to the view switch: a long name ("My Dark Skin v2
                //  final") would otherwise run under ALL 59, and at 11.5 the
                //  chip is wide enough for that to happen with a name of about
                //  thirty characters.
                chip.setWidth (juce::jmin (flat_.getX() - chip.getX() - 102,
                                           juce::GlyphArrangement::getStringWidthInt (f, nm) + 36));
                g.setColour (field);
                g.fillRoundedRectangle (chip.toFloat(), 5.0f);
                g.setColour (bodyT);
                g.setFont (f);
                g.drawText (nm, chip.reduced (5, 0), juce::Justification::centred, true);
                g.setFont (osui::labelFont (kFontBody));
                g.drawText (ui ("Skin style", "整体样式"), flat_.getBounds().translated (-86, 0).withWidth (76),
                            juce::Justification::centredRight);

                // the view switch: pages, or all 59 at once for consistency
                const auto allBtn = allButton_;
                g.setColour (allMode_ ? (juce::Colour) osui::kAccentOsc.base
                                      : (juce::Colour) osui::kFieldBg);
                g.fillRoundedRectangle (allBtn.toFloat(), 5.0f);
                g.setColour (allMode_ ? (juce::Colour) osui::kHeadingText : bodyT);
                g.setFont (osui::labelFont (kFontBody).withExtraKerningFactor (0.04f));
                g.drawText (allLabel(), allBtn, juce::Justification::centred, false);

                g.setColour (line.withAlpha (0.6f));
                g.drawHorizontalLine (head_.getBottom() - 1, (float) head_.getX(), (float) head_.getRight());
            }

            // ---- tabs ----
            {
                for (const auto& t : tabRects_)
                {
                    const auto& p = pages_[(std::size_t) t.second];
                    const bool on = ! allMode_ && t.second == page_;

                    if (on)
                    {
                        g.setColour ((juce::Colour) osui::kPageBg);
                        g.fillRect (t.first);
                        g.setColour ((juce::Colour) osui::kAccentOsc.base);
                        g.fillRect (t.first.getX() + 6, t.first.getBottom() - 2,
                                    t.first.getWidth() - 12, 2);
                    }
                    else if (t.first.contains (mousePos_))
                    {
                        g.setColour ((juce::Colour) osui::kFieldBg.withAlpha (0.55f));
                        g.fillRect (t.first);
                    }

                    //  Two ranks, both drawn at full alpha: the tab you are on
                    //  takes headingText and owns a pageBg fill plus the accent
                    //  rule; the rest take bodyText. The distinction does not
                    //  need to be made by ink - the fill and the rule already
                    //  make it - so there is no third tone between them.
                    //
                    //  This used to be bodyText at 0.72, which is 3.26:1 here,
                    //  and before that offText, which is the tone a switched-off
                    //  module wears: thirteen navigation labels reading as
                    //  disabled is the one thing a tab strip must never say.
                    //
                    //  The caption step became the body step in the same pass.
                    //  Fourteen labels fitted at 10 because the strip had 47 px
                    //  of air between each of them; at 11.5 it has 44, which is
                    //  the same strip reading as words rather than as marks.
                    g.setColour (on ? headT : bodyT);
                    g.setFont (osui::labelFont (kFontBody).withExtraKerningFactor (0.04f));
                    g.drawText (p.name, t.first, juce::Justification::centred, false);
                }

                g.setColour (line.withAlpha (0.5f));
                g.drawHorizontalLine (tabRects_.empty() ? tabBar_.getBottom() : tabBar_.getBottom() - 1,
                                      (float) tabBar_.getX(), (float) tabBar_.getRight());
            }

            // ---- the picture ----
            if (allMode_)
                paintAllGrid (g);
            else
                paintPage (g);

            // ---- dock ----
            paintDock (g);

            // ---- foot ----
            {
                g.setColour ((juce::Colour) osui::kCardBg);
                g.fillRect (foot_);
                g.setColour (line.withAlpha (0.6f));
                g.drawHorizontalLine (foot_.getY(), (float) foot_.getX(), (float) foot_.getRight());

                if (closeConfirm_)
                {
                    g.setColour (headT);
                    g.setFont (osui::valueFont (kFontBody));
                    g.drawText (zh() ? juce::String::fromUTF8 ("保留预览仅本次有效。放弃修改将恢复到编辑前或上次保存时的外观。")
                                     : "Keep preview for this session or discard unsaved edits?",
                                foot_.reduced (14, 0).withTrimmedRight (kCloseAskW),
                                juce::Justification::centredLeft, true);
                }
            }
        }

        //  One region, drawn at 1:1 when it fits. `drew` and `scale` are kept
        //  because the mouse handler has to invert exactly this rectangle - a
        //  hit test computed a second time is a second answer that can drift by
        //  a pixel and pick the neighbouring knob.
        void paintPage (juce::Graphics& g)
        {
            if (pages_.empty() || page_ < 0 || page_ >= (int) pages_.size())
                return;

            const auto headT = (juce::Colour) osui::kHeadingText;
            const auto bodyT = (juce::Colour) osui::kBodyText;

            auto& p = pages_[(std::size_t) page_];

            if (p.dirty || ! p.image.isValid())
                shoot (p);

            if (! p.image.isValid())
            {
                g.setColour ((juce::Colour) osui::kOffText);
                g.setFont (osui::valueFont());
                g.drawText ("this region has not been built yet",
                            picture_, juce::Justification::centred, false);
                return;
            }

            const auto avail = picture_.reduced (0, 8);
            //  The image is p.px pixels per logical pixel, so the size it wants
            //  on screen is its pixel size divided by p.px - using the raw pixel
            //  size here would report a 1.5x page as "0.67x" and shrink it.
            const float iw = (float) p.image.getWidth()  / juce::jmax (1.0f, p.px);
            const float ih = (float) p.image.getHeight() / juce::jmax (1.0f, p.px);
            const float k = juce::jmin (1.0f,
                                        (float) avail.getHeight() / ih,
                                        (float) avail.getWidth()  / iw);

            const int w = juce::roundToInt (iw * k);
            const int h = juce::roundToInt (ih * k);
            const juce::Rectangle<int> r (avail.getCentreX() - w / 2,
                                          avail.getY() + (avail.getHeight() - h) / 2,
                                          w, h);
            p.scale = k;

            //  The destination is given in *fractions*, on purpose.
            //
            //  The snapshot is p.px device px per logical px, so the size it
            //  wants on screen is imageSize / p.px - which is 310.67 logical px
            //  for a 311 px page at 1.5x, not 311. Rounded up to 311 the
            //  vertical ratio becomes 311 x 1.5 / 466 = 1.00107, the sample
            //  grid slips a hundredth of a pixel per row, and by the bottom of
            //  the picture every pixel is an interpolation of two. That is
            //  what "the page looks pale" was: fills within 4 units, text cores
            //  at 155 instead of 56, because text is what a resample destroys
            //  and a flat fill is what it does not.
            //
            //  Dividing by p.px instead of rounding keeps every sample on a
            //  pixel centre, so the picture is drawn as it was photographed.
            const float dev = juce::jmax (1.0f, p.px);
            const float fx  = (float) juce::roundToInt ((float) r.getX() * dev) / dev;
            const float fy  = (float) juce::roundToInt ((float) r.getY() * dev) / dev;
            //  k is applied here and nowhere else: a page taller than the band
            //  (ROLL is 643, PRESETS and AI are 566) has to be shrunk, and a
            //  rectangle built from the image size alone leaves it at full size
            //  and lets it run under the dock.
            const juce::Rectangle<float> rf (fx, fy,
                                             (float) p.image.getWidth()  / dev * k,
                                             (float) p.image.getHeight() / dev * k);

            //  What the picture actually covers, for hit-testing.
            p.drew = rf.getSmallestIntegerContainer();

            //  Opaque, explicitly. juce::Graphics::drawImage multiplies the
            //  picture by the *current fill colour's* alpha (see
            //  RenderingHelpers::renderImage: `alpha = fillType.colour.getAlpha()`),
            //  and the line above the picture leaves that alpha at 0.5 because a
            //  divider is drawn with `withAlpha (0.5f)`. Nothing about a colour
            //  set two statements earlier suggests it reaches an image - which
            //  is why this cost so long to find: every fill in the picture came
            //  back 4 units light (232,236,244 -> 228,233,241) and every glyph
            //  core at 155 instead of 56, which reads as "the page has been
            //  washed out" and not as "the last setColour is still in force".
            g.setOpacity (1.0f);
            g.drawImage (p.image, rf, juce::RectanglePlacement::stretchToFit);

            // ---- what is under the cursor ----
            //
            //  The picture was the one surface in this panel with no hover
            //  state: the tabs lit up, palette rows lit up, and the page -
            //  the thing the panel exists to let you aim at - stayed inert
            //  until you committed a click. On a page of forty knobs that
            //  means aiming is guesswork, and a wrong guess moves the picker
            //  and the whole dock to another slot.
            //
            //  Two marks, because they answer two questions. The box says
            //  *which rectangle* the click would take (it is the hit table's
            //  own rectangle, so the two cannot disagree); the label says what
            //  it is, beside the cursor rather than in a corner, because the
            //  eye is already there.
            if (hotSlot_ >= 0 && ! hotRect_.isEmpty() && hotRect_ != selectedRect_)
            {
                juce::Rectangle<int> s ((hotRect_.toFloat() * p.scale).getSmallestIntegerContainer());
                s.translate (p.drew.getX(), p.drew.getY());
                const auto acc = (juce::Colour) osui::kAccentOsc.base;
                g.setColour (acc.withAlpha (0.10f));
                g.fillRect (s);
                g.setColour (acc.withAlpha (0.80f));
                g.drawRect (s, 1);
            }

            //  The label sits over the box it names, not beside the cursor.
            //  Following the pointer would re-draw a 1060x337 composite on
            //  every mouse move for a 120 px pill; anchored, the picture only
            //  repaints when the box under the cursor changes.
            if (hotSlot_ >= 0 && ! hotRect_.isEmpty() && ! closeConfirm_)
            {
                auto label = displaySlot (hotSlot_);
                const int nh = countOnPage (hotSlot_);
                if (nh > 1)
                    label << "  " << dot() << "  " << nh << ui (" places", " 处");

                const auto f = osui::valueFont (kFontMeta);
                const int tw = juce::GlyphArrangement::getStringWidthInt (f, label) + 14;

                juce::Rectangle<int> hb;
                if (! hotRect_.isEmpty())
                {
                    hb = (hotRect_.toFloat() * p.scale).getSmallestIntegerContainer();
                    hb.translate (p.drew.getX(), p.drew.getY());
                }

                const int bx = hb.isEmpty()
                                   ? picture_.getCentreX() - tw / 2
                                   : juce::jlimit (p.drew.getX() + 4, picture_.getRight() - tw - 4,
                                                   hb.getX() + hb.getWidth() / 2 - tw / 2);
                int by = hb.isEmpty() ? picture_.getBottom() - 24 : hb.getY() - 22;
                if (! hb.isEmpty() && by < picture_.getY() + 4)
                    by = hb.getBottom() + 4;

                const juce::Rectangle<int> box (bx, by, tw, 18);
                g.setColour (((juce::Colour) osui::kFieldBg).withAlpha (0.95f));
                g.fillRoundedRectangle (box.toFloat(), 3.0f);
                g.setColour ((juce::Colour) osui::kBorder.withAlpha (0.6f));
                g.drawRoundedRectangle (box.toFloat().reduced (0.5f), 3.0f, 0.7f);
                g.setColour (hotSlot_ == activeSlot() ? headT : bodyT);
                g.setFont (f);
                g.drawText (label, box, juce::Justification::centred, false);
            }

            // the crop mark, when a click has landed somewhere
            if (selectedRect_.getWidth() > 0)
            {
                juce::Rectangle<int> s ((selectedRect_.toFloat() * p.scale).getSmallestIntegerContainer());
                s.translate (p.drew.getX(), p.drew.getY());
                g.setColour ((juce::Colour) osui::kAccentOsc.base);
                g.drawRect (s, 2);
            }

            //  How this picture stands relative to the real page, in the corner.
            //  1:1 on a full page is the normal case and says nothing; a scaled
            //  picture has to say so, because a scaled picture stops being
            //  evidence about stroke weights. A very short region gives its
            //  size instead: the tab strip is 24 px in a 337 px band, and
            //  without a number that reads as "this page failed to load".
            juce::String tag;
            if (k < 0.995f)
                tag = juce::String (k, 2) + "x";
            else if (ih < 120.0f)
                tag << juce::String (juce::roundToInt (iw)) << " x " << juce::String (juce::roundToInt (ih));

            if (tag.isNotEmpty())
            {
                const auto f = osui::valueFont (kFontMeta);
                const int tw = juce::roundToInt (f.getStringWidthFloat (tag)) + 14;
                //  Below a short picture, inside a full one: at 24 px tall there
                //  is no "inside the corner" that is not on top of the labels.
                const int by = (ih < 60.0f) ? p.drew.getBottom() + 2
                                            : p.drew.getBottom() - 22;
                juce::Rectangle<int> box (p.drew.getRight() - tw - 6, by, tw, 18);
                g.setColour ((juce::Colour) osui::kFieldBg.withAlpha (0.9f));
                g.fillRoundedRectangle (box.toFloat(), 3.0f);
                g.setColour ((juce::Colour) osui::kOffText);
                g.setFont (f);
                g.drawText (tag, box, juce::Justification::centred, false);
            }
        }

        //  59 swatches, eight across. Kept because "do these 59 read as one
        //  family" is a real question, and it is the one question a page layout
        //  cannot answer.
        void paintAllGrid (juce::Graphics& g)
        {
            const auto headT = (juce::Colour) osui::kHeadingText;
            const auto bodyT = (juce::Colour) osui::kBodyText;
            const auto offT  = (juce::Colour) osui::kOffText;

            for (const auto& c : cells_)
            {
                const auto base = valueOf (c.second);
                //  20 of swatch over 15 of name, then the hex when the cell is
                //  tall enough to hold a third line. The grid is 10 across and
                //  6 down in a 325 px band, so a cell is 54 and has the room;
                //  the test is there so a shorter panel drops the hex instead of
                //  drawing it through the bottom edge.
                juce::Rectangle<int> sw (c.first.getX(), c.first.getY(), c.first.getWidth(), 20);

                g.setColour (base);
                g.fillRoundedRectangle (sw.toFloat(), 3.0f);

                //  The same two-ring rule as the dock palette: a light slot on a
                //  light surface needs a dark edge to read as filled.
                g.setColour (base.getPerceivedBrightness() > 0.62f
                                 ? juce::Colour (0x4D000000)
                                 : juce::Colour (0x55FFFFFF));
                g.drawRoundedRectangle (sw.toFloat().reduced (0.5f), 3.0f, 0.8f);

                //  A section override wears a corner mark: it means "this value
                //  is not the one the whole window would give you". A slot pinned
                //  somewhere else gets a hollow one - visible in WHOLE, where the
                //  solid mark can never appear.
                if (isOverridden (c.second))
                {
                    g.setColour ((juce::Colour) osui::kAccentOsc.base);
                    g.fillRect (sw.getRight() - 4, sw.getY(), 4, 4);
                }
                else if (pinnedCount (c.second) > 0)
                {
                    g.setColour (((juce::Colour) osui::kAccentOsc.base).withAlpha (0.9f));
                    g.drawRect (sw.getRight() - 5, sw.getY() + 1, 5, 5, 1);
                }

                //  The name is the reason this grid exists, so it is drawn in
                //  bodyText, not offText. offText is the "disabled module" tone:
                //  on the light skin it lands at 3.2:1 against pageBg, which is
                //  under the 4.5:1 floor for text this size and reads as a grey
                //  smudge at a glance - exactly the wrong tone for the one thing
                //  a person is scanning for.
                g.setColour (c.second == activeSlot() ? headT : bodyT);
                g.setFont (osui::labelFont (kFontMeta));
                g.drawFittedText (displaySlot (c.second),
                                  c.first.withY (c.first.getY() + 21).withHeight (15),
                                  juce::Justification::centredLeft, 1, 0.85f);

                //  The value, under the key. The ALL view is the one place that
                //  answers "are these fifty-nine colours one family", and every
                //  other view already shows the hex - so without it here the one
                //  view meant for comparison was the one you could not compare
                //  against the file.
                if (c.first.getHeight() >= 44)
                {
                    g.setColour (offT);
                    g.setFont (osui::labelFont (kFontMeta));
                    g.drawText (displayHexOf (base),
                                c.first.withY (c.first.getY() + 36).withHeight (13),
                                juce::Justification::centredLeft, false);
                }
            }
        }

        void paintDock (juce::Graphics& g)
        {
            const auto headT = (juce::Colour) osui::kHeadingText;
            const auto bodyT = (juce::Colour) osui::kBodyText;
            const auto offT  = (juce::Colour) osui::kOffText;
            const auto line  = (juce::Colour) osui::kBorder;
            const auto field = (juce::Colour) osui::kFieldBg;

            g.setColour ((juce::Colour) osui::kCardBg);
            g.fillRect (dock_);
            g.setColour (line.withAlpha (0.6f));
            g.drawHorizontalLine (dock_.getY(), (float) dock_.getX(), (float) dock_.getRight());

            // ---- what is picked ----
            {
                auto r = pickedRow_;
                const auto title = ui ("Editing  /  ", "当前编辑  /  ")
                    + (range_ == ostheme::SectionId::none ? ui ("Whole skin", "整套皮肤")
                       : sectionKey (range_).toUpperCase() + ui (" only", " 仅此页"));
                g.setColour (headT);
                const auto font = osui::labelFont (kFontHead).withExtraKerningFactor (0.02f);
                g.setFont (font);
                const int tw = juce::GlyphArrangement::getStringWidthInt (font, title) + 6;
                g.drawText (title, r.removeFromLeft (std::min (r.getWidth(), tw)),
                            juce::Justification::centredLeft, false);

                const auto sub = pickedSubtitle();
                if (sub.isNotEmpty())
                {
                    r.removeFromLeft (10);
                    g.setColour (offT);
                    g.setFont (osui::valueFont (kFontBody));
                    g.drawText (sub, r, juce::Justification::centredLeft, false);
                }
            }

            // ---- the slots ----
            for (const auto& chip : chipRects_)
            {
                const int slot = chip.second;
                const bool on = slot == activeSlot();
                const auto c = valueOf (slot);

                g.setColour (on ? (juce::Colour) osui::kCardBg : (juce::Colour) osui::kFieldBg);
                g.fillRoundedRectangle (chip.first.toFloat(), 5.0f);
                if (on)
                {
                    g.setColour ((juce::Colour) osui::kAccentOsc.base);
                    g.drawRoundedRectangle (chip.first.toFloat().reduced (0.8f), 5.0f, 1.6f);
                }

                auto r = chip.first.reduced (6, 0);
                juce::Rectangle<int> sw (r.getX(), r.getCentreY() - 16, 32, 32);
                g.setColour (c);
                g.fillRoundedRectangle (sw.toFloat(), 4.0f);
                g.setColour ((juce::Colour) osui::kBorder.withAlpha (0.8f));
                g.drawRoundedRectangle (sw.toFloat().reduced (0.5f), 4.0f, 0.8f);

                r.removeFromLeft (42);
                //  Two lines, centred as a block rather than stacked from the
                //  top: at 44 tall the old stack (14 + 13 from y=0) left 17 px
                //  of dead space under the name, which is what made every chip
                //  look like it had slipped upwards.
                auto text = r.withTrimmedRight (34).withSizeKeepingCentre (r.getWidth() - 34, 34);

                //  The hex is the value; the name is the key. Sizing them the
                //  same made the card read as one run of small text, so the hex
                //  takes the emphasis step and the name the body step.
                g.setColour (headT);
                g.setFont (osui::valueFont (kFontHead));
                g.drawText (displayHexOf (c),
                            text.removeFromTop (17), juce::Justification::centredLeft, false);

                const auto nm  = displaySlot (slot);
                const auto use = zh() ? skinSlotName (slot) : skinSlotUse (slot);
                {
                    auto row = text.removeFromTop (17);
                    g.setColour (bodyT);
                    //  The body step, as the note above says. It was left on the
                    //  caption step when the sizes were re-plumbed, so the one
                    //  line that names the colour stayed the smallest text on
                    //  the card while the hex above it grew.
                    g.setFont (osui::valueFont (zh() ? kFontHead : kFontBody));
                    const int nw = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), nm) + 6;
                    g.drawText (nm, row.removeFromLeft (juce::jmin (row.getWidth(), nw)),
                                juce::Justification::centredLeft, false);
                    if (use.isNotEmpty() && row.getWidth() > 24)
                    {
                        row.removeFromLeft (5);
                        g.setColour (offT);
                        g.setFont (osui::valueFont (kFontMeta));
                        g.drawFittedText (dot() + " " + use, row,
                                          juce::Justification::centredLeft, 1, 0.85f);
                    }
                }

                // how many components on *this* region wear it - the number that
                // turns "I changed one colour" into "I changed twenty places"
                const int n = countOnPage (slot);
                if (n > 0)
                {
                    const juce::String cnt (n);
                    const auto f = osui::valueFont (kFontMeta);
                    const int cw = juce::roundToInt (f.getStringWidthFloat (cnt)) + 12;
                    juce::Rectangle<int> badge (chip.first.getRight() - cw - 6,
                                                chip.first.getCentreY() - 9, cw, 18);
                    //  A solid field behind the number, not a 35% wash of the
                    //  border: on the pale skin that wash and the offText digit
                    //  came out within a few values of each other and the badge
                    //  read as a plain grey ball with nothing in it.
                    g.setColour (field);
                    g.fillRoundedRectangle (badge.toFloat(), 9.0f);
                    g.setColour (bodyT);
                    g.setFont (f);
                    g.drawText (cnt, badge, juce::Justification::centred, false);
                }
            }

            if (! palRects_.empty())
            {
                g.setColour (offT);
                g.setFont (osui::labelFont (kFontMeta).withExtraKerningFactor (0.10f));
                g.drawText (ui ("PALETTE", "本页配色"), juce::Rectangle<int> (palBlock_.getX(), palBlock_.getY(),
                                                             palBlock_.getWidth(), kPalHeadH),
                            juce::Justification::centredLeft, false);

                //  The count says how many colours the page wears, which is the
                //  number that decides whether a skin is one palette or five.
                //
                //  It sat at 0.75 of offText, which is 3.12:1 on this card - the
                //  one number on the row a person is meant to read at a glance,
                //  drawn under the floor. Full offText is 5.11:1.
                {
                    const auto f = osui::labelFont (kFontMeta).withExtraKerningFactor (0.10f);
                    const int hw = juce::GlyphArrangement::getStringWidthInt (f, ui ("PALETTE", "本页配色")) + 10;
                    g.setColour (offT);
                    g.setFont (osui::valueFont (kFontMeta));
                    g.drawText (juce::String (palCount_) + ui (" on this page", " 色"),
                                juce::Rectangle<int> (palBlock_.getX() + hw, palBlock_.getY(),
                                                      palBlock_.getWidth() - hw, kPalHeadH),
                                juce::Justification::centredLeft, false);
                }

                for (const auto& e : palRects_)
                {
                    const int slot = e.second;
                    const bool on  = slot == activeSlot();
                    auto r = e.first;

                    if (slot == hotPal_ && ! on)
                    {
                        g.setColour ((juce::Colour) osui::kBorder.withAlpha (0.16f));
                        g.fillRoundedRectangle (r.toFloat(), 4.0f);
                    }

                    //  The live entry is washed as well as ringed. A ring alone
                    //  is not enough here: the swatch beside it is an arbitrary
                    //  colour, so on a green slot an accent ring reads as part
                    //  of the swatch rather than as a mark on it.
                    if (on)
                    {
                        g.setColour (((juce::Colour) osui::kAccentOsc.base).withAlpha (0.13f));
                        g.fillRoundedRectangle (r.toFloat(), 4.0f);
                    }

                    juce::Rectangle<int> sw (r.getX() + 1, r.getCentreY() - 5, 11, 11);
                    const auto sc = valueOf (slot);
                    g.setColour (sc);
                    g.fillRoundedRectangle (sw.toFloat(), 2.5f);

                    //  A ring that works on both ends of the palette. kBorder is
                    //  20% black, so a pale slot (keyWhite, rotaryBorder) on the
                    //  card was a white square with a nearly invisible edge - it
                    //  read as an empty checkbox, i.e. as "this colour is not
                    //  set", which is the opposite of what a solid fill means.
                    g.setColour (sc.getPerceivedBrightness() > 0.62f
                                     ? juce::Colour (0x4D000000)
                                     : juce::Colour (0x55FFFFFF));
                    g.drawRoundedRectangle (sw.toFloat().reduced (0.5f), 2.5f, 0.8f);
                    if (on)
                    {
                        g.setColour ((juce::Colour) osui::kAccentOsc.base);
                        g.drawRoundedRectangle (sw.toFloat().reduced (0.5f), 2.5f, 1.4f);
                    }

                    //  This slot carries a value in a region other than the one
                    //  being edited. In WHOLE the old mark said nothing at all
                    //  here, so a pinned colour and an inherited one looked
                    //  identical and the only way to find the difference was to
                    //  walk thirteen tabs.
                    //
                    //  It follows the name rather than sitting at the cell's
                    //  right edge: 30 px of air between a word and a mark makes
                    //  the mark look like it belongs to whatever comes next.
                    const auto nm = displaySlot (slot);
                    const auto nameFont = osui::valueFont (zh() ? kFontHead : kFontBody);
                    const int nameW = juce::GlyphArrangement::getStringWidthInt (nameFont, nm);
                    const int nameAvail = r.getWidth() - 18 - 8;

                    auto markRect = [&] { return juce::Rectangle<int> (
                        r.getX() + 18 + juce::jmin (nameW, nameAvail) + 5,
                        r.getCentreY() - 2, 5, 5); };

                    if (pinnedCount (slot) > 0 && markRect().getRight() < r.getRight() - 2)
                    {
                        g.setColour (((juce::Colour) osui::kAccentOsc.base).withAlpha (0.9f));
                        g.drawRect (markRect(), 1);
                    }

                    //  The slot name is the body of this panel - the thing the
                    //  palette exists to say - so it takes the body step, not
                    //  the caption step it shared with the heading above it.
                    //
                    //  Fitted rather than drawn: the column is measured from the
                    //  longest name at this same font, but 4 px of rounding and
                    //  a family with a wider fit can still push the last glyph
                    //  out - and "headingTex" is worse than a name set a tenth
                    //  smaller.
                    g.setColour (on ? headT : bodyT);
                    g.setFont (nameFont);
                    g.drawFittedText (nm,
                                      r.withTrimmedLeft (18).withTrimmedRight (8),
                                      juce::Justification::centredLeft, 1, 0.92f);
                }

                //  "+N" used to be a label. It is the only indication that the
                //  palette is holding more than it shows, so it is a button:
                //  clicking it pages the block, and the wheel does the same.
                palMore_ = {};
                if (palHidden_ > 0 && ! palRects_.empty())
                {
                    const auto last = palRects_.back().first;
                    const auto f = osui::valueFont (kFontMeta);
                    const auto label = "+" + juce::String (palHidden_);
                    const int w = juce::GlyphArrangement::getStringWidthInt (f, label) + 14;

                    palMore_ = { last.getRight() + 6, last.getCentreY() - 9,
                                 juce::jmin (w, juce::jmax (0, palBlock_.getRight() - last.getRight() - 6)),
                                 18 };

                    if (palMore_.getWidth() > 12)
                    {
                        g.setColour (palMore_.contains (mousePos_)
                                         ? (juce::Colour) osui::kAccentOsc.base
                                         : (juce::Colour) osui::kFieldBg);
                        g.fillRoundedRectangle (palMore_.toFloat(), 9.0f);
                        g.setColour (palMore_.contains (mousePos_) ? (juce::Colour) osui::kHeadingText
                                                                  : offT);
                        g.setFont (f);
                        g.drawText (label, palMore_, juce::Justification::centred, false);
                    }
                }
            }

            // ---- the change list ----
            //
            //  Vertical, one row per change, was -> now. It used to be a single
            //  horizontal strip of "the new colour" chips, which said what a
            //  slot became but never what it had been - the one thing an undo
            //  decision turns on - and it left the lower half of the dock empty
            //  because a row of chips is 20 px tall however many changes there
            //  are. A stack grows into that space instead of beside it.
            {
                auto r = changeStrip_;
                g.setColour (offT);
                g.setFont (osui::labelFont (kFontMeta).withExtraKerningFactor (0.10f));
                g.drawText (shapeChanged() ? ui ("CHANGES   /   SKIN STYLE", "修改记录  /  整体样式") : ui ("CHANGES", "修改记录"), r.removeFromTop (18), juce::Justification::centredLeft, false);

                if (changes_.empty())
                {
                    g.setColour (offT);
                    g.setFont (osui::valueFont (kFontMeta));
                    g.drawText (shapeChanged() ? (ostheme::baseStyle().neu ? ui ("Flat to raised", "平面 → 立体") : ui ("Raised to flat", "立体 → 平面")) : ui ("No changes", "暂无修改"), r.removeFromTop (18), juce::Justification::centredLeft, false);
                }
                else
                {
                    for (const auto& cr : changeRects_)
                    {
                        const auto& ch = changes_[(std::size_t) cr.second];
                        auto row = cr.first;

                        //  was -> now, as two swatches rather than two hex
                        //  strings: the question these rows answer is "is that
                        //  better than it was", and that is a comparison of
                        //  areas, not of digits.
                        juce::Rectangle<int> was (row.getX(), row.getCentreY() - 6, 12, 12);
                        // Only an all-zero section override inherits. Transparent
                        // global colours and nonzero RGB with zero alpha are values.
                        const bool local = ch.section != ostheme::SectionId::none;
                        const bool inherits = local && ch.now.getARGB() == 0;
                        const auto slot = (std::size_t) ch.slot;
                        g.setColour (local && ch.was.getARGB() == 0 ? base_.table[slot] : ch.was);
                        g.fillRoundedRectangle (was.toFloat(), 2.0f);
                        g.setColour ((juce::Colour) osui::kBorder.withAlpha (0.55f));
                        g.drawRoundedRectangle (was.toFloat().reduced (0.5f), 2.0f, 0.7f);

                        juce::Rectangle<int> arrow (was.getRight() + 3, row.getCentreY() - 5, 13, 10);
                        {
                            //  A drawn arrow, not a ">" or a "→": the first is
                            //  punctuation pretending to be an icon and the
                            //  second is a code point the Latin face may not
                            //  carry.
                            g.setColour (offT.withAlpha (0.75f));
                            g.drawHorizontalLine (arrow.getCentreY(),
                                                  (float) arrow.getX(), (float) arrow.getRight() - 3.0f);
                            juce::Path head;
                            head.addTriangle ((float) arrow.getRight() - 3.0f, (float) arrow.getCentreY() - 2.5f,
                                              (float) arrow.getRight(),       (float) arrow.getCentreY(),
                                              (float) arrow.getRight() - 3.0f, (float) arrow.getCentreY() + 2.5f);
                            g.fillPath (head);
                        }

                        juce::Rectangle<int> now (arrow.getRight() + 3, row.getCentreY() - 6, 12, 12);
                        g.setColour (inherits ? ostheme::table()[slot] : ch.now);
                        g.fillRoundedRectangle (now.toFloat(), 2.0f);
                        g.setColour ((juce::Colour) osui::kBorder.withAlpha (0.55f));
                        g.drawRoundedRectangle (now.toFloat().reduced (0.5f), 2.0f, 0.7f);

                        //  Name then value as two fixed columns rather than
                        //  name on the left and value pinned to the row's right
                        //  edge: at 470 wide that put 300 px of nothing between
                        //  a slot and its own hex, and the eye read them as two
                        //  unrelated lists.
                        auto text = row.withTrimmedLeft (now.getRight() - row.getX() + 8);
                        g.setColour (bodyT);
                        g.setFont (osui::valueFont (kFontMeta));
                        g.drawFittedText (displaySlot (ch.slot),
                                          text.removeFromLeft (juce::jmin (text.getWidth(), 86)),
                                          juce::Justification::centredLeft, 1, 0.85f);
                        text.removeFromLeft (6);
                        g.setColour (offT);
                        g.drawText (inherits ? ui ("Use global", "跟随全局") : displayHexOf (ch.now),
                                    text.removeFromLeft (juce::jmin (text.getWidth(), 64)),
                                    juce::Justification::centredLeft, false);

                        //  Which region the edit went to. The list said what
                        //  changed but not where, and a section edit and a whole
                        //  edit can produce two rows that read identically - the
                        //  one place the difference matters is the one place it
                        //  was not written down.
                        if (ch.section != ostheme::SectionId::none && text.getWidth() > 44)
                        {
                            //  Was 0.85 of offText - 3.78:1 - for the one word
                            //  that distinguishes a section edit from a whole
                            //  edit, in a list where two rows can otherwise read
                            //  identically.
                            g.setColour (offT);
                            g.setFont (osui::labelFont (kFontMeta).withExtraKerningFactor (0.08f));
                            g.drawText (sectionKey (ch.section).toUpperCase(), text,
                                        juce::Justification::centredRight, false);
                        }
                    }

                    const int hidden = (int) changes_.size() - (int) changeRects_.size();
                    if (hidden > 0)
                    {
                        //  Below the last row when there is room, under the
                        //  heading when there is not; never at a guessed offset.
                        const int top = changeRects_.empty()
                                            ? changeStrip_.getY() + 18
                                            : changeRects_.back().first.getBottom();

                        if (top + 18 <= changeStrip_.getBottom())
                        {
                            g.setColour (offT);
                            g.setFont (osui::valueFont (kFontMeta));
                            g.drawFittedText ("+" + juce::String (hidden) + ui (" more", " 项"),
                                              juce::Rectangle<int> (changeStrip_.getX(), top,
                                                                    changeStrip_.getWidth(), 18),
                                              juce::Justification::centredLeft, 1, 0.85f);
                        }
                    }
                }
            }
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            const auto acc = (juce::Colour) osui::kAccentOsc.base;
            const auto on  = ostheme::captionOn (acc, osui::kHeadingText);

            auto mark = [&g, &acc, &on] (juce::TextButton& b, bool selected)
            {
                if (! b.isVisible())
                    return;
                auto r = b.getBounds().toFloat();
                if (selected)
                {
                    g.setColour (acc);
                    g.fillRoundedRectangle (r, 5.0f);
                    g.setColour (on);
                    g.setFont (osui::labelFont (kFontBody));
                    g.drawText (b.getButtonText(), b.getBounds(), juce::Justification::centred, false);
                    g.fillRect (r.getX() + 4, r.getBottom() - 2, r.getWidth() - 8, 2.0f);
                }
            };

            mark (flat_, ! ostheme::baseStyle().neu);
            mark (raised_, ostheme::baseStyle().neu);
            mark (scopeAll_, range_ == ostheme::SectionId::none);
            mark (scopeSec_, range_ != ostheme::SectionId::none);
        }

        // --------------------------------------------------------------------
        //  Layout
        // --------------------------------------------------------------------
        void resized() override
        {
            auto b = getLocalBounds();
            head_    = b.removeFromTop (kHeadH);
            tabBar_  = b.removeFromTop (kTabH);
            foot_    = b.removeFromBottom (kFootH);
            dock_    = b.removeFromBottom (kDockH);
            picture_ = b;

            allButton_ = { head_.getRight() - 88 - 14, head_.getY() + 9, 88, 20 };
            raised_.setBounds (allButton_.getX() - 88, head_.getY() + 7, 68, 24);
            flat_.setBounds (raised_.getX() - 62, raised_.getY(), 58, 24);

            // ---- tabs ----
            //  Every tab is as wide as its own label plus one shared padding,
            //  and the strip is centred as a whole.
            //
            //  The old rule was `each = (width - 24) / n` clamped to 46..96 -
            //  one width for all of them, chosen without looking at any label.
            //  With thirteen regions that gave every tab 79 px: "BAR" sat in 79
            //  px of air and "TRANSCRIBE" filled 78 of them, so the strip read
            //  as a scattered row of words rather than as one control. Sizing
            //  from the text is what makes the gaps between words equal, and
            //  equal gaps are what makes it read as a strip.
            tabRects_.clear();
            if (! pages_.empty())
            {
                //  Measured with the same font the labels are drawn in. The two
                //  used to differ by a step, which is how a strip gets tabs whose
                //  text is bigger than the box it was measured for.
                const auto f = osui::labelFont (kFontBody).withExtraKerningFactor (0.04f);
                const int n = (int) pages_.size();
                juce::Array<int> need;
                int sum = 0;
                for (const auto& p : pages_)
                {
                    const int w = juce::roundToInt (f.getStringWidthFloat (p.name)) + 2;
                    need.add (w);
                    sum += w;
                }

                const int avail = tabBar_.getWidth() - 24;
                const int pad   = juce::jlimit (8, 48, (avail - sum) / juce::jmax (1, n));
                const int total = sum + pad * n;

                int x = tabBar_.getX() + juce::jmax (12, (tabBar_.getWidth() - total) / 2);
                for (int i = 0; i < n; ++i)
                {
                    const int w = need[i] + pad;
                    tabRects_.push_back ({ { x, tabBar_.getY(), w, tabBar_.getHeight() }, i });
                    x += w;
                }
            }

            // ---- the all-59 grid ----
            //
            //  Ten across rather than eight. Eight filled the band in eight
            //  rows of 36 and had no vertical room left for the value; ten
            //  gives six rows of 54, which is enough for swatch, name and hex -
            //  and the hex is what makes the ALL view useful, because every
            //  other view already shows one.
            cells_.clear();
            {
                const int n = (int) skinSlotItems().size();
                const int cols = 10;
                const int rows = juce::jmax (1, (n + cols - 1) / cols);
                allCols_ = cols;
                //  Inside a 10 px margin rather than flush against the window
                //  edge: at column 0 the name used to start 2 px from the frame,
                //  so the first letter of the first slot sat against the border
                //  and the whole grid read as if it had been pasted on.
                const auto area = picture_.reduced (10, 6);
                const int cw = area.getWidth() / cols;
                const int chs = juce::jmax (26, area.getHeight() / rows);
                int i = 0;
                for (int row = 0; row < rows && i < n; ++row)
                    for (int col = 0; col < cols && i < n; ++col, ++i)
                        cells_.push_back ({ { area.getX() + col * cw + 2,
                                              area.getY() + row * chs + 3,
                                              cw - 4, chs - 6 }, i });
            }

            // ---- dock: left column, then the picker block ----
            auto d = dock_.reduced (14, 10);
            auto right = d.removeFromRight (392);
            dockLeft_ = d.withTrimmedRight (12);

            //  218 rather than 196, and 236 rather than 196: the selector lays
            //  out a colour space plus a space-mode box plus four slider rows,
            //  and at 196 the last row (alpha) was clipped off the bottom - the
            //  one row a skin with any transparency in it needs. The extra
            //  width comes out of the 392-wide column it already had and never
            //  used.
            picker_.setBounds (right.getCentreX() - 118, dock_.getY() + 12, 236, 218);

            auto left = dockLeft_;
            pickedRow_   = left.removeFromTop (24);
            //  Reserve room for the change list and the verbs before the chips
            //  take what they want: a spot can wear six slots, and six chips
            //  eat the whole column - which used to push the list that says
            //  what changed off the bottom of the dock, the one panel that has
            //  to stay visible while you are changing things.
            const int wantRows = juce::jlimit (1, 3, ((int) picked_.size() + 1) / 2);
            const int gridMax  = juce::jmax (kChipH + 6, left.getHeight() - 92);
            const int rows     = juce::jlimit (1, wantRows, juce::jmax (1, gridMax / (kChipH + 6)));
            auto grid          = left.removeFromTop (rows * (kChipH + 6));

            chipRects_.clear();
            {
                const int w = (grid.getWidth() - 8) / 2;
                int i = 0;
                for (int row = 0; row < rows; ++row)
                    for (int col = 0; col < 2 && i < (int) picked_.size(); ++col, ++i)
                        chipRects_.push_back ({ { grid.getX() + col * (w + 8),
                                                  grid.getY() + row * (kChipH + 6), w, kChipH },
                                                picked_[(std::size_t) i] });
            }

            //  The list owns everything between the chips and the verbs row.
            //
            //  Between the chips and the list sits the page's palette - every
            //  slot the picture actually wears, as a swatch and a name. The
            //  dock is 250 tall because the picker beside it is 218 tall, not
            //  because the left column has that much to say: with one slot
            //  picked, the column used 74 px of its 230 and left a band of
            //  nothing above the verbs. The palette gives that band a job.
            //
            //  It is also the only way to reach a slot that is one pixel wide
            //  on the picture - the ruler line, a plot's hairline - and the
            //  only place that answers "how many colours does this page wear"
            //  at a glance.
            auto lower = left.withTrimmedBottom (38);   // verbs row + air above it
            palBlock_ = {};
            palRects_.clear();
            palHidden_ = 0;
            palCount_  = 0;

            //  The change list goes in two columns when the strip is wide enough
            //  for it - it is as wide as the dock's left half, some 700 px, and
            //  one row of "was -> now, name, hex" uses 226 of them.
            const int chgCols = lower.getWidth() >= 470 ? 2 : 1;
            int       chgRows = 0;    // rows the change list ends up with

            {
                std::vector<int> onPage;
                if (! allMode_)
                {
                    for (const auto& item : skinSlotItems())
                        if (countOnPage (item.slot) > 0)
                            onPage.push_back (item.slot);
                    palCount_ = (int) onPage.size();
                }

                //  Columns are sized from the longest name on this page rather
                //  than from a fixed slot: "pageBg" and "rotaryBorder" differ by
                //  a factor of three, and a fixed width either clips the long
                //  one or wastes a column on the short ones.
                //
                //  Measured with the body step, which is the step the names are
                //  drawn in - measuring at the caption step and drawing at the
                //  body step is how a column ends up 15% too narrow and clips
                //  "rotaryBorder".
                const auto f = osui::valueFont (kFontBody);
                int nameW = 0;
                for (int s : onPage)
                    nameW = juce::jmax (nameW, juce::GlyphArrangement::getStringWidthInt ((zh() ? osui::valueFont (kFontHead) : f), displaySlot (s)));

                // JUCE Font widths omit fallback glyphs. Leave room for the
                // outline marker and use shaped text widths for CJK labels.
                const int swatchW = 11, swatchGap = 5, colGap = 14;
                const int colW = swatchW + swatchGap + nameW + colGap + (zh() ? 6 : 0);
                const int cols = juce::jmax (1, lower.getWidth() / juce::jmax (1, colW));
                palCols_ = cols;

                //  The two blocks split what the column has left, and the order
                //  is: the change list is a decision, the palette is a reference.
                //  So the list asks for what it needs first - two rows of two,
                //  plus one line if there is overflow - and the palette takes the
                //  rest. If that leaves the palette a single row (nine of the
                //  twenty-three colours on FX), the list gives a row back: a
                //  reference that shows a third of itself is worse than a list
                //  that shows four changes instead of six.
                const int needPalRows = (int) ((onPage.size() + (std::size_t) cols - 1) / (std::size_t) cols);
                const int wantPalRows = juce::jmin (4, needPalRows);
                const int chgNeedRows = (int) ((changes_.size() + (std::size_t) chgCols - 1) / (std::size_t) chgCols);

                auto changeHeight = [this, chgNeedRows] (int shownRows)
                {
                    return 18 + shownRows * 20 + (chgNeedRows > shownRows ? 18 : 0);
                };

                chgRows = juce::jlimit (0, 2, chgNeedRows);

                auto palRowsFor = [&] (int changeRows)
                {
                    const int room = lower.getHeight() - changeHeight (changeRows) - 6;
                    return juce::jlimit (0, wantPalRows, juce::jmax (0, (room - kPalHeadH) / kPalRowH));
                };

                int palRows = palRowsFor (chgRows);
                if (palRows < juce::jmin (wantPalRows, 2) && chgRows > 0)
                {
                    --chgRows;
                    palRows = palRowsFor (chgRows);
                }

                if (palRows > 0 && ! onPage.empty())
                {
                    palBlock_ = lower.removeFromTop (kPalHeadH + palRows * kPalRowH);

                    //  What the wheel pages through. The clamp lives here rather
                    //  than in the wheel handler because how many entries fit is
                    //  only known once the rows are decided - and a page change
                    //  can carry a perfectly valid scroll offset into a page that
                    //  has fewer colours than the last one (FX has 23, BAR 4).
                    const int perPage = juce::jmax (1, cols * palRows);
                    palScroll_ = juce::jlimit (0, juce::jmax (0, (int) onPage.size() - perPage),
                                               palScroll_);

                    int i = 0;
                    for (int r = 0; r < palRows; ++r)
                        for (int c = 0; c < cols && i < perPage
                                           && palScroll_ + i < (int) onPage.size(); ++c, ++i)
                            palRects_.push_back ({ { palBlock_.getX() + c * colW,
                                                     palBlock_.getY() + kPalHeadH + r * kPalRowH,
                                                     colW - 2, kPalRowH },
                                                   onPage[(std::size_t) (palScroll_ + i)] });

                    palVisibleCount_ = i;
                    palHidden_ = (int) onPage.size() - palScroll_ - i;
                    lower.removeFromTop (6);
                }
                else
                {
                    palVisibleCount_ = 0;
                    palScroll_ = 0;
                }
            }

            changeStrip_ = lower;
            changeRects_.clear();
            {
                const int rowH = 20;
                const int cols = chgCols;
                const int colW = (changeStrip_.getWidth() - (cols - 1) * 16) / cols;

                int n = juce::jmin (chgRows * cols, (int) changes_.size());

                //  If rows are left over, slide them out one row at a time until
                //  the "+N more" line has a row of its own inside the strip -
                //  otherwise the line hangs below it and the verbs are painted
                //  over the top. That is what it did: "+4 more" sat on WHOLE.
                while (n > 0 && n < (int) changes_.size())
                {
                    const int rows = (n + cols - 1) / cols;
                    if (18 + rows * rowH + 18 <= changeStrip_.getHeight())
                        break;
                    n = juce::jmax (0, n - cols);
                }

                for (int i = 0; i < n; ++i)
                    changeRects_.push_back ({ { changeStrip_.getX() + (i % cols) * (colW + 16),
                                                changeStrip_.getY() + 18 + (i / cols) * rowH,
                                                colW, rowH }, i });
            }

            // verbs along the bottom of the left column
            {
                auto row = juce::Rectangle<int> (dockLeft_.getX(), dockLeft_.getBottom() - 24,
                                                 dockLeft_.getWidth(), 24);
                scopeAll_.setBounds (row.removeFromLeft (70));
                row.removeFromLeft (4);
                scopeSec_.setBounds (row.removeFromLeft (84));
                row.removeFromLeft (12);
                copy_.setBounds  (row.removeFromLeft (58));
                row.removeFromLeft (4);
                paste_.setBounds (row.removeFromLeft (60));
                row.removeFromLeft (4);
                reset_.setBounds (row.removeFromLeft (76));
                redoButton_.setBounds (row.removeFromRight (58));
                row.removeFromRight (4);
                undoButton_.setBounds (row.removeFromRight (58));
                const auto section = sectionOfPage (page_);
                scopeSec_.setEnabled (section != ostheme::SectionId::none);
                scopeSec_.setButtonText (zh() || section == ostheme::SectionId::none
                                         ? ui ("SECTION", "仅此页") : sectionKey (section).toUpperCase() + " ONLY");
                reset_.setButtonText (range_ == ostheme::SectionId::none
                                      ? ui ("RESET", "恢复默认") : ui ("INHERIT", "跟随全局"));
            }

            // ---- foot ----
            //
            //  Two layouts for one band, swapped rather than stacked. Normally
            //  the verbs; when something is unsaved and CLOSE was pressed, the
            //  four answers and the sentence they answer. Replacing the band
            //  instead of adding a row keeps the picture at a fixed height, so
            //  nothing the user was looking at moves while they decide.
            {
                auto fb = foot_.reduced (14, 6);

                const bool confirm = closeConfirm_;
                for (auto* b : { &save_, &saveAs_, &revert_, &folder_, &close_ })
                    b->setVisible (! confirm);
                name_.setVisible (! confirm);
                status_.setVisible (! confirm);

                closeSave_.setVisible (confirm);
                closeDiscard_.setVisible (confirm);
                preview_.setVisible (confirm);
                closeCancel_.setVisible (confirm);

                if (confirm)
                {
                    //  removeFromRight *returns* the piece it took: the buttons
                    //  are that piece, not what is left behind it. (Writing this
                    //  the other way round put all three of them against the left
                    //  edge, on top of the sentence they answer.)
                    auto ask = foot_.reduced (14, 6).removeFromRight (kCloseAskW);

                    closeCancel_.setBounds  (ask.removeFromRight (76));
                    ask.removeFromRight (8);
                    closeDiscard_.setBounds (ask.removeFromRight (84));
                    ask.removeFromRight (8);
                    preview_.setBounds (ask.removeFromRight (118));
                    ask.removeFromRight (8);
                    closeSave_.setBounds    (ask.removeFromRight (118));
                }
                else
                {
                    close_.setBounds  (fb.removeFromRight (64));
                    fb.removeFromRight (6);
                    folder_.setBounds (fb.removeFromRight (94));
                    fb.removeFromRight (6);
                    save_.setBounds   (fb.removeFromRight (56));
                    fb.removeFromRight (4);
                    saveAs_.setBounds (fb.removeFromRight (zh() ? 88 : 70));
                    fb.removeFromRight (4);
                    revert_.setBounds (fb.removeFromRight (zh() ? 74 : 64));
                    fb.removeFromRight (10);
                    name_.setBounds   (fb.removeFromRight (zh() ? 150 : 168));
                    fb.removeFromRight (10);
                    status_.setBounds (fb);
                }
            }

            //  The rect dump is supposed to describe the layout that is on
            //  screen, and this is the only place the layout is decided. Without
            //  it the dump kept describing whatever was true when the page was
            //  last photographed, which read as "the palette did not move when
            //  the change list grew" when it had. No-op unless the debug flag is
            //  set (see dumpTestRects).
            dumpTestRects();
        }

        // --------------------------------------------------------------------
        //  Input
        // --------------------------------------------------------------------
        void mouseDown (const juce::MouseEvent& e) override
        {
            //  setWantsKeyboardFocus alone does not give the panel the focus: a
            //  click on a painted area has to take it, or the shortcut set below
            //  only works until the first click into the name box. Clicks on a
            //  child (the buttons, the picker, the editor) never reach here.
            grabKeyboardFocus();

            const auto p = e.getPosition();

            if (allButton_.contains (p))
            {
                setAllMode (! allMode_);
                return;
            }

            for (const auto& t : tabRects_)
            {
                if (t.first.contains (p))
                {
                    allMode_ = false;
                    setPage (t.second);
                    return;
                }
            }

            if (picture_.contains (p))
            {
                if (allMode_)
                    pickAllCell (p);
                else
                    pickPicture (p);
                return;
            }

            for (const auto& c : chipRects_)
                if (c.first.contains (p)) { selectSlot (c.second); return; }

            for (const auto& c : palRects_)
                if (c.first.contains (p)) { pickPaletteSlot (c.second); return; }

            //  The "+N" chip pages the palette. It used to be a label that looked
            //  like a count, so the colours it was counting had no gesture that
            //  reached them.
            if (palMore_.contains (p))
            {
                palScroll_ += juce::jmax (1, palVisibleCount_);
                resized();
                repaint (picture_);
                dumpTestState();
                return;
            }

            for (const auto& c : changeRects_)
                if (c.first.contains (p)) { jumpToChange (c.second); return; }

            // clicking the reference block: accept a colour from anywhere
            if (picked_.empty())
                return;
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto p = e.getPosition();
            mousePos_ = p;
            int h = -1;
            for (const auto& t : tabRects_)
                if (t.first.contains (p)) h = t.second;
            if (h != hotTab_) { hotTab_ = h; repaint (tabBar_); }

            //  Shadowing the event `e` here used to be harmless and is now
            //  renamed: a hover in the palette and a hover in the picture are
            //  two different states that both wanted that name.
            int hp = -1;
            for (const auto& pr : palRects_)
                if (pr.first.contains (p)) hp = pr.second;
            if (hp != hotPal_) { hotPal_ = hp; repaint (palBlock_); }

            //  "+N" is a button, so it has to answer the cursor like one. It sits
            //  outside every palette row, which is why it needs its own flag -
            //  otherwise hovering it moved nothing and it read as a label again.
            const bool overMore = palMore_.contains (p);
            if (overMore != hotMore_) { hotMore_ = overMore; repaint (palBlock_); }

            //  Same two passes as the click, through the same function, so the
            //  box the cursor promises is the box the click delivers.
            int hs = -1;
            juce::Rectangle<int> hr;
            if (! allMode_ && picture_.contains (p))
            {
                if (const Hit* hit = hitAt (p))
                {
                    hs = hit->slot;
                    hr = hit->r;
                }
                else
                {
                    //  Inside the band but outside the photograph - the margin
                    //  around a short region. A click there answers pageBg, so
                    //  the hover does too, without a box: there is no control
                    //  under the pointer, only paper.
                    hs = (int) ostheme::ColorId::pageBg;
                }
            }

            if (hs != hotSlot_ || hr != hotRect_)
            {
                hotSlot_ = hs;
                hotRect_ = hr;
                repaint (picture_);
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            bool repaintTabs = false, repaintPal = false;
            if (hotTab_ >= 0) { hotTab_ = -1; repaintTabs = true; }
            if (hotPal_ >= 0) { hotPal_ = -1; repaintPal = true; }

            if (hotSlot_ >= 0)
            {
                hotSlot_ = -1;
                hotRect_ = {};
                repaint (picture_);
            }

            if (repaintTabs) repaint (tabBar_);
            if (repaintPal)  repaint (palBlock_);
        }

        //  The wheel scrolls the page's palette. It exists because the palette
        //  shows four rows at most and FX wears twenty-three colours - so nine
        //  of them were reachable by no gesture at all, and "+9" was a label
        //  that looked like a count and behaved like a wall.
        void mouseWheelMove (const juce::MouseEvent& e,
                             const juce::MouseWheelDetails& w) override
        {
            juce::ignoreUnused (e);

            if (palRects_.empty() || closeConfirm_)
                return;

            const int step = (w.deltaY < 0.0f) ? 1 : -1;
            const int next = juce::jlimit (0, juce::jmax (0, palCount_ - palVisibleCount_),
                                           palScroll_ + step);
            if (next == palScroll_)
                return;

            palScroll_ = next;
            resized();
            repaint (picture_);
            dumpTestState();
        }

        //  The constructor called setWantsKeyboardFocus and then no key was ever
        //  answered, which is worse than not taking focus at all: Tab landed in
        //  the panel and Escape did nothing, so the only way out of a
        //  full-window overlay was the mouse.
        bool keyPressed (const juce::KeyPress& k) override
        {
            //  Escape means "back out of whatever is in front of me". With the
            //  close question showing that is CANCEL; otherwise it is CLOSE,
            //  which asks the same question.
            if (k == juce::KeyPress::escapeKey)
            {
                if (closeConfirm_)
                    cancelClose();
                else
                    requestClose();
                return true;
            }

            const auto mods = k.getModifiers();
            const auto key  = k.getKeyCode();

            if (mods.isCommandDown())
            {
                switch (key)
                {
                    case 26: case 'Z': case 'z': return stepHistory (mods.isShiftDown());
                    case 25: case 'Y': case 'y': return stepHistory (true);
                    case 'S': case 's':
                        if (mods.isShiftDown())
                            saveAs();
                        else
                            save();
                        return true;
                    case 'C': case 'c': copyCurrent();       return true;
                    case 'V': case 'v': pasteIntoCurrent();  return true;
                    default: break;
                }
            }

            //  Arrows walk whichever list is on screen, in its own reading
            //  order. This is the one keyboard verb that replaces a click
            //  rather than a hover, which is why it is the one worth having.
            const int cols = allMode_ ? allCols_ : palCols_;
            if (key == juce::KeyPress::leftKey)   return stepList (-1);
            if (key == juce::KeyPress::rightKey)  return stepList (1);
            if (key == juce::KeyPress::upKey)     return stepList (-juce::jmax (1, cols));
            if (key == juce::KeyPress::downKey)   return stepList (juce::jmax (1, cols));

            return false;
        }

        void changeListenerCallback (juce::ChangeBroadcaster* src) override
        {
            if (src == &picker_)
                applyPickedColour();
        }

    private:
        // --------------------------------------------------------------------
        //  Pages
        // --------------------------------------------------------------------
        struct Hit
        {
            juce::Rectangle<int> r;
            int slot = 0;
            int depth = 0;     // for "innermost wins"
            bool inherited = false;   // true => this box has no slot of its own
        };

        struct Page
        {
            juce::String             name;
            juce::Component*         comp = nullptr;
            ostheme::SectionId       section = ostheme::SectionId::none;
            bool                     current = false;
            juce::Image              image;
            std::vector<Hit>         hits;
            bool                     dirty = true;
            juce::Rectangle<int>     drew;
            float                    scale = 1.0f;   //  logical, for hit-testing
            float                    px = 1.0f;      //  snapshot pixels per logical px
            int                      crop = 0;       //  0 = whole; else top N logical px
            std::uint64_t            shape = 0;      //  child tree signature
        };

        void buildPages()
        {
            pages_.clear();
            if (! pageRoots)
                return;

            for (auto& e : pageRoots())
            {
                Page p;
                p.name = e.name;
                p.comp = e.comp;
                p.section = sectionOf (e.comp);
                p.current = e.current;
                p.crop = e.cropHeight;
                pages_.push_back (std::move (p));
            }
        }

        //  A cheap signature of the subtree: how many children, and where each
        //  one sits. Used to notice that a page has rearranged itself - a sub
        //  tab was clicked, a preset was loaded, the window was resized - none
        //  of which broadcast a change the designer could listen to, and all of
        //  which leave the photograph showing a page that no longer exists.
        //
        //  Bounds and count only: including colours would make every picker
        //  drag dirty twice, once for the colour and once for the shape, and the
        //  picture is already rebuilt for the colour.
        static std::uint64_t shapeOf (juce::Component& c)
        {
            std::uint64_t h = 1469598103934665603ull;
            std::function<void (juce::Component&)> walk = [&] (juce::Component& n)
            {
                h = (h ^ (std::uint64_t) n.getNumChildComponents()) * 1099511628211ull;
                h = (h ^ (std::uint64_t) (n.getWidth() * 131 + n.getHeight() * 17
                                          + n.getX() * 7 + n.getY())) * 1099511628211ull;
                for (auto* ch : n.getChildren())
                    walk (*ch);
            };
            walk (c);
            return h;
        }

        //  Capture one region and rebuild its hit map.
        //
        //  No hiding this time, and that is not an oversight: the snapshot is
        //  taken of the region, and this overlay is a sibling of the tab strip
        //  rather than a descendant of any page, so it is not in the subtree
        //  being painted. The old code photographed `body_`, which *did* contain
        //  this component, and had to make itself invisible for the duration.
        void shoot (Page& p)
        {
            p.dirty = false;
            p.image = {};
            p.hits.clear();

            if (p.comp == nullptr || p.comp->getWidth() <= 0 || p.comp->getHeight() <= 0)
                return;

            //  A tab that is not selected is `setVisible(false)`, and several
            //  pages' paint() early-outs on that - so the snapshot came back
            //  washed out, as if every colour had been mixed with white. Making
            //  it visible for the duration of one synchronous call fixes it
            //  without the screen ever showing the swap (no repaint happens
            //  between these lines), which is the same trick the old body
            //  capture used in the other direction.
            //  Photograph at the density the screen will draw at, not at 1:1
            //  logical. A 1x snapshot does not come back "slightly soft" - it
            //  comes back with every small stroke (the 9 px labels, the 1 px
            //  ring on a knob) sampled at one pixel and then stretched over
            //  one and a half, so the glyph *cores* lose their colour and the
            //  whole page reads as if it had been mixed with white. Measured
            //  on the module title: 85,96,114 in the real page, 165,174,187 in
            //  the picture - same fill, lighter text, which is the signature of
            //  a resample and not of a wrong colour.
            //
            //  The peer, not getApproximateScaleFactorForComponent: that one
            //  multiplies the *user* scale factor and answered 1.0 on this
            //  150% display, which is exactly the number that made the snapshot
            //  come back washed (measured, twice). Three sources in order,
            //  because the page's own peer is not always reachable from a
            //  hidden tab.
            float px = 0.0f;
            if (auto* peer = p.comp->getPeer())
                px = peer->getPlatformScaleFactor();
            if (px < 1.01f)
                if (auto* peer = getPeer())
                    px = peer->getPlatformScaleFactor();
            if (px < 1.01f)
                if (const auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                    px = (float) d->scale;
            p.px = juce::jlimit (1.0f, 4.0f, px);

            const bool wasVisible = p.comp->isVisible();
            if (! wasVisible)
                p.comp->setVisible (true);

            //  And the height: a page behind another tab is laid out at the
            //  height of the page in front of it, which is why ROLL - 643 tall
            //  on its own - came back as the top 311px of itself. Ask for the
            //  height it would have if it were selected, lend it that for the
            //  duration of the call, and put it back.
            const auto wasBounds = p.comp->getBounds();
            if (pageHeight != nullptr)
            {
                const int want = pageHeight (p.comp);
                if (want > 0 && want != wasBounds.getHeight())
                    p.comp->setBounds (wasBounds.withHeight (want));
            }

            //  Painted straight onto the picture, not snapshotted onto a
            //  transparent one and composited afterwards. Two things made the
            //  composite version wrong and neither showed up as an error:
            //
            //   - createComponentSnapshot returns a transparent-backed image
            //     (a page does not paint its own background - the tab strip
            //     does), so the page had to be laid over pageBg first.
            //   - That second pass is a Graphics on a fresh image, and for
            //     several pages it produced an image with alpha 0 everywhere -
            //     measured, by writing both images out: OSC came back as
            //     2968 bytes of nothing while SAMPLE came back at 231 KB. What
            //     the dock then drew was an empty picture, and what it looked
            //     like was a pale page.
            //
            //  One Graphics, one fillAll, one paint pass: nothing to flush, no
            //  intermediate image to get wrong.
            const int iw = p.comp->getWidth();
            const int ih = p.comp->getHeight();

            p.image = juce::Image (juce::Image::ARGB,
                                   juce::roundToInt ((float) iw * p.px),
                                   juce::roundToInt ((float) ih * p.px), true);

            //  Lend the page this designer's LookAndFeel for the duration of the
            //  offscreen pass, then give it back.
            //
            //  Measured, and it is the reason half of "this little thing will
            //  not change" was unfixable: the offscreen paint did not resolve
            //  the same LookAndFeel the on-screen one does. Every TextButton,
            //  ComboBox and ScrollBar inside a page came back drawn by V4's own
            //  dark scheme - LOAD .WASM and REFRESH as dark grey, the module
            //  picker as a dark field - while the same controls in the live
            //  window were the skin's widgetBg. So the picture the designer
            //  showed was a picture of a window that does not exist, and aiming
            //  at a control in it landed on whatever the page inherits, which
            //  is `pageBg`. Proof: the same build, one launch with the designer
            //  and one without, at the same tab.
            //
            //  Restoring by value rather than unconditionally clearing: a page
            //  could own one, and `setLookAndFeel (nullptr)` would then delete
            //  a decision that was not ours.
            auto& lafBefore = p.comp->getLookAndFeel();
            auto* lafBeforePtr = &lafBefore;
            p.comp->setLookAndFeel (&getLookAndFeel());

            {
                juce::Graphics ig (p.image);
                ig.addTransform (juce::AffineTransform::scale (p.px));
                {
                    ostheme::SectionScope scope (p.section);
                    ig.fillAll ((juce::Colour) osui::kPageBg);
                }
                p.comp->paintEntireComponent (ig, true);
            }

            p.comp->setLookAndFeel (lafBeforePtr == &juce::LookAndFeel::getDefaultLookAndFeel()
                                        ? nullptr : lafBeforePtr);

            //  Hits are collected *while the borrowed height is still in force*,
            //  not after it is put back.
            //
            //  The picture above was taken at that height, so the child tree that
            //  painted it is the tree a click has to be matched against. Run this
            //  one line lower and the hit table describes a layout that is not on
            //  screen - measured on TRANSCRIBE, whose page is 567 px in this
            //  window and 311 px as the user normally sees it: the picture came
            //  back at 311 while the table said 567, and clicking the line that
            //  reads "Selection 0.00 - 2.00 s" selected the waveform 250 px above
            //  it. Pages that are not in the tab strip ask for their own height,
            //  so for them this is the same call in the same place.
            collect (*p.comp, { 0, 0 }, 0, p.hits, (int) ostheme::ColorId::pageBg);

            if (p.comp->getBounds() != wasBounds)
                p.comp->setBounds (wasBounds);

            if (! wasVisible)
                p.comp->setVisible (false);

            if (! p.image.isValid())
                return;

            //  Cut to the part that is actually this region. The tab strip's
            //  button bar is laid out 334 px tall while its labels occupy the
            //  top 24, so photographing it whole gave a 502 px picture of which
            //  480 was empty page - which is why TABS measured 0 hits and read
            //  as a blank page.
            if (p.crop > 0)
            {
                const int wantH = juce::roundToInt ((float) p.crop * p.px);
                if (wantH > 0 && wantH < p.image.getHeight())
                {
                    juce::Image cut (juce::Image::ARGB, p.image.getWidth(), wantH, true);
                    {
                        juce::Graphics cg (cut);
                        cg.setOpacity (1.0f);
                        cg.drawImageAt (p.image, 0, 0);
                    }
                    p.image = cut;
                }
            }

            if (std::getenv ("ERRA_SYNTH_SKIN_DESIGNER_DUMP") != nullptr)
            {
                juce::PNGImageFormat png;
                if (auto stream = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                        .getChildFile ("pgimage_" + p.name + ".png")
                                        .createOutputStream())
                    png.writeImageToStream (p.image, *stream);
            }

            if (p.crop > 0)
                p.hits.erase (std::remove_if (p.hits.begin(), p.hits.end(),
                                              [&] (const Hit& h) { return h.r.getY() >= p.crop; }),
                              p.hits.end());

            p.shape = shapeOf (*p.comp);
        }

        //  Every visible child becomes a hit box, not only the ones that went
        //  through ostheme::skinColour.
        //
        //  Coverage measured over the 13 regions with the old rule: ROLL 4%,
        //  MATRIX 8%, FX 15%, PRESETS/KEYS/TABS 0%. The reason is that a lot of
        //  what you see is drawn, not composed - the piano roll is one
        //  component painting a grid, the keyboard paints its own keys, a
        //  SubTabStrip paints its own labels - so there is nothing carrying an
        //  `erraSkin.*` property at the place the mouse lands. A designer where
        //  96% of a page silently does nothing is a designer that "cannot be
        //  clicked", which is exactly the complaint.
        //
        //  So the box is inherited: a component without a slot of its own
        //  answers with the nearest ancestor that has one, and a page's root
        //  falls back to pageBg. The inheritance is flagged, because "this
        //  control is the accent" and "this gap belongs to the panel behind it"
        //  are different answers and the picking rule below prefers the former.
        //  Slots recorded on one component, at one rectangle.
        int pushSlots (juce::Component& c, juce::Rectangle<int> r, int depth,
                       std::vector<Hit>& out)
        {
            const auto& props = c.getProperties();
            int own = -1;

            for (int i = 0; i < props.size(); ++i)
            {
                const auto key = props.getName (i).toString();
                if (! key.startsWith (ostheme::kSkinColourPropPrefix))
                    continue;

                const int slot = props.getValueAt (i).toString()
                                     .upToFirstOccurrenceOf (":", false, false).getIntValue();
                if (slot >= 0 && slot < (int) ostheme::ColorId::count)
                {
                    out.push_back ({ r, slot, depth, false });
                    if (own < 0)
                        own = slot;
                }
            }
            return own;
        }

        void collect (juce::Component& c, juce::Point<int> origin, int depth,
                      std::vector<Hit>& out, int inherited)
        {
            //  The region root is a control in its own right more often than it
            //  looks: the keyboard is one component that paints every key, and
            //  all six of its slots sit on the root. Walking only children left
            //  KEYS 2% clickable with six unused slots one line above the walk.
            if (depth == 0)
            {
                const juce::Rectangle<int> r (origin.getX(), origin.getY(),
                                              c.getWidth(), c.getHeight());
                const int own = pushSlots (c, r, 0, out);
                if (own >= 0)
                    inherited = own;
            }

            for (auto* child : c.getChildren())
            {
                if (! child->isVisible())
                    continue;

                const auto r = child->getBounds() + origin;
                if (r.getWidth() <= 0 || r.getHeight() <= 0)
                    continue;

                const int own = pushSlots (*child, r, depth, out);

                if (own < 0 && inherited >= 0)
                    out.push_back ({ r, inherited, depth, true });

                collect (*child, r.getTopLeft(), depth + 1, out,
                         own >= 0 ? own : inherited);
            }
        }

        void shootCurrent()
        {
            if (allMode_ || page_ < 0 || page_ >= (int) pages_.size())
                return;
            shoot (pages_[(std::size_t) page_]);
        }

        ostheme::SectionId sectionOfPage (int i) const
        {
            if (i < 0 || i >= (int) pages_.size())
                return ostheme::SectionId::none;
            return pages_[(std::size_t) i].section;
        }

        //  The page the editor is showing right now, if it is one of ours.
        int defaultPageIndex() const
        {
            for (int i = 0; i < (int) pages_.size(); ++i)
                if (pages_[(std::size_t) i].current)
                    return i;

            for (int i = 0; i < (int) pages_.size(); ++i)
            {
                auto* c = pages_[(std::size_t) i].comp;
                if (c != nullptr && c->isShowing() && c->getHeight() > 100)
                    return i;
            }
            return pages_.empty() ? -1 : 0;
        }

        void setPage (int i)
        {
            if (i < 0 || i >= (int) pages_.size())
                return;

            allMode_ = false;
            page_ = i;

            if (pages_[(std::size_t) i].dirty)
                shoot (pages_[(std::size_t) i]);

            // choosing a tab is choosing the scope: SECTION has to mean the
            // region you are looking at, or it is a second control to keep in
            // sync with the first one.
            if (range_ != ostheme::SectionId::none)
                range_ = sectionOfPage (i);

            //  A page always has a background, so there is always something
            //  picked - the dock must never open on "nothing here", that reads
            //  as broken rather than as empty.
            picked_.clear();
            selectedRect_ = {};
            pickedInherited_ = false;
            picked_.push_back ((int) ostheme::ColorId::pageBg);
            active_ = (int) ostheme::ColorId::pageBg;

            //  The palette belongs to the page that is open, so a scroll offset
            //  from the last one means nothing here: FX shows 23 colours and BAR
            //  four, and carrying "+18" into BAR would have asked for entry 19
            //  of a list of 4.
            palScroll_ = 0;
            hotSlot_ = -1;
            hotRect_ = {};
            picker_.setCurrentColour (valueOf (active_), juce::dontSendNotification);
            resized();
            refreshSkinColours();
            repaint();

            //  The rect dump has to be refreshed with the page: `drew` and
            //  `scale` only exist after a paint, and a stale dump makes every
            //  page look like the one that was open before it - which is how a
            //  regression script ends up asserting the picture of OSC fourteen
            //  times in a row and reporting success.
            testDumps_ = 3;
            if (! isTimerRunning())
                startTimer (kShotDelayMs);

            dumpTestState();
        }

        void setAllMode (bool on)
        {
            allMode_ = on;
            // Keep the picker connected when moving between page and palette.
            picked_.assign (1, activeSlot());
            active_ = picked_.front();
            selectedRect_ = {};
            pickedInherited_ = false;
            palScroll_ = 0;
            hotSlot_ = -1;
            hotRect_ = {};
            resized();
            repaint();
            dumpTestState();
        }

        // --------------------------------------------------------------------
        //  Picking
        // --------------------------------------------------------------------
        //  The innermost box under a point in the picture, or nullptr.
        //
        //  One function for two callers on purpose: the hover mark and the click
        //  answer have to resolve to the same box, or hovering a control and
        //  clicking it select different colours - which reads as a panel that is
        //  off by a pixel, the same failure the `drew`/`scale` pair exists to
        //  prevent.
        //
        //  Innermost wins: `collect` walks down, so a knob's slot sits at a
        //  deeper depth than the panel it is on. Two passes, because a control
        //  that names its own colour always beats a gap that merely belongs to
        //  the panel behind it, even when the gap's box is deeper - otherwise
        //  the empty strip between two knobs would answer for the neighbour.
        const Hit* hitAt (juce::Point<int> p) const
        {
            if (allMode_ || pages_.empty() || page_ < 0 || page_ >= (int) pages_.size())
                return nullptr;

            const auto& page = pages_[(std::size_t) page_];
            if (! page.image.isValid() || page.scale <= 0.0f || ! page.drew.contains (p))
                return nullptr;

            const auto pt = juce::Point<int> (juce::roundToInt ((p.getX() - page.drew.getX()) / page.scale),
                                              juce::roundToInt ((p.getY() - page.drew.getY()) / page.scale));

            const Hit* best = nullptr;
            for (int pass = 0; pass < 2 && best == nullptr; ++pass)
                for (const auto& h : page.hits)
                {
                    if (h.inherited != (pass == 1) || ! h.r.contains (pt))
                        continue;

                    if (best == nullptr || h.depth > best->depth
                        || (h.depth == best->depth && h.r.getWidth() * h.r.getHeight()
                                                      < best->r.getWidth() * best->r.getHeight()))
                        best = &h;
                }

            return best;
        }

        void pickPicture (juce::Point<int> p)
        {
            if (pages_.empty() || page_ < 0 || page_ >= (int) pages_.size())
                return;

            const auto& page = pages_[(std::size_t) page_];

            //  A click in the band but outside the picture - the margin above and
            //  below a short region like the keyboard, which is 76 px in a 337 px
            //  band - used to return silently, and silence is what "cannot be
            //  clicked" feels like. hitAt answers nullptr there, which is the same
            //  answer it gives for a gap, and a gap is pageBg: "I heard you, this
            //  is paper".
            const Hit* best = hitAt (p);

            picked_.clear();
            selectedRect_ = {};
            pickedInherited_ = false;

            if (best == nullptr)
            {
                //  Empty space is the page background, and it is a slot like any
                //  other - a designer that ignored clicks on the gaps would have
                //  no way at all to reach `pageBg`.
                picked_.push_back ((int) ostheme::ColorId::pageBg);
                active_ = (int) ostheme::ColorId::pageBg;
            }
            else
            {
                active_ = best->slot;
                selectedRect_ = best->r;
                pickedInherited_ = best->inherited;

                const auto same = best->r;
                for (const auto& h : page.hits)
                    if (! h.inherited && h.r == same
                        && std::find (picked_.begin(), picked_.end(), h.slot) == picked_.end())
                        picked_.push_back (h.slot);

                // the active one first, so "the thing you aimed at" is the chip
                // the picker is showing
                std::sort (picked_.begin(), picked_.end(), [&] (int a, int b)
                {
                    if (a == active_) return true;
                    if (b == active_) return false;
                    return a < b;
                });
            }

            if (range_ != ostheme::SectionId::none)
                range_ = sectionOfPage (page_);

            picker_.setCurrentColour (valueOf (active_), juce::dontSendNotification);
            resized();
            refreshSkinColours();
            repaint();
            dumpTestState();
        }

        void pickAllCell (juce::Point<int> p)
        {
            for (const auto& c : cells_)
                if (c.first.contains (p))
                {
                    picked_.assign (1, c.second);
                    active_ = c.second;
                    selectedRect_ = {};
                    picker_.setCurrentColour (valueOf (active_), juce::dontSendNotification);
                    resized();
                    refreshSkinColours();
                    repaint();
                    dumpTestState();
                    return;
                }
        }

        //  Move the selection one entry along whichever list is showing. `delta`
        //  arrives in entries, so the caller decides what "one row" means for
        //  the list in front (the palette and the ALL grid have different
        //  column counts).
        bool stepList (int delta)
        {
            const auto& list = allMode_ ? cells_ : palRects_;
            if (list.empty())
                return false;

            int at = -1;
            for (int i = 0; i < (int) list.size(); ++i)
                if (list[(std::size_t) i].second == activeSlot())
                    at = i;

            const int next = juce::jlimit (0, (int) list.size() - 1,
                                           at < 0 ? 0 : at + delta);

            //  Consumed either way: an arrow at the end of the list is a key the
            //  panel understood, not one it dropped - returning false there would
            //  hand the key to the window behind the overlay.
            if (next == at)
                return true;

            if (allMode_)
                pickAllCell (list[(std::size_t) next].first.getCentre());
            else
                pickPaletteSlot (list[(std::size_t) next].second);
            return true;
        }

        void selectSlot (int slot)
        {
            if (slot < 0)
                return;
            active_ = slot;
            if (std::find (picked_.begin(), picked_.end(), slot) == picked_.end())
                picked_.insert (picked_.begin(), slot);
            picker_.setCurrentColour (valueOf (slot), juce::dontSendNotification);
            refreshSkinColours();
            repaint();
            dumpTestState();
        }

        //  A palette entry names one slot and nothing else, so it replaces the
        //  picked set instead of joining it: the chips answer "what does this
        //  spot wear", and adding an unrelated slot to them would make that
        //  answer false. The spot highlight goes with it.
        void pickPaletteSlot (int slot)
        {
            if (slot < 0)
                return;
            picked_.assign (1, slot);
            active_ = slot;
            pickedInherited_ = false;
            selectedRect_ = {};
            picker_.setCurrentColour (valueOf (slot), juce::dontSendNotification);
            resized();
            refreshSkinColours();
            repaint();
            dumpTestState();
        }

        int activeSlot() const
        {
            if (! picked_.empty())
                return active_;
            return (int) ostheme::ColorId::pageBg;
        }

        //  How many components on the page being shown wear this slot. Zero is
        //  a real answer and worth showing: it means the colour is used
        //  elsewhere, so the edit will not move anything in this picture.
        int countOnPage (int slot) const
        {
            if (allMode_ || page_ < 0 || page_ >= (int) pages_.size())
                return 0;
            int n = 0;
            for (const auto& h : pages_[(std::size_t) page_].hits)
                if (h.slot == slot)
                    ++n;
            return n;
        }

        juce::String pickedSubtitle() const
        {
            if (picked_.empty()) return ui ("Pick a colour", "请选择颜色");
            if (range_ == ostheme::SectionId::none)
            {
                const int count = pinnedCount (active_);
                if (count > 0)
                    return juce::String (count) + (count == 1 ? ui (" section has its own colour", " 个区域有独立配色")
                                                              : ui (" sections have their own colours", " 个区域有独立配色"));
            }
            else if (readSlot (active_, range_) == 0)
                return ui ("Inherits the global colour", "当前跟随全局");
            return pickedInherited_ ? ui ("Uses the underlying colour", "此处使用底层颜色") : juce::String();
        }

        // --------------------------------------------------------------------
        //  Editing - the two-layer contract
        // --------------------------------------------------------------------
        juce::Colour valueOf (int slot) const
        {
            if (slot < 0 || slot >= (int) ostheme::ColorId::count)
                return {};

            if (range_ != ostheme::SectionId::none)
            {
                const auto argb = ostheme::sections()[(std::size_t) range_]
                                      .colours[(std::size_t) slot];
                if (argb != 0)
                    return juce::Colour (argb);
            }
            return ostheme::table()[(std::size_t) slot];
        }

        bool isOverridden (int slot) const
        {
            return range_ != ostheme::SectionId::none
                && ostheme::sections()[(std::size_t) range_].colours[(std::size_t) slot] != 0;
        }

        //  How many regions pin this slot to a value of their own - counting
        //  every region except the one currently being written to, whose
        //  override is already answered by isOverridden().
        //
        //  The hole this fills: in WHOLE, range_ is none, so isOverridden() is
        //  false for every slot on the panel. A colour that a region had pinned
        //  therefore looked exactly like one that inherits - same swatch, no
        //  mark - and the only way to find it was to visit thirteen tabs and
        //  watch the SECTION button. The information was in the table the whole
        //  time; nothing was reading it.
        int pinnedCount (int slot) const
        {
            if (slot < 0 || slot >= (int) ostheme::ColorId::count)
                return 0;

            int n = 0;
            for (int s = 0; s < (int) ostheme::kSectionCount; ++s)
            {
                if (range_ != ostheme::SectionId::none && s == (int) range_)
                    continue;
                if (ostheme::sections()[(std::size_t) s].colours[(std::size_t) slot] != 0)
                    ++n;
            }
            return n;
        }

        // The one place a picked colour lands. A section writes into its
        // override array - where 0 means "inherit" - and the top level writes
        // the table itself. Nothing else in this file touches either, so
        // "which of the two did that click go to" has exactly one answer, and
        // the section path is the only one that can ever set the sentinel.
        struct ColourEdit
        {
            int slot;
            ostheme::SectionId section;
            juce::uint32 before, after;
            double time;
            bool shape = false;
        };
        std::vector<ColourEdit> undo_, redo_;

        // Bit zero is the base. Preserve section exceptions across A/B and undo,
        // even when an exception temporarily matches the selected base shape.
        static juce::uint32 shapeBits()
        {
            static_assert (ostheme::kSectionCount <= 32);
            juce::uint32 bits = ostheme::baseStyle().neu ? 1u : 0u;
            for (std::size_t i = 1; i < ostheme::kSectionCount; ++i)
                if (ostheme::sections()[i].hasStyle && ostheme::sections()[i].style.neu)
                    bits |= 1u << i;
            return bits;
        }

        static void restoreShape (juce::uint32 bits)
        {
            ostheme::baseStyle().neu = (bits & 1u) != 0;
            for (std::size_t i = 1; i < ostheme::kSectionCount; ++i)
                if (ostheme::sections()[i].hasStyle)
                    ostheme::sections()[i].style.neu = (bits & (1u << i)) != 0;
        }

        void setRaised (bool raised)
        {
            if (raised == ostheme::baseStyle().neu) return;
            if (closeConfirm_) cancelClose();
            if (externalChange()) syncExternal();
            const auto before = shapeBits();
            if (raised == ((baseShape_ & 1u) != 0))
                restoreShape (baseShape_);
            else
                ostheme::patchBaseStyle (ostheme::StyleKey::shape, raised ? "neu" : "flat");
            pushEdit ({ 0, ostheme::SectionId::none, before, shapeBits(), -1, true });
            edited();
        }

        void pushEdit (const ColourEdit& edit)
        {
            redo_.clear();
            if (undo_.size() >= 128) undo_.erase (undo_.begin());
            if (edit.before != edit.after) undo_.push_back (edit);
        }

        static juce::uint32 readSlot (int slot, ostheme::SectionId section)
        {
            return section == ostheme::SectionId::none
                ? ostheme::table()[(std::size_t) slot].getARGB()
                : ostheme::sections()[(std::size_t) section].colours[(std::size_t) slot];
        }

        static void writeSlot (const ColourEdit& edit, juce::uint32 value)
        {
            if (edit.shape) restoreShape (value);
            else if (edit.section == ostheme::SectionId::none)
                ostheme::table()[(std::size_t) edit.slot] = juce::Colour (value);
            else
                ostheme::sections()[(std::size_t) edit.section].colours[(std::size_t) edit.slot] = value;
        }

        bool stepHistory (bool redo)
        {
            auto& from = redo ? redo_ : undo_;
            // Empty history must not fall through to synth undo.
            if (from.empty() || closeConfirm_) return true;
            auto edit = from.back();
            if (externalChange()
                || (edit.shape ? shapeBits() : readSlot (edit.slot, edit.section)) != (redo ? edit.before : edit.after))
            {
                syncExternal();
                refreshChanges();
                status_.setText (ui ("Skin changed elsewhere. History cleared.", "皮肤已在其他位置修改，撤销记录已清空。"), juce::dontSendNotification);
                return true;
            }
            from.pop_back();
            edit.time = -1;
            (redo ? undo_ : redo_).push_back (edit);
            writeSlot (edit, redo ? edit.after : edit.before);
            picker_.setCurrentColour (valueOf (activeSlot()), juce::dontSendNotification);
            edited();
            return true;
        }

        void commitColour (juce::uint32 next, bool continuous)
        {
            const auto slot = activeSlot();
            const auto before = readSlot (slot, range_);
            if (before == next) return;
            if (closeConfirm_) cancelClose();
            if (externalChange()) syncExternal();
            const double now = juce::Time::getMillisecondCounterHiRes();
            ColourEdit edit { slot, range_, before, next, continuous ? now : -1.0 };
            if (continuous && redo_.empty() && ! undo_.empty())
            {
                const auto& last = undo_.back();
                if (last.slot == slot && last.section == range_ && last.after == before
                    && last.time >= 0 && now - last.time < 300.0)
                {
                    edit.before = last.before;
                    undo_.pop_back();
                }
            }
            pushEdit (edit);
            writeSlot (edit, next);
            picker_.setCurrentColour (valueOf (slot), juce::dontSendNotification);
            edited();
        }

        void applyPickedColour()
        {
            if (! picked_.empty())
                commitColour (picker_.getCurrentColour().getARGB(), true);
        }

        void copyCurrent()
        {
            if (picked_.empty())
                return;
            clip_ = valueOf (activeSlot());
            hasClip_ = true;
            paste_.setEnabled (true);
            status_.setText (ui ("copied ", "已复制 ") + ostheme::hexOf (clip_), juce::dontSendNotification);
            dumpTestState();
        }

        void pasteIntoCurrent()
        {
            if (! hasClip_ || picked_.empty())
                return;
            commitColour (clip_.getARGB(), false);
        }

        //  Two different verbs that look alike, and the difference is the whole
        //  `sections` contract:
        //    whole window -> the factory value for this slot (defaultTable)
        //    a section    -> 0, i.e. "not named here", so it inherits again
        //  Writing the global value into a section instead would turn the region
        //  into a snapshot that stops following the top level - the exact bug
        //  Theme.h SectionOverride's comment warns about.
        void resetCurrent()
        {
            if (picked_.empty())
                return;

            commitColour (range_ == ostheme::SectionId::none
                ? ostheme::defaultTable()[(std::size_t) activeSlot()].getARGB() : 0, false);
        }

        //  Every edit funnels through here: the editor walks the tree, the page
        //  is marked dirty, the change list is rebuilt. The snapshot is deferred
        //  rather than taken per event, because the picker broadcasts on every
        //  pixel of a drag and a 1060x311 render per pixel is a drag that lags
        //  behind the cursor.
        void edited()
        {
            if (onChanged != nullptr)
                onChanged();

            for (auto& page : pages_) page.dirty = true;

            schedulePreview();

            refreshChanges();
            status_.setText (changesPending() ? saveHint() : pickHint(), juce::dontSendNotification);
            refreshSkinColours();

            //  The list's row rects come from resized(), and how many rows fit
            //  depends on how many changes there are - so an edit made here has
            //  to re-lay out, or the first colour picked on a fresh skin lands
            //  in `changes_` with no rectangle to draw in and the list stays
            //  empty until something else happens to resize the panel. (External
            //  writes went through the watch tick, which does call resized(),
            //  which is why this only ever showed up on in-panel edits.)
            resized();
            repaint();
            dumpTestState();
        }

        void schedulePreview()
        {
            pendingShot_ = true;
            // Accelerate the idle watcher once. Restarting on every picker
            // event would postpone every preview until the drag ended.
            if (! isTimerRunning() || getTimerInterval() > kShotDelayMs)
                startTimer (kShotDelayMs);
        }

        void timerCallback() override
        {
            stopTimer();
            if (! isVisible())
            {
                pendingShot_ = false;
                return;
            }

            if (pendingShot_)
            {
                pendingShot_ = false;
                shootCurrent();
                repaint (picture_);
            }

            // Waiting for the window, see onShown(): the first dump can run
            // before the peer exists, and the rect dump has to be in client
            // pixels. Sixty tries at ~110ms is longer than any editor takes.
            if (testDumps_ > 0)
            {
                if (getPeer() != nullptr)
                {
                    dumpTestRects();
                    testDumps_ = 0;
                }
                else
                {
                    --testDumps_;
                }
            }

            watchShape();

            startTimer (pendingShot_ || testDumps_ > 0 ? kShotDelayMs : kWatchMs);
        }

        //  A page rearranges itself without broadcasting anything the designer
        //  could listen to. Clicking the sub tab strip on OSC swaps the whole
        //  knob row; picking a different effect on FX swaps the detail area
        //  below the rack; loading a preset fills PRESETS; switching a module
        //  changes MODULES. None of those go through `edited()` - they are not
        //  skin edits - so the photograph stayed on the page that used to be
        //  there, and the complaint was "the sub pages do not show".
        //
        //  Comparing the child tree is enough and needs no cooperation from the
        //  pages: if the count or any bounds moved, the picture is stale.
        void watchShape()
        {
            //  The colour table can move without this panel being touched: the
            //  AI writes through the skin port and the window repaints live, so
            //  the list that says what changed has to re-read the table on its
            //  own or it sits there saying "nothing yet" over a skin it just
            //  watched change. Same timer as the shape watch, for the same
            //  reason: neither half of the skin belongs to this panel alone.
            if (externalChange())
            {
                if (closeConfirm_) cancelClose();
                syncExternal();
                refreshChanges();

                //  A colour that moved outside this panel moves the preview too.
                //  Without this the snapshot kept the old pixels while the real
                //  window painted the new ones - the panel showing a skin it was
                //  no longer describing.
                for (auto& pg : pages_)
                    pg.dirty = true;
                pendingShot_ = true;

                picker_.setCurrentColour (valueOf (activeSlot()), juce::dontSendNotification);
                refreshSkinColours();
                resized();
                repaint();
            }

            if (allMode_ || page_ < 0 || page_ >= (int) pages_.size() || ! isShowing())
                return;

            auto& p = pages_[(std::size_t) page_];
            if (p.comp == nullptr)
                return;

            if (shapeOf (*p.comp) == p.shape || p.shape == 0)
                return;

            p.dirty = true;
            shoot (p);
            repaint (picture_);
            dumpTestRects();
        }

        // --------------------------------------------------------------------
        //  Changes
        // --------------------------------------------------------------------
        struct Baseline
        {
            std::array<juce::Colour, ostheme::kColorCount> table {};
            std::array<ostheme::SectionOverride, ostheme::kSectionCount> sections {};
        };

        struct Change
        {
            int          slot = 0;
            ostheme::SectionId section = ostheme::SectionId::none;
            juce::Colour was, now;
        };

        void takeBaseline()
        {
            undo_.clear();
            redo_.clear();
            historyName_ = ostheme::loadedName();
            baseShape_ = shapeBits();
            base_.table = ostheme::table();
            base_.sections = ostheme::sections();
        }

        void refreshChanges()
        {
            changes_.clear();

            for (int i = 0; i < (int) ostheme::ColorId::count; ++i)
                if (ostheme::table()[(std::size_t) i] != base_.table[(std::size_t) i])
                    changes_.push_back ({ i, ostheme::SectionId::none,
                                          base_.table[(std::size_t) i],
                                          ostheme::table()[(std::size_t) i] });

            for (int s = 0; s < (int) ostheme::kSectionCount; ++s)
                for (int i = 0; i < (int) ostheme::ColorId::count; ++i)
                    if (ostheme::sections()[(std::size_t) s].colours[(std::size_t) i]
                        != base_.sections[(std::size_t) s].colours[(std::size_t) i])
                        changes_.push_back ({ i, (ostheme::SectionId) s,
                                              juce::Colour (base_.sections[(std::size_t) s].colours[(std::size_t) i]),
                                              juce::Colour (ostheme::sections()[(std::size_t) s].colours[(std::size_t) i]) });

            //  This is also the watcher's bookmark: whatever was read here is
            //  what the next tick compares against, so a table that stops
            //  moving stops waking the panel.
            lastShape_ = shapeBits();
            undoButton_.setEnabled (! undo_.empty());
            redoButton_.setEnabled (! redo_.empty());
            lastSeen_ = ostheme::table();
            for (std::size_t i = 0; i < lastSections_.size(); ++i)
                lastSections_[i] = ostheme::sections()[i].colours;
        }

        void jumpToChange (int i)
        {
            if (i < 0 || i >= (int) changes_.size())
                return;

            const auto ch = changes_[(std::size_t) i];

            // History identifies a scope as well as a colour. Never redirect
            // an unavailable section to the current page or the whole skin.
            if (ch.section != ostheme::SectionId::none)
            {
                int page = 0;
                while (page < (int) pages_.size() && sectionOfPage (page) != ch.section)
                    ++page;
                if (page == (int) pages_.size()) return;
                setPage (page);
            }

            range_ = ch.section;
            pickPaletteSlot (ch.slot);
        }

        // --------------------------------------------------------------------
        //  Scope
        // --------------------------------------------------------------------
        void setScope (ostheme::SectionId s)
        {
            range_ = s;
            if (picked_.empty())
                picked_.push_back (activeSlot());
            picker_.setCurrentColour (valueOf (active_), juce::dontSendNotification);
            resized();
            refreshSkinColours();
            repaint();
            dumpTestState();
        }

        // --------------------------------------------------------------------
        //  Files
        // --------------------------------------------------------------------
        juce::String currentName() const
        {
            const auto n = ostheme::loadedName();
            return n.isNotEmpty() ? n : juce::String ("unsaved");
        }

        bool save (bool asCopy = false)
        {
            auto nm = name_.getText().trim();
            if (asCopy && nm.isEmpty())
            {
                status_.setText (saveHint(), juce::dontSendNotification);
                name_.grabKeyboardFocus();
                return false;
            }
            const bool useCurrent = nm.isEmpty() && ! asCopy;
            if (useCurrent)
                nm = ostheme::loadedName();

            juce::String detail;
            const auto error = ostheme::saveCurrentSkin (skinsDir,
                useCurrent ? ostheme::SaveIntent::current : ostheme::SaveIntent::copy, nm, detail);
            if (error.isNotEmpty())
            {
                if (closeConfirm_)
                    cancelClose();
                auto message = error;
                if (zh())
                {
                    if (error == "Name in use. Choose a new name.") message = juce::String::fromUTF8 ("名称已被使用，请换一个名称。");
                    if (error == "Enter a valid skin name.") message = juce::String::fromUTF8 ("请输入有效的皮肤名称。");
                    if (error == "Reserved skin name. Choose a new name.") message = juce::String::fromUTF8 ("这是内置皮肤名称，请换一个名称。");
                    if (error == "File changed. Save under a new name.") message = juce::String::fromUTF8 ("文件已更改，请使用新名称另存。");
                }
                status_.setText (message, juce::dontSendNotification);
                name_.grabKeyboardFocus();
                name_.selectAll();
                return false;
            }
            osui::UiSettings::get().setThemeName (nm);
            if (onSaved) onSaved();
            name_.setText ({}, juce::dontSendNotification);

            takeBaseline();
            refreshChanges();
            status_.setText (ui ("Saved ", "已保存 ") + ostheme::skinFileName (nm),
                             juce::dontSendNotification);

            //  Ctrl+S while the close question is up answers it: nothing is
            //  pending any more, so the footer goes back to the verbs. (The
            //  SAVE & CLOSE button reaches doClose() from its own callback.)
            if (closeConfirm_)
            {
                closeConfirm_ = false;
                resized();
            }

            repaint();
            dumpTestState();
            return true;
        }

        void saveAs() { save (true); }

        static juce::String reloadFailure (const juce::String& detail)
        {
            if (detail.startsWith ("skin not found:"))
                return ui ("Reload failed: file not found.", "重新载入失败：找不到皮肤文件。");
            if (detail == "not a JSON object")
                return ui ("Reload failed: cannot read skin data.", "重新载入失败：无法读取皮肤数据。");
            if (detail.startsWith ("format is not"))
                return ui ("Reload failed: invalid skin format.", "重新载入失败：皮肤格式不正确。");
            if (detail.startsWith ("written for a newer version"))
                return ui ("Reload failed: newer skin version.", "重新载入失败：皮肤版本过高。");
            if (detail.startsWith ("No usable skin settings"))
                return ui ("Reload failed: check colours and styles.", "重新载入失败：请检查颜色和样式。");
            return ui ("Reload failed. Edits kept.", "重新载入失败，已保留当前修改。");
        }

        //  REVERT means "throw away what I did and go back to the file", not
        //  "go back to the table I happened to open with" - the latter would be
        //  an undo that quietly becomes a different feature the first time you
        //  revert twice.
        void revert()
        {
            const auto r = ostheme::applyByName (currentName(), skinsDir);
            if (! r.ok)
            {
                status_.setText (reloadFailure (r.detail), juce::dontSendNotification);
                return; // Preserve the edit baseline when the file is unavailable.
            }
            status_.setText (ui ("reverted to ", "已载入 ") + r.name,
                             juce::dontSendNotification);

            if (onChanged != nullptr)
                onChanged();

            for (auto& pg : pages_)
                pg.dirty = true;
            schedulePreview();

            // the baseline moves with the file: a change list describing edits
            // that no longer exist is worse than no list
            takeBaseline();
            refreshChanges();
            picker_.setCurrentColour (valueOf (activeSlot()), juce::dontSendNotification);
            refreshSkinColours();
            repaint();
            dumpTestState();
        }

        void openFolder()
        {
            skinsDir.createDirectory();
            skinsDir.revealToUser();
        }

        // --------------------------------------------------------------------
        //  Closing
        //
        bool keepPreview_ = false;
        juce::uint32 baseShape_ = 0, lastShape_ = 0;
        bool shapeChanged() const { return baseShape_ != shapeBits(); }
        bool changesPending() const { return shapeChanged() || ! changes_.empty(); }

        static juce::String ui (const char* en, const char* cn)
        {
            return juce::String::fromUTF8 (zh() ? cn : en);
        }

        // Only display labels are translated. Files and automation use the original keys.
        static juce::String displaySlot (int slot)
        {
            const auto key = skinSlotName (slot);
            if (! zh()) return key;
            static const struct { const char* key; const char* label; } labels[] = {
                { "background", "全局背景" },
                { "widgetBg", "控件背景" },
                { "headingBg", "标题背景" },
                { "body", "滑杆底色" },
                { "bodyText", "正文文字" },
                { "headingText", "标题文字" },
                { "border", "边框" },
                { "textBg", "文本框背景" },
                { "rotaryBody", "旋钮表面" },
                { "rotaryBorder", "旋钮边框" },
                { "hand", "指针" },
                { "arcUnselect", "旋钮空弧" },
                { "pageBg", "页面背景" },
                { "offText", "辅助文字" },
                { "danger", "警示文字" },
                { "fieldBg", "输入区背景" },
                { "fieldBgDeep", "输入区底色" },
                { "plotBg", "图表背景" },
                { "cardBg", "模块面板" },
                { "minor", "辅助色" },
                { "warning", "开启状态" },
                { "remove", "删除操作" },
                { "keyWhite", "白键" },
                { "keyBlack", "黑键" },
                { "keyLabel", "琴键文字" },
                { "osc", "振荡器" },
                { "env", "包络" },
                { "filter", "滤波器" },
                { "fx", "效果器" },
                { "reverb", "混响" },
                { "delay", "延迟" },
                { "voice", "声部" },
                { "lfo", "低频振荡" },
                { "random", "随机" },
                { "matrix", "调制矩阵" },
                { "distort", "失真" },
                { "eq", "均衡器" },
                { "comp", "压缩器" },
                { "chorus", "合唱" },
                { "phaser", "移相器" },
                { "shift", "移频器" },
                { "engine", "引擎" }
            };
            const bool second = key.endsWithChar ('2');
            const auto base = second ? key.dropLastCharacters (1) : key;
            for (const auto& item : labels)
                if (base == item.key)
                    return juce::String::fromUTF8 (item.label) + (second ? " 2" : "");
            return key;
        }

        static bool zh()
        {
            static const bool chinese = juce::SystemStats::getUserLanguage().startsWithIgnoreCase ("zh");
            return chinese;
        }

        static juce::String pickHint()
        {
            return zh() ? juce::String::fromUTF8 ("点预览或色块选颜色，在右侧调色。")
                        : "Pick a colour in the preview or palette, then adjust it on the right.";
        }

        static juce::String saveHint()
        {
            return zh() ? juce::String::fromUTF8 ("输入名称后点“另存新皮肤”，下次从 SKIN 选择。")
                        : "Enter a new name and choose SAVE AS. Find your copy in SKIN.";
        }

        // A second editor may edit a different slot. Discard only our own
        // changes, and never roll that editor back to our opening snapshot.
        void syncExternal()
        {
            if (historyName_ != ostheme::loadedName())
            {
                name_.clear();
                takeBaseline();
                return;
            }
            undo_.clear();
            redo_.clear();
            if (lastShape_ != shapeBits()) baseShape_ = shapeBits();
            for (std::size_t slot = 0; slot < lastSeen_.size(); ++slot)
            {
                if (lastSeen_[slot] != ostheme::table()[slot])
                    base_.table[slot] = ostheme::table()[slot];
                for (std::size_t i = 0; i < lastSections_.size(); ++i)
                    if (lastSections_[i][slot] != ostheme::sections()[i].colours[slot])
                        base_.sections[i].colours[slot] = ostheme::sections()[i].colours[slot];
            }
        }

        bool externalChange() const
        {
            if (historyName_ != ostheme::loadedName() || lastShape_ != shapeBits()
                || ostheme::table() != lastSeen_) return true;
            for (std::size_t i = 0; i < lastSections_.size(); ++i)
                if (lastSections_[i] != ostheme::sections()[i].colours) return true;
            return false;
        }

        void discard()
        {
            if (externalChange())
            {
                cancelClose();
                status_.setText (ui ("Skin changed elsewhere. Review before closing.", "皮肤已在其他位置修改，请核对后再关闭。"), juce::dontSendNotification);
                return;
            }
            ostheme::table() = base_.table;
            for (std::size_t i = 0; i < base_.sections.size(); ++i)
                ostheme::sections()[i].colours = base_.sections[i].colours;
            restoreShape (baseShape_);
            edited();
            doClose();
        }

        void requestClose()
        {
            if (externalChange())
            {
                syncExternal();
                refreshChanges();
            }
            if (! changesPending())
            {
                doClose();
                return;
            }

            closeConfirm_ = true;
            resized();
            repaint();
            dumpTestState();
        }

        void doClose()
        {
            closeConfirm_ = false;
            if (onClose != nullptr)
                onClose();
        }

        void cancelClose()
        {
            closeConfirm_ = false;
            resized();
            repaint();
            dumpTestState();
        }

        // --------------------------------------------------------------------
        //  Test hooks
        //
        //  Screenshots prove the pixels and nothing else. These two dumps are
        //  what lets a script assert the parts a screenshot cannot see: which
        //  slot a click landed on, and which of the two layers an edit was
        //  written to. They only exist when the environment says so.
        // --------------------------------------------------------------------
        void dumpTestState()
        {
            if (std::getenv ("ERRA_SYNTH_SKIN_DESIGNER_DEBUG") == nullptr)
                return;

            juce::String j;
            j << "{\n  \"all\": " << (allMode_ ? "true" : "false") << ",\n";
            j << "  \"page\": " << page_ << ",\n";
            j << "  \"pages\": [";
            for (std::size_t i = 0; i < pages_.size(); ++i)
                j << (i ? "," : "") << "\"" << pages_[i].name << "\"";
            j << "],\n";
            j << "  \"section\": \"" << sectionKey (sectionOfPage (page_)) << "\",\n";
            j << "  \"range\": \"" << sectionKey (range_) << "\",\n";
            j << "  \"picked\": [";
            for (std::size_t i = 0; i < picked_.size(); ++i)
                j << (i ? "," : "") << picked_[i];
            j << "],\n";
            j << "  \"active\": " << activeSlot() << ",\n";
            j << "  \"activeName\": \"" << skinSlotName (activeSlot()) << "\",\n";
            j << "  \"inherited\": " << (pickedInherited_ ? "true" : "false") << ",\n";
            j << "  \"activeHex\": \"" << ostheme::hexOf (valueOf (activeSlot())) << "\",\n";
            j << "  \"factoryHex\": \"" << ostheme::hexOf (ostheme::defaultTable()[(std::size_t) activeSlot()]) << "\",\n";
            j << "  \"countHere\": " << countOnPage (activeSlot()) << ",\n";
            j << "  \"px\": "
              << (page_ >= 0 && page_ < (int) pages_.size()
                      ? juce::String (pages_[(std::size_t) page_].px, 3) : juce::String ("-")) << ",\n";            j << "  \"changes\": " << (int) changes_.size() << ",\n";
            j << "  \"clip\": " << (hasClip_ ? "\"" + ostheme::hexOf (clip_) + "\"" : juce::String ("null")) << "\n";
            j << "}\n";

            juce::File (juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("skindesigner_state.json")).replaceWithText (j);
        }

        void dumpTestRects()
        {
            if (std::getenv ("ERRA_SYNTH_SKIN_DESIGNER_DEBUG") == nullptr)
                return;

            //  Everything below is in *client pixels*, resolved through the
            //  peer. Four attempts got this wrong before: the overlay's parent
            //  does not carry the UI scale, localPointToGlobal answers in JUCE's
            //  space rather than Win32's, getTopLevelComponent is not stable
            //  across launches, and peer->globalToLocal still returns logical
            //  pixels that need multiplying by the platform scale factor.
            //  Asking the peer and publishing the answer means the test maps
            //  nothing and cannot be wrong about the mapping.
            auto raw = [] (const juce::Rectangle<int>& r)
            {
                return "[" + juce::String (r.getX()) + "," + juce::String (r.getY()) + ","
                           + juce::String (r.getWidth()) + "," + juce::String (r.getHeight()) + "]";
            };

            auto* peer = getPeer();
            const float ps = peer != nullptr ? peer->getPlatformScaleFactor() : 1.0f;

            auto rect = [this, peer, ps, &raw] (const juce::Rectangle<int>& r)
            {
                const auto g = juce::Rectangle<int> (localPointToGlobal (r.getTopLeft()),
                                                     localPointToGlobal (r.getBottomRight()));
                if (peer != nullptr)
                {
                    const auto l = peer->globalToLocal (g);
                    return raw ({ juce::roundToInt (l.getX() * ps), juce::roundToInt (l.getY() * ps),
                                  juce::roundToInt (l.getWidth() * ps), juce::roundToInt (l.getHeight() * ps) });
                }
                return raw (g);
            };

            juce::String j;
            j << "{\n  \"page\": " << page_ << ",\n";
            j << "  \"all\": " << (allMode_ ? "true" : "false") << ",\n";
            j << "  \"pageName\": \""
              << (page_ >= 0 && page_ < (int) pages_.size()
                      ? pages_[(std::size_t) page_].name : juce::String ("-")) << "\",\n";
            j << "  \"self\": " << rect (getLocalBounds()) << ",\n";
            j << "  \"client\": " << raw ({ 0, 0, getWidth(), getHeight() }) << ",\n";
            j << "  \"picture\": " << rect (picture_) << ",\n";
            j << "  \"dock\": " << rect (dock_) << ",\n";
            j << "  \"allButton\": " << rect (allButton_) << ",\n";
            j << "  \"scopeAll\": " << rect (scopeAll_.getBounds()) << ",\n";
            j << "  \"scopeSec\": " << rect (scopeSec_.getBounds()) << ",\n";
            j << "  \"copy\": " << rect (copy_.getBounds()) << ",\n";
            j << "  \"paste\": " << rect (paste_.getBounds()) << ",\n";
            j << "  \"reset\": " << rect (reset_.getBounds()) << ",\n";
            j << "  \"save\": " << rect (save_.getBounds()) << ",\n";
            j << "  \"picker\": " << rect (picker_.getBounds()) << ",\n";

            j << "  \"tabs\": [";
            for (std::size_t i = 0; i < tabRects_.size(); ++i)
                j << (i ? "," : "") << "{\"r\":" << rect (tabRects_[i].first)
                  << ",\"i\":" << tabRects_[i].second << "}";
            j << "],\n";

            j << "  \"chips\": [";
            for (std::size_t i = 0; i < chipRects_.size(); ++i)
                j << (i ? "," : "") << "{\"r\":" << rect (chipRects_[i].first)
                  << ",\"slot\":" << chipRects_[i].second << "}";
            j << "],\n";

            j << "  \"palette\": [";
            for (std::size_t i = 0; i < palRects_.size(); ++i)
                j << (i ? "," : "") << "{\"r\":" << rect (palRects_[i].first)
                  << ",\"slot\":" << palRects_[i].second
                  << ",\"name\":\"" << skinSlotName (palRects_[i].second) << "\"}";
            j << "],\n";
            j << "  \"paletteCount\": " << palCount_ << ",\n";
            j << "  \"paletteHidden\": " << palHidden_ << ",\n";
            j << "  \"changeStrip\": " << rect (changeStrip_) << ",\n";

            if (! allMode_ && page_ >= 0 && page_ < (int) pages_.size())
            {
                const auto& p = pages_[(std::size_t) page_];
                j << "  \"image\": [" << p.image.getWidth() << "," << p.image.getHeight() << "],\n";
                j << "  \"drew\": " << rect (p.drew) << ",\n";
                j << "  \"scale\": " << juce::String (p.scale, 4) << ",\n";
                j << "  \"px\": " << juce::String (p.px, 4) << ",\n";
                j << "  \"crop\": " << p.crop << ",\n";
                j << "  \"dpi\": " << juce::String (ps, 4) << ",\n";

                const auto& hits = p.hits;
                j << "  \"hot\": [";
                for (std::size_t i = 0; i < hits.size(); ++i)
                    j << (i ? "," : "") << "{\"r\":" << raw (hits[i].r)
                      << ",\"slot\":" << hits[i].slot << ",\"d\":" << hits[i].depth
                      << ",\"i\":" << (hits[i].inherited ? 1 : 0) << "}";
                j << "],\n";
            }

            j << "  \"changes\": [";
            for (std::size_t i = 0; i < changeRects_.size(); ++i)
                j << (i ? "," : "") << "{\"r\":" << rect (changeRects_[i].first)
                  << ",\"i\":" << changeRects_[i].second << "}";
            j << "]\n}\n";

            juce::File (juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("skindesigner_rects.json")).replaceWithText (j);
        }

        // --------------------------------------------------------------------
        //  State
        // --------------------------------------------------------------------
        static constexpr int kShotDelayMs = 110;
        //  How often a page is checked for having rearranged itself. Fast enough
        //  that clicking a sub tab and looking down feels immediate, slow enough
        //  that the walk costs nothing: a hundred pointer reads every 0.4 s
        //  against a 1060x311 re-render, which is the thing worth avoiding.
        static constexpr int kWatchMs = 400;

        juce::Rectangle<int> head_, tabBar_, picture_, dock_, foot_, dockLeft_,
                             pickedRow_, changeStrip_, allButton_, palBlock_;

        std::vector<Page> pages_;
        int   page_ = 0;
        bool  allMode_ = false;

        std::vector<std::pair<juce::Rectangle<int>, int>> tabRects_;   // rect -> page index
        std::vector<std::pair<juce::Rectangle<int>, int>> chipRects_;  // rect -> slot
        std::vector<std::pair<juce::Rectangle<int>, int>> changeRects_;
        std::vector<std::pair<juce::Rectangle<int>, int>> cells_;      // ALL grid: rect -> slot
        std::vector<std::pair<juce::Rectangle<int>, int>> palRects_;   // page palette: rect -> slot
        int  palCount_  = 0;   // slots worn by the page being shown
        int  palHidden_ = 0;   // of those, how many did not fit
        int  palVisibleCount_ = 0;   // how many the block is showing right now
        int  palScroll_ = 0;         // first entry shown, for the wheel and "+N"
        int  palCols_   = 1;         // entries per palette row, for the arrow keys
        int  allCols_   = 1;         // the same for the ALL grid
        int  hotPal_    = -1;
        bool hotMore_   = false;   // the "+N" chip is under the cursor
        juce::Rectangle<int> palMore_;   // the "+N" chip, when there is one

        std::vector<int>      picked_;
        int                   active_ = 0;
        //  True when the box under the cursor has no colour of its own and is
        //  answering with the panel behind it. Worth saying out loud in the
        //  dock: "you clicked a gap" and "you clicked this control" look the
        //  same otherwise, and only one of them is what you meant.
        bool                  pickedInherited_ = false;
        juce::Rectangle<int>  selectedRect_;
        ostheme::SectionId    range_ = ostheme::SectionId::none;
        int                   hotTab_ = -1;
        juce::Point<int>      mousePos_ { -1, -1 };

        //  What the pointer is over in the picture: the slot, and the hit
        //  table's own rectangle for it (empty when the pointer is over the
        //  band but outside the photograph, where the answer is pageBg and
        //  there is no box to draw).
        int                   hotSlot_ = -1;
        juce::Rectangle<int>  hotRect_;

        //  The footer is showing the save question instead of the verbs.
        bool                  closeConfirm_ = false;

        juce::Colour  clip_ {};
        bool          hasClip_ = false;

        juce::String historyName_;
        Baseline      base_ {};
        std::array<decltype (ostheme::SectionOverride::colours), ostheme::kSectionCount> lastSections_ {};
        std::vector<Change> changes_;
        //  The table as of the last watch tick, so a change made from outside
        //  (the skin port, the AI) can be noticed without a notification path.
        std::array<juce::Colour, ostheme::kColorCount> lastSeen_ {};

        juce::ColourSelector picker_ { juce::ColourSelector::showAlphaChannel
                                     | juce::ColourSelector::showColourspace
                                     | juce::ColourSelector::showColourAtTop
                                     | juce::ColourSelector::showSliders };

        juce::TextButton scopeAll_, scopeSec_, copy_, paste_, reset_,
                         save_, saveAs_, revert_, folder_, close_;

        juce::TextButton flat_, raised_, undoButton_, redoButton_;
        juce::TextButton closeSave_, preview_, closeDiscard_, closeCancel_;

        juce::TextEditor name_;
        juce::Label      status_;

        juce::String    loadedName_;

        bool  pendingShot_ = false;
        int   testDumps_ = 0;
    };
}
