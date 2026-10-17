#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <functional>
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
//  end of both - 58 slots as they actually are, a colour picker wired to the
//  live table, and the change applied to the window while you look at it.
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
//     the slot a widget came from. So a change calls
//     `ostheme::refreshSkinTree` over the editor's body, and the *editor* owns
//     that call: the designer knows which slot moved, the tree it has to be
//     re-applied to is the editor's, and one `onChanged` hook carries the fact
//     between them.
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
//  human finally meets it: an overridden slot gets a corner mark, and CLEAR
//  puts it back to inheriting rather than to some copied value.
//
//  The skin folder is passed in rather than looked up here. It belongs to the
//  processor (the same Documents/ErraSynth tree that holds Presets), and a
//  designer that recomputed the path would be a second answer to a question
//  that already has one - the same reasoning `ostheme::applyByName` records.
// ============================================================================
namespace osui
{
    // ------------------------------------------------------------------------
    //  The 58 slots, flattened for a grid.
    //
    //  `keySlots()` lists 41 entries because an accent is *one* thing in the
    //  file - a pair - but it is two independent colours on screen, and a
    //  designer that showed one swatch for "osc" would be hiding one of the two
    //  values it is holding. The pair is expanded here in the order Theme.h
    //  declares the ids, which makes `items()[i].slot == i` for every i: the
    //  index in the grid and the index in the table are the same number, and no
    //  lookup can drift.
    // ------------------------------------------------------------------------
    struct SkinSlotItem
    {
        int          slot;    // ColorId as int, 0..57
        juce::String name;    // short key: "background" | "osc" | "osc2"
        int          group;   // 0 palette, 1 editor, 2 accents
    };

    inline const std::vector<SkinSlotItem>& skinSlotItems()
    {
        static const std::vector<SkinSlotItem> items = []
        {
            std::vector<SkinSlotItem> v;
            int n = 0;
            const auto* slots = ostheme::keySlots (n);

            for (int i = 0; i < n; ++i)
            {
                const auto& s = slots[i];
                const juce::String sec (s.section);
                const int g = sec == "palette" ? 0
                            : sec == "editor"  ? 1 : 2;

                v.push_back ({ (int) s.id, juce::String (s.key), g });

                // The pair's second half. Its name is the file's own spelling -
                // the key plus "2", which is what the id is called in Theme.h
                // and what a hand-written file says - so the label a designer
                // shows is the key an author would type.
                if (s.isAccent)
                    v.push_back ({ (int) s.id + 1, juce::String (s.key) + "2", g });
            }
            return v;
        }();
        return items;
    }

    inline const char* skinGroupName (int group)
    {
        switch (group)
        {
            case 0:  return "PALETTE";
            case 1:  return "EDITOR";
            default: return "ACCENTS";
        }
    }

