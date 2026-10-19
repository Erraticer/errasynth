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
//  end of both - 59 slots as they actually are, a colour picker wired to the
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
// ----------------------------------------------------------------------------
//  WHY IT IS THREE COLUMNS AND A STRIP (10-20)
//
//  The first version was a four-column grid of 59 swatches straight down the
//  card, with three group headers that were the *file's* grouping - palette,
//  editor, accents. That grouping is how the format is read, not how a colour
//  is looked for. Measured against a real edit ("make the dock darker"), the
//  grid forced a scan of 59 cells, it drew each accent pair as two cells eight
//  positions apart, and it had no preview at all: the only way to see a change
//  was to close the designer and look at the window.
//
//  So the middle column is grouped by *what the colour is for*:
//
//    the five views   palette by role (surface / field / text / line / rotary /
//                     verdict / key), accents by module (17 pairs, together),
//                     sections, shape, and one flat "all 59" view kept for
//                     consistency checks - everything at once is the one thing
//                     a card layout is bad at.
//    the inspector    one slot, large, with what it is used by and the three
//                     verbs a colour needs (copy, paste, back to factory).
//    the strip        a live snapshot of the editor, clickable - click the
//                     thing whose colour you want - and an A/B line against
//                     the state the designer was opened in.
//
//  The snapshot is `createComponentSnapshot` of the editor's body, taken with
//  this overlay hidden. That is not a drawing of the interface, it is the
//  interface, which matters: a hand-drawn diagram would be a second answer to
//  "what does this colour look like" and would be wrong the first time a page
//  changed. The overlay is hidden for the duration of one synchronous call, so
//  the snapshot never sees itself and the screen never shows the gap.
//
//  Clicking the snapshot works because the tree already knows which slot each
//  widget wears: `skinColour` records `erraSkin.<colourId>` on every component
//  it dresses (Theme.h). Walk the body, keep the ones with that property, and
//  the snapshot becomes a map - no hand-maintained table of "which rectangle is
//  cardBg", and it grows by itself as the editor is built.
//
//  The skin folder is passed in rather than looked up here. It belongs to the
//  processor (the same Documents/ErraSynth tree that holds Presets), and a
//  designer that recomputed the path would be a second answer to a question
//  that already has one - the same reasoning `ostheme::applyByName` records.
// ============================================================================
namespace osui
{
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

    // Short name of a slot, for a card, a chip and the change list.
    inline juce::String skinSlotName (int slot)
    {
        const auto& items = skinSlotItems();
        return (slot >= 0 && slot < (int) items.size()) ? items[(std::size_t) slot].name
                                                        : juce::String();
    }

