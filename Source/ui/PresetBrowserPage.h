#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>
#include <vector>

// Named rather than reached for, for the same reason RecordingPage.h names it:
// this page hands files to importPreset and marks the name the engine reports,
// so it needs the processor's definition and not whichever view happened to
// pull it in.
#include "../PluginProcessor.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "Theme.h"

// ============================================================================
//  The PRESETS page: the ninth top-level tab.
//
//  A page for finding a preset, which the bar at the top cannot be. The bar's
//  menu is two levels of PopupMenu because one does not fit - the Serum 2
//  library is 209 columns at 20 to a column and a PopupMenu clamps its columns
//  to the monitor, so most of it is not off screen but *unreachable* (see
//  PresetBar::showBrowser). A page has real estate instead of a clamp: a list
//  that scrolls, a search box, and a rail that groups by folder, which is what
//  "find and file them" needs and what a menu cannot do at any depth.
//
//  Four decisions worth naming.
//
//    - **The data comes from scanPresetLibrary(), and only from there.** That
//      is the same door `preset list`, `preset load`, the top bar's menu and
//      the AI's own library command all go through, so the page cannot come to
//      a different answer about what the library is or what a preset is called
//      than the loader that will have to find it again by name.
//
//    - **Loading is importPreset(file)**, exactly what `<`/`>` does. There is
//      no second load path, and so no second set of rules about what happens to
//      the sample slots or the wavetables when a preset arrives.
//
//    - **The scan is paid when the page opens, not on a timer.** The walk is
//      ~750 ms and scanPresetLibrary() answers from a 5 s cache, so a page that
//      polled would either hitch the message thread every five seconds or copy
//      several thousand entries to throw them away. It is paid in the one place
//      the top bar's menu already pays it and the one place a user can see why
//      the list took a beat: the moment the tab is opened. REFRESH re-pays it
//      on demand, which is what you want after saving a preset somewhere else.
//
//    - **The dock gives up its height here**, for the reason it does on AI and
//      ROLL (dockAppliesToCurrentPage, ErraSynthEditor.cpp): a browser has no
//      control to drop a curve onto, and a list wants height more than it wants
//      256px of instrument it cannot act on. 567px of list is ~24 rows against
//      311px of ~13.
//
//  The page is appended at the *end* of the strip, after REC and ROLL. That is
//  the one position a page can take without moving the ones a user already
//  knows the position of - the rule REC's own construction comment states. The
//  way in is the preset name in the top bar, which is already where a user
//  looks to find out what is loaded.
// ============================================================================
namespace osui
{
    class PresetBrowserPage : public juce::Component,
                              public ostheme::SkinAware
    {
    public:
        explicit PresetBrowserPage (ErraSynthAudioProcessor& p);

        // The editor's timer. Re-reads the loaded preset name - it can change
        // from the top bar, from `<`/`>`, from the AI or from a project load,
        // so the mark is re-read rather than tracked - and does nothing else
        // expensive on purpose. See the banner for why the scan is not here.
        void syncFromEngine();

        // Ask for a scan the next time the page is shown. Called by REFRESH, and
        // by the page itself after it loads something, because a load can write
        // a file back (a converted Serum preset lands in the user's own tree).
        void markLibraryStale();

        void visibilityChanged() override;
        void refreshSkinColours() override;
        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        using Entry = ErraSynthAudioProcessor::PresetEntry;

        // ---- geometry -------------------------------------------------------
        static constexpr int kEdge     = 8;    // the page's own margin, as on every page
        static constexpr int kToolH    = 30;   // the search row
        static constexpr int kRowH     = 21;   // one preset, and one rail entry
        static constexpr int kRailW    = 208;  // the folder rail on the left
        static constexpr int kChipW    = 64;   // one library chip
        static constexpr int kChipGap  = 4;
        static constexpr int kFolderW  = 190;  // the folder column inside a row
        static constexpr int kLibW     = 74;   // the library column, right of it

        // ---- the left rail ---------------------------------------------------
        //  The folders the current filter can offer, as a flat list of paths
        //  ("Factory/Bass"). Flat rather than a tree because the libraries are
        //  two levels deep at most and a tree control costs a disclosure triangle
        //  per node for a decision the user makes once.
        class Rail : public juce::Component
        {
        public:
            explicit Rail (PresetBrowserPage& owner) : owner_ (owner) {}
            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseMove (const juce::MouseEvent&) override;
            void mouseExit (const juce::MouseEvent&) override;
            int  rows() const;
        private:
            int rowAt (juce::Point<int> p) const { return p.y / kRowH; }
            PresetBrowserPage& owner_;
            int hover_ = -1;
            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Rail)
        };