    class SkinDesigner : public juce::Component,
                         public ostheme::SkinAware,
                         private juce::ChangeListener
    {
    private:
        //  A colour that a human picks, as a control.
        //
        //  Not a juce::TextButton: a button's face is drawn by the
        //  LookAndFeel, and the style this editor is being designed *in* may be
        //  the flat one (no faces), the neu one (shaded plates) or whatever the
        //  author is mid-way through inventing. A swatch has to show one
        //  colour, exactly, regardless - so it paints itself and nothing else
        //  touches it.
        struct ColourSwatch : public juce::Component,
                              public juce::SettableTooltipClient
        {
            std::function<juce::Colour()> colour;
            std::function<void()>         onClick;

            void paint (juce::Graphics& g) override
            {
                g.setColour (colour != nullptr ? colour() : juce::Colours::transparentBlack);
                g.fillRoundedRectangle (getLocalBounds().reduced (2).toFloat(), 3.0f);
                g.setColour (osui::kBorder.withAlpha (0.7f));
                g.drawRoundedRectangle (getLocalBounds().reduced (2).toFloat(), 3.0f, 1.0f);
            }

            void mouseDown (const juce::MouseEvent&) override
            {
                if (onClick != nullptr) onClick();
            }
        };

    public:
        explicit SkinDesigner (juce::File skinsDir)
            : skinsDir_ (std::move (skinsDir)),
              picker_ (juce::ColourSelector::showAlphaChannel
                     | juce::ColourSelector::showColourAtTop
                     | juce::ColourSelector::showSliders
                     | juce::ColourSelector::showColourspace)
        {
            // ---- header ----------------------------------------------------
            title_.setFont (osui::valueFont (13.0f));
            title_.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (title_);

            subtitle_.setFont (osui::labelFont (10.5f));
            subtitle_.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (subtitle_);

            // ---- range -----------------------------------------------------
            //  Item 1 is the whole window; 2.. are the 12 regions, spelled
            //  exactly as the file spells them, so a range and a `sections` key
            //  are the same word - an author can read one off the other.
            rangeBox_.addItem ("Whole window", 1);
            {
                int n = 0;
                const auto* keys = ostheme::sectionKeys (n);
                for (int i = 0; i < n; ++i)
                    rangeBox_.addItem ("section: " + juce::String (keys[i].key), i + 2);
            }
            rangeBox_.setSelectedId (1, juce::dontSendNotification);
            rangeBox_.onChange = [this] { setRange (rangeBox_.getSelectedId()); };
            addAndMakeVisible (rangeBox_);

            // ---- the picker -------------------------------------------------
            picker_.addChangeListener (this);
            addAndMakeVisible (picker_);

            swatchName_.setFont (osui::valueFont (11.5f));
            swatchName_.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (swatchName_);

            swatchHex_.setFont (osui::labelFont (10.0f));
            swatchHex_.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (swatchHex_);

            // ---- shape -------------------------------------------------------
            //  The style is the other half of what a skin says, and the half no
            //  colour grid can express: `neu` is a lighting model, not a palette
            //  (Theme.h StyleParams). The two swatches are the light and the
            //  shadow - colours, but not slots: they are named here rather than
            //  given ids because a light source is not something the rest of the
            //  editor can address by slot.
            shape_.addItem ("flat", 1);
            shape_.addItem ("neu",  2);
            shape_.onChange = [this] { writeStyle(); };
            addAndMakeVisible (shape_);

            // ---- typeface ----------------------------------------------------
            //  The one control here that is *not* scoped by the range box: a
            //  window is in one family or it is not, so there is no per-section
            //  font (Theme.h StyleParams::font). The combo is disabled under a
            //  section for that reason - a control that silently wrote the
            //  global value while the range said `section: dock` would be the
            //  one control in this window that lies about its own scope.
            //
            //  It also does not take effect the way a colour does. A Label
            //  caches its Font at setFont() time, so a family swapped under an
            //  open window would reach only what paint() draws - half the
            //  window in each face. Hence the hint beside it, and the same
            //  instruction the SKIN menu has always given.
            for (int i = 0; i < (int) osui::uifont::families().size(); ++i)
                font_.addItem (osui::uifont::families()[(std::size_t) i].label, i + 1);
            font_.setTooltip ("The family this window draws with. Reopen the window to see it.");
            font_.onChange = [this] { writeFont(); };
            addAndMakeVisible (font_);

            fontHint_.setFont (osui::labelFont (9.0f));
            fontHint_.setJustificationType (juce::Justification::centredLeft);
            fontHint_.setText ("reopen to apply", juce::dontSendNotification);
            fontHint_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (fontHint_);

            auto setupSlider = [this] (juce::Slider& s, double lo, double hi,
                                       double step, const juce::String& suffix)
            {
                s.setSliderStyle (juce::Slider::LinearBar);
                s.setRange (lo, hi, step);
                s.setTextValueSuffix (suffix);
                s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 18);
                s.onValueChange = [this] { writeStyle(); };
                addAndMakeVisible (s);
            };
            setupSlider (radius_, 0.0, 20.0,  0.5,  " px");
            setupSlider (shadow_, 0.0, 24.0,  0.5,  " px");
            setupSlider (depth_,  0.0,  5.0,  0.05, "");
            setupSlider (bias_,   0.0,  1.0,  0.05, "");

            // The light and the shadow are read through the *range*, like every
            // slot: a section can say "the dock is lit from the other side" and
            // the swatches have to agree with the picker about which one is
            // being edited - showing the global value while writing the
            // section's would be a control that lies about its own value.
            lightSwatch_.colour  = [this] { return targetStyle().neuLight; };
            lightSwatch_.onClick = [this] { pickAux (Aux::light); };
            lightSwatch_.setTooltip ("the light source colour");
            addAndMakeVisible (lightSwatch_);

            darkSwatch_.colour  = [this] { return targetStyle().neuDark; };
            darkSwatch_.onClick = [this] { pickAux (Aux::dark); };
            darkSwatch_.setTooltip ("the shadow colour");
            addAndMakeVisible (darkSwatch_);

            // ---- footer ------------------------------------------------------
            //  The placeholder goes in refreshSkinColours, not here: the field
            //  wears a slot (below), so the text that sits on it has to move
            //  with that slot. Set once here, it would be the only string in
            //  this window still lit for the previous skin.
            name_.setMultiLine (false, false);
            name_.setFont (osui::labelFont (12.0f));
            addAndMakeVisible (name_);

            clear_.setTooltip ("drop this section's override for the selected slot");
            clear_.onClick = [this] { clearSelectedOverride(); };
            addAndMakeVisible (clear_);

            save_.onClick   = [this] { save (false); };
            saveAs_.onClick = [this] { save (true);  };
            revert_.onClick = [this] { revert();     };
            folder_.onClick = [this] { revealFolder(); };
            close_.onClick  = [this] { if (onClose != nullptr) onClose(); };
            for (auto* b : { &clear_, &save_, &saveAs_, &revert_, &folder_, &close_ })
                addAndMakeVisible (*b);

            status_.setFont (osui::labelFont (10.0f));
            status_.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (status_);

            syncShapeControls();
            refreshSkinColours();
            selectSlot (0);
        }

