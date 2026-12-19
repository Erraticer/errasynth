#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "Menu.h"                  // osui::menu: one way to open a popup
#include <map>
#include <set>
#include "UiSettings.h"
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
//    - **Serum 2 is hidden until it is asked for.** The 626 native Serum 2
//      presets are the ones the converter is still chasing, and in ALL they
//      arrive mixed into a list that is otherwise stuff that loads as intended,
//      so one click can land on a preset that comes in wrong. A switch, off by
//      default, keeps them out of every view that is not explicitly Serum 2 -
//      see showsSerum2(). What is hidden is always counted on the foot line,
//      for the same reason the duplicate switch is: the page reflects the
//      library, it does not quietly shrink it. Picking the Serum 2 chip turns
//      the switch on, because a user who names the library has asked for it;
//      the arrangement is a default, not a locked door.
//
//  The page is appended at the *end* of the strip, after REC and ROLL. That is
//  the one position a page can take without moving the ones a user already
//  knows the position of - the rule REC's own construction comment states. The
//  way in is the preset name in the top bar, which is already where a user
//  looks to find out what is loaded: that click lands here now, in the name
//  itself, while the chevron beside it keeps the quick menu (PresetBar::mouseDown).
// ============================================================================
namespace osui
{
    class PresetBrowserPage : public juce::Component,
                              public ostheme::SkinAware,
                              public juce::SettableTooltipClient
    {
    public:
        explicit PresetBrowserPage (ErraSynthAudioProcessor& p);
        ~PresetBrowserPage() override { stopAudition(); }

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

        //  The foot line answers the tooltip question itself, but JUCE will
        //  never ask it: the strip is deliberately click-through, and hit-testing
        //  skips such a component, so it is never "under the mouse".  The page is
        //  what the pointer actually lands on down there, so the page forwards -
        //  only while the pointer is inside the strip's rectangle, so hovering
        //  the list or the rail still produces no bubble.
        juce::String getTooltip() override;

    private:
        using Entry = ErraSynthAudioProcessor::PresetEntry;

        // ---- geometry -------------------------------------------------------
        static constexpr int kEdge     = 8;    // the page's own margin, as on every page
        static constexpr int kToolH    = 30;   // the search row
        static constexpr int kRowH     = 25;   // one preset, and one rail entry
        static constexpr int kHeadH    = 16;   // the column titles over the list
        static constexpr int kRailW    = 180;  // the folder rail on the left
        static constexpr int kChipW    = 64;   // one library chip
        static constexpr int kLibW     = 66;   // the library column, right of the folder
        static constexpr int kDateW    = 76;   // "2026-10-17" - last modified

        //  "Sequence" is 8 characters, ~62px at this font, and the longest style
        //  name is "Percussion" at ~72px; the rest of the 104 is the tilde that
        //  marks an inferred value and the gap that keeps it from touching the
        //  folder.  Size lost its own column to buy this one - see the foot
        //  detail line, where "278 KB" now sits beside the date.
        static constexpr int kStyleW   = 104;

        //  The one row at the foot.  It replaced the 16px status line rather
        //  than joining it: the counts it used to carry are still here, in the
        //  left-hand slot that lines up with the rail, so the page did not grow
        //  a strip to hold three lines of metadata.
        //
        //  Two heights, and which one is used answers "did anybody write
        //  anything about this patch".  Thirty-five percent of the library has
        //  no description at all; a fixed 56 used to leave that third line
        //  blank and cost the list a row for nothing.  When there *is* text the
        //  row grows by one line, because a description is 22 characters at the
        //  median and 56 at p99 (measured over 4400 entries) - one line fits
        //  most of them, and the ones it does not fit are exactly the ones
        //  worth the extra 14px.
        static constexpr int kDetailH     = 56;   // no description: count + hover head
        static constexpr int kDetailTall  = 74;   // description: two lines for it

        //  How wide the description is allowed to run.  It used to take the
        //  whole strip - 942px at 10px, about 190 characters a line, more than
        //  twice the readable maximum.  At that measure the note stops reading
        //  as a sentence and starts reading as a texture: the eye loses the
        //  line on the way back to the left margin.  570 is ~115 characters,
        //  still generous, and the room it leaves on the right is where the
        //  hovered path now goes.
        static constexpr int kDescW    = 570;

        //  Wide enough for "Electric Himalaya", the longest author that actually
        //  repeats (194 times in the Serum 2 factory set, 105px at this font).
        //  Longer ones - "J. Scott G. / Libra Rising" - stop at the ellipsis and
        //  the foot line spells them out on hover, as it does for the folder.
        //
        //  The column is thin for the serum 1 libraries: .fxp states an author,
        //  and it is read, but most of that library leaves the slot empty and
        //  7170 of the 7916 entries here are .fxp.  What it mainly buys is the
        //  626 Serum 2 presets, whose folder is "Presets/Factory/Arp" and so
        //  never says who wrote them.
        static constexpr int kAuthorW  = 118;
        static constexpr int kSerum2W  = 108;  // the "show serum 2" switch
        static constexpr int kStyleBtnW = 84;  // "STYLE" / "Pad" - the filter menu

        //  The one library name the switch below is about, spelled once.  It has
        //  to match scanPresetLibrary()'s "Serum 2" root exactly: the strings are
        //  compared, not resolved to an enum.
        static constexpr const char* kSerum2Library = "Serum 2";

        //  The name column is a fixed 230px.  It was 260 when this page ran at
        //  10px; the two columns on the right (size, date) are what that 30px
        //  plus the old slack in the folder column paid for.  p99 of the names
        //  across all 7916 entries is 183px at this font, so nothing that used
        //  to fit whole stops fitting.  The folder column keeps what is left -
        //  a median of 40 characters, a 122-character worst case, and hovering
        //  a row still spells the whole path on the foot line.
        static constexpr int kNameW    = 230;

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
        class List : public juce::Component, public juce::SettableTooltipClient
        {
        public:
            explicit List (PresetBrowserPage& owner) : owner_ (owner)
            {
                setComponentID ("presetResults");
                setWantsKeyboardFocus (true);
            }
            void clearHover() { hover_ = -1; }
            bool keyPressed (const juce::KeyPress& key) override
            {
                if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
                {
                    owner_.step (key == juce::KeyPress::upKey ? -1 : 1);
                    return true;
                }
                return false;
            }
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

        // ---- the foot line ---------------------------------------------------
        //  One row that carries three things at once: the counts the old status
        //  line reported, the preset that is loaded, and the full path of
        //  whatever the pointer is over.
        //
        //  At the foot rather than above the list, unlike Vital's fixed left
        //  panel, for two reasons that are about this page and not about taste:
        //  the rail already takes the left edge, and the list is the only part
        //  of the page that has to show many rows - a strip at the top would
        //  cost two of them for something read *after* choosing, never during.
        //  Putting it here also let the 16px status line go away instead of
        //  adding to it, so the page pays 40px for three lines, not 72.
        class Detail : public juce::Component,
                       public juce::SettableTooltipClient
        {
        public:
            explicit Detail (PresetBrowserPage& owner) : owner_ (owner) {}
            void paint (juce::Graphics&) override;

            //  Only when the description does not fit the two lines it is
            //  given: the row is the only place it appears, so a truncated one
            //  has no other way to be read.  Answered here rather than stored,
            //  because what is described changes with the loaded preset.
            juce::String getTooltip() override;
        private:
            PresetBrowserPage& owner_;
            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Detail)
        };

        friend class Rail;
        friend class List;
        friend class Detail;

        // ---- the two things that write the filter ---------------------------
        void rescan();                 // the only writer of all_ and dupOf_
        void markDuplicates();         // all_ -> dupOf_, dupCount_ (called by rescan)
        void refilter();               // all_ + the three filters -> folders_, shown_
        void updateStatus();           // the foot line: counts, or the hovered path
        void setHoverDetail (const juce::String& detail);
        void setLibraryFilter (const juce::String& library);
        void setFolderFilter (const juce::String& folder);
        void setStyleFilter (const juce::String& style);
        void showStyleMenu();          // built from what the other filters left
        const Entry* loadedEntry() const;   // the one the foot line describes
        //  How tall the foot line wants to be right now - kDetailTall when the
        //  loaded entry carries a description, kDetailH otherwise.  Asked by
        //  resized(), and re-asked by the poll whenever the loaded preset
        //  changes, because that is the only moment the answer can change.
        int detailHeight() const;
        void loadRow (int row);        // the only caller of importPreset here
        void keepLoadedRowVisible();
        void sizeResults();

        //  Whether the Serum 2 entries are allowed into the list at all.  True
        //  when the switch is on, and true whenever the Serum 2 chip is the one
        //  selected - a filter that names a library must not answer "no preset
        //  matches" about it.  Every place that asks goes through here, so the
        //  switch and the chips cannot contradict each other.
        bool showsSerum2() const;

        //  The columns of a row, in one place so the header drawn above the list
        //  and the rows inside it cannot drift apart.
        static void columnsOf (juce::Rectangle<int> strip,
                               juce::Rectangle<int>& nameCell,
                               juce::Rectangle<int>& styleCell,
                               juce::Rectangle<int>& folderCell,
                               juce::Rectangle<int>& authorCell,
                               juce::Rectangle<int>& dateCell,
                               juce::Rectangle<int>& libCell);

        // ---- text helpers ----------------------------------------------------
        //  The same two the top bar's menu uses, re-stated rather than shared:
        //  they are file-static inside ErraSynthEditor.cpp, and a browser that
        //  reached into the editor's anonymous namespace would be the coupling
        //  the two-hop include above is meant to avoid.
        static juce::String leafName (const juce::String& displayName);
        static juce::String folderOf (const juce::String& relPath);

        //  Capitals with air between them, which is what a small all-caps label
        //  needs to stay legible: at 9px the letters of NAME alone sit 0.9px
        //  apart, so the word reads as a block rather than five letters.
        //
        //  Not asked of the Font: JUCE keeps extraKerningFactor as a Font field
        //  but only the DirectWrite layout path reads it
        //  (juce_win32_DirectWriteTypeLayout.cpp:132), while drawFittedText and
        //  the measured paths lay text out themselves and ignore it. Measured
        //  here instead, so the spacing cannot depend on which draw call was
        //  used - and so the same helper can lay out the date column.
        static void drawTracked (juce::Graphics&, const juce::String& text,
                                 juce::Rectangle<int> area, const juce::Font&,
                                 float tracking, bool rightAligned = false);

        //  Figures at one advance each, so a column of dates has a straight
        //  edge. It moved to osui::drawTabular (UiFont.h) when the readouts
        //  needed it too - a dial being dragged slides a centred number by the
        //  same few pixels this column was ragged by, and two copies of the
        //  measurement would be one copy too many.

        //  Cuts a path in the middle rather than at the end.  The rail is 180px
        //  and a folder can be 122 characters, so something has to go - but the
        //  end is exactly what tells four folders apart ("Halcyon Future Riddim
        //  Vol 1/Drums", ".../Bass"), and an end ellipsis turns them into four
        //  identical rows.  Keeps 40% of the room for the head, 60% for the
        //  tail: the file-system direction is left to right, so the leaf is on
        //  the right and it is the part worth reading.
        static juce::String elideMiddle (const juce::Font&, const juce::String& text,
                                         float maxWidth);

        //  The foot line while the pointer is on a row.  The absolute path comes
        //  first because it is the one spelling the row cannot show: the row
        //  knows the library and the path below it, not which of the four roots
        //  it is on.  Then the two fields only some formats carry, which the
        //  author column can cut but never extend.
        static juce::String hoverText (const ErraSynthAudioProcessor::PresetEntry& e);
        //  Both collapse "nothing known" to an empty string rather than "0 B" or
        //  "1970-01-01": a row for a file that vanished mid-scan should show a
        //  gap, not a wrong number.
        static juce::String sizeText (juce::int64 bytes);
        static juce::String dateText (juce::int64 ms);

        ErraSynthAudioProcessor& proc_;

        juce::TextButton folderMode_ { "Folders" }, styleMode_ { "Styles" }, recent_ { "Recent" };
        juce::TextButton previous_ { "PREV" }, audition_ { "PLAY" }, next_ { "NEXT" };
        juce::TextButton lower_ { "-" }, pitch_ { "C4" }, higher_ { "+" };
        int auditionPitch_ = 60, heldPitch_ = -1;
        void setAuditionPitch (int note)
        {
            stopAudition();
            auditionPitch_ = juce::jlimit (24, 84, note);
            const auto name = juce::MidiMessage::getMidiNoteName (auditionPitch_, true, true, 4);
            pitch_.setButtonText (name);
            lower_.setEnabled (auditionPitch_ > 24);
            higher_.setEnabled (auditionPitch_ < 84);
            audition_.setTooltip ("Hold to audition " + name + ". Release to stop.");
        }
        juce::StringArray history_, recentOrder_, styles_;
        std::map<juce::String, int> styleCounts_;
        int unstyled_ = 0;

        void stopAudition()
        {
            if (heldPitch_ < 0) return;
            const auto note = heldPitch_;
            heldPitch_ = -1;
            pitch_.setToggleState (false, juce::dontSendNotification);
            if (auto* keys = proc_.engine().getKeyboardState())
                keys->noteOff (1, note, 0.0f);
        }

        void audition()
        {
            if (! audition_.isDown()) return stopAudition();
            if (heldPitch_ >= 0 || ! isVisible()) return;
            auto* keys = proc_.engine().getKeyboardState();
            if (! keys || keys->isNoteOnForChannels (0xffff, auditionPitch_)) return;
            heldPitch_ = auditionPitch_;
            keys->noteOn (1, heldPitch_, 0.65f);
            pitch_.setToggleState (true, juce::dontSendNotification);
        }

        juce::TextButton favoritesOnly_ { "FAVORITES" }, reset_ { "RESET" };
        std::set<juce::String> favorites_;
        juce::String loadedPath_, error_;
        int loadedIndex_ = -1;

        static juce::File favoritesFile() { return UiSettings::folder().getChildFile ("preset-favorites.json"); }
        bool readFavorites()
        {
            const auto file = favoritesFile();
            std::set<juce::String> next;
            if (file.existsAsFile())
            {
                const auto data = juce::JSON::parse (file);
                if (! data.isArray()) return false;
                for (const auto& path : *data.getArray())
                {
                    if (! path.isString()) return false;
                    next.insert (path.toString());
                }
            }
            favorites_.swap (next);
            return true;
        }

        bool toggleFavorite (const juce::String& path)
        {
            juce::InterProcessLock lock ("ErraSynthPresetFavorites");
            if (! lock.enter (100)) return false;
            const juce::ScopeGuard unlock { [&] { lock.exit(); } };
            if (! readFavorites()) return false;
            auto next = favorites_;
            if (! next.erase (path)) next.insert (path);
            juce::Array<juce::var> paths;
            for (const auto& item : next) paths.add (item);
            const auto file = favoritesFile();
            if (file.getParentDirectory().createDirectory().failed()) return false;
            juce::TemporaryFile tmp (file);
            if (! tmp.getFile().replaceWithText (juce::JSON::toString (juce::var (paths)))
                || ! tmp.overwriteTargetFileWithTemporary()) return false;
            favorites_.swap (next);
            return true;
        }

        bool matchesSearch (const Entry& e, const juce::StringArray& terms) const
        {
            if (recent_.getToggleState() && ! recentOrder_.contains (e.file.getFullPathName())) return false;
            if (favoritesOnly_.getToggleState() && ! favorites_.count (e.file.getFullPathName())) return false;
            for (const auto& term : terms)
                if (! e.name.containsIgnoreCase (term) && ! e.author.containsIgnoreCase (term)
                    && ! e.style.containsIgnoreCase (term) && ! e.description.containsIgnoreCase (term)
                    && ! e.relPath.containsIgnoreCase (term) && ! e.tags.contains (term, true))
                    return false;
            return true;
        }

        void resolveLoaded()
        {
            loadedIndex_ = -1;
            int match = -1;
            for (int i = 0; i < (int) all_.size(); ++i)
            {
                const auto& e = all_[(size_t) i];
                if (loadedPath_.isNotEmpty())
                {
                    if (e.file.getFullPathName() == loadedPath_) { loadedIndex_ = i; return; }
                }
                else if (loadedName_.isNotEmpty() && (e.name.equalsIgnoreCase (loadedName_)
                         || leafName (e.name).equalsIgnoreCase (loadedName_)))
                    match = match == -1 ? i : -2;
            }
            if (match >= 0) loadedIndex_ = match;
        }

        void step (int delta)
        {
            if (shown_.empty()) return;
            const auto it = std::find (shown_.begin(), shown_.end(), loadedIndex_);
            const int row = it == shown_.end() ? (delta > 0 ? 0 : (int) shown_.size() - 1)
                                               : (int) (it - shown_.begin()) + delta;
            loadRow (row);
        }

        juce::TextEditor    search_;
        juce::TextButton    chips_[5];
        juce::TextButton    refresh_ { "REFRESH" };
        //  The library is two of everything: the four roots overlap by junction,
        //  so 3553 of the 7916 entries are the same file reached twice (measured;
        //  Serum 2 Presets\Presets\S1 Presets is a junction onto the Serum tree).
        //  The switch is on by default and the counts in the foot line always say
        //  how many are folded away - the page reflects the library, it does not
        //  hide what the library is.
        juce::TextButton    hideDups_ { "hide dups" };
        //  Off by default: see the banner's "Serum 2 is hidden until it is asked
        //  for". It sits with the two controls that decide what the library *is*
        //  rather than with the five chips, because it is not a sixth library -
        //  it is a switch about one of them.
        juce::TextButton    showSerum2_ { "show serum 2" };
        //  The style filter, as a menu rather than nine chips: the tool row
        //  already holds two switches and five library chips, and a tenth
        //  control of chip width would push the search box to its minimum at
        //  1080.  Nine roles plus "unlabelled" is also more than a strip can
        //  carry without becoming a second table.
        juce::TextButton    styleButton_ { "STYLE" };

        juce::Rectangle<int> headerArea_;   // the column titles, over the list only

        juce::Viewport      railView_;
        juce::Viewport      listView_;
        std::unique_ptr<Rail> rail_;
        std::unique_ptr<List> list_;
        std::unique_ptr<Detail> detail_;    // the foot line
        int detailH_ = kDetailH;            // the height it was last laid out at

        // The library as it was when the page was last opened. Held rather than
        // re-asked, because asking means either the 750 ms walk or a copy of
        // every entry - see the banner.
        std::vector<Entry>  all_;
        std::vector<int>    shown_;       // indices into all_, after the filters
        juce::StringArray   folders_;     // the rail, after the same filters

        juce::String query_;              // search_, trimmed
        juce::String libraryFilter_;      // empty = all four roots
        juce::String folderFilter_;       // empty = every folder
        juce::String styleFilter_;        // empty = every style; "none" = unlabelled
        juce::String loadedName_;         // what the engine reported last tick
        juce::String hoverDetail_;        // a full path, while the pointer is on a row
        juce::String statusText_;         // the counts, when the pointer is nowhere

        //  Duplicates by resolved path. dupOf_[i] is the index of the entry kept
        //  when all_[i] is the same file reached another way, or -1 when all_[i]
        //  is itself the keeper. Filled once per scan - the resolve is a file
        //  system call, so it is done per folder and memoised: 257 folders cost
        //  51 ms where 7916 files cost 4119 ms (measured on this machine), and
        //  the memoised key agreed with the per-file key on all 7916 of them.
        std::vector<int>    dupOf_;
        int                 dupCount_ = 0;

        //  How many Serum 2 entries the switch is keeping out of the list right
        //  now - after the search, so it says "of the ones you were looking for,
        //  this many are Serum 2" rather than a fixed 626.
        int                 serum2Hidden_ = 0;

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

    inline juce::String PresetBrowserPage::hoverText (const ErraSynthAudioProcessor::PresetEntry& e)
    {
        juce::String s = e.file.getFullPathName();

        if (e.author.isNotEmpty())
            s << "   |   " << e.author;

        //  The description used to be appended here as well, from when it was
        //  not on this strip at all.  It is now the second line of every row of
        //  the foot line and has a tooltip of its own for the long ones, so
        //  repeating it here spent the hover column - which exists to show the
        //  path the row cannot - on text that is already on screen underneath.
        return s;
    }

    //  One decimal for megabytes, none for kilobytes: these are presets, and a
    //  ".5" on a 900 KB file would be noise in a column that exists to answer
    //  "is this the heavyweight one".
    //
    //  ★ juce::String (double, 0) does NOT mean "no decimals" - 0 is the
    //  sentinel for "use the default", which is four, and that is how this
    //  column first read "10.4688 KB". Round to an integer and hand JUCE an int.
    inline juce::String PresetBrowserPage::sizeText (juce::int64 bytes)
    {
        if (bytes <= 0)
            return {};

        if (bytes < 1024)
            return juce::String (bytes) + " B";
        if (bytes < 1024 * 1024)
            return juce::String (juce::roundToInt (bytes / 1024.0)) + " KB";

        return juce::String (bytes / (1024.0 * 1024.0), 1) + " MB";
    }

    inline juce::String PresetBrowserPage::dateText (juce::int64 ms)
    {
        return ms > 0 ? juce::Time (ms).formatted ("%Y-%m-%d") : juce::String();
    }

    inline PresetBrowserPage::PresetBrowserPage (ErraSynthAudioProcessor& p)
        : proc_ (p)
    {
        addAndMakeVisible (search_);
        search_.setComponentID ("presetSearch");
        search_.setTooltip ("Search name, folder, style, author or description. Enter loads the first result. Esc clears search.");
        search_.onEscapeKey = [this] { search_.clear(); };
        search_.onReturnKey = [this] {
            if (! shown_.empty()) { loadRow (0); if (list_->isShowing()) list_->grabKeyboardFocus(); }
        };
        for (auto* b : { &folderMode_, &styleMode_, &recent_, &audition_ })
            addAndMakeVisible (*b);
        for (auto* b : { &folderMode_, &styleMode_ })
        {
            b->setClickingTogglesState (true);
            b->setRadioGroupId (0x6f730002);
            b->onClick = [this] { railView_.setViewPosition (0, 0); refilter(); };
        }
        folderMode_.setToggleState (true, juce::dontSendNotification);
        styleMode_.setTooltip ("Browse by style within the current folder and filters");
        recent_.setClickingTogglesState (true);
        recent_.setTooltip ("Last 32 presets loaded here during this editor session. Reopen Recent to refresh the order.");
        recent_.onClick = [this] {
            // Freeze order while browsing so the arrow keys do not chase a moving row.
            recentOrder_ = history_;
            refilter();
        };
        for (auto* b : { &previous_, &next_, &lower_, &pitch_, &higher_ })
        {
            addAndMakeVisible (*b);
            b->setMouseClickGrabsKeyboardFocus (false);
        }
        previous_.setTooltip ("Previous filtered result (Up)");
        next_.setTooltip ("Next filtered result (Down)");
        lower_.setTooltip ("Audition one octave lower");
        higher_.setTooltip ("Audition one octave higher");
        pitch_.setTooltip ("Reset audition pitch to middle C (C4)");
        previous_.onClick = [this] { step (-1); };
        next_.onClick = [this] { step (1); };
        lower_.onClick = [this] { setAuditionPitch (auditionPitch_ - 12); };
        higher_.onClick = [this] { setAuditionPitch (auditionPitch_ + 12); };
        pitch_.onClick = [this] { setAuditionPitch (60); };
        setAuditionPitch (60);
        audition_.setMouseClickGrabsKeyboardFocus (false);
        audition_.onStateChange = [this] { audition(); };
        addAndMakeVisible (favoritesOnly_);
        favoritesOnly_.setClickingTogglesState (true);
        favoritesOnly_.setTooltip ("Show starred presets. Click a row star to save a favorite without loading it.");
        favoritesOnly_.onClick = [this] { readFavorites(); refilter(); };
        addAndMakeVisible (reset_);
        reset_.setTooltip ("Clear filters and search. Keep saved favorites.");
        reset_.onClick = [this] {
            search_.setText ({}, false);
            query_.clear();
            folderFilter_.clear();
            libraryFilter_.clear();
            chips_[0].setToggleState (true, juce::dontSendNotification);
            recent_.setToggleState (false, juce::dontSendNotification);
            folderMode_.setToggleState (true, juce::dontSendNotification);
            favoritesOnly_.setToggleState (false, juce::dontSendNotification);
            showSerum2_.setToggleState (false, juce::dontSendNotification);
            hideDups_.setToggleState (true, juce::dontSendNotification);
            setStyleFilter ({});
        };
        search_.setTextToShowWhenEmpty ("Search presets", kBodyText.withAlpha (0.7f));
        search_.setFont (labelFont (metrics::kFontTitle));
        search_.onTextChange = [this]
        {
            query_ = search_.getText().trim();
            refilter();
        };

        // One chip per root, plus ALL. A radio group rather than toggles: the
        // filter is one of five, and five checkboxes that can all be off would
        // need a sixth state to mean "everything".
        //  Order is a preference, not a taxonomy: ErraSynth first because it is
        //  the one that is ours, then the two that are a different engine, then
        //  Serum 2 last because it is the one we are still chasing.  The chips
        //  are a radio group over these names, so reordering the array is the
        //  whole change - setLibraryFilter() matches on the button text.
        static const char* const kLibraryNames[] = { "ALL", "ErraSynth", "Vital", "Serum", "Serum 2" };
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
                //  Naming the library is asking for it: a chip that answers
                //  "no preset matches" because a switch two controls to its left
                //  is off would be the page arguing with itself.
                if (juce::String (chips_[i].getButtonText()) == kSerum2Library)
                    showSerum2_.setToggleState (true, juce::dontSendNotification);

                setLibraryFilter (i == 0 ? juce::String() : juce::String (chips_[i].getButtonText()));
            };
        }