        // ---- the list --------------------------------------------------------
        class List : public juce::Component
        {
        public:
            explicit List (PresetBrowserPage& owner) : owner_ (owner) {}
            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseMove (const juce::MouseEvent&) override;
            void mouseExit (const juce::MouseEvent&) override;
            int  rows() const;
        private:
            int rowAt (juce::Point<int> p) const { return p.y / kRowH; }
            PresetBrowserPage& owner_;
            int hover_ = -1;
            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (List)
        };

        friend class Rail;
        friend class List;

        // ---- the two things that write the filter ---------------------------
        void rescan();                 // the only writer of all_
        void refilter();               // all_ + the three filters -> folders_, shown_
        void setLibraryFilter (const juce::String& library);
        void setFolderFilter (const juce::String& folder);
        void loadRow (int row);        // the only caller of importPreset here
        void keepLoadedRowVisible();

        // ---- text helpers ----------------------------------------------------
        //  The same two the top bar's menu uses, re-stated rather than shared:
        //  they are file-static inside ErraSynthEditor.cpp, and a browser that
        //  reached into the editor's anonymous namespace would be the coupling
        //  the two-hop include above is meant to avoid.
        static juce::String leafName (const juce::String& displayName);
        static juce::String folderOf (const juce::String& relPath);

        ErraSynthAudioProcessor& proc_;

        juce::TextEditor    search_;
        juce::TextButton    chips_[5];
        juce::TextButton    refresh_ { "REFRESH" };
        juce::Label         status_;

        juce::Viewport      railView_;
        juce::Viewport      listView_;
        std::unique_ptr<Rail> rail_;
        std::unique_ptr<List> list_;

        // The library as it was when the page was last opened. Held rather than
        // re-asked, because asking means either the 750 ms walk or a copy of
        // every entry - see the banner.
        std::vector<Entry>  all_;
        std::vector<int>    shown_;       // indices into all_, after the filters
        juce::StringArray   folders_;     // the rail, after the same filters

        juce::String query_;              // search_, trimmed
        juce::String libraryFilter_;      // empty = all four roots
        juce::String folderFilter_;       // empty = every folder
        juce::String loadedName_;         // what the engine reported last tick