        // The picker broadcasts asynchronously (ChangeBroadcaster), so the
        // listener has to be unhooked while both it and its target are still
        // alive: neither end unregisters the other by itself, and a designer
        // closed with a drag in flight would otherwise be a dangling listener
        // the next time the picker sent a change.
        ~SkinDesigner() override
        {
            picker_.removeChangeListener (this);
        }

        // The designer is an overlay in the editor's bounds, so it is built with
        // the editor and starts hidden - exactly the shape SettingsOverlay has,
        // for the same reason: a designer nobody opened must cost nothing and
        // draw nothing.
        std::function<void()> onClose;

        //  The table moved. The *editor* owns the tree this has to be applied
        //  to (Theme.h refreshSkinTree), so the designer reports and the editor
        //  walks. One hook, because every edit - a colour, a shape, a section
        //  clear - means the same thing to the tree.
        std::function<void()> onChanged;

        // ---- SkinAware ------------------------------------------------------
        //  Every colour in here is a named slot set through ostheme::skinColour,
        //  so the table walk already puts those faces back. This is the half the
        //  walk cannot do itself: the swatches, which paint from the table, and
        //  CLEAR's enabled state, which depends on the range.
        void refreshSkinColours() override
        {
            title_.setColour    (juce::Label::textColourId, (juce::Colour) osui::kHeadingText);
            subtitle_.setColour (juce::Label::textColourId, osui::kBodyText.withAlpha (0.6f));
            swatchName_.setColour (juce::Label::textColourId, (juce::Colour) osui::kHeadingText);
            swatchHex_.setColour  (juce::Label::textColourId, osui::kBodyText.withAlpha (0.75f));
            status_.setColour     (juce::Label::textColourId, osui::kBodyText.withAlpha (0.6f));
            // "text that is present but not the content" - the same slot the
            // name field's placeholder uses below, and for the same reason.
            fontHint_.setColour   (juce::Label::textColourId, osui::kOffText);

            // The one field in here. It wears the same three slots Visualisers.h
            // gives its TextEditor, because it is the same kind of control; what
            // it must *not* do is inherit the LookAndFeel's own field colours,
            // which is what it did first - and the result was a placeholder in
            // kBodyText at 35% over a dark field, i.e. a name box nobody could
            // read the instruction in. kOffText is the slot this project already
            // uses for "text that is present but not the content", which is
            // exactly what a placeholder is.
            ostheme::skinColour (name_, juce::TextEditor::backgroundColourId, osui::kFieldBg);
            ostheme::skinColour (name_, juce::TextEditor::textColourId,       osui::kBodyText);
            ostheme::skinColour (name_, juce::TextEditor::outlineColourId,    osui::kBorder);
            name_.setTextToShowWhenEmpty ("name for SAVE AS", (juce::Colour) osui::kOffText);

            for (auto* b : { &clear_, &save_, &saveAs_, &revert_, &folder_ })
                ostheme::skinColour (*b, juce::TextButton::buttonColourId, osui::kWidgetBg);
            // CLOSE wears the heading face - the same computation PresetBar's
            // barButtonFace does, and the same reason: a button that is the way
            // out should not read like the buttons that are not.
            ostheme::skinColour (close_, juce::TextButton::buttonColourId, osui::kHeadingBg);
            for (auto* b : { &clear_, &save_, &saveAs_, &revert_, &folder_, &close_ })
                ostheme::skinColour (*b, juce::TextButton::textColourOffId, osui::kHeadingText);

            clear_.setEnabled (range_ != ostheme::SectionId::none);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            // The scrim, then the card. The editor stays visible around it on
            // purpose - a designer you cannot see the instrument behind is a
            // designer you cannot design against.
            g.fillAll (juce::Colours::black.withAlpha (0.62f));
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (card_.toFloat(), 6.0f);
            g.setColour (osui::kBorder.withAlpha (0.9f));
            g.drawRoundedRectangle (card_.toFloat(), 6.0f, 1.0f);

            const auto& tableNow   = ostheme::table();
            const bool  sectioned  = range_ != ostheme::SectionId::none;
            const auto& over       = ostheme::sections()[(std::size_t) range_];

            // group headers. A copy each time: removeFromLeft would shrink the
            // member, and the next paint would draw a header 120px shorter.
            g.setFont (osui::valueFont (10.5f));
            for (int gi = 0; gi < 3; ++gi)
            {
                auto head = groups_[gi];
                if (head.isEmpty())
                    continue;
                g.setColour ((juce::Colour) osui::kHeadingText);
                g.drawText (skinGroupName (gi), head.removeFromLeft (120),
                            juce::Justification::centredLeft, false);
                g.setColour (osui::kBorder.withAlpha (0.4f));
                g.drawHorizontalLine (groups_[gi].getCentreY(),
                                      (float) groups_[gi].getX(),
                                      (float) groups_[gi].getRight());
            }

            // the grid
            const auto& items = skinSlotItems();
            for (std::size_t i = 0; i < items.size() && i < cells_.size(); ++i)
            {
                const auto r    = cells_[i];
                const int  slot = items[i].slot;
                const bool overridden = sectioned && over.colours[(std::size_t) slot] != 0;
                const auto c    = sectioned ? (overridden ? juce::Colour (over.colours[(std::size_t) slot])
                                                          : tableNow[(std::size_t) slot])
                                            : tableNow[(std::size_t) slot];

                auto box = r.reduced (3, 3);
                if ((int) i == sel_)
                {
                    g.setColour ((juce::Colour) osui::kAccentOsc.base);
                    g.drawRoundedRectangle (box.toFloat(), 3.0f, 1.6f);
                }
                else if ((int) i == hover_)
                {
                    g.setColour (osui::kBorder.withAlpha (0.7f));
                    g.drawRoundedRectangle (box.toFloat(), 3.0f, 1.0f);
                }

                auto swatch = box.removeFromLeft (box.getHeight()).reduced (2, 2);
                g.setColour (c);
                g.fillRoundedRectangle (swatch.toFloat(), 2.0f);
                g.setColour (osui::kBorder.withAlpha (0.55f));
                g.drawRoundedRectangle (swatch.toFloat(), 2.0f, 1.0f);

                // An override is a *different* thing from an inherited value
                // and has to read as one at a glance. The mark is a shape, not a
                // coloured border, because this skin language has no borders to
                // borrow (Theme.h D2).
                if (overridden)
                {
                    g.setColour ((juce::Colour) osui::kAccentOsc.base);
                    g.fillEllipse ((float) swatch.getRight() - 4.0f, (float) swatch.getY() - 1.0f,
                                   6.0f, 6.0f);
                }

                auto text = box.reduced (6, 0);
                g.setFont (osui::labelFont (10.5f));
                g.setColour ((juce::Colour) osui::kBodyText);
                g.drawText (items[i].name, text.removeFromTop (text.getHeight() / 2),
                            juce::Justification::centredLeft, false);
                g.setFont (osui::labelFont (9.0f));
                g.setColour (osui::kBodyText.withAlpha (0.5f));
                g.drawText (ostheme::hexOf (c), text, juce::Justification::centredLeft, false);
            }

            // the selected colour, big, above the picker
            g.setColour (selColour());
            g.fillRoundedRectangle (selSwatch_.toFloat(), 4.0f);
            g.setColour (pickingAux_ != Aux::none ? (juce::Colour) osui::kAccentOsc.base
                                                  : osui::kBorder.withAlpha (0.9f));
            g.drawRoundedRectangle (selSwatch_.toFloat(), 4.0f,
                                    pickingAux_ != Aux::none ? 2.0f : 1.0f);
        }