        addAndMakeVisible (refresh_);
        refresh_.onClick = [this]
        {
            markLibraryStale();
            rescan();
        };

        addAndMakeVisible (hideDups_);
        hideDups_.setClickingTogglesState (true);
        hideDups_.setToggleState (true, juce::dontSendNotification);
        hideDups_.onClick = [this] { refilter(); };

        //  A latching button rather than a juce::ToggleButton: this row is a strip
        //  of TextButtons (REFRESH, hide dups, the five chips), and a tick box at
        //  15px would be a different control language in the same line. What it
        //  loses in "looks like a checkbox" it keeps in state: a TextButton in
        //  the on state is drawn with buttonOnColourId, so on and off are visible
        //  without reading the label.
        addAndMakeVisible (showSerum2_);
        showSerum2_.setTooltip ("Serum 2 presets are hidden by default. Import support is partial, so some sounds may differ.");
        showSerum2_.setClickingTogglesState (true);
        showSerum2_.setToggleState (false, juce::dontSendNotification);
        showSerum2_.onClick = [this] {
            if (! showSerum2_.getToggleState() && libraryFilter_ == kSerum2Library)
            {
                chips_[0].setToggleState (true, juce::dontSendNotification);
                libraryFilter_.clear();
            }
            refilter();
        };