        bool stale_ = true;               // a scan is owed
        bool scanned_ = false;            // ever scanned - "empty" reads differently

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetBrowserPage)
    };

    // ------------------------------------------------------------------------
    //  Implementation. A page lives in one header in this tree - AiPage.h,
    //  RecordingPage.h, UserModulesPage.h and PianoRollPage.h all do - so the
    //  inlines below are the house shape rather than an oversight.
    // ------------------------------------------------------------------------

    inline juce::String PresetBrowserPage::leafName (const juce::String& displayName)
    {
        const int slash = displayName.lastIndexOfChar ('/');
        return slash < 0 ? displayName : displayName.substring (slash + 1);
    }

    inline juce::String PresetBrowserPage::folderOf (const juce::String& relPath)
    {
        const int slash = relPath.lastIndexOfChar ('/');
        return slash < 0 ? juce::String() : relPath.substring (0, slash);
    }

    inline PresetBrowserPage::PresetBrowserPage (ErraSynthAudioProcessor& p)
        : proc_ (p)
    {
        addAndMakeVisible (search_);
        search_.setTextToShowWhenEmpty ("search", kOffText);
        search_.setFont (labelFont (metrics::kFontCaption));
        search_.onTextChange = [this]
        {
            query_ = search_.getText().trim();
            refilter();
        };

        // One chip per root, plus ALL. A radio group rather than toggles: the
        // filter is one of five, and five checkboxes that can all be off would
        // need a sixth state to mean "everything".
        static const char* const kLibraryNames[] = { "ALL", "ErraSynth", "Serum", "Serum 2", "Vital" };
        for (int i = 0; i < 5; ++i)
        {
            auto& chip = chips_[i];
            addAndMakeVisible (chip);
            chip.setButtonText (kLibraryNames[i]);
            chip.setClickingTogglesState (true);
            chip.setRadioGroupId (0x6f730001);   // private to this page
            //  Left and right meet their neighbours; the two ends meet only the
            //  side that has one. Without this ALL keeps its right edge and
            //  Vital its left, and the strip reads as three buttons plus two
            //  stray seams. (JUCE: ConnectedOnLeft = 1, ConnectedOnRight = 2.)
            chip.setConnectedEdges (i == 0 ? 2 : (i == 4 ? 1 : 3));
            chip.setToggleState (i == 0, juce::dontSendNotification);
            chip.onClick = [this, i]
            {
                setLibraryFilter (i == 0 ? juce::String() : juce::String (chips_[i].getButtonText()));
            };
        }

        addAndMakeVisible (refresh_);
        refresh_.onClick = [this]
        {
            markLibraryStale();
            rescan();
        };

        addAndMakeVisible (status_);
        status_.setJustificationType (juce::Justification::centredRight);
        status_.setInterceptsMouseClicks (false, false);

        rail_ = std::make_unique<Rail> (*this);
        list_ = std::make_unique<List> (*this);
        addAndMakeVisible (railView_);
        addAndMakeVisible (listView_);
        railView_.setViewedComponent (rail_.get(), false);
        listView_.setViewedComponent (list_.get(), false);
        railView_.setScrollBarsShown (true, false);
        listView_.setScrollBarsShown (true, false);

        refreshSkinColours();
    }

    inline void PresetBrowserPage::refreshSkinColours()
    {
        //  Only the two slots a LookAndFeel pass cannot reach: a TextEditor's
        //  field and the status line. Everything else in here - the chips, the
        //  REFRESH button - is a TextButton, and the editor's construction pass
        //  over the finished tree has already coloured it (buildPages, the
        //  "one LookAndFeel pass" block), which is why the page is added before
        //  that pass and not after.
        search_.setColour (juce::TextEditor::backgroundColourId, kFieldBg);
        search_.setColour (juce::TextEditor::outlineColourId,    kBorder);
        search_.setColour (juce::TextEditor::textColourId,       kBodyText);
        status_.setColour (juce::Label::textColourId,            kOffText);
        status_.setFont (labelFont (metrics::kFontCaption));
        repaint();
    }

    inline void PresetBrowserPage::markLibraryStale()
    {
        stale_ = true;
    }

    inline void PresetBrowserPage::visibilityChanged()
    {
        //  The scan is 750 ms, so it is paid where a user asked for the page
        //  rather than on a timer. Switching tabs hides and shows the content
        //  component, so this fires on every return to the tab - which is also
        //  the moment the list may have gone stale under it (a preset saved
        //  from the top bar, an import that converted a Serum file).
        if (isShowing() && stale_)
            rescan();
    }

    inline void PresetBrowserPage::rescan()
    {
        all_ = ErraSynthAudioProcessor::scanPresetLibrary();
        stale_ = false;
        scanned_ = true;

        //  A preset that is no longer there must not stay selected, or the rail
        //  would filter to nothing and the page would look broken.
        refilter();
    }

    inline void PresetBrowserPage::refilter()
    {
        const juce::String needle = query_.toLowerCase();

        folders_.clear();
        shown_.clear();

        for (int i = 0; i < (int) all_.size(); ++i)
        {
            const auto& e = all_[(size_t) i];

            if (libraryFilter_.isNotEmpty() && e.library != libraryFilter_)
                continue;
            if (needle.isNotEmpty() && ! e.name.toLowerCase().contains (needle))
                continue;

            const auto folder = folderOf (e.relPath);
            if (folderFilter_.isNotEmpty() && folder != folderFilter_)
                continue;

            if (rail_ != nullptr && folder.isNotEmpty() && ! folders_.contains (folder))
                folders_.add (folder);

            shown_.push_back (i);
        }

        //  Sorted so the rail reads as a table of contents rather than in scan
        //  order, which follows the filesystem.
        folders_.sort (true);

        //  The folder the selection pointed at can have been filtered away by a
        //  library change; fall back to every folder rather than showing none.
        if (folderFilter_.isNotEmpty() && ! folders_.contains (folderFilter_))
            folderFilter_.clear();

        status_.setText (shown_.empty()
                           ? (scanned_ ? "no preset matches" : juce::String())
                           : juce::String ((int) shown_.size()) + " of " + juce::String ((int) all_.size()),
                         juce::dontSendNotification);

        if (rail_ != nullptr)
        {
            rail_->setSize (kRailW - (railView_.isVerticalScrollBarShown() ? railView_.getScrollBarThickness() : 0),
                            juce::jmax (1, rail_->rows()) * kRowH);
            rail_->repaint();
        }
        if (list_ != nullptr)
        {
            list_->setSize (listView_.getWidth() - (listView_.isVerticalScrollBarShown() ? listView_.getScrollBarThickness() : 0),
                            juce::jmax (1, list_->rows()) * kRowH);
            list_->repaint();
        }
        keepLoadedRowVisible();
    }

    inline void PresetBrowserPage::setLibraryFilter (const juce::String& library)
    {
        libraryFilter_ = library;
        refilter();
    }

    inline void PresetBrowserPage::setFolderFilter (const juce::String& folder)
    {
        folderFilter_ = folder;
        refilter();
    }

    inline void PresetBrowserPage::loadRow (int row)
    {
        if (row < 0 || row >= (int) shown_.size())
            return;

        //  The one load path, shared with `<`/`>` and the top bar's menu.
        //
        //  Loading does not mark the library stale. An import *sounds* like it
        //  might write a converted file back into the user's tree, but none of
        //  the three does: importSerum2, importFxp and importVital fill the
        //  engine's state and stop there - the only writers in the processor
        //  are the factory-preset seeder and savePreset. Marking it here cost a
        //  full re-walk of 7916 files on the next timer tick (33 ms later, the
        //  editor's 30 Hz poll) whenever the 5 s scan cache had lapsed: a 750 ms
        //  hitch of the message thread, plus a refilter that could move the
        //  list under the user's scroll, for a click that changed nothing about
        //  the library. REFRESH is still how a new file is picked up on demand.
        proc_.importPreset (all_[(size_t) shown_[(size_t) row]].file);
        loadedName_ = proc_.engine().getPresetName();

        if (list_ != nullptr)
            list_->repaint();
        if (rail_ != nullptr)
            rail_->repaint();
    }

    inline void PresetBrowserPage::keepLoadedRowVisible()
    {
        if (list_ == nullptr || listView_.getHeight() <= 0 || loadedName_.isEmpty())
            return;

        for (int r = 0; r < (int) shown_.size(); ++r)
        {
            const auto& e = all_[(size_t) shown_[(size_t) r]];
            if (e.name != loadedName_ && leafName (e.name) != loadedName_)
                continue;

            const int y = r * kRowH;
            if (y >= listView_.getViewPositionY() && y + kRowH <= listView_.getViewPositionY() + listView_.getHeight())
                return;   // already on screen - do not fight the user's scroll

            listView_.setViewPosition (0, juce::jmax (0, y - listView_.getHeight() / 2));
            return;
        }
    }

    inline void PresetBrowserPage::syncFromEngine()
    {
        //  The scan is owed until it is paid, and visibilityChanged() is not
        //  enough on its own to notice that it is owed. It fires when *this*
        //  component's visibility changes - which covers a tab switch - but a
        //  page opened before the window is on screen (ERRA_SYNTH_TAB selects
        //  the tab during construction) sees isShowing() false at that moment
        //  and is never called again, because what changed afterwards was an
        //  ancestor's visibility, not this page's. Without the poll below the
        //  page sits on "opening the library..." for ever.
        //
        //  A bool per tick, and the same guard visibilityChanged() uses, so the
        //  two can never disagree about whether a scan is owed.
        if (stale_ && isShowing())
            rescan();

        const auto now = proc_.engine().getPresetName();
        if (now == loadedName_)
            return;

        loadedName_ = now;
        if (list_ != nullptr)
            list_->repaint();
        if (rail_ != nullptr)
            rail_->repaint();
    }

    inline void PresetBrowserPage::paint (juce::Graphics& g)
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)

        const auto tool = juce::Rectangle<int> (kEdge, kEdge, getWidth() - 2 * kEdge, kToolH).toFloat();

        //  The search row is the same neu channel the REC page's toolbar is: the
        //  strip is pressed into the page and the controls stand out of it. See
        //  NeuStyle.h for why the style is a pair of readings and not a look.
        if (neu::on())
            neu::inset (g, tool, 4.0f, kFieldBg, 0.55f);
        else
        {
            g.setColour (kFieldBg.withAlpha (0.75f));
            g.fillRoundedRectangle (tool, 4.0f);
        }

        //  The seam between the rail and the list. One line, because the rail
        //  and the list are the same surface and only the grouping differs.
        if (railView_.isVisible() && railView_.getWidth() > 0)
        {
            const float x = (float) railView_.getRight() + 3.0f;
            g.setColour (kBorder.withAlpha (0.35f));
            g.fillRect (juce::Rectangle<float> (x, (float) railView_.getY(), 1.0f, (float) railView_.getHeight()));
        }
    }

    inline void PresetBrowserPage::resized()
    {
        auto r = getLocalBounds().reduced (kEdge);

        auto tool = r.removeFromTop (kToolH);
        tool.removeFromLeft (6);
        tool.removeFromRight (6);
        search_.setBounds (tool.removeFromLeft (juce::jmax (160, tool.getWidth() / 3)));

        status_.setBounds (tool.removeFromRight (116));
        refresh_.setBounds (tool.removeFromRight (78).reduced (0, 5));
        tool.removeFromRight (kChipGap);
        for (int i = 4; i >= 0; --i)
        {
            chips_[i].setBounds (tool.removeFromRight (kChipW).reduced (0, 5));
            tool.removeFromRight (kChipGap);
        }

        r.removeFromTop (8);
        railView_.setBounds (r.removeFromLeft (kRailW));
        r.removeFromLeft (8);
        listView_.setBounds (r);

        //  Both children size themselves from their own content, so a change in
        //  the viewport's width has to be told to them - the scrollbar takes a
        //  few pixels that the row layout has to know about.
        refilter();
    }

    // ------------------------------------------------------------------------
    //  The rail. Row 0 is "all folders"; the rest are folders_ in order. A flat
    //  list rather than a tree, for the reason the class comment gives.
    // ------------------------------------------------------------------------
    inline int PresetBrowserPage::Rail::rows() const
    {
        return owner_.folders_.size() + 1;
    }

    inline void PresetBrowserPage::Rail::paint (juce::Graphics& g)
    {
        ostheme::SectionScope sectionScope (*this);

        g.setFont (labelFont (metrics::kFontCaption));

        const int count = rows();
        for (int i = 0; i < count; ++i)
        {
            const bool isAll = (i == 0);
            const auto folder = isAll ? juce::String ("ALL FOLDERS") : owner_.folders_[i - 1];
            const bool selected = isAll ? owner_.folderFilter_.isEmpty()
                                        : (owner_.folderFilter_ == folder);

            juce::Rectangle<int> row (0, i * kRowH, getWidth(), kRowH);

            if (selected)
            {
                g.setColour (kTextBg.withAlpha (0.55f));
                g.fillRect (row);
                g.setColour (kBodyText);
            }
            else if (i == hover_)
            {
                g.setColour (kBorder.withAlpha (0.18f));
                g.fillRect (row);
                g.setColour (kBodyText);
            }
            else
            {
                g.setColour (isAll ? kBodyText : kOffText);
            }

            //  Indented past the selection bar so the bar reads as attached to
            //  the row rather than as a divider between two of them.
            auto text = row.reduced (8, 0);
            if (! isAll)
                text.removeFromLeft (10);

            g.drawText (folder, text, juce::Justification::centredLeft, true);
        }
    }

    inline void PresetBrowserPage::Rail::mouseDown (const juce::MouseEvent& e)
    {
        const int i = rowAt (e.getPosition());
        if (i < 0 || i >= rows())
            return;

        owner_.setFolderFilter (i == 0 ? juce::String() : owner_.folders_[i - 1]);
        repaint();
    }

    inline void PresetBrowserPage::Rail::mouseMove (const juce::MouseEvent& e)
    {
        const int i = rowAt (e.getPosition());
        if (i == hover_)
            return;
        hover_ = (i >= 0 && i < rows()) ? i : -1;
        repaint();
    }

    inline void PresetBrowserPage::Rail::mouseExit (const juce::MouseEvent&)
    {
        if (hover_ == -1)
            return;
        hover_ = -1;
        repaint();
    }

    // ------------------------------------------------------------------------
    //  The list. One row per shown_ entry: the leaf name, the folder it sits in
    //  and the library it came from. The folder and the library are drawn dim
    //  because the name is what the user is looking for and the other two are
    //  how they tell two of the same name apart - which is exactly the problem
    //  the four roots create.
    // ------------------------------------------------------------------------
    inline int PresetBrowserPage::List::rows() const
    {
        return (int) owner_.shown_.size();
    }

    inline void PresetBrowserPage::List::paint (juce::Graphics& g)
    {
        ostheme::SectionScope sectionScope (*this);

        const int count = rows();
        if (count == 0)
        {
            g.setFont (labelFont (metrics::kFontCaption));
            g.setColour (kOffText);
            g.drawText (owner_.scanned_ ? "no preset matches" : "opening the library...",
                        getLocalBounds(), juce::Justification::centred, false);
            return;
        }

        for (int i = 0; i < count; ++i)
        {
            const auto& e = owner_.all_[(size_t) owner_.shown_[(size_t) i]];
            const bool loaded = (e.name == owner_.loadedName_)
                             || (leafName (e.name) == owner_.loadedName_);

            juce::Rectangle<int> row (0, i * kRowH, getWidth(), kRowH);

            if (loaded)
            {
                g.setColour (kTextBg.withAlpha (0.55f));
                g.fillRect (row);
            }
            else if (i == hover_)
            {
                g.setColour (kBorder.withAlpha (0.14f));
                g.fillRect (row);
            }

            //  The mark for "this is the one playing". A 2px bar on the leading
            //  edge rather than a bullet, because the list is scanned from the
            //  left and a mark in the middle of a column would be read as text.
            if (loaded)
            {
                g.setColour (kBodyText);
                g.fillRect (juce::Rectangle<int> (0, i * kRowH, 2, kRowH));
            }

            auto cells = row.reduced (8, 0);

            //  Right to left: the library, then the folder, then whatever is
            //  left for the name.
            auto libCell = cells.removeFromRight (kLibW);
            auto folderCell = cells.removeFromRight (kFolderW);

            g.setFont (labelFont (metrics::kFontCaption));
            g.setColour (kOffText);
            g.drawText (e.library, libCell, juce::Justification::centredRight, true);
            g.drawText (folderOf (e.relPath), folderCell, juce::Justification::centredLeft, true);

            g.setColour (loaded ? kBodyText : kBodyText.withAlpha (0.82f));
            g.setFont (loaded ? valueFont (metrics::kFontCaption)
                              : labelFont (metrics::kFontCaption));
            g.drawText (leafName (e.name), cells, juce::Justification::centredLeft, true);
        }
    }

    inline void PresetBrowserPage::List::mouseDown (const juce::MouseEvent& e)
    {
        owner_.loadRow (rowAt (e.getPosition()));
    }

    inline void PresetBrowserPage::List::mouseMove (const juce::MouseEvent& e)
    {
        const int i = rowAt (e.getPosition());
        if (i == hover_)
            return;
        hover_ = (i >= 0 && i < rows()) ? i : -1;
        repaint();
    }

    inline void PresetBrowserPage::List::mouseExit (const juce::MouseEvent&)
    {
        if (hover_ == -1)
            return;
        hover_ = -1;
        repaint();
    }
}