        void resized() override
        {
            card_ = getLocalBounds().reduced (osui::metrics::kPageEdgeX);
            auto body = card_.reduced (14, 12);

            // header
            auto header = body.removeFromTop (30);
            title_.setBounds (header.removeFromLeft (140));
            subtitle_.setBounds (header.removeFromLeft (juce::jmax (0, header.getWidth() - 180)));
            rangeBox_.setBounds (header.removeFromRight (180).withSizeKeepingCentre (180, 24));
            body.removeFromTop (osui::metrics::kGapField);

            // footer
            auto footer = body.removeFromBottom (30);
            {
                auto f = footer;
                close_.setBounds (f.removeFromRight (74));
                f.removeFromRight (osui::metrics::kGapRow);
                folder_.setBounds (f.removeFromRight (106));
                f.removeFromRight (osui::metrics::kGapRow);
                revert_.setBounds (f.removeFromRight (74));
                f.removeFromRight (osui::metrics::kGapRow);
                saveAs_.setBounds (f.removeFromRight (86));
                f.removeFromRight (osui::metrics::kGapRow);
                save_.setBounds (f.removeFromRight (62));
                f.removeFromRight (osui::metrics::kGapField);
                name_.setBounds (f.removeFromRight (juce::jmin (180, f.getWidth())));
            }
            // The status line sits directly above the buttons rather than beside
            // them: "could not write ..." is a sentence, and a sentence in the
            // 60px a button row can spare is a sentence nobody reads.
            status_.setBounds (body.removeFromBottom (18));
            body.removeFromBottom (osui::metrics::kGapGroup);

            // side
            auto side = body.removeFromRight (364);
            selSwatch_ = side.removeFromTop (44).reduced (0, 2);
            swatchName_.setBounds (side.removeFromTop (18));
            swatchHex_.setBounds (side.removeFromTop (16));
            side.removeFromTop (osui::metrics::kGapGroup);
            picker_.setBounds (side.removeFromTop (296));
            side.removeFromTop (osui::metrics::kGapField);

            {
                auto shapeRow = side.removeFromTop (24);
                shape_.setBounds (shapeRow.removeFromLeft (110));
                shapeRow.removeFromLeft (osui::metrics::kGapGroup);
                lightSwatch_.setBounds (shapeRow.removeFromLeft (28).withSizeKeepingCentre (24, 20));
                shapeRow.removeFromLeft (osui::metrics::kGapRow);
                darkSwatch_.setBounds (shapeRow.removeFromLeft (28).withSizeKeepingCentre (24, 20));
                shapeRow.removeFromLeft (osui::metrics::kGapGroup);
                clear_.setBounds (shapeRow);
            }
            side.removeFromTop (osui::metrics::kGapRow);
            {
                // Same 110 as the shape combo above - the two are the only
                // two-word drop-downs in this column and line up on purpose.
                auto fontRow = side.removeFromTop (24);
                font_.setBounds (fontRow.removeFromLeft (110));
                fontRow.removeFromLeft (osui::metrics::kGapGroup);
                fontHint_.setBounds (fontRow);
            }
            for (auto* s : { &radius_, &shadow_, &depth_, &bias_ })
                s->setBounds (side.removeFromTop (24).reduced (0, 1));

            body.removeFromRight (osui::metrics::kGapSection);

            // the grid: three groups, each opening with a header row of its own
            cells_.clear();
            groups_[0] = groups_[1] = groups_[2] = {};

            const auto& items = skinSlotItems();
            const int cols  = 4;
            const int cellW = juce::jmax (60, body.getWidth() / cols);
            const int cellH = 30;
            const int headH = 22;

            int group = -1;
            int col   = 0;
            juce::Rectangle<int> row;
            for (const auto& it : items)
            {
                if (it.group != group)
                {
                    if (group >= 0) body.removeFromTop (6);
                    groups_[it.group] = body.removeFromTop (headH);
                    group = it.group;
                    col = 0;             // a new group always starts a new row
                }
                if (col == 0)
                    row = body.removeFromTop (cellH);

                cells_.push_back ({ row.getX() + col * cellW, row.getY(), cellW, cellH });
                if (++col >= cols)
                    col = 0;
            }
        }