        //  The style menu. Populated on click from the entries in hand, not
        //  once at startup: the library it describes is whatever the other four
        //  filters left, and a menu that offered "Pad" while the current library
        //  had none would be a trap.
        addAndMakeVisible (styleButton_);
        styleButton_.onClick = [this] { showStyleMenu(); };

        rail_ = std::make_unique<Rail> (*this);
        list_ = std::make_unique<List> (*this);
        detail_ = std::make_unique<Detail> (*this);
        addAndMakeVisible (railView_);
        addAndMakeVisible (listView_);
        addAndMakeVisible (*detail_);
        //  Read-only: a strip that took the click would swallow the one gesture
        //  that matters here, which is clicking a row above it.
        detail_->setInterceptsMouseClicks (false, false);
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
        //  `skinColour` and not `setColour`, which is what these three were.
        //
        //  The difference is not bookkeeping. `setColour` writes a value and
        //  nothing else, so the field was whatever the table said at the moment
        //  this page was built - and, worse, the designer had no record to read
        //  back: a click on the search box resolved to the page behind it and
        //  offered `pageBg`. Measured off the running build, that box was
        //  291x27 px that did not move when its own slot was pushed to magenta,
        //  and it was the largest patch on the whole window in that state.
        //  `skinColour` writes the same value *and* records the slot, so the
        //  tree walk puts it back and a click in the designer opens `fieldBg`.
        ostheme::skinColour (search_, juce::TextEditor::backgroundColourId, kFieldBg);
        ostheme::skinColour (search_, juce::TextEditor::outlineColourId,    kBorder);
        ostheme::skinColour (search_, juce::TextEditor::textColourId,       kBodyText);
        //  The placeholder colour is not a colour *property* - it is an argument
        //  to setTextToShowWhenEmpty, taken by value - so skinColour has no key
        //  to record it under and the tree walk cannot put it back. Same
        //  reasoning as the setFont next to it, and the same fix: say it again.
        //  Without this the word "search" kept the previous skin's placeholder
        //  colour (266 px on a NeuLight -> stock switch, and the only thing left
        //  on the page).
        search_.setTextToShowWhenEmpty ("Search presets", kBodyText.withAlpha (0.7f));

        //  The toggled chips. A TextButton in the on state is drawn from
        //  `buttonOnColourId` (juce_TextButton.cpp:60), and nothing in this page
        //  ever named that id - so the selected chip was painted from whichever
        //  colour LookAndFeel_V4 happened to be born with. Off chips followed
        //  the skin and the selected one did not, which is the exact shape of
        //  "everything works except this one little thing": measured on the
        //  page, 72x15 px of pill that stayed put while its five neighbours all
        //  moved. RecordingPage's REC button and the designer's own buttons
        //  already name it (kDanger, kAccentOsc); this is the same fix on the
        //  same id.
        //
        //  The face is `headingText` and not `headingBg`, and that pair is the
        //  point. A selected chip has to out-shout its neighbours, which means
        //  inverting: the face takes the colour this palette reserves for text
        //  on a heading, and the label takes the heading's own ground. Both are
        //  dark-on-light or light-on-dark *by construction*, so the pair stays
        //  readable on every skin without a contrast test. `headingBg` as the
        //  face was the first try and was measurably wrong: on the light skin
        //  the selected chip came out 10 levels from the unselected ones and the
        //  state disappeared.
        for (auto* b : { &hideDups_, &showSerum2_, &favoritesOnly_, &folderMode_, &styleMode_, &recent_, &pitch_ })
        {
            ostheme::skinColour (*b, juce::TextButton::buttonOnColourId, kHeadingText);
            ostheme::skinColour (*b, juce::TextButton::textColourOnId, kHeadingBg);
        }