    // Kept because the file-level grouping is still the thing a skin *document*
    // is organised by, and SKIN_FORMAT.md points at these names.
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
                         private juce::ChangeListener,
                         private juce::Timer
    {
    public:
        // ---- what the middle column is showing ------------------------------
        //  Ordered as the rail lists them, because the rail is generated from
        //  this enum and a second list would be one more thing to keep in step.
        enum class View { palette, accents, sections, shape, all, count };

        // A colour that a human picks, as a control.
        //
        // Not a juce::TextButton: a button's face is drawn by the LookAndFeel,
        // and the style this editor is being designed *in* may be the flat one
        // (no faces), the neu one (shaded plates) or whatever the author is
        // mid-way through inventing. A swatch has to show one colour, exactly,
        // regardless - so it paints itself and nothing else touches it.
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

    private:
        //  What the picker is pointed at. Declared here rather than with the
        //  members because it is a parameter type (pickAux), and a nested type
        //  has to be complete before the first declaration that uses it.
        enum class Aux { none, light, dark };

        //  A thin layer that paints *over* two TextButtons. The segment has to
        //  show which half is live, and a TextButton's own two faces are the
        //  LookAndFeel's business - on the light skin the "on" face came out
        //  darker than the panel by accident, and on the dark one it was
        //  invisible. Drawing the mark here means it is one decision, in one
        //  place, in the skin's own accent, in every skin.
        struct Overlay : juce::Component
        {
            std::function<void (juce::Graphics&)> onPaint;

            Overlay() { setInterceptsMouseClicks (false, false); }

            void paint (juce::Graphics& g) override
            {
                if (onPaint != nullptr)
                    onPaint (g);
            }
        };

        // ---- one card in the gallery ----------------------------------------
        //  A card is a titled box holding 1..n slots. `slots` are indices into
        //  the flattened list, i.e. slot ids - not arbitrary numbers - because
        //  every consumer (paint, click, override mark) wants the id.
        struct Card
        {
            juce::String title;
            juce::String note;
            std::vector<int> slots;
            juce::Rectangle<int> bounds, head, body;
        };

        // A clickable cell: a chip inside a card, a flat cell in the "all"
        // view, or a row in the sections list. One vector, one hit test.
        struct Cell
        {
            juce::Rectangle<int> r;
            int slot = -1;      // -1 for a section row
            int section = 0;    // SectionId as int, 0 = the whole-window row
        };

        // One row of the change list in the bottom strip.
        struct Change
        {
            int slot = 0;
            int section = 0;
            juce::Colour was, now;
        };

        // ---- the snapshot, as a map ----------------------------------------
        //  One per component that was dressed through skinColour, in the body's
        //  own coordinates. `area` is kept so a hit can prefer the innermost
        //  thing under the cursor: a page, a card and a label can all contain
        //  the same point, and the label is the one the user pointed at.
        struct Hot
        {
            juce::Rectangle<int> r;
            int slot = 0;
            int area = 0;
        };

        // The state the A/B line divides. A whole copy rather than a diff: the
        // copy is 59 colours plus 15 sections, the diff would be a second
        // representation to keep correct, and SET A happens once a session.
        struct Baseline
        {
            std::array<juce::Colour, ostheme::kColorCount> table {};
            std::array<ostheme::SectionOverride, ostheme::kSectionCount> sections {};
            ostheme::StyleParams style;
        };

        // ---- the gallery ----------------------------------------------------
        //  Its own component because it scrolls: a viewport needs a content
        //  component to move, and the card rectangles have to be laid out
        //  against *its* width rather than the window's.
        class Gallery : public juce::Component
        {
        public:
            explicit Gallery (SkinDesigner& o) : owner_ (o) {}

            void paint (juce::Graphics& g) override { owner_.paintGallery (g, *this); }

            void mouseDown (const juce::MouseEvent& e) override
            {
                owner_.galleryClicked (e.getPosition());
            }

            void mouseMove (const juce::MouseEvent& e) override
            {
                owner_.galleryHovered (e.getPosition());
            }

            void mouseExit (const juce::MouseEvent&) override
            {
                owner_.galleryHovered ({ -1000, -1000 });
            }

        private:
            SkinDesigner& owner_;
        };

    public:
        explicit SkinDesigner (juce::File skinsDir)
            : skinsDir_ (std::move (skinsDir)),
              gallery_ (*this),
              //  `showColourspace` is on: without it the picker is a hex label
              //  over four sliders and a dead half-panel, which is what the
              //  first screenshot of this inspector showed - the one control
              //  the whole screen exists for was the one it did not have. The
              //  field and the hue strip fit because the picker is given the
              //  inspector's whole remaining height, and a picker that is too
              //  short degrades by dropping the field rather than by clipping
              //  the sliders.
              picker_ (juce::ColourSelector::showAlphaChannel
                     | juce::ColourSelector::showColourAtTop
                     | juce::ColourSelector::showColourspace
                     | juce::ColourSelector::showSliders)
        {
            viewport_.setViewedComponent (&gallery_, false);
            viewport_.setScrollBarsShown (true, false);
            viewport_.setScrollBarThickness (8);
            addAndMakeVisible (viewport_);

            // ---- inspector ---------------------------------------------------
            picker_.addChangeListener (this);
            addAndMakeVisible (picker_);

            //  The scope segment. It is two buttons and not a combo because it
            //  has exactly two states and one of them is a mode you are *in* -
            //  a mode hidden in a drop-down that says "Whole window" is
            //  indistinguishable from a drop-down that says nothing.
            scopeAll_.setButtonText ("WHOLE");
            scopeSec_.setButtonText ("SECTION");
            scopeAll_.setConnectedEdges (juce::Button::ConnectedOnRight);
            scopeSec_.setConnectedEdges (juce::Button::ConnectedOnLeft);
            scopeAll_.onClick = [this] { setRange (ostheme::SectionId::none); };
            scopeSec_.onClick = [this] { setRange ((ostheme::SectionId) lastSection_); };
            scopeAll_.setClickingTogglesState (true);
            scopeSec_.setClickingTogglesState (true);
            scopeAll_.setRadioGroupId (0x5c1);
            scopeSec_.setRadioGroupId (0x5c1);
            scopeAll_.setTooltip ("every value in the window follows this slot");
            scopeSec_.setTooltip ("only the chosen region overrides it; the rest keeps the whole-window value");
            addAndMakeVisible (scopeAll_);
            addAndMakeVisible (scopeSec_);

            paste_.setEnabled (false);
            copy_.setButtonText ("COPY");
            paste_.setButtonText ("PASTE");
            reset_.setButtonText ("RESET");
            copy_.setTooltip ("remember this colour");
            paste_.setTooltip ("write the remembered colour here");
            reset_.setTooltip ("whole window: back to the factory value.  section: back to inheriting");
            copy_.onClick  = [this] { copyCurrent(); };
            paste_.onClick = [this] { pasteIntoCurrent(); };
            reset_.onClick = [this] { resetCurrent(); };
            for (auto* b : { &copy_, &paste_, &reset_ })
                addAndMakeVisible (*b);

            // ---- shape --------------------------------------------------------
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

            // ---- typeface ------------------------------------------------------
            //  The one control here that is *not* scoped by the range: a window
            //  is in one family or it is not, so there is no per-section font
            //  (Theme.h StyleParams::font). The combo is disabled under a section
            //  for that reason - a control that silently wrote the global value
            //  while the range said `section: dock` would be the one control in
            //  this window that lies about its own scope.
            //
            //  It also does not take effect the way a colour does. A Label caches
            //  its Font at setFont() time, so a family swapped under an open
            //  window would reach only what paint() draws - half the window in
            //  each face. Hence the hint beside it, and the same instruction the
            //  SKIN menu has always given.
            for (int i = 0; i < (int) osui::uifont::families().size(); ++i)
                font_.addItem (osui::uifont::families()[(std::size_t) i].label, i + 1);
            font_.setTooltip ("The family this window draws with. Reopen the window to see it.");
            font_.onChange = [this] { writeFont(); };
            addAndMakeVisible (font_);

            //  The selector is a JUCE component with its own colour ids, and its
            //  defaults come from the LookAndFeel's scheme - a dark slab inside a
            //  light inspector. Named here so it belongs to the panel it sits in.
            ostheme::skinColour (picker_, juce::ColourSelector::backgroundColourId, osui::kFieldBg);
            ostheme::skinColour (picker_, juce::ColourSelector::labelTextColourId, osui::kBodyText);

            fontHint_.setFont (osui::labelFont (9.0f));
            fontHint_.setJustificationType (juce::Justification::centredLeft);
            fontHint_.setText ("reopen to apply", juce::dontSendNotification);
            fontHint_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (fontHint_);

            //  Painted over the pair, added after them so it is on top.
            scopeMark_.onPaint = [this] (juce::Graphics& g)
            {
                const bool all = range_ == ostheme::SectionId::none;
                auto r = (all ? scopeAll_ : scopeSec_).getBounds()
                             .translated (-scopeMark_.getX(), -scopeMark_.getY())
                             .toFloat();
                const auto accent = (juce::Colour) osui::kAccentOsc.base;

                g.setColour (accent.withAlpha (0.10f));
                g.fillRoundedRectangle (r, 3.0f);
                g.setColour (accent);
                g.fillRoundedRectangle (r.withTrimmedTop (r.getHeight() - 2.0f), 1.0f);
            };
            addAndMakeVisible (scopeMark_);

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

            // ---- the strip ------------------------------------------------------
            //  A/B and SET A live here rather than in the inspector: they are
            //  about the *picture*, and the picture is this strip.
            abOnToggle_.setButtonText ("A/B");
            abOnToggle_.setClickingTogglesState (true);
            abOnToggle_.setToggleState (true, juce::dontSendNotification);
            abOnToggle_.setTooltip ("split the preview: left is how it was when you opened the designer");
            abOnToggle_.onClick = [this]
            {
                abOn_ = abOnToggle_.getToggleState();
                repaint (strip_);
            };
            addAndMakeVisible (abOnToggle_);

            setA_.setButtonText ("SET A");
            setA_.setTooltip ("take the current window as the left-hand side of the A/B split");
            setA_.onClick = [this]
            {
                takeBaseline();
                capturePreview (true);
                refreshChanges();
                status_.setText ("A re-taken from the window as it is now", juce::dontSendNotification);
                repaint();
            };
            addAndMakeVisible (setA_);

            // ---- footer ------------------------------------------------------
            //  The placeholder goes in refreshSkinColours, not here: the field
            //  wears a slot (below), so the text that sits on it has to move
            //  with that slot. Set once here, it would be the only string in
            //  this window still lit for the previous skin.
            name_.setMultiLine (false, false);
            name_.setFont (osui::labelFont (12.0f));
            addAndMakeVisible (name_);

            save_.setButtonText ("SAVE");
            saveAs_.setButtonText ("SAVE AS");
            revert_.setButtonText ("REVERT");
            folder_.setButtonText ("OPEN FOLDER");
            close_.setButtonText ("CLOSE");

            save_.onClick   = [this] { save (false); };
            saveAs_.onClick = [this] { save (true);  };
            revert_.onClick = [this] { revert();     };
            folder_.onClick = [this] { revealFolder(); };
            close_.onClick  = [this] { if (onClose != nullptr) onClose(); };
            for (auto* b : { &save_, &saveAs_, &revert_, &folder_, &close_ })
                addAndMakeVisible (*b);

            status_.setFont (osui::labelFont (10.0f));
            status_.setJustificationType (juce::Justification::centredLeft);
            status_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (status_);

            takeBaseline();
            setView (View::palette);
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
            stopTimer();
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

        //  The component whose snapshot is the preview. It is the editor's body
        //  and the editor hands it over, for the same reason onChanged walks
        //  from there: this class must not reach upwards for its parent - the
        //  parent is an implementation detail of where the overlay was put.
        std::function<juce::Component*()> previewRoot;

        // Called by the editor *after* it has shown this overlay. Re-baselines
        // A and takes the first snapshot: a picture taken while this thing was
        // hidden (i.e. in the constructor) would be a picture of a window that
        // had not been laid out yet.
        void onShown()
        {
            takeBaseline();
            refreshChanges();
            capturePreview (true);
            status_.setText ({}, juce::dontSendNotification);

            dumpTestRects();
            dumpTestState();

            //  The rects dump needs a peer to come out in client pixels, and
            //  the ERRA_SYNTH_SKIN_DESIGNER hook runs from the editor's
            //  constructor - before the editor has a window. Rather than dump
            //  once into the wrong space and never correct it, ask again a few
            //  times until the peer shows up.
            if (std::getenv ("ERRA_SYNTH_SKIN_DESIGNER_DEBUG") != nullptr
                && getPeer() == nullptr)
            {
                testDumps_ = 60;
                if (! isTimerRunning())
                    startTimer (kPreviewDelayMs);
            }

            //  ERRA_SYNTH_SKIN_DESIGNER_VIEW=accents lands on one of the five
            //  views. The same reason ERRA_SYNTH_SKIN_DESIGNER exists: a rail
            //  item is a control, and a control cannot be clicked from a test.
            if (const char* want = std::getenv ("ERRA_SYNTH_SKIN_DESIGNER_VIEW"))
            {
                const juce::String v (want);
                for (int i = 0; i < (int) View::count; ++i)
                    if (viewLabel ((View) i).startsWithIgnoreCase (v))
                        setView ((View) i);
            }
        }

        //  ERRA_SYNTH_SKIN_DESIGNER_DEBUG=1 writes every clickable rectangle to
        //  a JSON file in the temp directory, in this component's coordinates.
        //
        //  Why it exists: this window is 59 swatches, five rail items, two
        //  buttons that write to one of two layers, and a thumbnail whose click
        //  target is a tree walk - none of which can be reached by a shell
        //  script that only knows pixel coordinates. The alternative was a test
        //  that re-derived the layout arithmetic in Python, which is a second
        //  copy of the layout to keep correct. This is the layout telling the
        //  test where things are.
        //
        //  Off unless the variable is set, so a shipped build never writes it.
        void dumpTestRects()
        {
            if (std::getenv ("ERRA_SYNTH_SKIN_DESIGNER_DEBUG") == nullptr)
                return;

            //  Everything below is in *client pixels*, produced by the peer.
            //
            //  Three attempts got this wrong before landing here, and each one
            //  is a lesson worth keeping:
            //    - local rects plus "scale off the parent's transform" came
            //      back as 1.0 while the window drew at 1.5, because the UI
            //      scale sits on a different ancestor;
            //    - localPointToGlobal answers in JUCE's global space, which is
            //      not what ScreenToClient expects;
            //    - anchoring on getTopLevelComponent() was not stable - it
            //      returned the editor's body on one run and the window on the
            //      next, which quietly changed the mapping between runs.
            //  The peer is the one thing that knows how this component's
            //  pixels reach the OS client area, transforms and DPI included.
            auto raw = [] (const juce::Rectangle<int>& r)
            {
                return "[" + juce::String (r.getX()) + "," + juce::String (r.getY()) + ","
                           + juce::String (r.getWidth()) + "," + juce::String (r.getHeight()) + "]";
            };
            auto rect = [this, &raw] (const juce::Rectangle<int>& r)
            {
                const auto g = juce::Rectangle<int> (localPointToGlobal (r.getTopLeft()),
                                                     localPointToGlobal (r.getBottomRight()));
                auto* peer = getPeer();
                if (peer == nullptr)
                    return raw (g);

                //  globalToLocal is not the last step. JUCE's global space is
                //  the *logical* desktop, so it comes back 1060 wide while the
                //  window is 1593 physical pixels across - and a click aimed at
                //  the logical number lands two-thirds of the way to the
                //  target. The platform scale factor is the missing term, and
                //  the peer is the only thing that knows it.
                const auto s = (float) peer->getPlatformScaleFactor();
                const auto o = peer->getBounds().getPosition();
                const juce::Rectangle<int> local (g.getX() - o.x, g.getY() - o.y,
                                                  g.getWidth(), g.getHeight());
                return raw (juce::Rectangle<int>::leftTopRightBottom (
                                juce::roundToInt (local.getX() * s),
                                juce::roundToInt (local.getY() * s),
                                juce::roundToInt (local.getRight() * s),
                                juce::roundToInt (local.getBottom() * s)));
            };

            // cells_ live in the gallery, which lives in a viewport that scrolls;
            // the offset is what turns one coordinate system into the other.
            const auto galleryOrigin = viewport_.getPosition() + gallery_.getPosition();

            juce::String j;
            j << "{\n";

            //  Two reference rectangles, because "screen coordinates" is not
            //  one space. JUCE's global space and Win32's are related by a
            //  scale and an offset this app does not control (its own uiScale,
            //  the desktop DPI, where the window ended up), so the dump names a
            //  rectangle in JUCE's space and lets the test ask Windows for the
            //  same rectangle. Two measurements of one object solve the mapping
            //  exactly - including the case where the window was still moving
            //  when the dump ran, which is what the first attempt tripped on.
            j << "  \"selfLocal\": " << raw (getLocalBounds()) << ",\n";
            j << "  \"space\": " << (getPeer() != nullptr ? "\"client\"" : "\"global\"") << ",\n";
            if (auto* peer = getPeer())
            {
                j << "  \"peer\": " << raw (peer->getBounds()) << ",\n";
                j << "  \"peerScale\": " << juce::String (peer->getPlatformScaleFactor(), 4) << ",\n";
                j << "  \"desktopScale\": "
                  << juce::String (juce::Desktop::getInstance().getGlobalScaleFactor(), 4) << ",\n";
            }
            j << "  \"preview\": " << rect (previewArea_) << ",\n";
            //  The snapshot's own size, which is what the hit map is measured
            //  in. It is not derivable from the hit map: a child that hangs off
            //  the edge of the body makes the largest recorded rectangle wider
            //  than the picture, and a test that inferred the width from it
            //  would scale every click by the wrong ratio.
            j << "  \"image\": [" << kPreviewW << "," << kPreviewH << "],\n";
            j << "  \"scopeAll\": " << rect (scopeAll_.getBounds()) << ",\n";
            j << "  \"scopeSec\": " << rect (scopeSec_.getBounds()) << ",\n";
            j << "  \"copy\": " << rect (copy_.getBounds()) << ",\n";
            j << "  \"paste\": " << rect (paste_.getBounds()) << ",\n";
            j << "  \"reset\": " << rect (reset_.getBounds()) << ",\n";
            j << "  \"rail\": [";
            for (std::size_t i = 0; i < railItems_.size(); ++i)
                j << (i ? "," : "") << rect (railItems_[i].first);
            j << "],\n  \"cells\": [";
            for (std::size_t i = 0; i < cells_.size(); ++i)
            {
                j << (i ? "," : "") << "{\"r\":" << rect (cells_[i].r.translated (galleryOrigin.x, galleryOrigin.y))
                  << ",\"slot\":" << cells_[i].slot
                  << ",\"section\":" << cells_[i].section << "}";
            }
            j << "],\n  \"stripRows\": [";
            for (std::size_t i = 0; i < stripRows_.size(); ++i)
            {
                j << (i ? "," : "") << "{\"r\":" << rect (stripRows_[i].r)
                  << ",\"slot\":" << stripRows_[i].slot
                  << ",\"section\":" << stripRows_[i].section << "}";
            }
            //  The whole hit map, not a sample. It is ~800 rectangles of about
            //  thirty characters, and having all of them is what lets a test
            //  reproduce slotAtPreview's rule - innermost rectangle wins - and
            //  therefore assert an exact slot instead of "something changed".
            //  These stay in the *snapshot's* space on purpose: that is what
            //  slotAtPreview measures in, and the test applies the same ratio
            //  the paint path uses to put the picture on screen.
            j << "],\n  \"hot\": [";
            for (std::size_t i = 0; i < hot_.size(); ++i)
                j << (i ? "," : "") << "{\"r\":" << raw (hot_[i].r)
                  << ",\"slot\":" << hot_[i].slot << "}";
            j << "]\n}\n";

            juce::File (juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("skindesigner_rects.json")).replaceWithText (j);
        }

        //  The counterpart of dumpTestRects: what the state *is* after a click.
        //
        //  Rectangles alone would let a test prove it clicked something; they
        //  would not let it prove the click did what the label said. The two
        //  claims worth checking here are the ones a screenshot cannot settle:
        //  a colour picked under SECTION has to land in
        //  `sections()[s].colours[slot]` and *not* in `table()`, and RESET under
        //  a section has to write 0 (inherit) rather than the global value. So
        //  the dump carries both layers side by side, read straight out of
        //  ostheme after the mouse button came up.
        void dumpTestState()
        {
            if (std::getenv ("ERRA_SYNTH_SKIN_DESIGNER_DEBUG") == nullptr)
                return;

            const bool sect = range_ != ostheme::SectionId::none;
            const auto  raw  = sect ? ostheme::sections()[(std::size_t) range_]
                                          .colours[(std::size_t) sel_]
                                    : 0;

            juce::String j;
            j << "{\n";
            j << "  \"view\": \""        << viewLabel (view_) << "\",\n";
            j << "  \"scope\": \""       << (sect ? "section" : "whole") << "\",\n";
            j << "  \"section\": "       << (int) range_ << ",\n";
            j << "  \"sectionKey\": \""  << (sect ? juce::String (ostheme::sectionKeyFor (range_)) : juce::String()) << "\",\n";
            j << "  \"sel\": "           << sel_ << ",\n";
            j << "  \"selName\": \""     << skinSlotItems()[(std::size_t) sel_].name << "\",\n";
            //  valueOf is what the swatch and the picker are showing right now;
            //  tableHex and overrideA are the two places it could have come
            //  from, kept apart so the test can tell "changed the window" from
            //  "changed this section".
            j << "  \"valueHex\": \""    << hex6 (pickingAux_ == Aux::none ? valueOf (sel_) : selColour()) << "\",\n";
            j << "  \"tableHex\": \""    << hex6 (ostheme::table()[(std::size_t) sel_]) << "\",\n";
            j << "  \"factoryHex\": \""  << hex6 (ostheme::defaultTable()[(std::size_t) sel_]) << "\",\n";
            j << "  \"overrideA\": "     << (juce::int64) raw << ",\n";
            j << "  \"aux\": "           << (int) pickingAux_ << ",\n";
            j << "  \"clip\": "          << (hasClip_ ? ("\"" + hex6 (clip_) + "\"") : juce::String ("null")) << ",\n";
            j << "  \"status\": \""      << status_.getText().replace ("\"", "'") << "\",\n";
            j << "  \"overrides\": [";
            if (sect)
            {
                bool first = true;
                const auto& ov = ostheme::sections()[(std::size_t) range_];
                for (std::size_t i = 0; i < ov.colours.size(); ++i)
                {
                    if (ov.colours[i] == 0)
                        continue;
                    j << (first ? "" : ",") << "{\"slot\":" << (int) i
                      << ",\"argb\":" << (juce::int64) ov.colours[i] << "}";
                    first = false;
                }
            }
            j << "],\n  \"changes\": [";
            for (std::size_t i = 0; i < changes_.size(); ++i)
                j << (i ? "," : "") << "{\"slot\":" << changes_[i].slot
                  << ",\"section\":" << changes_[i].section
                  << ",\"was\":\"" << hex6 (changes_[i].was) << "\""
                  << ",\"now\":\"" << hex6 (changes_[i].now) << "\"}";
            j << "]\n}\n";

            //  Two files rather than one: the rects are written once when the
            //  overlay appears, the state on every edit, and a test that wants
            //  to know whether a click registered should not have to care that
            //  rewriting one of them would erase the other.
            juce::File (juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("skindesigner_state.json")).replaceWithText (j);
        }

        // ---- SkinAware ------------------------------------------------------
        //  Every colour in here is a named slot set through ostheme::skinColour,
        //  so the table walk already puts those faces back. This is the half the
        //  walk cannot do itself: the text drawn by paint(), the swatches, and
        //  the enabled state of the scope segment, which depends on the range.
        void refreshSkinColours() override
        {
            ostheme::skinColour (status_, juce::Label::textColourId, osui::kBodyText, 0.6f);

            //  The one field in here. It wears the same three slots Visualisers.h
            //  gives its TextEditor, because it is the same kind of control; what
            //  it must *not* do is inherit the LookAndFeel's own field colours,
            //  which is what it did first - and the result was a placeholder in
            //  kBodyText at 35% over a dark field, i.e. a name box nobody could
            //  read the instruction in. kOffText is the slot this project already
            //  uses for "text that is present but not the content", which is
            //  exactly what a placeholder is.
            ostheme::skinColour (name_, juce::TextEditor::backgroundColourId, osui::kFieldBg);
            ostheme::skinColour (name_, juce::TextEditor::textColourId,       osui::kBodyText);
            ostheme::skinColour (name_, juce::TextEditor::outlineColourId,    osui::kBorder);
            name_.setTextToShowWhenEmpty ("name for SAVE AS", (juce::Colour) osui::kOffText);

            for (auto* b : { &scopeAll_, &scopeSec_, &copy_, &paste_, &reset_,
                             &abOnToggle_, &setA_, &save_, &saveAs_, &revert_, &folder_ })
                ostheme::skinColour (*b, juce::TextButton::buttonColourId, osui::kWidgetBg);
            // CLOSE wears the heading face - the same computation PresetBar's
            // barButtonFace does, and the same reason: a button that is the way
            // out should not read like the buttons that are not.
            ostheme::skinColour (close_, juce::TextButton::buttonColourId, osui::kHeadingBg);
            for (auto* b : { &scopeAll_, &scopeSec_, &copy_, &paste_, &reset_,
                             &abOnToggle_, &setA_, &save_, &saveAs_, &revert_, &folder_, &close_ })
                ostheme::skinColour (*b, juce::TextButton::textColourOffId, osui::kHeadingText);

            //  A *toggled* button does not use buttonColourId - it uses the "on"
            //  face, which the LookAndFeel derives from the colour scheme. Left
            //  alone, the lit half of the scope segment turned into a dark slab
            //  on the light skin. Both halves of the pair are named here so the
            //  segment reads as one control in any skin.
            ostheme::skinColour (abOnToggle_, juce::TextButton::buttonOnColourId, osui::kHeadingBg);
            ostheme::skinColour (abOnToggle_, juce::TextButton::textColourOnId,   osui::kHeadingText);
            //  The scope pair keeps the same face on both halves on purpose: the
            //  overlay below is what says which one is live, and two different
            //  plates would be a second, weaker answer to the same question.
            for (auto* b : { &scopeAll_, &scopeSec_ })
            {
                ostheme::skinColour (*b, juce::TextButton::buttonOnColourId, osui::kWidgetBg);
                ostheme::skinColour (*b, juce::TextButton::textColourOnId,   osui::kHeadingText);
            }

            ostheme::skinColour (fontHint_, juce::Label::textColourId, osui::kOffText);

            for (auto* s : { &radius_, &shadow_, &depth_, &bias_ })
            {
                ostheme::skinColour (*s, juce::Slider::backgroundColourId,       osui::kFieldBgDeep);
                ostheme::skinColour (*s, juce::Slider::trackColourId,            osui::kAccentOsc.base);
                ostheme::skinColour (*s, juce::Slider::thumbColourId,            osui::kAccentOsc.base);
                ostheme::skinColour (*s, juce::Slider::textBoxBackgroundColourId, osui::kFieldBg);
                ostheme::skinColour (*s, juce::Slider::textBoxTextColourId,      osui::kBodyText);
                ostheme::skinColour (*s, juce::Slider::textBoxOutlineColourId,   osui::kBorder);
            }

            //  The segment is a *mode* indicator, so it shows the mode rather
            //  than being a pair of buttons that happen to be enabled: whichever
            //  layer the picker is writing to is lit.
            scopeAll_.setToggleState (range_ == ostheme::SectionId::none,
                                      juce::dontSendNotification);
            scopeSec_.setToggleState (range_ != ostheme::SectionId::none,
                                      juce::dontSendNotification);
            repaint();
        }

        // --------------------------------------------------------------------
        //  Geometry
        // --------------------------------------------------------------------
        void resized() override
        {
            card_ = getLocalBounds().reduced (osui::metrics::kPageEdgeX);
            auto inner = card_.reduced (12, 10);

            header_ = inner.removeFromTop (kHeaderH);
            inner.removeFromTop (6);

            footer_ = inner.removeFromBottom (kFooterH);
            inner.removeFromBottom (6);
            strip_ = inner.removeFromBottom (kStripH);
            inner.removeFromBottom (6);

            rail_ = inner.removeFromLeft (kRailW);
            inner.removeFromLeft (8);
            inspector_ = inner.removeFromRight (kInspectorW);
            inner.removeFromRight (8);
            middle_ = inner;

            auto midHead = middle_.removeFromTop (kMidHeaderH);
            midHead_ = midHead;
            middle_.removeFromTop (4);
            midBody_ = middle_;

            // ---- rail ---------------------------------------------------------
            //  Five rows, 34 each, from the top. Not a ListBox: a list box brings
            //  a scrollbar and a row height policy for five items that always fit.
            railItems_.clear();
            {
                auto r = rail_.reduced (0, 4);
                for (int i = 0; i < (int) View::count; ++i)
                    railItems_.push_back ({ r.removeFromTop (kRailRowH), i });
            }

            // ---- middle: gallery or shape -------------------------------------
            if (view_ == View::shape)
            {
                layoutShape (midBody_);
            }
            else
            {
                const int w = juce::jmax (120, midBody_.getWidth() - kScrollPad);
                layoutCards (w);
                gallery_.setSize (w, juce::jmax (contentH_, midBody_.getHeight()));
            }
            viewport_.setBounds (midBody_);
            viewport_.setVisible (view_ != View::shape);

            // ---- inspector -----------------------------------------------------
            //  Inset by 8, not by 0: the panel is painted edge to edge and the
            //  first version put its labels at the panel's own x, so "background"
            //  started one pixel off the card and read as "ackground".
            auto isp = inspector_.reduced (8, 8);
            bigSwatch_ = isp.removeFromTop (56);
            isp.removeFromTop (6);
            inspName_ = isp.removeFromTop (15);
            inspHex_  = isp.removeFromTop (13);
            isp.removeFromTop (6);
            auto scopeRow = isp.removeFromTop (22);
            scopeAll_.setBounds (scopeRow.removeFromLeft (scopeRow.getWidth() / 2));
            scopeSec_.setBounds (scopeRow);
            scopeMark_.setBounds (inspector_.getX() + 8, scopeAll_.getY() - 1,
                                  inspector_.getWidth() - 16, scopeAll_.getHeight() + 2);
            isp.removeFromTop (6);
            inspUses_ = isp.removeFromTop (28);
            isp.removeFromTop (6);
            auto verbs = isp.removeFromBottom (22);
            {
                const int w3 = (verbs.getWidth() - 12) / 3;
                copy_.setBounds (verbs.removeFromLeft (w3));
                verbs.removeFromLeft (6);
                paste_.setBounds (verbs.removeFromLeft (w3));
                verbs.removeFromLeft (6);
                reset_.setBounds (verbs);
            }
            isp.removeFromBottom (6);
            picker_.setBounds (isp);

            // ---- footer --------------------------------------------------------
            {
                auto f = footer_;
                close_.setBounds (f.removeFromRight (66));
                f.removeFromRight (6);
                folder_.setBounds (f.removeFromRight (96));
                f.removeFromRight (6);
                revert_.setBounds (f.removeFromRight (66));
                f.removeFromRight (6);
                saveAs_.setBounds (f.removeFromRight (76));
                f.removeFromRight (6);
                save_.setBounds (f.removeFromRight (56));
                f.removeFromRight (8);
                name_.setBounds (f.removeFromRight (juce::jmin (150, juce::jmax (0, f.getWidth()))));
                f.removeFromRight (8);
                status_.setBounds (f);
            }

            // ---- strip ---------------------------------------------------------
            {
                auto s = strip_;
                stripHead_ = s.removeFromTop (kStripHeadH);
                s.removeFromTop (4);
                stripBody_ = s;

                auto h = stripHead_;
                setA_.setBounds (h.removeFromRight (52));
                h.removeFromRight (4);
                abOnToggle_.setBounds (h.removeFromRight (44));
                h.removeFromRight (8);
                stripHeadText_ = h;

                //  The preview keeps the window's aspect. It is fitted to the
                //  *height* the strip has, because that is the scarce one: the
                //  strip is 1020 wide and 160 tall, and the window is 1060 by
                //  701 - so the height decides, and the change list gets the
                //  rest of the width.
                const float sc = juce::jmin ((float) stripBody_.getHeight() / (float) kPreviewH,
                                             (float) stripBody_.getWidth() / (float) kPreviewW);
                const int pw = juce::roundToInt ((float) kPreviewW * sc);
                const int ph = juce::roundToInt ((float) kPreviewH * sc);
                previewArea_ = stripBody_.withWidth (pw).withHeight (ph)
                                        .withY (stripBody_.getY() + (stripBody_.getHeight() - ph) / 2);
                stripList_ = stripBody_.withTrimmedLeft (pw + 12);
            }

            layoutStripRows();
        }

        // --------------------------------------------------------------------
        //  Painting
        // --------------------------------------------------------------------
        void paint (juce::Graphics& g) override
        {
            using juce::Colour;
            const auto page  = ostheme::colour (ostheme::ColorId::pageBg);
            const auto surf  = ostheme::colour (ostheme::ColorId::cardBg);
            const auto line  = ostheme::colour (ostheme::ColorId::border);
            const auto headT = ostheme::colour (ostheme::ColorId::headingText);
            const auto bodyT = ostheme::colour (ostheme::ColorId::bodyText);
            const auto offT  = ostheme::colour (ostheme::ColorId::offText);
            const auto accent = (Colour) osui::kAccentOsc.base;

            // The scrim, then the card. The editor stays visible around it on
            // purpose - a designer you cannot see the instrument behind is a
            // designer you cannot design against.
            g.fillAll (juce::Colours::black.withAlpha (0.62f));
            g.setColour (ostheme::colour (ostheme::ColorId::widgetBg));
            g.fillRoundedRectangle (card_.toFloat(), 6.0f);
            g.setColour (line.withAlpha (0.9f));
            g.drawRoundedRectangle (card_.toFloat(), 6.0f, 1.0f);

            paintHeader (g, headT, bodyT, offT, line, accent);

            // ---- rail ----------------------------------------------------------
            g.setColour (page.darker (0.25f));
            g.fillRoundedRectangle (rail_.toFloat(), 4.0f);
            for (const auto& it : railItems_)
                paintRailItem (g, it, headT, bodyT, offT, accent);

            // ---- middle header --------------------------------------------------
            {
                g.setFont (osui::valueFont (10.5f));
                g.setColour (headT);
                g.drawText (viewTitle(), midHead_, juce::Justification::centredLeft, false);

                g.setFont (osui::labelFont (9.5f));
                g.setColour (offT);
                g.drawText (viewNote(), midHead_.withTrimmedRight (4),
                            juce::Justification::centredRight, false);
                g.setColour (line.withAlpha (0.22f));
                g.drawHorizontalLine (midHead_.getBottom() + 1,
                                      (float) midHead_.getX(), (float) midHead_.getRight());
            }

            // ---- the middle surface ---------------------------------------------
            if (view_ != View::shape)
            {
                g.setColour (page);
                g.fillRoundedRectangle (midBody_.toFloat(), 4.0f);
            }
            else
            {
                paintShapeFrames (g, surf, line, headT, offT);
            }

            // ---- inspector --------------------------------------------------------
            g.setColour (page.darker (0.15f));
            g.fillRoundedRectangle (inspector_.toFloat(), 4.0f);
            paintInspector (g, line, headT, bodyT, offT, accent);

            // ---- strip ------------------------------------------------------------
            paintStrip (g, page, surf, line, headT, bodyT, offT, accent);
        }

    private:
        // --------------------------------------------------------------------
        //  Header
        // --------------------------------------------------------------------
        void paintHeader (juce::Graphics& g, juce::Colour headT, juce::Colour bodyT,
                          juce::Colour offT, juce::Colour line, juce::Colour accent)
        {
            auto h = header_;
            g.setFont (osui::valueFont (13.0f));
            g.setColour (headT);
            g.drawText ("SKIN DESIGNER", h.removeFromLeft (120),
                        juce::Justification::centredLeft, false);

            // The skin being edited, canonical - the same name the SKIN menu
            // ticks, so "which file am I about to overwrite" is answered here.
            auto nameArea = h.removeFromLeft (juce::jmax (0, h.getWidth() - 150));
            g.setFont (osui::labelFont (10.0f));
            g.setColour (bodyT.withAlpha (0.75f));
            g.drawText (ostheme::loadedName() + "   ·   " + juce::String ((int) ostheme::kColorCount)
                            + " slots   ·   " + (changes_.empty()
                                                   ? juce::String ("unmodified")
                                                   : juce::String ((int) changes_.size()) + " changed"),
                        nameArea, juce::Justification::centredLeft, false);

            // The scope badge. Always on screen, because a section write that
            // looks like a global write is the one mistake this format invites -
            // the value you are looking at is not the value you are changing
            // unless this badge says so.
            const bool sect = range_ != ostheme::SectionId::none;
            scopeBadge_ = header_.removeFromRight (146).withSizeKeepingCentre (146, 20);
            g.setColour (sect ? accent.withAlpha (0.18f) : line.withAlpha (0.10f));
            g.fillRoundedRectangle (scopeBadge_.toFloat(), 3.0f);
            g.setColour (sect ? accent.withAlpha (0.85f) : line.withAlpha (0.28f));
            g.drawRoundedRectangle (scopeBadge_.toFloat(), 3.0f, 1.0f);
            g.setFont (osui::labelFont (9.5f));
            g.setColour (sect ? accent : offT);
            g.drawText (sect ? ("EDITING  section: " + juce::String (ostheme::sectionKeyFor (range_)))
                             : juce::String ("EDITING  whole window"),
                        scopeBadge_, juce::Justification::centred, false);
        }

        void paintRailItem (juce::Graphics& g, const std::pair<juce::Rectangle<int>, int>& it,
                            juce::Colour headT, juce::Colour bodyT, juce::Colour offT,
                            juce::Colour accent)
        {
            const bool on = (View) it.second == view_;
            const bool hov = it.second == railHover_;
            auto r = it.first;

            if (on)
            {
                g.setColour (ostheme::colour (ostheme::ColorId::cardBg));
                g.fillRoundedRectangle (r.toFloat(), 3.0f);
                g.setColour (accent);
                g.fillRoundedRectangle (r.toFloat().withWidth (2.0f), 1.0f);
            }
            else if (hov)
            {
                g.setColour (headT.withAlpha (0.06f));
                g.fillRoundedRectangle (r.toFloat(), 3.0f);
            }

            auto t = r.reduced (10, 0);
            g.setFont (osui::labelFont (8.5f));
            g.setColour (on ? accent.withAlpha (0.9f) : offT.withAlpha (0.7f));
            g.drawText (juce::String (it.second + 1).paddedLeft ('0', 2),
                        t.removeFromLeft (16), juce::Justification::centredLeft, false);

            g.setFont (osui::valueFont (10.5f));
            g.setColour (on ? headT : bodyT.withAlpha (0.85f));
            g.drawText (viewLabel ((View) it.second), t, juce::Justification::centredLeft, false);

            // A dot when this view holds anything that differs from A. Without
            // it, "where did I change something" is answered only by opening
            // every view in turn.
            if (viewDirty ((View) it.second))
            {
                g.setColour (accent.withAlpha (0.9f));
                g.fillEllipse ((float) r.getRight() - 9.0f, (float) r.getCentreY() - 2.0f, 4.0f, 4.0f);
            }
        }

        void paintInspector (juce::Graphics& g, juce::Colour line, juce::Colour headT,
                             juce::Colour bodyT, juce::Colour offT, juce::Colour accent)
        {
            const auto c = selColour();
            const bool sect = range_ != ostheme::SectionId::none;
            const bool over = sect && pickingAux_ == Aux::none
                              && ostheme::sections()[(std::size_t) range_]
                                     .colours[(std::size_t) sel_] != 0;

            // The colour itself, large. A 56px block is enough to judge a
            // surface; the 20px the old grid allowed was not.
            g.setColour (c);
            g.fillRoundedRectangle (bigSwatch_.toFloat(), 4.0f);
            g.setColour (pickingAux_ != Aux::none ? accent : line.withAlpha (0.8f));
            g.drawRoundedRectangle (bigSwatch_.toFloat(), 4.0f,
                                    pickingAux_ != Aux::none ? 2.0f : 1.0f);

            // Where the value comes from, spelled out - "section" alone does not
            // tell you whether you are looking at an override or an inherited
            // value, and those two behave differently on the next SAVE.
            if (over)
            {
                g.setColour (accent);
                g.fillEllipse ((float) bigSwatch_.getRight() - 10.0f,
                               (float) bigSwatch_.getY() + 4.0f, 6.0f, 6.0f);
            }

            g.setFont (osui::valueFont (11.5f));
            g.setColour (headT);
            g.drawText (pickingAux_ == Aux::light ? juce::String ("style.light")
                      : pickingAux_ == Aux::dark  ? juce::String ("style.dark")
                                                  : skinSlotName (sel_),
                        inspName_, juce::Justification::centredLeft, false);

            g.setFont (osui::labelFont (10.0f));
            g.setColour (bodyT.withAlpha (0.75f));
            juce::String hex = ostheme::hexOf (c);
            if (over)                     hex << "   section";
            else if (sect)                hex << "   inherited";
            g.drawText (hex, inspHex_, juce::Justification::centredLeft, false);

            // "Used by N components" - the answer to "does this slot matter",
            // which the old grid could not give at all. It is *direct* bindings
            // only: widgets dressed by the LookAndFeel carry no property, so the
            // number is a floor and says "components", not "places".
            {
                auto u = inspUses_;
                g.setFont (osui::labelFont (9.0f));
                const int n = pickingAux_ == Aux::none ? useCount (sel_) : -1;
                if (n < 0)
                {
                    g.setColour (offT);
                    g.drawText ("a style colour, not a slot", u, juce::Justification::topLeft, false);
                }
                else if (hot_.empty())
                {
                    g.setColour (offT);
                    g.drawText ("no preview yet - nothing to count", u,
                                juce::Justification::topLeft, false);
                }
                else if (n == 0)
                {
                    // Not a warning: `hand` and a few others are read only by
                    // paint code that never calls skinColour. But it is worth
                    // seeing, because the other reading of 0 is "this slot is
                    // dead", and that is worth knowing before shipping a skin.
                    g.setColour (osui::kMinor.withAlpha (0.85f));
                    g.drawText ("no component binds it directly", u, juce::Justification::topLeft, false);
                }
                else
                {
                    g.setColour (offT);
                    g.drawText (juce::String (n) + (n == 1 ? " component binds it directly"
                                                           : " components bind it directly"),
                                u, juce::Justification::topLeft, false);
                }
                g.setColour (offT.withAlpha (0.7f));
                g.drawText (sect ? "writes this section only" : "writes the whole window",
                            u.withTrimmedTop (13), juce::Justification::topLeft, false);
            }
        }

        void paintShapeFrames (juce::Graphics& g, juce::Colour surf, juce::Colour line,
                               juce::Colour headT, juce::Colour offT)
        {
            for (const auto& c : shapeCards_)
            {
                g.setColour (ostheme::colour (ostheme::ColorId::pageBg));
                g.fillRoundedRectangle (c.bounds.toFloat(), 4.0f);
                g.setColour (surf.withAlpha (0.55f));
                g.fillRoundedRectangle (c.body.toFloat(), 3.0f);
                g.setColour (line.withAlpha (0.22f));
                g.drawRoundedRectangle (c.bounds.toFloat(), 4.0f, 1.0f);

                g.setFont (osui::valueFont (10.0f));
                g.setColour (headT);
                g.drawText (c.title, c.head, juce::Justification::centredLeft, false);
                g.setFont (osui::labelFont (9.0f));
                g.setColour (offT);
                g.drawText (c.note, c.head, juce::Justification::centredRight, false);
            }

            // The two swatches get their names from here: they are 28px squares
            // and a label under each would not fit, so the name sits beside.
            g.setFont (osui::labelFont (9.0f));
            g.setColour (offT);
            for (const auto& l : shapeLabels_)
            {
                g.drawText (l.first, l.second, juce::Justification::centredLeft, false);
            }
        }

        void paintStrip (juce::Graphics& g, juce::Colour page, juce::Colour surf,
                         juce::Colour line, juce::Colour headT, juce::Colour bodyT,
                         juce::Colour offT, juce::Colour accent)
        {
            g.setColour (page.darker (0.15f));
            g.fillRoundedRectangle (strip_.toFloat(), 4.0f);

            g.setFont (osui::valueFont (10.0f));
            g.setColour (headT);
            g.drawText ("PREVIEW", stripHeadText_, juce::Justification::centredLeft, false);
            g.setFont (osui::labelFont (9.0f));
            g.setColour (offT);
            g.drawText (preview_.isValid()
                            ? ("click it to pick the colour of what you clicked   ·   "
                               + juce::String (hot_.size()) + " bound components")
                            : juce::String ("no preview yet"),
                        stripHeadText_.withTrimmedLeft (62),
                        juce::Justification::centredLeft, false);

            // ---- the picture ---------------------------------------------------
            if (preview_.isValid() && ! previewArea_.isEmpty())
            {
                juce::Graphics::ScopedSaveState save (g);
                g.reduceClipRegion (previewArea_);

                // The split: right of the line is now, left of it is how the
                // window was when the designer opened. Drawn by painting "now"
                // first and then the left slice of "then" over it, which is the
                // cheaper direction - the common case is looking at B.
                g.drawImage (preview_,
                             previewArea_.toFloat(),
                             juce::RectanglePlacement::stretchToFit);

                if (abOn_ && before_.isValid() && before_.getWidth() == preview_.getWidth())
                {
                    const int splitX = previewArea_.getX()
                                       + juce::roundToInt ((float) previewArea_.getWidth() * abX_);
                    if (splitX > previewArea_.getX())
                    {
                        juce::Graphics::ScopedSaveState clip (g);
                        g.reduceClipRegion (juce::Rectangle<int> (previewArea_.getX(),
                                                                  previewArea_.getY(),
                                                                  splitX - previewArea_.getX(),
                                                                  previewArea_.getHeight()));
                        g.drawImage (before_,
                                     previewArea_.toFloat(),
                                     juce::RectanglePlacement::stretchToFit);
                    }

                    g.setColour (accent);
                    g.drawVerticalLine (splitX, (float) previewArea_.getY(),
                                        (float) previewArea_.getBottom());
                    g.setColour (accent);
                    g.fillEllipse ((float) splitX - 5.0f,
                                   (float) previewArea_.getCentreY() - 9.0f, 10.0f, 18.0f);

                    g.setFont (osui::labelFont (8.0f));
                    g.setColour (page);
                    g.drawText ("A", splitX - 5, previewArea_.getCentreY() - 4, 10, 8,
                                juce::Justification::centred, false);
                }

                g.setColour (line.withAlpha (0.5f));
                g.drawRoundedRectangle (previewArea_.toFloat().reduced (0.5f), 2.0f, 1.0f);

                // What the cursor is over, in the picture's own terms.
                if (previewHover_ >= 0)
                {
                    for (const auto& h : hot_)
                    {
                        if (h.slot != previewHover_)
                            continue;
                        const float s = (float) previewArea_.getWidth() / (float) kPreviewW;
                        g.setColour (accent.withAlpha (0.9f));
                        g.drawRect (previewArea_.getX() + juce::roundToInt ((float) h.r.getX() * s),
                                    previewArea_.getY() + juce::roundToInt ((float) h.r.getY() * s),
                                    juce::roundToInt ((float) h.r.getWidth() * s),
                                    juce::roundToInt ((float) h.r.getHeight()  * s), 1);
                    }
                }
            }
            else
            {
                g.setColour (ostheme::colour (ostheme::ColorId::fieldBgDeep));
                g.fillRoundedRectangle (previewArea_.toFloat(), 3.0f);
                g.setColour (offT);
                g.setFont (osui::labelFont (9.0f));
                g.drawText ("snapshot pending", previewArea_, juce::Justification::centred, false);
            }

            // ---- the change list ------------------------------------------------
            //  "What have I changed" is the question a designer is asked
            //  second-most after "what colour is that", and the one thing a wall
            //  of swatches cannot answer: every cell looks equally untouched.
            auto list = stripList_;
            if (list.isEmpty())
                return;

            if (changes_.empty())
            {
                g.setFont (osui::labelFont (9.5f));
                g.setColour (offT);
                g.drawFittedText ("nothing changed yet - pick a colour on the right",
                                  list, juce::Justification::centredLeft, 1);
                return;
            }

            g.setFont (osui::labelFont (8.5f));
            g.setColour (offT.withAlpha (0.8f));
            g.drawText (juce::String ((int) changes_.size()) + " CHANGED   (click one to select it)",
                        list.removeFromTop (11), juce::Justification::centredLeft, false);

            //  The rows were laid out when the list was rebuilt, not here: a
            //  hit test that depends on a paint having happened is a hit test
            //  that fails on the first click after a resize.
            for (const auto& row : stripRows_)
            {
                auto r = row.r;
                auto chip = r.removeFromLeft (11).withSizeKeepingCentre (9, 9);
                // The *new* value: a change list is read to find the one you just
                // made, not the one you left.
                g.setColour (row.now);
                g.fillRoundedRectangle (chip.toFloat(), 2.0f);
                g.setColour (line.withAlpha (0.5f));
                g.drawRoundedRectangle (chip.toFloat(), 2.0f, 1.0f);

                g.setFont (osui::labelFont (9.0f));
                g.setColour (bodyT.withAlpha (0.85f));
                const juce::String nm = (row.section > 0
                                             ? juce::String (ostheme::sectionKeyFor ((ostheme::SectionId) row.section)) + ":"
                                             : juce::String())
                                        + skinSlotName (row.slot);
                g.drawText (nm, r.withTrimmedLeft (4), juce::Justification::centredLeft, false);
            }

            const int shown = (int) stripRows_.size();
            if ((int) changes_.size() > shown)
            {
                g.setFont (osui::labelFont (9.0f));
                g.setColour (offT);
                g.drawText ("+" + juce::String ((int) changes_.size() - shown) + " more",
                            list, juce::Justification::bottomLeft, false);
            }
        }

        // --------------------------------------------------------------------
        //  The gallery: cards of chips
        // --------------------------------------------------------------------
        void paintGallery (juce::Graphics& g, juce::Component&)
        {
            using juce::Colour;
            const auto line  = ostheme::colour (ostheme::ColorId::border);
            const auto headT = ostheme::colour (ostheme::ColorId::headingText);
            const auto offT  = ostheme::colour (ostheme::ColorId::offText);
            const auto accent = (Colour) osui::kAccentOsc.base;

            // cards
            for (const auto& c : cards_)
            {
                bool anyChanged = false, anyOverride = false;
                for (int s : c.slots)
                {
                    anyChanged  = anyChanged  || isChangedFromBaseline (s);
                    anyOverride = anyOverride || isOverridden (s);
                }

                g.setColour (ostheme::colour (ostheme::ColorId::cardBg));
                g.fillRoundedRectangle (c.bounds.toFloat(), 4.0f);
                g.setColour (line.withAlpha (anyOverride ? 0.45f : 0.18f));
                g.drawRoundedRectangle (c.bounds.toFloat(), 4.0f, 1.0f);

                g.setFont (osui::valueFont (10.0f));
                g.setColour (headT);
                auto head = c.head;
                const int titleW = juce::roundToInt (g.getCurrentFont()
                                                        .getStringWidthFloat (c.title)) + 10;
                g.drawText (c.title, head.removeFromLeft (juce::jmin (head.getWidth(), titleW)),
                            juce::Justification::centredLeft, false);

                //  The note is the *second* line of information on a card, so it
                //  is the one that yields: a card narrow enough that "page / on
                //  top" would be cut in half shows no note at all rather than a
                //  fragment that reads as a typo.
                head.removeFromLeft (6);
                if (head.getWidth() >= 56)
                {
                    g.setFont (osui::labelFont (8.5f));
                    g.setColour (offT.withAlpha (0.8f));
                    g.drawFittedText (c.note, head, juce::Justification::centredRight, 1, 0.8f);
                }

                if (anyChanged)
                {
                    g.setColour (accent.withAlpha (0.85f));
                    g.fillEllipse ((float) c.bounds.getRight() - 9.0f,
                                   (float) c.bounds.getY() + 5.0f, 4.0f, 4.0f);
                }
            }

            // chips - one loop for every view, because a chip is a chip whether
            // it sits in a role card, an accent card or the flat "all 59" grid.
            // Not for `sections`: those cells are rows, they carry no slot, and
            // a chip would have to invent one.
            if (view_ != View::sections)
                for (std::size_t i = 0; i < cells_.size(); ++i)
                    paintChip (g, cells_[i], (int) i == hoverCell_, accent, line, headT, offT);

            // section rows are not chips: a bar says "how much of it you have
            // touched" and a chip has nowhere to put one.
            if (view_ == View::sections)
                paintSectionRows (g, line, headT, bodyT_of(), offT, accent);
        }

        juce::Colour bodyT_of() const { return ostheme::colour (ostheme::ColorId::bodyText); }

        void paintChip (juce::Graphics& g, const Cell& cell, bool hov,
                        juce::Colour accent, juce::Colour line,
                        juce::Colour headT, juce::Colour offT)
        {
            auto r = cell.r;
            const int slot = cell.slot;
            const bool sel  = slot == sel_;
            const bool over = isOverridden (slot);
            const bool chg  = isChangedFromBaseline (slot);
            const auto c    = valueOf (slot);

            if (hov || sel)
            {
                g.setColour (sel ? accent.withAlpha (0.22f) : headT.withAlpha (0.06f));
                g.fillRoundedRectangle (r.reduced (1).toFloat(), 3.0f);
            }
            if (sel)
            {
                g.setColour (accent);
                g.drawRoundedRectangle (r.reduced (1).toFloat(), 3.0f, 1.4f);
            }

            auto box = r.reduced (3);
            auto sw  = box.removeFromTop (juce::jmax (14, box.getHeight() - 20)).reduced (0, 1);
            g.setColour (c);
            g.fillRoundedRectangle (sw.toFloat(), 2.0f);
            g.setColour (line.withAlpha (0.55f));
            g.drawRoundedRectangle (sw.toFloat(), 2.0f, 1.0f);

            // An override is a *different* thing from an inherited value and has
            // to read as one at a glance. The mark is a shape, not a coloured
            // border, because this skin language has no borders to borrow
            // (Theme.h D2). A change from A is a second, weaker mark.
            if (over)
            {
                g.setColour (accent);
                g.fillEllipse ((float) sw.getRight() - 6.0f, (float) sw.getY() + 1.0f, 5.0f, 5.0f);
            }
            else if (chg)
            {
                g.setColour (accent.withAlpha (0.55f));
                g.fillEllipse ((float) sw.getRight() - 5.0f, (float) sw.getY() + 2.0f, 3.5f, 3.5f);
            }

            auto nameRow = box.removeFromTop (10);
            g.setFont (osui::labelFont (8.5f));
            g.setColour (sel ? headT : bodyT_of());
            g.drawFittedText (skinSlotName (slot), nameRow, juce::Justification::centred, 1, 0.82f);

            g.setFont (osui::labelFont (7.5f));
            g.setColour (offT.withAlpha (0.8f));
            g.drawFittedText (hex6 (c), box, juce::Justification::centred, 1, 0.82f);
        }

        void paintSectionRows (juce::Graphics& g, juce::Colour line, juce::Colour headT,
                               juce::Colour bodyT, juce::Colour offT, juce::Colour accent)
        {
            for (std::size_t i = 0; i < cells_.size(); ++i)
            {
                const auto& cell = cells_[i];
                auto r = cell.r;
                const bool isAll = cell.section == 0;
                const bool on = isAll ? range_ == ostheme::SectionId::none
                                      : (ostheme::SectionId) cell.section == range_;
                const bool hov = (int) i == hoverCell_;

                if (on)
                {
                    g.setColour (accent.withAlpha (0.16f));
                    g.fillRoundedRectangle (r.toFloat(), 3.0f);
                    g.setColour (accent);
                    g.drawRoundedRectangle (r.toFloat(), 3.0f, 1.2f);
                }
                else if (hov)
                {
                    g.setColour (headT.withAlpha (0.06f));
                    g.fillRoundedRectangle (r.toFloat(), 3.0f);
                }

                auto t = r.reduced (8, 0);
                g.setFont (osui::valueFont (10.0f));
                g.setColour (on ? headT : bodyT.withAlpha (0.9f));
                g.drawText (isAll ? juce::String ("whole window")
                                  : juce::String (ostheme::sectionKeyFor ((ostheme::SectionId) cell.section)),
                            t.removeFromLeft (128), juce::Justification::centredLeft, false);

                // How much of this region is overridden, as a bar and a count.
                // The count is the one number that tells "customised" from
                // "untouched" - the format stores 0 for "inherits", so there is
                // no other way to see it.
                int n = 0;
                if (! isAll)
                {
                    const auto& ov = ostheme::sections()[(std::size_t) cell.section];
                    for (std::size_t k = 0; k < ostheme::kColorCount; ++k)
                        if (ov.colours[k] != 0)
                            ++n;
                }

                auto right = t.removeFromRight (96);
                g.setFont (osui::labelFont (9.0f));
                g.setColour (n > 0 ? accent.withAlpha (0.9f) : offT.withAlpha (0.7f));
                g.drawText (isAll ? juce::String ("the fallback")
                                  : juce::String (n) + " / " + juce::String ((int) ostheme::kColorCount),
                            right, juce::Justification::centredRight, false);

                if (! isAll)
                {
                    auto bar = t.reduced (6, 0);
                    const float h = 4.0f;
                    const float y = (float) bar.getCentreY() - h / 2.0f;
                    g.setColour (line.withAlpha (0.15f));
                    g.fillRoundedRectangle ((float) bar.getX(), y, (float) bar.getWidth(), h, h / 2.0f);
                    if (n > 0)
                    {
                        const float w = (float) bar.getWidth() * (float) n / (float) ostheme::kColorCount;
                        g.setColour (accent.withAlpha (0.75f));
                        g.fillRoundedRectangle ((float) bar.getX(), y, juce::jmax (3.0f, w), h, h / 2.0f);
                    }
                }
            }
        }

        // --------------------------------------------------------------------
        //  Layout: cards
        // --------------------------------------------------------------------
        void layoutCards (int w)
        {
            cards_.clear();
            cells_.clear();

            if (view_ == View::sections)
            {
                int y = 0;
                for (int s = 0; s <= (int) ostheme::kSectionCount - 1; ++s)
                {
                    cells_.push_back ({ juce::Rectangle<int> (2, y, w - 4, kSectionRowH), -1, s });
                    y += kSectionRowH + 2;
                }
                contentH_ = y + 4;
                return;
            }

            if (view_ == View::all)
            {
                // One flat grid, deliberately no grouping: this view exists for
                // the one job a card layout is bad at - checking that 59 colours
                // read as a family. 6 across at 628 wide is a 96px chip, close to
                // the size that shows a colour truthfully.
                const int cols = 6;
                const int gap  = 4;
                const int cw   = (w - gap * (cols - 1) - 8) / cols;
                const int ch   = 52;
                int i = 0;
                for (const auto& it : skinSlotItems())
                {
                    const int cx = i % cols, cy = i / cols;
                    cells_.push_back ({ juce::Rectangle<int> (4 + cx * (cw + gap),
                                                             4 + cy * (ch + gap), cw, ch),
                                        it.slot, 0 });
                    ++i;
                }
                contentH_ = 4 + ((i + cols - 1) / cols) * (ch + gap) + 4;
                return;
            }

            // ---- card views --------------------------------------------------
            const auto& defs = (view_ == View::accents) ? accentCards() : paletteCards();
            const int cols = (view_ == View::accents) ? 3 : 2;
            const int gap  = 8;
            const int cw   = (w - gap * (cols - 1) - 8) / cols;

            // Masonry, not rows: the palette cards hold 2 to 6 chips and a row
            // layout would leave a 90px hole under every short one. Two columns,
            // each card into the shorter one - the height of the column is the
            // only state, so there is no packing search to get wrong.
            std::vector<int> colY ((std::size_t) cols, 4);
            for (const auto& d : defs)
            {
                //  Accent cards hold two chips and want them large - a pair is
                //  read by comparing its two halves, so they sit side by side at
                //  half the card each rather than in a 4-up grid with empty
                //  cells. The role cards pack as many as fit, up to four.
                const int chipsPerRow = (view_ == View::accents)
                                            ? (int) juce::jmax ((std::size_t) 1, d.slots.size())
                                            : juce::jmax (1, juce::jmin (4, (cw - 14) / 56));
                const int nRows = ((int) d.slots.size() + chipsPerRow - 1) / chipsPerRow;
                const int chH = (view_ == View::accents) ? 46 : 50;
                const int headH = 18;
                const int h = headH + 4 + nRows * chH + (nRows - 1) * 3 + 10;

                int col = 0;
                for (int i = 1; i < cols; ++i)
                    if (colY[(std::size_t) i] < colY[(std::size_t) col])
                        col = i;
                const int x = 4 + col * (cw + gap);

                Card c;
                c.title = d.title;
                c.note  = d.note;
                c.slots = d.slots;
                c.bounds = { x, colY[col], cw, h };
                c.head   = { x + 7, colY[col] + 5, cw - 14, headH - 6 };
                c.body   = { x + 5, colY[col] + headH + 2, cw - 10, h - headH - 8 };

                // chips
                const int chipW = (c.body.getWidth() - (chipsPerRow - 1) * 3) / chipsPerRow;
                for (std::size_t i = 0; i < d.slots.size(); ++i)
                {
                    const int cx = (int) i % chipsPerRow, cy = (int) i / chipsPerRow;
                    cells_.push_back ({ juce::Rectangle<int> (c.body.getX() + cx * (chipW + 3),
                                                              c.body.getY() + cy * (chH + 3),
                                                              chipW, chH),
                                        d.slots[i], 0 });
                }

                cards_.push_back (c);
                colY[(std::size_t) col] += h + gap;
            }

            contentH_ = *std::max_element (colY.begin(), colY.end()) + 4;
        }

        void layoutShape (juce::Rectangle<int> area)
        {
            shapeCards_.clear();

            //  The gallery is hidden in this view, so the swatch cells it left
            //  behind are hit targets for a component nobody can click. They
            //  were also being published by the test dump, which is how it
            //  showed up: 15 stale rows in a view that has no rows at all.
            cells_.clear();
            shapeLabels_.clear();

            const int x = area.getX();
            const int w = area.getWidth();

            //  Stacked, not side by side. Three columns looked tidy and were
            //  unusable: a 200px card cannot hold a labelled slider (a LinearBar
            //  spends 54 of its width on the readout alone), so the first
            //  version drew four black slabs whose numbers ran into the next
            //  control. A shape control is a *row*, and rows are wide.
            auto addCard = [&] (const char* title, const char* note, int y, int h)
            {
                Card c;
                c.title  = title;
                c.note   = note;
                c.bounds = { x, area.getY() + y, w, h };
                c.head   = { x + 10, c.bounds.getY() + 6, w - 20, 12 };
                c.body   = { x + 10, c.bounds.getY() + 24, w - 20, h - 30 };
                shapeCards_.push_back (c);
                return c;
            };

            int y = 0;

            const auto lit = addCard ("LIGHTING", "flat shading, or a light and a shadow", y, 82);
            {
                auto b = lit.body;
                auto row = b.removeFromTop (24);
                shape_.setBounds (row.removeFromLeft (juce::jmin (96, row.getWidth())));
                row.removeFromLeft (18);
                shapeLabels_.push_back ({ "light", row.removeFromLeft (30) });
                lightSwatch_.setBounds (row.removeFromLeft (30).withSizeKeepingCentre (26, 22));
                row.removeFromLeft (20);
                shapeLabels_.push_back ({ "shadow", row.removeFromLeft (42) });
                darkSwatch_.setBounds (row.removeFromLeft (30).withSizeKeepingCentre (26, 22));
            }
            y += 82 + 8;

            const auto geo = addCard ("GEOMETRY", "radius / shadow / depth / bias", y, 112);
            {
                auto b = geo.body;
                const int colW = juce::jmax (120, (b.getWidth() - 14) / 2);

                //  The left edge is read *before* removeFromLeft moves it: the
                //  first version added colW to the already-advanced x, and the
                //  second slider of each row landed 300px to the right, on top
                //  of the inspector.
                const int x0 = b.getX();

                auto r1 = b.removeFromTop (24);
                radius_.setBounds (r1.removeFromLeft (colW));
                shadow_.setBounds ({ x0 + colW + 14, r1.getY(), colW, 24 });

                b.removeFromTop (6);
                auto r2 = b.removeFromTop (24);
                depth_.setBounds (r2.removeFromLeft (colW));
                bias_.setBounds ({ x0 + colW + 14, r2.getY(), colW, 24 });
            }
            y += 112 + 8;

            const auto typ = addCard ("TYPEFACE", "one family per window", y, 64);
            {
                auto b = typ.body;
                auto row = b.removeFromTop (24);
                font_.setBounds (row.removeFromLeft (juce::jmin (180, row.getWidth())));
                row.removeFromLeft (10);
                fontHint_.setBounds (row);
            }
        }

        // --------------------------------------------------------------------
        //  Layout: the card definitions
        // --------------------------------------------------------------------
        struct CardDef
        {
            const char* title;
            const char* note;
            std::vector<int> slots;
        };

        //  Grouped by role - what the colour *is*, not where the file keeps it.
        //  The names on the right are the keys in the file, so the two halves of
        //  the panel agree: a card says "surface" and its chips say what to type.
        static const std::vector<CardDef>& paletteCards()
        {
            static const std::vector<CardDef> v = []
            {
                auto s = [] (ostheme::ColorId id) { return (int) id; };
                return std::vector<CardDef> {
                    { "SURFACES", "window / page / on top",
                      { s (ostheme::ColorId::background), s (ostheme::ColorId::pageBg),
                        s (ostheme::ColorId::cardBg),     s (ostheme::ColorId::widgetBg),
                        s (ostheme::ColorId::headingBg) } },
                    { "FIELDS", "type in / under text / plots",
                      { s (ostheme::ColorId::fieldBg),  s (ostheme::ColorId::fieldBgDeep),
                        s (ostheme::ColorId::textBg),   s (ostheme::ColorId::plotBg) } },
                    { "TEXT", "body / heading / disabled",
                      { s (ostheme::ColorId::bodyText), s (ostheme::ColorId::headingText),
                        s (ostheme::ColorId::offText),  s (ostheme::ColorId::keyLabel) } },
                    { "LINES", "the only two edges there are",
                      { s (ostheme::ColorId::border), s (ostheme::ColorId::body) } },
                    { "ROTARIES", "body / rim / arc / pointer",
                      { s (ostheme::ColorId::rotaryBody),   s (ostheme::ColorId::rotaryBorder),
                        s (ostheme::ColorId::arcUnselect),  s (ostheme::ColorId::hand) } },
                    { "VERDICTS", "danger / warning / minor / remove",
                      { s (ostheme::ColorId::danger),  s (ostheme::ColorId::warning),
                        s (ostheme::ColorId::minor),   s (ostheme::ColorId::remove) } },
                    { "KEYS", "the keyboard, both rows",
                      { s (ostheme::ColorId::keyWhite), s (ostheme::ColorId::keyBlack) } },
                };
            }();
            return v;
        }

        //  One card per module, in the order the file declares the pairs - so
        //  this view reads down the same list a hand-written `accents` block
        //  does, and a pair is never split.
        static const std::vector<CardDef>& accentCards()
        {
            static const std::vector<CardDef> v = []
            {
                std::vector<CardDef> out;
                int n = 0;
                const auto* slots = ostheme::keySlots (n);
                for (int i = 0; i < n; ++i)
                {
                    if (! slots[i].isAccent)
                        continue;
                    out.push_back ({ slots[i].key, "base / 2",
                                     { (int) slots[i].id, (int) slots[i].id + 1 } });
                }
                return out;
            }();
            return v;
        }

        // --------------------------------------------------------------------
        //  Rail / views
        // --------------------------------------------------------------------
        static juce::String viewLabel (View v)
        {
            switch (v)
            {
                case View::palette:  return "PALETTE";
                case View::accents:  return "ACCENTS";
                case View::sections: return "SECTIONS";
                case View::shape:    return "SHAPE";
                default:             return "ALL 59";
            }
        }

        juce::String viewTitle() const
        {
            switch (view_)
            {
                case View::palette:  return "PALETTE   by role";
                case View::accents:  return "ACCENTS   one pair per module";
                case View::sections: return "SECTIONS   pick what the right-hand panel edits";
                case View::shape:    return "SHAPE   radius, shading, typeface";
                default:             return "ALL 59   the whole table at once";
            }
        }

        juce::String viewNote() const
        {
            switch (view_)
            {
                case View::palette:
                case View::accents:  return "click a swatch, then pick on the right";
                case View::sections: return "the count is how many slots this region overrides";
                case View::shape:    return "moves the whole window, not a section";
                default:             return "for checking that the set reads as one family";
            }
        }

        void setView (View v)
        {
            view_ = v;
            hoverCell_ = -1;

            const bool shape = v == View::shape;
            for (auto* c : { (juce::Component*) &shape_, (juce::Component*) &font_,
                             (juce::Component*) &fontHint_,
                             (juce::Component*) &radius_, (juce::Component*) &shadow_,
                             (juce::Component*) &depth_,  (juce::Component*) &bias_,
                             (juce::Component*) &lightSwatch_, (juce::Component*) &darkSwatch_ })
                c->setVisible (shape);

            resized();
            repaint();

            //  The cells are rebuilt in resized(), so a view change makes the
            //  rects file a description of a layout that is no longer on
            //  screen. Rewriting it here is what lets a test click its way from
            //  one view to the next and keep aiming at real controls.
            dumpTestRects();
            dumpTestState();
        }

        //  Does this view hold anything that differs from A? Used for the rail's
        //  dot. Cheap: 59 comparisons per view, and only while painting.
        bool viewDirty (View v) const
        {
            if (v == View::shape)
                return base_.style.neu != ostheme::baseStyle().neu
                    || ! juce::approximatelyEqual (base_.style.radius, ostheme::baseStyle().radius)
                    || ! juce::approximatelyEqual (base_.style.shadow, ostheme::baseStyle().shadow)
                    || ! juce::approximatelyEqual (base_.style.depth,  ostheme::baseStyle().depth)
                    || ! juce::approximatelyEqual (base_.style.lightBias, ostheme::baseStyle().lightBias)
                    || base_.style.neuLight != ostheme::baseStyle().neuLight
                    || base_.style.neuDark  != ostheme::baseStyle().neuDark;

            if (v == View::sections)
            {
                for (std::size_t s = 1; s < ostheme::kSectionCount; ++s)
                    for (std::size_t i = 0; i < ostheme::kColorCount; ++i)
                        if (ostheme::sections()[s].colours[i] != base_.sections[s].colours[i])
                            return true;
                return false;
            }

            if (v == View::all)
            {
                for (std::size_t i = 0; i < ostheme::kColorCount; ++i)
                    if (ostheme::table()[i] != base_.table[i])
                        return true;
                return false;
            }

            const auto& defs = (v == View::accents) ? accentCards() : paletteCards();
            for (const auto& d : defs)
                for (int s : d.slots)
                    if (isChangedFromBaseline (s))
                        return true;
            return false;
        }

        // --------------------------------------------------------------------
        //  Slots
        // --------------------------------------------------------------------
        void selectSlot (int slot)
        {
            if (slot < 0 || slot >= (int) skinSlotItems().size())
                return;

            // Selecting a slot while the inspector is pointed at the light or the
            // shadow would leave the swatch on one thing and the labels on
            // another; the slot is the thing the user just clicked.
            sel_ = slot;
            pickingAux_ = Aux::none;
            picker_.setCurrentColour (selColour(), juce::dontSendNotification);
            refreshSkinColours();
            repaint();
            dumpTestState();
        }

        void pickAux (Aux which)
        {
            pickingAux_ = which;
            picker_.setCurrentColour (selColour(), juce::dontSendNotification);
            repaint();
            dumpTestState();
        }

        void setRange (ostheme::SectionId sec)
        {
            if (sec != ostheme::SectionId::none)
                lastSection_ = (int) sec;
            range_ = sec;
            syncShapeControls();
            refreshSkinColours();
            picker_.setCurrentColour (selColour(), juce::dontSendNotification);
            repaint();
            dumpTestState();
        }

        //  The value the *current range* would draw with: an override if this
        //  section named one, the table otherwise. Every chip, the big swatch and
        //  the picker read through this, so they cannot disagree.
        juce::Colour valueOf (int slot) const
        {
            if (range_ != ostheme::SectionId::none)
            {
                const auto argb = ostheme::sections()[(std::size_t) range_]
                                      .colours[(std::size_t) slot];
                if (argb != 0)
                    return juce::Colour (argb);
            }
            return ostheme::table()[(std::size_t) slot];
        }

        //  `hexOf` always prints eight digits so a section can show "how
        //  transparent" a value is; a chip is 60px wide and does not have room
        //  for two more characters that are `FF` in every skin anyone ships.
        static juce::String hex6 (juce::Colour c)
        {
            return c.toDisplayString (c.getAlpha() != 255);
        }

        juce::Colour selColour()
        {
            if (pickingAux_ == Aux::light) return targetStyle().neuLight;
            if (pickingAux_ == Aux::dark)  return targetStyle().neuDark;
            return valueOf (sel_);
        }

        bool isOverridden (int slot) const
        {
            return range_ != ostheme::SectionId::none
                && ostheme::sections()[(std::size_t) range_].colours[(std::size_t) slot] != 0;
        }

        bool isChangedFromBaseline (int slot) const
        {
            return ostheme::table()[(std::size_t) slot] != base_.table[(std::size_t) slot];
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

            edited();
        }

        void copyCurrent()
        {
            clip_ = selColour();
            hasClip_ = true;
            paste_.setEnabled (true);
            status_.setText ("copied " + ostheme::hexOf (clip_), juce::dontSendNotification);
            dumpTestState();
        }

        void pasteIntoCurrent()
        {
            if (! hasClip_)
                return;
            picker_.setCurrentColour (clip_, juce::dontSendNotification);
            applyPickedColour();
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
            if (pickingAux_ != Aux::none)
            {
                auto& st = targetStyle();
                const auto d = ostheme::StyleParams();
                if (pickingAux_ == Aux::light) st.neuLight = d.neuLight;
                else                           st.neuDark  = d.neuDark;
                picker_.setCurrentColour (selColour(), juce::dontSendNotification);
                edited();
                return;
            }

            if (range_ == ostheme::SectionId::none)
                ostheme::table()[(std::size_t) sel_]
                    = ostheme::defaultTable()[(std::size_t) sel_];
            else
                ostheme::sections()[(std::size_t) range_].colours[(std::size_t) sel_] = 0;

            picker_.setCurrentColour (selColour(), juce::dontSendNotification);
            edited();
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
            fontHint_.setVisible (range_ == ostheme::SectionId::none && view_ == View::shape);
        }

        void writeStyle()
        {
            auto& st = targetStyle();
            st.neu       = shape_.getSelectedId() == 2;
            st.radius    = (float) radius_.getValue();
            st.shadow    = (float) shadow_.getValue();
            st.depth     = (float) depth_.getValue();
            st.lightBias = (float) bias_.getValue();

            edited();
        }

        //  The font is written to the global style and nowhere else; the combo
        //  is disabled while a section is selected (syncShapeControls), so this
        //  cannot be reached with a range set. Deliberately no tree walk: the
        //  family the *strings* use is settled when each Label was constructed -
        //  repainting now would show a window in two families. The status line
        //  says what to do instead.
        void writeFont()
        {
            const auto idx = (std::size_t) juce::jmax (0, font_.getSelectedItemIndex());
            const auto& fam = osui::uifont::families()
                                  [juce::jmin (idx, osui::uifont::families().size() - 1)];

            ostheme::baseStyle().font = fam.id;

            status_.setText ("font: " + juce::String (fam.label)
                                 + "  - saved with the skin, applied when you reopen this window",
                             juce::dontSendNotification);
            edited();
        }

        // --------------------------------------------------------------------
        //  The preview
        // --------------------------------------------------------------------
        void capturePreview (bool withBaseline)
        {
            auto* root = previewRoot ? previewRoot() : nullptr;
            if (root == nullptr)
                return;

            // Hidden for one synchronous call: a snapshot taken with this overlay
            // in the tree would be a picture of the designer, and there is no
            // repaint between these two lines, so the screen never shows it gone.
            const bool wasVisible = isVisible();
            if (wasVisible)
                setVisible (false);
            preview_ = root->createComponentSnapshot (root->getLocalBounds(), true, 1.0f);
            if (wasVisible)
                setVisible (true);

            if (! preview_.isValid())
                return;

            kPreviewW = preview_.getWidth();
            kPreviewH = preview_.getHeight();
            buildHotMap (*root);
            if (withBaseline)
                before_ = preview_;

            resized();      // the aspect changed: the strip's split needs the size
            repaint (strip_);
        }

        //  Walk the body and record, for every component that was dressed through
        //  `skinColour`, the slot and the rectangle. Properties rather than a
        //  registry, for the reason Theme.h gives: the record dies with the
        //  component, and this editor rebuilds plenty of children.
        void buildHotMap (juce::Component& root)
        {
            hot_.clear();
            collect (root, { 0, 0 });
        }

        void collect (juce::Component& c, juce::Point<int> origin)
        {
            for (auto* child : c.getChildren())
            {
                const auto r = child->getBounds() + origin;
                const auto& props = child->getProperties();

                for (int i = 0; i < props.size(); ++i)
                {
                    const auto key = props.getName (i).toString();
                    if (! key.startsWith (ostheme::kSkinColourPropPrefix))
                        continue;

                    const int slot = props.getValueAt (i).toString()
                                         .upToFirstOccurrenceOf (":", false, false).getIntValue();
                    if (slot < 0 || slot >= (int) ostheme::kColorCount)
                        continue;

                    hot_.push_back ({ r, slot, r.getWidth() * r.getHeight() });
                }

                if (! child->getChildren().isEmpty())
                    collect (*child, r.getPosition());
            }
        }

        // How many components bind a slot directly. A floor, not a total: the
        // LookAndFeel dresses every gadget without a property, so this counts
        // the ones a designer can click in the preview.
        int useCount (int slot) const
        {
            int n = 0;
            for (const auto& h : hot_)
                if (h.slot == slot)
                    ++n;
            return n;
        }

        int slotAtPreview (juce::Point<int> p) const
        {
            if (previewArea_.isEmpty() || previewArea_.getWidth() <= 0)
                return -1;

            const float s = (float) previewArea_.getWidth() / (float) juce::jmax (1, kPreviewW);
            const juce::Point<int> pt (juce::roundToInt ((float) (p.x - previewArea_.getX()) / s),
                                       juce::roundToInt ((float) (p.y - previewArea_.getY()) / s));

            int best = -1, bestArea = std::numeric_limits<int>::max();
            for (const auto& h : hot_)
            {
                if (h.area < bestArea && h.r.contains (pt))
                {
                    bestArea = h.area;
                    best = h.slot;
                }
            }
            return best;
        }

        // --------------------------------------------------------------------
        //  Baseline and the change list
        // --------------------------------------------------------------------
        void takeBaseline()
        {
            base_.table    = ostheme::table();
            base_.sections = ostheme::sections();
            base_.style    = ostheme::baseStyle();
        }

        //  Where the change rows go. Column-major: the list is read top-down
        //  and the eye starts at the left, so the newest edits stay in the first
        //  column instead of running off the bottom.
        void layoutStripRows()
        {
            stripRows_.clear();
            if (stripList_.isEmpty() || changes_.empty())
                return;

            auto list = stripList_;
            list.removeFromTop (11);            // the "N CHANGED" caption

            constexpr int rowH = 15;
            constexpr int cols = 3;
            const int rows = juce::jmax (1, list.getHeight() / rowH);
            const int colW = juce::jmax (1, list.getWidth() / cols);

            for (int i = 0; i < (int) changes_.size() && i < rows * cols; ++i)
            {
                const int cx = i / rows, cy = i % rows;
                stripRows_.push_back ({ { list.getX() + cx * colW,
                                          list.getY() + cy * rowH,
                                          colW - 6, rowH },
                                        changes_[(std::size_t) i].slot,
                                        changes_[(std::size_t) i].section,
                                        changes_[(std::size_t) i].now });
            }
        }

        void refreshChanges()
        {
            changes_.clear();

            for (std::size_t i = 0; i < ostheme::kColorCount; ++i)
                if (ostheme::table()[i] != base_.table[i])
                    changes_.push_back ({ (int) i, 0, base_.table[i], ostheme::table()[i] });

            for (std::size_t s = 1; s < ostheme::kSectionCount; ++s)
                for (std::size_t i = 0; i < ostheme::kColorCount; ++i)
                {
                    const auto nowC = ostheme::sections()[s].colours[i];
                    const auto wasC = base_.sections[s].colours[i];
                    if (nowC == wasC)
                        continue;
                    changes_.push_back ({ (int) i, (int) s,
                                          wasC != 0 ? juce::Colour (wasC) : ostheme::table()[i],
                                          nowC != 0 ? juce::Colour (nowC) : ostheme::table()[i] });
                }

            layoutStripRows();
            repaint();
        }

        //  Every edit funnels through here: the editor walks the tree, the
        //  snapshot is scheduled, the change list is rebuilt. The snapshot is
        //  throttled rather than taken per event, because the picker broadcasts
        //  on every pixel of a drag and a 1060x701 render per pixel is a drag
        //  that lags behind the cursor.
        void edited()
        {
            if (onChanged != nullptr)
                onChanged();

            pendingPreview_ = true;
            if (! isTimerRunning())
                startTimer (kPreviewDelayMs);

            refreshChanges();
            picker_.setCurrentColour (selColour(), juce::dontSendNotification);
            dumpTestState();
        }

        void timerCallback() override
        {
            stopTimer();

            if (pendingPreview_)
            {
                pendingPreview_ = false;
                capturePreview (false);
            }

            //  Waiting for the window, see onShown(). Sixty tries at ~120ms is
            //  seven seconds, which is longer than any editor takes to appear
            //  and short enough that a shipped build never notices: the whole
            //  timer only exists when the debug variable is set.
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

            if (pendingPreview_ || testDumps_ > 0)
                startTimer (kPreviewDelayMs);
        }

        // --------------------------------------------------------------------
        //  Input
        // --------------------------------------------------------------------
        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto p = e.getPosition();

            // the rail
            for (const auto& it : railItems_)
            {
                if (it.first.contains (p))
                {
                    setView ((View) it.second);
                    return;
                }
            }

            // the scope badge: a click means "show me the sections"
            if (scopeBadge_.contains (p))
            {
                setView (View::sections);
                return;
            }

            // the preview: the line first, then the picture
            if (previewArea_.contains (p) && preview_.isValid())
            {
                const int splitX = previewArea_.getX()
                                   + juce::roundToInt ((float) previewArea_.getWidth() * abX_);
                if (abOn_ && std::abs (p.x - splitX) <= 5)
                {
                    draggingSplit_ = true;
                    return;
                }

                const int slot = slotAtPreview (p);
                if (slot >= 0)
                {
                    selectSlot (slot);
                    return;
                }
            }

            // a row of the change list
            for (const auto& row : stripRows_)
            {
                if (! row.r.contains (p))
                    continue;
                if (row.section > 0)
                    setRange ((ostheme::SectionId) row.section);
                selectSlot (row.slot);
                return;
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! draggingSplit_)
                return;
            const int w = juce::jmax (1, previewArea_.getWidth());
            abX_ = juce::jlimit (0.0f, 1.0f, (float) (e.getPosition().x - previewArea_.getX()) / (float) w);
            repaint (strip_);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            draggingSplit_ = false;
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto p = e.getPosition();

            int rh = -1;
            for (const auto& it : railItems_)
                if (it.first.contains (p))
                    rh = it.second;
            if (rh != railHover_)
            {
                railHover_ = rh;
                repaint (rail_);
            }

            // Hover in the preview names the thing under the cursor by
            // highlighting every rectangle that binds the same slot - the
            // question "what else does this colour do" in one gesture.
            if (previewArea_.contains (p) && preview_.isValid())
            {
                const int s = slotAtPreview (p);
                if (s != previewHover_)
                {
                    previewHover_ = s;
                    repaint (strip_);
                }
            }
            else if (previewHover_ != -1)
            {
                previewHover_ = -1;
                repaint (strip_);
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            bool dirty = false;
            if (railHover_ != -1)   { railHover_ = -1;   dirty = true; }
            if (previewHover_ != -1) { previewHover_ = -1; dirty = true; }
            if (dirty) repaint();
        }

        void galleryHovered (juce::Point<int> p)
        {
            int hit = -1;
            for (std::size_t i = 0; i < cells_.size(); ++i)
                if (cells_[i].r.contains (p))
                    hit = (int) i;

            if (hit != hoverCell_)
            {
                hoverCell_ = hit;
                gallery_.repaint();
            }
        }

        void galleryClicked (juce::Point<int> p)
        {
            for (const auto& c : cells_)
            {
                if (! c.r.contains (p))
                    continue;

                if (c.slot >= 0)
                {
                    selectSlot (c.slot);
                }
                else
                {
                    // a section row. Choosing one *is* the range change, so the
                    // two cannot drift: the row that is lit is the scope the
                    // inspector writes to.
                    setRange (c.section == 0 ? ostheme::SectionId::none
                                             : (ostheme::SectionId) c.section);
                    setView (View::palette);
                }
                return;
            }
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
            repaint (header_);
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

            if (onChanged != nullptr)
                onChanged();

            // The A baseline is the state the *window* was opened in; a revert
            // throws the window back to the file, so the honest baseline is the
            // one it just landed on - otherwise the change list would describe
            // edits that no longer exist.
            takeBaseline();
            refreshChanges();
            capturePreview (true);
            refreshSkinColours();
        }

        void revealFolder()
        {
            skinsDir_.createDirectory();
            skinsDir_.revealToUser();
            status_.setText ("opened " + skinsDir_.getFullPathName(), juce::dontSendNotification);
        }

        void changeListenerCallback (juce::ChangeBroadcaster*) override
        {
            applyPickedColour();
        }

        // --------------------------------------------------------------------
        //  Members
        // --------------------------------------------------------------------
        static constexpr int kHeaderH     = 26;
        static constexpr int kFooterH     = 44;
        static constexpr int kStripH      = 186;
        static constexpr int kStripHeadH  = 20;
        static constexpr int kRailW       = 118;
        static constexpr int kRailRowH    = 34;
        static constexpr int kInspectorW  = 236;
        static constexpr int kMidHeaderH  = 18;
        static constexpr int kSectionRowH = 26;
        static constexpr int kScrollPad   = 10;
        static constexpr int kPreviewDelayMs = 120;

        juce::File skinsDir_;

        // geometry, all in this component's coordinates
        juce::Rectangle<int> card_, header_, footer_, strip_, stripHead_, stripHeadText_,
                             stripBody_, rail_, inspector_, middle_,
                             midHead_, midBody_, previewArea_, stripList_,
                             bigSwatch_, inspName_, inspHex_, inspUses_, scopeBadge_;
        std::vector<std::pair<juce::Rectangle<int>, int>> railItems_;
        std::vector<Card>  cards_, shapeCards_;
        std::vector<Cell>  cells_;
        std::vector<std::pair<juce::String, juce::Rectangle<int>>> shapeLabels_;
        struct Row { juce::Rectangle<int> r; int slot; int section; juce::Colour now; };
        std::vector<Row>   stripRows_;

        int contentH_ = 0;
        int kPreviewW = 1060, kPreviewH = 701;

        juce::Viewport viewport_;
        Gallery gallery_;

        int  sel_ = 0;
        int  hoverCell_ = -1;
        int  railHover_ = -1;
        int  previewHover_ = -1;
        int  lastSection_ = (int) ostheme::SectionId::dock;
        ostheme::SectionId range_ = ostheme::SectionId::none;
        Aux  pickingAux_ = Aux::none;
        View view_ = View::palette;

        bool  abOn_ = true;
        float abX_ = 0.5f;
        bool  draggingSplit_ = false;
        bool  pendingPreview_ = false;
        //  How many times the debug dump still wants to retry waiting for a
        //  peer. Zero in every shipped build.
        int   testDumps_ = 0;
        bool  hasClip_ = false;
        juce::Colour clip_;

        juce::Image preview_, before_;
        std::vector<Hot> hot_;
        std::vector<Change> changes_;
        Baseline base_;

        juce::ColourSelector picker_;
        Overlay scopeMark_;
        juce::TextButton scopeAll_, scopeSec_, copy_, paste_, reset_,
                         abOnToggle_, setA_, save_, saveAs_, revert_, folder_, close_;
        juce::ComboBox shape_, font_;
        juce::Label    fontHint_;
        juce::Slider   radius_, shadow_, depth_, bias_;
        ColourSwatch   lightSwatch_, darkSwatch_;
        juce::TextEditor name_;
        juce::Label    status_;
    };
}