    private:
        enum class Aux { none, light, dark };

        // --------------------------------------------------------------------
        //  Slots
        // --------------------------------------------------------------------
        void selectSlot (int slot)
        {
            if (slot < 0 || slot >= (int) skinSlotItems().size())
                return;

            sel_ = slot;
            pickingAux_ = Aux::none;
            picker_.setCurrentColour (selColour(), juce::dontSendNotification);
            updateSwatchLabels();
            repaint();
        }

        void pickAux (Aux which)
        {
            pickingAux_ = which;
            picker_.setCurrentColour (selColour(), juce::dontSendNotification);
            updateSwatchLabels();
            repaint();
        }

        void setRange (int id)
        {
            // 1 = whole window; 2.. = sections in the order sectionKeys() lists
            // them, which is the order the combo was filled from and the order
            // SectionId numbers them.
            range_ = id <= 1 ? ostheme::SectionId::none
                             : (ostheme::SectionId) (id - 1);
            syncShapeControls();
            selectSlot (sel_);
            refreshSkinColours();
        }

        juce::Colour selColour()
        {
            if (pickingAux_ == Aux::light) return targetStyle().neuLight;
            if (pickingAux_ == Aux::dark)  return targetStyle().neuDark;
            return ostheme::colourFor ((ostheme::ColorId) sel_);
        }