        for (auto& chip : chips_)
        {
            ostheme::skinColour (chip, juce::TextButton::buttonOnColourId, kHeadingText);
            ostheme::skinColour (chip, juce::TextButton::textColourOnId, kHeadingBg);
        }
        repaint();
    }

    inline void PresetBrowserPage::markLibraryStale()
    {
        stale_ = true;
    }

    inline void PresetBrowserPage::visibilityChanged()
    {
        if (! isShowing()) stopAudition();
        //  The scan is 750 ms, so it is paid where a user asked for the page
        //  rather than on a timer. Switching tabs hides and shows the content
        //  component, so this fires on every return to the tab - which is also
        //  the moment the list may have gone stale under it (a preset saved
        //  from the top bar, an import that converted a Serum file).
        if (isShowing() && stale_)
            rescan();
        else if (isShowing())
        {
            const auto previous = favorites_;
            if (readFavorites() && previous != favorites_) refilter();
        }
    }

    inline void PresetBrowserPage::rescan()
    {
        all_ = ErraSynthAudioProcessor::scanPresetLibrary();
        stale_ = false;
        scanned_ = true;

        readFavorites();
        resolveLoaded();
        markDuplicates();
        if (getWidth() > 0 && detailHeight() != detailH_) resized();

        //  A preset that is no longer there must not stay selected, or the rail
        //  would filter to nothing and the page would look broken.
        refilter();
    }

    inline void PresetBrowserPage::markDuplicates()
    {
        //  Kept after the scanner started pruning links (collectPresets in
        //  PluginProcessor.cpp): that fix removes the one overlap this machine
        //  had, but a root pair can still overlap in ways the scan cannot see -
        //  two SETTINGS paths beneath one another, a copy made by hand.  This is
        //  the net under that, and it now costs nothing because it finds nothing.
        //
        //  What it was built for: Serum 2 Presets\Presets\S1 Presets is a
        //  junction onto the Serum tree, so the walk (findChildFiles follows it
        //  by default) reported every Serum preset a second time under the
        //  Serum 2 root.  Measured then: 7916 entries, 4362 distinct files,
        //  3553 duplicates, and every one of the 3553 groups was the same
        //  preset under the names "Serum" and "Serum 2" - the Serum 2 side
        //  always arriving through "S1 Presets".
        //
        //  The test is where the file really is, because the two paths differ
        //  and the names are identical. File::getLinkedTarget() is the one API
        //  for that on Windows (juce_Files_windows.cpp :954 - CreateFile with
        //  FILE_FLAG_BACKUP_SEMANTICS, then GetFinalPathNameByHandle), and it is
        //  called per *folder* and memoised: 257 calls, 51 ms, against 7916
        //  calls and 4119 ms if it were done per file.
        dupOf_.assign (all_.size(), -1);
        dupCount_ = 0;

        const auto sep = juce::String (juce::File::getSeparatorChar());
        std::map<juce::String, juce::String> folderCanon;
        std::map<juce::String, int> keeper;

        for (int i = 0; i < (int) all_.size(); ++i)
        {
            const auto full = all_[(size_t) i].file.getFullPathName();
            const int slash = full.lastIndexOfChar (juce::File::getSeparatorChar());
            const auto dir  = slash < 0 ? juce::String() : full.substring (0, slash);
            const auto leaf = slash < 0 ? full : full.substring (slash + 1);

            auto it = folderCanon.find (dir);
            if (it == folderCanon.end())
                it = folderCanon.emplace (dir, juce::File (dir).getLinkedTarget().getFullPathName()).first;

            const auto key = it->second + sep + leaf;

            auto k = keeper.find (key);
            if (k == keeper.end())
            {
                keeper.emplace (key, i);
                continue;
            }

            //  Same file twice. Keep the one that is *not* reached through the
            //  junction, so the survivor is the entry whose library and folder
            //  are the file's own - measured to be possible for all 3553 groups.
            const int held = k->second;
            const bool heldIsLink = all_[(size_t) held].relPath.contains ("S1 Presets");
            const bool thisIsLink = all_[(size_t) i].relPath.contains ("S1 Presets");

            if (heldIsLink && ! thisIsLink)
            {
                dupOf_[(size_t) held] = i;
                dupOf_[(size_t) i] = -1;
                k->second = i;
            }
            else
            {
                dupOf_[(size_t) i] = held;
            }

            ++dupCount_;
        }
    }

    inline void PresetBrowserPage::refilter()
    {
        const auto terms = juce::StringArray::fromTokens (query_, true);
        if (list_) list_->clearHover();
        hoverDetail_.clear();
        error_.clear();

        styles_.clear();
        styleCounts_.clear();
        unstyled_ = 0;
        folders_.clear();
        shown_.clear();
        serum2Hidden_ = 0;

        for (int i = 0; i < (int) all_.size(); ++i)
        {
            const auto& e = all_[(size_t) i];

            if (libraryFilter_.isNotEmpty() && e.library != libraryFilter_)
                continue;
            //  Folded away when the switch is on. Skipped here rather than at the
            //  scan so that turning the switch off is instant, and so the rail is
            //  built from what is actually on screen - otherwise it would list
            //  the junction's folders beside their originals with nothing in them.
            if (hideDups_.getToggleState() && (size_t) i < dupOf_.size() && dupOf_[(size_t) i] >= 0)
                continue;
            if (! matchesSearch (e, terms)) continue;

            const auto folder = folderOf (e.relPath);
            const bool matchesFolder = folderFilter_.isEmpty() || folder == folderFilter_;
            if (matchesFolder && (e.library != kSerum2Library || showsSerum2()))
            {
                if (e.styleFrom == Entry::styleNone) ++unstyled_;
                else ++styleCounts_[e.style];
            }
            if (styleFilter_.isNotEmpty() && (styleFilter_.equalsIgnoreCase ("none")
                    ? e.styleFrom != Entry::styleNone : ! e.style.equalsIgnoreCase (styleFilter_)))
                continue;

            //  Serum 2 last of the three filters, because it has to be counted
            //  *after* the search: "12 serum 2 hidden" while a search is running
            //  should mean twelve of the matches, not twelve of the library.
            //  It is still ahead of the rail, so a folder that holds nothing but
            //  Serum 2 presets does not appear as a dead end.
            if (e.library == kSerum2Library && ! showsSerum2())
            {
                ++serum2Hidden_;
                continue;
            }

            //  The rail is built from the library and the search alone, never
            //  from the folder that happens to be selected. Built after the
            //  folder test it would collapse to that one row as soon as a folder
            //  was picked, leaving no way back except the ALL FOLDERS row.
            if (rail_ != nullptr && folder.isNotEmpty() && ! folders_.contains (folder))
                folders_.add (folder);

            if (folderFilter_.isNotEmpty() && folder != folderFilter_)
                continue;

            shown_.push_back (i);
        }

        //  Sorted so the rail reads as a table of contents rather than in scan
        //  order, which follows the filesystem.
        folders_.sort (true);
        for (const auto& entry : styleCounts_) styles_.add (entry.first);
        if (unstyled_ > 0) styles_.add ("none");
        if (recent_.getToggleState())
            std::stable_sort (shown_.begin(), shown_.end(), [this] (int a, int b) {
                return recentOrder_.indexOf (all_[(size_t) a].file.getFullPathName())
                     < recentOrder_.indexOf (all_[(size_t) b].file.getFullPathName());
            });

        //  The folder the selection pointed at can have been filtered away by a
        //  library change; fall back to every folder rather than showing none.
        //  Clearing the filter is not enough on its own: every entry above was
        //  already skipped by the folder test, so shown_ is empty and the list
        //  would sit on "no preset matches" until the user clicked the same chip
        //  a second time. Re-run with the filter gone and let that pass fill in.
        if (folderFilter_.isNotEmpty() && ! folders_.contains (folderFilter_))
        {
            folderFilter_.clear();
            refilter();
            return;
        }

        //  The foot line, not a corner of the tool row: it has to be able to
        //  spell out a whole path, which is what hovering a row puts there.
        updateStatus();
        sizeResults();
    }

    inline void PresetBrowserPage::sizeResults()
    {
        if (rail_ != nullptr)
        {
            rail_->setSize (kRailW - (rail_->rows() * kRowH > railView_.getHeight() ? railView_.getScrollBarThickness() : 0),
                            juce::jmax (1, rail_->rows()) * kRowH);
            rail_->repaint();
        }
        if (list_ != nullptr)
        {
            list_->setSize (listView_.getWidth() - (list_->rows() * kRowH > listView_.getHeight() ? listView_.getScrollBarThickness() : 0),
                            juce::jmax (1, list_->rows()) * kRowH);
            list_->repaint();
        }
        keepLoadedRowVisible();
        repaint (headerArea_);
        repaint (kEdge, getHeight() - kEdge - kDetailTall, kRailW, 20);
    }

    inline void PresetBrowserPage::setLibraryFilter (const juce::String& library)
    {
        libraryFilter_ = library;
        refilter();
    }

    inline bool PresetBrowserPage::showsSerum2() const
    {
        return showSerum2_.getToggleState() || libraryFilter_ == kSerum2Library;
    }

    inline void PresetBrowserPage::updateStatus()
    {
        //  One line with two jobs. Normally the counts; while the pointer is over
        //  a row, that row's file in full. It is the only place a 122 character
        //  folder or a library root can be read whole - the rail is 208px and the
        //  folder column is 466, and both clip.
        if (hoverDetail_.isNotEmpty())
        {
            statusText_ = hoverDetail_;
            if (detail_ != nullptr)
                detail_->repaint();
            return;
        }

        juce::String text = shown_.empty()
                              ? (scanned_ ? juce::String ("no preset matches") : juce::String())
                              : juce::String ((int) shown_.size()) + " of " + juce::String ((int) all_.size());

        //  How many the switch is folding away, always in words: the page shows
        //  the library, so the library's duplications may be hidden from the list
        //  but not from the reader.
        if (dupCount_ > 0 && ! all_.empty())
            text << "  ·  " << dupCount_
                 << (hideDups_.getToggleState() ? " dups hidden" : " dups shown");

        //  The same honesty for the switch that keeps Serum 2 out of every view
        //  it was not asked for. It reads as zero only when the library being
        //  shown *is* Serum 2, or when the search matched none.
        if (serum2Hidden_ > 0)
        {
            //  A search that matched only Serum 2 presets would otherwise report
            //  "no preset matches" while holding the answer behind a switch two
            //  controls to the left - a dead end that reads as a bug.
            if (shown_.empty() && scanned_ && ! showsSerum2())
                text = juce::String (serum2Hidden_)
                     + (serum2Hidden_ == 1 ? " match is serum 2" : " matches are all serum 2")
                     + " - turn on \"show serum 2\"";
            else
                text << "  ·  " << serum2Hidden_ << " Serum 2 hidden (partial support)";
        }

        statusText_ = text;
        if (detail_ != nullptr)
            detail_->repaint();
    }

    inline void PresetBrowserPage::setHoverDetail (const juce::String& detail)
    {
        if (detail == hoverDetail_)
            return;
        hoverDetail_ = detail;
        updateStatus();
    }

    inline void PresetBrowserPage::columnsOf (juce::Rectangle<int> strip,
                                              juce::Rectangle<int>& nameCell,
                                              juce::Rectangle<int>& styleCell,
                                              juce::Rectangle<int>& folderCell,
                                              juce::Rectangle<int>& authorCell,
                                              juce::Rectangle<int>& dateCell,
                                              juce::Rectangle<int>& libCell)
    {
        auto cells = strip.reduced (8, 0).withTrimmedLeft (24);
        libCell  = cells.removeFromRight (kLibW);
        //  The date sits between the folder and the library, right-aligned like
        //  the library: a column of numbers reads as a magnitude only when the
        //  digits line up.  Taking them off the right is what keeps the folder
        //  column anchored - it is the one that has to absorb whatever width is
        //  left over.  Size used to sit beside it and no longer does: "278 KB"
        //  is a file property, not a patch property, and it answered a question
        //  nobody asks while choosing a sound.  The foot line carries it now.
        dateCell = cells.removeFromRight (strip.getWidth() < 730 ? 0 : kDateW);
        //  The author goes next to the folder rather than next to the numbers:
        //  both are text about the preset, and a name reads as a caption to the
        //  path it was written under.
        authorCell = cells.removeFromRight (strip.getWidth() < 730 ? 88 : kAuthorW);
        //  The name is a fixed width and comes first, because it is what the
        //  row is filed under; style follows it, in front of the folder.  Both
        //  orders were tried: style first read as a prefix to the name, which it
        //  is not.
        nameCell  = cells.removeFromLeft (juce::jmin (kNameW, juce::jmax (80, cells.getWidth() - 160)));
        //  Style is a short, fixed vocabulary, so it takes a fixed width.
        styleCell = cells.removeFromLeft (juce::jmin (kStyleW, juce::jmax (0, cells.getWidth() - 120)));
        folderCell = cells;
    }

    //  One measurement, then one draw per character. The alternative - asking
    //  the Font for a kerning factor and hoping every draw call honours it - was
    //  measured and does not hold across drawText and drawFittedText.
    inline void PresetBrowserPage::drawTracked (juce::Graphics& g, const juce::String& text,
                                                juce::Rectangle<int> area, const juce::Font& font,
                                                float tracking, bool rightAligned)
    {
        if (text.isEmpty())
            return;

        //  charPointer rather than substring(i, i+1): a surrogate pair survives
        //  the walk, and the label vocabulary is not guaranteed to stay ASCII.
        float total = 0.0f;
        int   count = 0;

        //  getAndAdvance() moves the pointer, so the loop must not also ++ it.
        for (auto p = text.getCharPointer(); ! p.isEmpty(); )
        {
            total += font.getStringWidthFloat (juce::String::charToString (p.getAndAdvance()));
            ++count;
        }

        total += tracking * (float) (count - 1);

        //  Wider than the cell: the spacing was the whole point, but a label that
        //  no longer fits is worse than a tight one. Hand it back to drawText.
        if (total > (float) area.getWidth())
        {
            g.setFont (font);
            g.drawText (text, area, rightAligned ? juce::Justification::centredRight
                                                 : juce::Justification::centredLeft, false);
            return;
        }

        float x = (float) area.getX() + (rightAligned ? (float) area.getWidth() - total : 0.0f);
        const float h = (float) area.getHeight();

        g.setFont (font);

        for (auto p = text.getCharPointer(); ! p.isEmpty(); )
        {
            const auto ch = juce::String::charToString (p.getAndAdvance());
            const float w  = font.getStringWidthFloat (ch);

            //  Two pixels of slack in the box: drawText lays the glyph out from
            //  the box's left edge, and a box measured exactly to the advance
            //  clips the right-hand curve of a character on some faces.
            g.drawText (ch, juce::Rectangle<float> (x, (float) area.getY(), w + 2.0f, h)
                               .toNearestInt(),
                        juce::Justification::centredLeft, false);

            x += w + tracking;
        }
    }


    inline juce::String PresetBrowserPage::elideMiddle (const juce::Font& font,
                                                        const juce::String& text,
                                                        float maxWidth)
    {
        if (text.isEmpty() || font.getStringWidthFloat (text) <= maxWidth)
            return text;

        //  From a code point rather than a literal, for the reason the middle
        //  dot in the foot line gives: MSVC reads a non-BOM source file in the
        //  system code page unless /utf-8 is on.
        const auto ellipsis = juce::String::charToString ((juce::juce_wchar) 0x2026);

        //  A character-level cut is the last resort, because these strings are
        //  paths and a cut at an arbitrary index lands inside a word: it turned
        //  "Billain/Presets/Factory Presets" into "Billain/Pre...ts/Factory
        //  Presets", which is longer than what it saved and reads as a typo.
        //  Cutting at the separators instead keeps the two segments that
        //  identify a folder - which tree it is in, and which folder - and
        //  drops what is between them, which is the boilerplate ("Presets",
        //  "Factory") every one of these paths shares.
        const auto parts = juce::StringArray::fromTokens (text, "/", "");

        if (parts.size() >= 2)
        {
            const auto leaf = parts[parts.size() - 1];
            const auto gap  = "/" + ellipsis + "/";
            const auto gapAndLeaf = font.getStringWidthFloat (gap + leaf);

            //  The head gets a fixed share of the width, not everything the leaf
            //  leaves over. Given the leftover, two folders in the same library
            //  cut their common prefix at two different places - "Halcyon
            //  Futur.../Aweminus" above "Halcyon Future .../Oolacile" - and a
            //  column that ragged reads as a layout fault rather than as two
            //  names. A fixed share also means a short library name is shown
            //  whole instead of being cut short to make room it does not need.
            const auto room = juce::jmin (maxWidth * 0.48f, maxWidth - gapAndLeaf);

            if (room > font.getStringWidthFloat (ellipsis))
            {
                //  Whole segment when it fits, otherwise a tail-cut of it: a
                //  library is recognised from its start, unlike a leaf.
                if (font.getStringWidthFloat (parts[0]) <= room)
                    return parts[0] + gap + leaf;

                int lo = 1, hi = parts[0].length();
                int best = 0;

                while (lo <= hi)
                {
                    const int mid = (lo + hi) / 2;

                    if (font.getStringWidthFloat (parts[0].substring (0, mid) + ellipsis)
                          <= room)
                    {
                        best = mid;
                        lo = mid + 1;
                    }
                    else
                    {
                        hi = mid - 1;
                    }
                }

                if (best > 0)
                    return parts[0].substring (0, best) + ellipsis + gap + leaf;
            }
        }

        int lo = 0, hi = text.length();
        juce::String best = ellipsis;

        //  The width of a candidate is monotone in how many characters it keeps,
        //  so one binary search finds the longest that fits.
        while (lo <= hi)
        {
            const int keep = (lo + hi) / 2;
            const int head = (keep * 2) / 5;
            const int tail = keep - head;

            const auto candidate = text.substring (0, head) + ellipsis
                                     + text.substring (text.length() - tail);

            if (font.getStringWidthFloat (candidate) <= maxWidth)
            {
                best = candidate;
                lo = keep + 1;
            }
            else
            {
                hi = keep - 1;
            }
        }

        return best;
    }

    inline void PresetBrowserPage::setFolderFilter (const juce::String& folder)
    {
        folderFilter_ = folder;
        refilter();
    }

    inline void PresetBrowserPage::setStyleFilter (const juce::String& style)
    {
        styleFilter_ = style;
        //  The button says what is filtered rather than staying "STYLE": a
        //  filter that is on and does not say so is indistinguishable from an
        //  empty library, which is the one mistake this control can make.
        styleButton_.setButtonText (style.isEmpty()            ? "STYLE"
                                  : style.equalsIgnoreCase ("none") ? "no style"
                                                                    : style);
        refilter();
    }

    inline void PresetBrowserPage::showStyleMenu()
    {
        //  Counted through the other filters but not through this one, so the
        //  menu describes the library as it stands and never collapses to the
        //  single entry already chosen - the same rule the rail follows.
        const auto& tally = styleCounts_;
        const int unstyled = unstyled_;

        juce::PopupMenu menu;
        menu.addItem (1, "all styles", true, styleFilter_.isEmpty());

        std::vector<juce::String> names;
        int id = 2;

        if (! tally.empty())
            menu.addSeparator();

        for (const auto& [name, n] : tally)
        {
            menu.addItem (id, name + "   (" + juce::String (n) + ")", true, styleFilter_ == name);
            names.push_back (name);
            ++id;
        }

        //  "No style" is a real answer here and not a failure: 2228 of the 4388
        //  entries on this machine have none, so hiding the empty ones would
        //  make a filter that looks broken. Vital never needs this row because
        //  65% of its library states a style; ours is 49%.
        if (unstyled > 0)
        {
            menu.addSeparator();
            menu.addItem (999, "no style   (" + juce::String (unstyled) + ")", true,
                          styleFilter_.equalsIgnoreCase ("none"));
        }

        //  Was a bare showMenuAsync: the only menu in the editor that never told
        //  its window to use this LookAndFeel, so it drew V4's dark plate in
        //  17px Arial over the light interface. See ui/Menu.h.
        osui::menu::show (menu, styleButton_,
                          [this, names] (int result)
                          {
                              if (result == 0)
                                  return;

                                if (result == 1)
                                {
                                    setStyleFilter ({});
                                    return;
                                }

                                if (result == 999)
                                {
                                    setStyleFilter ("none");
                                    return;
                                }

                                const int index = result - 2;
                                if (index >= 0 && index < (int) names.size())
                                    setStyleFilter (names[(size_t) index]);
                            });
    }

    inline const ErraSynthAudioProcessor::PresetEntry* PresetBrowserPage::loadedEntry() const
    {
        return loadedIndex_ >= 0 ? &all_[(size_t) loadedIndex_] : nullptr;
    }

    inline int PresetBrowserPage::detailHeight() const
    {
        const auto* e = loadedEntry();
        return (e != nullptr && e->description.isNotEmpty()) ? kDetailTall : kDetailH;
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
        const int index = shown_[(size_t) row];
        const auto file = all_[(size_t) index].file;
        stopAudition();
        if (! proc_.importPreset (file))
        {
            error_ = "Could not load " + file.getFileName() + ". Check the file or refresh the library.";
            detail_->repaint();
            return;
        }
        error_.clear();
        loadedPath_ = file.getFullPathName();
        history_.removeString (loadedPath_);
        history_.insert (0, loadedPath_);
        if (history_.size() > 32) history_.remove (32);
        loadedIndex_ = index;
        loadedName_ = proc_.engine().getPresetName();
        if (detailHeight() != detailH_) resized();
        keepLoadedRowVisible();

        if (list_ != nullptr)
            list_->repaint();
        if (rail_ != nullptr)
            rail_->repaint();
        if (detail_ != nullptr)
            detail_->repaint();
    }

    inline void PresetBrowserPage::keepLoadedRowVisible()
    {
        const auto it = std::find (shown_.begin(), shown_.end(), loadedIndex_);
        previous_.setEnabled (! shown_.empty() && it != shown_.begin());
        next_.setEnabled (! shown_.empty() && (it == shown_.end() || it + 1 != shown_.end()));
        if (list_ == nullptr || listView_.getHeight() <= 0 || it == shown_.end())
            return;

        const int y = (int) (it - shown_.begin()) * kRowH;
        const int top = listView_.getViewPositionY();
        if (y < top) listView_.setViewPosition (0, y);
        else if (y + kRowH > top + listView_.getHeight())
            listView_.setViewPosition (0, y + kRowH - listView_.getHeight());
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

        stopAudition();
        loadedName_ = now;
        loadedPath_.clear();
        error_.clear();
        resolveLoaded();
        keepLoadedRowVisible();

        //  The foot line is taller when the new preset has something to say, so
        //  a change of preset can change the page's layout and not just its
        //  pixels.  Only re-laid-out when the answer actually moved: this runs
        //  at 20 Hz and a needless resized() would re-bound every row on every
        //  tick.
        if (const int wanted = detailHeight(); wanted != detailH_)
        {
            detailH_ = wanted;
            resized();
        }

        if (list_ != nullptr)
            list_->repaint();
        if (rail_ != nullptr)
            rail_->repaint();
        if (detail_ != nullptr)
            detail_->repaint();
    }

    inline void PresetBrowserPage::paint (juce::Graphics& g)
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)

        g.fillAll (kPageBg);
        auto count = juce::Rectangle<int> (kEdge + 4, getHeight() - kEdge - kDetailTall, kRailW - 8, 20);
        g.setColour (kBodyText);
        g.setFont (labelFont (11.5f));
        g.drawText (juce::String ((int) shown_.size()) + " of " + juce::String ((int) all_.size()),
                    count, juce::Justification::centredRight);
        g.drawText ("RESULTS", count.removeFromLeft (60), juce::Justification::centredLeft);
        const auto tool = juce::Rectangle<int> (kEdge, kEdge, getWidth() - 2 * kEdge, getWidth() < 1060 ? 60 : kToolH).toFloat();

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

        //  The column titles, over the list only - the rail's own row 0 is its
        //  header ("ALL FOLDERS"). Without them a cut-off folder reads as the
        //  whole folder, which is exactly the wrong conclusion about a column
        //  whose content is 40 characters at the median and 122 at the worst.
        if (! headerArea_.isEmpty())
        {
            juce::Rectangle<int> nameCell, styleCell, folderCell, authorCell, dateCell, libCell;
            columnsOf (headerArea_.withWidth (list_->getWidth()), nameCell, styleCell, folderCell, authorCell, dateCell, libCell);

            const auto titleFont = labelFont (10.5f);
            const float track = 0.5f;

            g.setColour (kBodyText.withAlpha (0.95f));

            drawTracked (g, "NAME",    nameCell,   titleFont, track);
            drawTracked (g, "STYLE",   styleCell,  titleFont, track);
            drawTracked (g, "FOLDER",  folderCell, titleFont, track);
            drawTracked (g, "AUTHOR",  authorCell, titleFont, track);
            drawTracked (g, "DATE",    dateCell,   titleFont, track, true);
            drawTracked (g, "LIBRARY", libCell,    titleFont, track, true);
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
        const bool narrow = getWidth() < 1060;
        auto filters = narrow ? r.removeFromTop (kToolH).reduced (6, 0) : tool;
        if (! narrow) tool.removeFromRight (720);
        reset_.setBounds (tool.removeFromRight (56).reduced (2, 3));
        favoritesOnly_.setBounds (tool.removeFromRight (88).reduced (2, 3));
        search_.setBounds (tool.reduced (2, 2));
        if (! narrow) filters = filters.withTrimmedLeft (filters.getWidth() - 720);
        styleButton_.setBounds (filters.removeFromLeft (kStyleBtnW).reduced (2, 3));
        for (auto& chip : chips_)
            chip.setBounds (filters.removeFromLeft (kChipW).reduced (1, 3));
        refresh_.setBounds (filters.removeFromRight (78).reduced (2, 3));
        showSerum2_.setBounds (filters.removeFromRight (kSerum2W).reduced (2, 3));
        hideDups_.setBounds (filters.removeFromRight (86).reduced (2, 3));

        r.removeFromTop (8);

        //  The foot line spans the page: it carries a whole path while the
        //  pointer is over a row, so it must not be as narrow as the corner it
        //  used to sit in.  Its height is whatever the loaded preset asks for -
        //  see detailHeight() - so the cached value is refreshed here, which is
        //  the one place that lays it out.
        detailH_ = detailHeight();

        const auto foot = r.removeFromBottom (detailH_);
        if (detail_ != nullptr)
            detail_->setBounds (foot);
        r.removeFromBottom (4);

        auto rail = r.removeFromLeft (kRailW);
        auto tabs = rail.removeFromTop (28);
        folderMode_.setBounds (tabs.removeFromLeft (62).reduced (1, 2));
        styleMode_.setBounds (tabs.removeFromLeft (56).reduced (1, 2));
        recent_.setBounds (tabs.reduced (1, 2));
        // Keep all six targets stationary when a description appears or disappears.
        railView_.setBounds (rail.withTrimmedBottom (kDetailTall - detailH_));
        auto controls = foot.withTop (foot.getBottom() - kDetailTall).withWidth (kRailW);
        auto buttons = controls.removeFromBottom (29);
        previous_.setBounds (buttons.removeFromLeft (56).reduced (1, 1));
        next_.setBounds (buttons.removeFromRight (56).reduced (1, 1));
        audition_.setBounds (buttons.reduced (2, 1));
        auto pitch = controls.removeFromBottom (25);
        lower_.setBounds (pitch.removeFromLeft (30).reduced (1, 1));
        higher_.setBounds (pitch.removeFromRight (30).reduced (1, 1));
        pitch_.setBounds (pitch.reduced (2, 1));
        r.removeFromLeft (8);

        headerArea_ = r.removeFromTop (kHeadH);
        // Keep the last result fully readable at rest, including with the tall detail pane.
        if (r.getHeight() >= kRowH)
            r.setHeight (r.getHeight() / kRowH * kRowH);
        listView_.setBounds (r);

        // A description changing height must not re-run the library search.
        sizeResults();
    }

    // ------------------------------------------------------------------------
    //  The rail. Row 0 is "all folders"; the rest are folders_ in order. A flat
    //  list rather than a tree, for the reason the class comment gives.
    // ------------------------------------------------------------------------
    inline int PresetBrowserPage::Rail::rows() const
    {
        return (owner_.styleMode_.getToggleState() ? owner_.styles_ : owner_.folders_).size() + 1;
    }

    inline void PresetBrowserPage::Rail::paint (juce::Graphics& g)
    {
        ostheme::SectionScope sectionScope (*this);

        const auto rowFont = labelFont (metrics::kFontTitle);
        g.setFont (rowFont);

        const int count = rows();
        const auto clip = g.getClipBounds();
        for (int i = juce::jmax (0, clip.getY() / kRowH); i < juce::jmin (count, clip.getBottom() / kRowH + 1); ++i)
        {
            const bool isAll = (i == 0);
            const bool byStyle = owner_.styleMode_.getToggleState();
            const auto& filter = byStyle ? owner_.styleFilter_ : owner_.folderFilter_;
            const auto& entries = byStyle ? owner_.styles_ : owner_.folders_;
            const auto key = isAll ? juce::String() : entries[i - 1];
            const auto folder = isAll ? juce::String (byStyle ? "ALL STYLES" : "ALL FOLDERS")
                                      : (byStyle && key == "none" ? juce::String ("No style") : key);
            const bool selected = filter == key;

            juce::Rectangle<int> row (0, i * kRowH, getWidth(), kRowH);

            if (selected)
            {
                g.setColour (kAccentOsc.base.withAlpha (0.14f));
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
                //  Same ink as a preset name rather than the palette's off tone:
                //  a folder is a thing to click, not a caption, and offText put it
                //  at 2.2:1 - the same hole the list's field columns were in.
                g.setColour (kBodyText.withAlpha (isAll ? 1.0f : 0.86f));
            }

            //  Indented past the selection bar so the bar reads as attached to
            //  the row rather than as a divider between two of them.
            auto text = row.reduced (8, 0);
            if (! isAll)
                text.removeFromLeft (10);
            if (byStyle && ! isAll)
            {
                const int total = key == "none" ? owner_.unstyled_ : owner_.styleCounts_.at (key);
                g.drawText (juce::String (total), text.removeFromRight (40), juce::Justification::centredRight);
            }

            //  Cut in the middle rather than at the end, and drawn whole rather
            //  than left to drawText's end ellipsis: the tail of a folder path is
            //  the part that distinguishes it from its siblings, and an end
            //  ellipsis spends the 180px showing four identical prefixes.
            g.drawText (PresetBrowserPage::elideMiddle (rowFont, folder,
                                                        (float) text.getWidth() - 2.0f),
                        text, juce::Justification::centredLeft, false);
        }
    }

    inline void PresetBrowserPage::Rail::mouseDown (const juce::MouseEvent& e)
    {
        const int i = rowAt (e.getPosition());
        if (i < 0 || i >= rows())
            return;

        if (owner_.styleMode_.getToggleState())
            owner_.setStyleFilter (i == 0 ? juce::String() : owner_.styles_[i - 1]);
        else
            owner_.setFolderFilter (i == 0 ? juce::String() : owner_.folders_[i - 1]);
        repaint();
    }

    inline void PresetBrowserPage::Rail::mouseMove (const juce::MouseEvent& e)
    {
        const int i = rowAt (e.getPosition());
        if (i != hover_)
        {
            hover_ = (i >= 0 && i < rows()) ? i : -1;
            repaint();
        }

        //  The rail is 208px and the folder it shows can be 122 characters, so
        //  the same foot line spells it out - with the library in front of it when
        //  a chip is narrowing the list, because then the folder alone does not
        //  say which tree it is in.
        setMouseCursor (hover_ >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        if (owner_.styleMode_.getToggleState())
        {
            owner_.setHoverDetail ({});
            return;
        }
        const bool onAFolder = (hover_ > 0 && hover_ <= owner_.folders_.size());
        owner_.setHoverDetail (onAFolder
                                 ? (owner_.libraryFilter_.isNotEmpty()
                                      ? owner_.libraryFilter_ + "  /  " + owner_.folders_[hover_ - 1]
                                      : owner_.folders_[hover_ - 1])
                                 : juce::String());
    }

    inline void PresetBrowserPage::Rail::mouseExit (const juce::MouseEvent&)
    {
        owner_.setHoverDetail (juce::String());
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
            g.setColour (kBodyText.withAlpha (0.86f));
            g.drawText (! owner_.scanned_ ? "Opening the library..." : owner_.recent_.getToggleState() && owner_.recentOrder_.isEmpty() ? "No recent presets. Turn off Recent and load a preset here." : owner_.favoritesOnly_.getToggleState() && owner_.favorites_.empty() ? "No favorites yet. Turn off Favorites and click a star to save a preset." : "No matches. Reset filters or try another search.",
                        getLocalBounds(), juce::Justification::centred, false);
            return;
        }

        const auto clip = g.getClipBounds();
        for (int i = juce::jmax (0, clip.getY() / kRowH); i < juce::jmin (count, clip.getBottom() / kRowH + 1); ++i)
        {
            const int index = owner_.shown_[(size_t) i];
            const auto& e = owner_.all_[(size_t) index];
            const bool loaded = index == owner_.loadedIndex_;

            juce::Rectangle<int> row (0, i * kRowH, getWidth(), kRowH);

            if (loaded)
            {
                g.setColour (kAccentOsc.base.withAlpha (0.14f));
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
                g.setColour (kAccentOsc.base);
                g.fillRect (juce::Rectangle<int> (0, i * kRowH, 3, kRowH));
            }

            juce::Rectangle<int> nameCell, styleCell, folderCell, authorCell, dateCell, libCell;
            juce::Path star;
            star.addStar ({ 16.0f, row.getCentreY() + 0.5f }, 5, 3.6f, 7.0f);
            if (owner_.favorites_.count (e.file.getFullPathName()))
            {
                g.setColour (kAccentOsc.base);
                g.fillPath (star);
            }
            else
            {
                g.setColour (kBodyText.withAlpha (i == hover_ ? 0.9f : 0.36f));
                g.strokePath (star, juce::PathStrokeType (1.0f));
            }
            columnsOf (row, nameCell, styleCell, folderCell, authorCell, dateCell, libCell);

            const auto fieldFont = labelFont (11.5f);
            const auto fieldInk  = kBodyText.withAlpha (0.86f);

            g.setFont (fieldFont);
            g.setColour (fieldInk);
            g.drawText (e.library, libCell, juce::Justification::centredRight, true);
            g.drawText (folderOf (e.relPath), folderCell, juce::Justification::centredLeft, true);
            //  Empty for every .fxp, which is most of the library.  Drawn at the
            //  same weight as the folder: it is the same kind of fact, and giving
            //  it a brighter colour would make the seven-tenths of rows that have
            //  no author look like a gap rather than a property of the format.
            g.drawText (e.author, authorCell, juce::Justification::centredLeft, true);

            //  The one numeric column, and therefore the one place where
            //  proportional digits show.  Right-aligned is not the same as
            //  aligned when "1" is 40/1000 em and "0" is 63: twenty-five dates
            //  ending at the same x still start at twenty-five different places.
            //  A fixed advance for the eight digits of "%Y-%m-%d" makes every
            //  date the same width, which is what a straight column is.
            if (const auto dt = dateText (e.modifiedMs); dt.isNotEmpty())
                osui::drawTabular (g, dt, dateCell, fieldFont, juce::Justification::centredRight);

            //  Three states, three weights, and the tilde is what carries the
            //  difference: a style the file states is a fact, a style read off
            //  the folder is a guess, and a row with neither must not look like
            //  a row with an empty guess.  Without the mark the 2160 inferred
            //  and the 76 stated would read as one column of equal truth.
            //
            //  The three no longer lean on two colours from opposite ends of the
            //  palette: a stated style is the one field in the row allowed to
            //  reach full strength, an inferred one sits with its neighbours,
            //  and the dash sits at the floor.
            //
            //  "The dash stays a hole" used to mean kBodyText at 0.30, which
            //  composites to 1.6:1 on the page - not a hole, a smudge. A hole
            //  has to be *drawn*: 2160 rows carry no style, and the only thing
            //  telling them apart from 76 stated ones is this mark. At 1.6:1 it
            //  was a grey fog that read as a rendering fault, and the three
            //  weights were 5.9 / 4.9 / 1.6 - a cliff, not a scale. kOffText is
            //  the tier that exists for "allowed to be the lightest thing in the
            //  row", so the scale is now 5.9 / 4.9 / 4.5 and the tilde still
            //  carries the stated-versus-inferred distinction.
            {
                const auto style = e.styleFrom == Entry::styleNone ? juce::String (juce::String::charToString ((juce::juce_wchar) 0x2014))
                                 : e.styleFrom == Entry::styleFromPath ? "~" + e.style
                                 : e.style;

                g.setColour (e.styleFrom == Entry::styleInFile ? kBodyText
                          : e.styleFrom == Entry::styleFromPath ? fieldInk
                          : kOffText);
                g.drawText (style, styleCell, juce::Justification::centredLeft, true);
            }

            //  The name keeps the plain face even when it is the loaded one.
            //  valueFont() is MiSans Heavy, which is cut for headings: at this
            //  height its stems touch and the row it marks reads as smudged
            //  rather than as emphasised. The 2px bar on the leading edge and the
            //  tinted row behind it already say "this is the one".
            g.setFont (labelFont (metrics::kFontTitle));
            g.setColour (loaded ? kBodyText : kBodyText.withAlpha (0.9f));
            g.drawText (leafName (e.name), nameCell, juce::Justification::centredLeft, true);
        }
    }

    inline void PresetBrowserPage::List::mouseDown (const juce::MouseEvent& e)
    {
        const int row = rowAt (e.getPosition());
        if (row < 0 || row >= rows()) return;
        if (isShowing()) grabKeyboardFocus();
        if (e.x < 30)
        {
            const auto path = owner_.all_[(size_t) owner_.shown_[(size_t) row]].file.getFullPathName();
            if (! owner_.toggleFavorite (path))
            {
                owner_.error_ = "Could not save favorites. Check the settings folder.";
                owner_.detail_->repaint();
            }
            else if (owner_.favoritesOnly_.getToggleState()) owner_.refilter();
            else { owner_.error_.clear(); owner_.detail_->repaint(); repaint(); }
            return;
        }
        owner_.loadRow (row);
    }

    inline void PresetBrowserPage::List::mouseMove (const juce::MouseEvent& e)
    {
        const int i = rowAt (e.getPosition());
        if (i != hover_)
        {
            hover_ = (i >= 0 && i < rows()) ? i : -1;
            repaint();
        }

        setTooltip (hover_ < 0 ? "" : e.x < 30 ? "Toggle favorite without loading"
                                              : "Click to load. Use Up and Down to step through results.");
        setMouseCursor (hover_ >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        //  What is under the pointer, in full, on the foot line. The row cannot
        //  show it: the folder column is 466px against a 122 character worst case
        //  and the name is whatever the file is called. The absolute path is the
        //  one spelling that cannot be guessed from the row - the row knows the
        //  library and the path below it, not which of the four roots it is on.
        owner_.setHoverDetail (hover_ >= 0
                                 ? PresetBrowserPage::hoverText (owner_.all_[(size_t) owner_.shown_[(size_t) hover_]])
                                 : juce::String());
    }

    inline void PresetBrowserPage::List::mouseExit (const juce::MouseEvent&)
    {
        owner_.setHoverDetail (juce::String());
        if (hover_ == -1)
            return;
        hover_ = -1;
        repaint();
    }

    // ------------------------------------------------------------------------
    //  The foot line. Three rows, in the order they get asked: which patch is
    //  this, what does it say about itself, and what did whoever made it write.
    //
    //  The columns above answer those questions one field at a time, and this
    //  answers them once for one patch. That is not duplication: the columns are
    //  for scanning three thousand rows, this is for confirming one, and the
    //  fields are too narrow to confirm anything - the author column clips at
    //  105px and the description has no column at all.
    // ------------------------------------------------------------------------
    inline void PresetBrowserPage::Detail::paint (juce::Graphics& g)
    {
        ostheme::SectionScope sectionScope (*this);

        auto area = getLocalBounds().reduced (0, 3);

        //  The slot on the left is the rail's width, so the eye finds the seam
        //  without a divider being drawn: the counts belong to the library, the
        //  rest belongs to one patch.
        area.removeFromLeft (kRailW);
        area.removeFromLeft (8);

        if (owner_.error_.isNotEmpty())
        {
            g.setColour (kHeadingText);
            g.setFont (labelFont (13.0f));
            g.drawText (owner_.error_, area.reduced (10, 0), juce::Justification::centredLeft);
            return;
        }
        const auto* e = owner_.loadedEntry();

        //  Nothing loaded: the counts and the hover path, which is what this
        //  strip did before it had a patch to describe.
        if (e == nullptr)
        {
            g.setFont (labelFont (metrics::kFontCaption));
            g.setColour (kBodyText.withAlpha (0.86f));
            g.drawText (owner_.statusText_, area.reduced (2, 0),
                        juce::Justification::centredLeft, true);
            return;
        }

        // ---- row 1: the name, and how the patch is built ---------------------
        //  Twenty rather than seventeen: the name moves to the emphasis layer
        //  (13.0, which ErraSynthTheme.h reserves for exactly this - "preset
        //  readout"), and 13px of type in a 17px box would sit against both edges.
        auto row1 = area.removeFromTop (20);
        g.setColour (kBodyText);
        g.setFont (labelFont (10.5f));
        g.drawText ("LOADED", row1.removeFromLeft (55), juce::Justification::centredLeft);
        const bool starred = owner_.favorites_.count (e->file.getFullPathName()) != 0;
        if (starred)
        {
            juce::Path star;
            star.addStar (row1.removeFromLeft (20).toFloat().getCentre(), 5, 3.6f, 7.0f);
            g.setColour (kAccentOsc.base);
            g.fillPath (star);
        }

        if (! e->tags.isEmpty())
        {
            //  "Preview" is 100 of the 626 Serum 2 presets and means nothing
            //  about the sound; the rest are construction (Wavetable, Mono,
            //  Granular, Arp) and are the reason to read this line at all.
            juce::StringArray tags;
            for (const auto& t : e->tags)
                if (! t.equalsIgnoreCase ("Preview"))
                    tags.add (t);

            if (! tags.isEmpty())
            {
                auto tagArea = row1.removeFromRight (juce::jmin (row1.getWidth() / 2, 240));
                //  Built from a code point rather than a UTF-8 literal: MSVC
                //  reads a non-BOM source file in the system code page unless
                //  /utf-8 is on, and a middle dot is not worth depending on that.
                const juce::String dot = juce::String::charToString ((juce::juce_wchar) 0x00B7);

                g.setFont (labelFont (metrics::kFontCaption));
                g.setColour (kBodyText.withAlpha (0.86f));
                g.drawText (tags.joinIntoString ("  " + dot + "  "), tagArea,
                            juce::Justification::centredRight, true);
            }
        }

        g.setFont (valueFont (metrics::kFontEmphasis));
        g.setColour (kBodyText);
        g.drawText (leafName (e->name), row1, juce::Justification::centredLeft, true);

        //  Two columns below the name instead of one full-width block.  The
        //  right-hand one is the hovered path, and taking it out here is what
        //  gives the description a measure it can be read at: the note used to
        //  run the full 942px, about 190 characters a line, and the path sat at
        //  the right end of the line above it, where the note's last line now
        //  ran underneath it.  Neither column changes width when the pointer
        //  moves - the description would re-wrap under the cursor otherwise,
        //  which is worse than a wide measure.
        auto hoverCol = area.removeFromRight (juce::jmax (0, area.getWidth() - kDescW));

        auto row2 = area.removeFromTop (16);

        //  A middle dot between the fields rather than the three spaces this
        //  used to run on. Three spaces carry no meaning - they are a gap, and a
        //  gap between five values of different kinds reads as one run-on
        //  string. The dot is the separator the tags already use on row 1.
        const juce::String dot = juce::String::charToString ((juce::juce_wchar) 0x00B7);
        const juce::String sep = "  " + dot + "  ";

        juce::String meta;

        if (e->styleFrom != Entry::styleNone)
            meta << (e->styleFrom == Entry::styleFromPath ? "~" : "") << e->style << sep;

        meta << e->library;
        if (const auto folder = folderOf (e->relPath); folder.isNotEmpty())
            meta << sep << elideMiddle (labelFont (metrics::kFontCaption), folder, 158);

        if (e->author.isNotEmpty())
            meta << sep << e->author;
        if (const auto sz = sizeText (e->size); sz.isNotEmpty())
            meta << sep << sz;
        if (const auto dt = dateText (e->modifiedMs); dt.isNotEmpty())
            meta << sep << dt;

        g.setFont (labelFont (metrics::kFontCaption));
        g.setColour (kBodyText.withAlpha (0.86f));
        g.drawText (meta, row2.withTrimmedRight (8),
                    juce::Justification::centredLeft, true);

        //  The hovered path, in the column reserved for it above.  It used to
        //  share the metadata line, where five values already sat - the path is
        //  transient and the metadata is not, so they were competing for the
        //  same pixels for different reasons.  Aligned to the metadata's line so
        //  the two columns share a baseline.
        if (owner_.hoverDetail_.isNotEmpty() && hoverCol.getWidth() > 60)
        {
            //  0.55 of offText was 1.9:1 - dimmer than the fields it sits beside,
            //  for the one string the pointer was moved here to read. It stays a
            //  step below the metadata (0.8 against 0.86) because it is
            //  transient, not because it is unimportant.
            const auto pathFont = labelFont (metrics::kFontCaption);
            g.setFont (pathFont);
            g.setColour (kBodyText.withAlpha (0.8f));

            //  Middle-cut rather than an end ellipsis: the file name is at the
            //  end of a path and the drive at the start, and the end ellipsis
            //  this used to rely on threw away the one part that says which
            //  preset it is.
            g.drawText (PresetBrowserPage::elideMiddle (pathFont, owner_.hoverDetail_,
                                                        (float) hoverCol.getWidth() - 2.0f),
                        hoverCol.removeFromTop (16),
                        juce::Justification::centredRight, false);
        }

        // ---- row 3: what its author wrote -----------------------------------
        //
        //  Its own type scale and its own colour, because it is the only field
        //  on this strip that is a sentence rather than a value.  It used to be
        //  the same 11.5px as the metadata line above it and dimmer than it,
        //  which made the one human-written line on the page read as one more
        //  field.  Caption size, close to full strength, 3px of air: three
        //  signals for "this is prose, the line above is fields".
        //
        //  Measured, not assumed: at alpha 0.72 the text rendered *lighter*
        //  than the metadata (ink luminance 478 against 295), because offText
        //  is already a mid tone and bodyText is only about one step away from
        //  it.  Alpha has to sit near the top to read as content on this page.
        if (e->description.isNotEmpty())
        {
            area.removeFromTop (3);

            g.setFont (labelFont (metrics::kFontCaption));
            g.setColour (kBodyText.withAlpha (0.92f));

            //  Two lines, word-wrapped, ellipsis when even those run out.
            //  Detail::getTooltip() is where the rest of it can be read.
            //
            //  `area` is kDescW wide here, not the whole strip: the hover
            //  column was taken off the right before this point.  That is the
            //  change - at 942px the note ran about 190 characters a line and
            //  the eye could not find the next line.
            g.drawFittedText (e->description, area, juce::Justification::topLeft, 2, 0.95f);
        }
    }

    //  The description in full, offered only when the two printed lines were
    //  not enough.  A one-line note - 22 characters at the median - gets no
    //  tooltip at all: a bubble repeating what is already on screen is noise,
    //  and it would fire over most of the library.
    //
    //  Measured with the same font and the same left edge paint() uses, so the
    //  answer and the drawing cannot disagree about whether it fits.
    inline juce::String PresetBrowserPage::Detail::getTooltip()
    {
        const auto* e = owner_.loadedEntry();
        if (e == nullptr || e->description.isEmpty())
            return {};

        const auto font = labelFont (metrics::kFontCaption);

        //  The measure paint() actually gives the note - kDescW, not the whole
        //  strip, because the hover column is taken off the right first. The
        //  answer has to follow the drawing: measured against the old full
        //  width this said "two lines will do" for notes that now need three.
        const float width = (float) kDescW;

        //  1.9 rather than 2.0: word wrapping never fills the last line exactly,
        //  so text that measures just under two lines still needs three.
        return font.getStringWidthFloat (e->description) > width * 1.9f
                 ? e->description : juce::String();
    }

    //  The page is the component the tooltip machinery actually finds under the
    //  pointer over the foot strip.  Two conditions, and both matter: the strip
    //  is visible (the page also draws when the preset tab is not the current
    //  one, and a tooltip from a hidden page would be a lie), and the pointer is
    //  inside its rectangle - the page spans everything, so without that test
    //  every pixel of the page would answer with the loaded preset's
    //  description, including the list.
    inline juce::String PresetBrowserPage::getTooltip()
    {
        if (detail_ == nullptr || ! detail_->isVisible())
            return {};

        const bool inside = detail_->getBounds().contains (getMouseXYRelative());
        return inside ? detail_->getTooltip() : juce::String();
    }
}