        void updateSwatchLabels()
        {
            const juce::String nm = pickingAux_ == Aux::light ? juce::String ("style.light")
                                  : pickingAux_ == Aux::dark  ? juce::String ("style.dark")
                                                              : skinSlotItems()[(std::size_t) sel_].name;
            const juce::String scope = range_ == ostheme::SectionId::none
                                           ? juce::String ("whole window")
                                           : "section: " + juce::String (ostheme::sectionKeyFor (range_));
            swatchName_.setText (nm + "   (" + scope + ")", juce::dontSendNotification);
            swatchHex_.setText (ostheme::hexOf (selColour()), juce::dontSendNotification);
        }

        // The one place a picked colour lands. A section writes into its
        // override array - where 0 means "inherit" - and the top level writes
        // the table itself. Nothing else in this file touches either, so
        // "which of the two did that click go to" has exactly one answer, and
        // the section path is the only one that can ever set the sentinel.
        void applyPickedColour()
        {
            const auto c = picker_.getCurrentColour();

            if (pickingAux_ != Aux::none)
            {
                auto& st = targetStyle();
                if (pickingAux_ == Aux::light) st.neuLight = c;
                else                           st.neuDark  = c;
            }
            else if (range_ == ostheme::SectionId::none)
            {
                ostheme::table()[(std::size_t) sel_] = c;
            }
            else
            {
                ostheme::sections()[(std::size_t) range_].colours[(std::size_t) sel_]
                    = (juce::uint32) c.getARGB();
            }

            if (onChanged != nullptr)
                onChanged();

            updateSwatchLabels();
            repaint();
        }

        void clearSelectedOverride()
        {
            if (range_ == ostheme::SectionId::none)
                return;

            // Back to *inheriting*, not to a copy of today's global value: 0 is
            // the format's own spelling for "not named here" (Theme.h
            // SectionOverride), and writing the global value instead would turn
            // a section into a snapshot that stops following the top level.
            ostheme::sections()[(std::size_t) range_].colours[(std::size_t) sel_] = 0;

            if (onChanged != nullptr)
                onChanged();

            picker_.setCurrentColour (selColour(), juce::dontSendNotification);
            updateSwatchLabels();
            refreshSkinColours();
        }

        // --------------------------------------------------------------------
        //  Style
        // --------------------------------------------------------------------
        //  `sections()[s].style` is a *resolved copy* seeded from the global
        //  one, so a section has to be handed the global shape the first time it
        //  is touched - a default-constructed StyleParams would say "flat,
        //  radius 5" and silently drop everything the skin's top level said.
        ostheme::StyleParams& targetStyle()
        {
            if (range_ == ostheme::SectionId::none)
                return ostheme::baseStyle();

            auto& ov = ostheme::sections()[(std::size_t) range_];
            if (! ov.hasStyle)
            {
                ov.style = ostheme::baseStyle();
                ov.hasStyle = true;
            }
            return ov.style;
        }

        void syncShapeControls()
        {
            const auto& st = targetStyle();
            shape_.setSelectedId (st.neu ? 2 : 1, juce::dontSendNotification);
            radius_.setValue (st.radius,    juce::dontSendNotification);
            shadow_.setValue (st.shadow,    juce::dontSendNotification);
            depth_.setValue  (st.depth,     juce::dontSendNotification);
            bias_.setValue   (st.lightBias, juce::dontSendNotification);

            // Read from the *global* style, not from targetStyle(): a section's
            // copy carries a font it never chose (it was seeded from the global
            // one), and showing that as the section's answer would suggest a
            // per-section font exists.
            const auto idx = osui::uifont::indexOf (ostheme::baseStyle().font);
            font_.setSelectedItemIndex ((int) idx, juce::dontSendNotification);
            font_.setEnabled (range_ == ostheme::SectionId::none);
            fontHint_.setVisible (range_ == ostheme::SectionId::none);
        }

        void writeStyle()
        {
            auto& st = targetStyle();
            st.neu       = shape_.getSelectedId() == 2;
            st.radius    = (float) radius_.getValue();
            st.shadow    = (float) shadow_.getValue();
            st.depth     = (float) depth_.getValue();
            st.lightBias = (float) bias_.getValue();

            if (onChanged != nullptr)
                onChanged();
            repaint();
        }

        //  The font is written to the global style and nowhere else; the combo
        //  is disabled while a section is selected (syncShapeControls), so this
        //  cannot be reached with a range set. Deliberately no onChanged(): the
        //  tree walk that hook triggers repaints every component with the new
        //  colours, but the family the *strings* use is settled when each
        //  Label was constructed - repainting now would show a window in two
        //  families. The status line says what to do instead.
        void writeFont()
        {
            const auto idx = (std::size_t) juce::jmax (0, font_.getSelectedItemIndex());
            const auto& fam = osui::uifont::families()
                                  [juce::jmin (idx, osui::uifont::families().size() - 1)];

            ostheme::baseStyle().font = fam.id;

            status_.setText ("font: " + juce::String (fam.label)
                                 + "  - saved with the skin, applied when you reopen this window",
                             juce::dontSendNotification);
        }

        // --------------------------------------------------------------------
        //  Files
        // --------------------------------------------------------------------
        juce::String currentName() const
        {
            // Canonical, so the designer offers to save the name the menu would
            // have ticked - a settings file spelling the stock table the old way
            // must not produce a "Default.erratheme" that nothing can load.
            return ostheme::canonicalSkinName (osui::UiSettings::get().themeName());
        }

        void save (bool asNew)
        {
            auto name = asNew ? name_.getText().trim() : currentName();

            if (ostheme::canonicalSkinName (name) == ostheme::kStockSkinName)
            {
                // Writing over the stock table's name would produce a file the
                // loader never reads - `applyByName` answers that name from the
                // table and never opens one - so the name is asked for rather
                // than invented. A skin with no name is a skin nobody can pick
                // again.
                status_.setText ("give it a name first (SAVE AS)", juce::dontSendNotification);
                name_.grabKeyboardFocus();
                return;
            }

            name = juce::File::createLegalFileName (name);

            juce::String detail;
            const auto file = skinsDir_.getChildFile (ostheme::skinFileName (name));
            if (! ostheme::writeFile (file, name, {}, {}, detail))
            {
                status_.setText (detail, juce::dontSendNotification);
                return;
            }

            // The window is now wearing this file, so the loader's own name for
            // it moves with the save - otherwise REVERT and the SKIN menu would
            // still point at whatever was loaded before.
            osui::UiSettings::get().setThemeName (name);
            ostheme::loadedName_() = name;
            name_.setText ({}, juce::dontSendNotification);
            status_.setText ("saved " + file.getFileName() + "   (" + detail + ")",
                             juce::dontSendNotification);
        }

        void revert()
        {
            const auto r = ostheme::applyByName (currentName(), skinsDir_);
            // A failed revert must not look like a successful one: the loader
            // leaves the table on defaults either way, so the tree is walked
            // regardless - but the reason is what gets printed when there is one.
            status_.setText (r.ok ? ("reverted to " + r.name) : r.detail,
                             juce::dontSendNotification);

            syncShapeControls();
            picker_.setCurrentColour (selColour(), juce::dontSendNotification);
            updateSwatchLabels();

            if (onChanged != nullptr)
                onChanged();
            refreshSkinColours();
        }

        void revealFolder()
        {
            skinsDir_.createDirectory();
            skinsDir_.revealToUser();
            status_.setText ("opened " + skinsDir_.getFullPathName(), juce::dontSendNotification);
        }

        // --------------------------------------------------------------------
        //  Input
        // --------------------------------------------------------------------
        void mouseDown (const juce::MouseEvent& e) override
        {
            for (std::size_t i = 0; i < cells_.size(); ++i)
            {
                if (cells_[i].contains (e.getPosition()))
                {
                    selectSlot ((int) i);
                    return;
                }
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            int hit = -1;
            for (std::size_t i = 0; i < cells_.size(); ++i)
                if (cells_[i].contains (e.getPosition()))
                    hit = (int) i;

            if (hit != hover_)
            {
                hover_ = hit;
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hover_ != -1)
            {
                hover_ = -1;
                repaint();
            }
        }

        void changeListenerCallback (juce::ChangeBroadcaster*) override
        {
            applyPickedColour();
        }

        // --------------------------------------------------------------------
        //  Members
        // --------------------------------------------------------------------
        juce::File skinsDir_;
        juce::Rectangle<int> card_, selSwatch_;
        std::vector<juce::Rectangle<int>> cells_;
        juce::Rectangle<int> groups_[3];

        int  sel_   = 0;
        int  hover_ = -1;
        ostheme::SectionId range_ = ostheme::SectionId::none;
        Aux  pickingAux_ = Aux::none;

        juce::Label    title_    { "skintitle", "SKIN DESIGNER" };
        juce::Label    subtitle_ { "skinsub", "58 slots, live. Pick a slot, pick a colour, then SAVE." };
        juce::ComboBox rangeBox_;
        juce::ColourSelector picker_;
        juce::Label    swatchName_, swatchHex_;

        juce::ComboBox shape_;
        juce::ComboBox font_;
        juce::Label    fontHint_;
        juce::Slider   radius_, shadow_, depth_, bias_;
        ColourSwatch   lightSwatch_, darkSwatch_;
        juce::TextButton clear_ { "CLEAR" };

        juce::TextEditor name_;
        juce::TextButton save_ { "SAVE" }, saveAs_ { "SAVE AS" }, revert_ { "REVERT" },
                         folder_ { "OPEN FOLDER" }, close_ { "CLOSE" };
        juce::Label    status_;
    };
}
