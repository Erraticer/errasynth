#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "Menu.h"                  // osui::menu: one way to open a popup
#include <array>
#include <map>
#include <set>
#include "UiSettings.h"
#include "../PresetIndex.h"
#include "PresetFolder.h"
#include <memory>
#include <vector>

// Named rather than reached for, for the same reason RecordingPage.h names it:
// this page hands files to importPreset and marks the name the engine reports,
// so it needs the processor's definition and not whichever view happened to
// pull it in.
#include "../PluginProcessor.h"
#include "ErraSynthTheme.h"
#include "DemoTransport.h"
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
//    - **Scan on first use, changed roots or cache invalidation only.** Never
//      walk the library on idle polls. Refresh explicitly for external writes.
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
    // One cursor per editor. The bar walks the full library, the browser walks
    // its filtered rows, but both must start from the same file. Converted FXP
    // patches can have an internal name unrelated to the file on disk.
    class PresetSelection : public std::enable_shared_from_this<PresetSelection>
    {
    public:
        // Return whether the request was accepted. A trial becomes the
        // selection only when its entire bank has reached the engine.
        bool load (ErraSynthAudioProcessor& proc, const juce::File& file,
                   ErraSynthAudioProcessor::ImportCallback done = {},
                   ErraSynthAudioProcessor::BankApproval approved = {})
        {
            if (proc.canQueueSerum2 (file))
            {
                proc.requestSerum2 (file, [weak = weak_from_this(), &proc, file, done] (bool ok, bool cancelled)
                {
                    if (ok && ! cancelled) proc.notifyEditorPresetLoaded();
                    if (auto self = weak.lock())
                    {
                        if (ok) self->remember (proc, file);
                        if (done) done (ok, cancelled);
                    }
                }, {}, {}, std::move (approved));
                return true;
            }
            if (approved) return false;
            const bool ok = proc.importPreset (file);
            if (ok) remember (proc, file);
            if (ok) proc.notifyEditorPresetLoaded();
            if (done) done (ok, false);
            return ok;
        }

        void save (ErraSynthAudioProcessor& proc, const juce::File& file)
        {
            // FXP is an export. Only native and Vital saves rename the patch.
            if (proc.savePreset (file) && ! file.hasFileExtension ("fxp"))
                remember (proc, file.hasFileExtension ("errasynth") ? file : file.withFileExtension ("vital"));
        }

        void sync (ErraSynthAudioProcessor& proc)
        {
            const auto sequence = proc.lastImportSeq.load();
            const auto name = proc.engine().getPresetName();
            const bool imported = sequence != sequence_
                               && proc.lastImportKind == ErraSynthAudioProcessor::ImportKind::loaded;
            sequence_ = sequence;
            if (! imported && name == name_) return;

            // importVital reports the native extension. A converted patch can
            // leave an old native file with the same stem and folder behind.
            juce::File file;
            if (imported)
            {
                const auto active = proc.engine().getActiveFile();
                if (active != juce::File() && active.getFileExtension().equalsIgnoreCase (proc.lastImportMessage)
                    && active.getParentDirectory() == proc.lastPresetDir && active.getFileNameWithoutExtension() == name)
                    file = active;
            }
            set (name, file);
        }

        int indexIn (const std::vector<ErraSynthAudioProcessor::PresetEntry>& entries) const
        {
            int match = -1;
            for (int i = 0; i < (int) entries.size(); ++i)
            {
                const auto& e = entries[(size_t) i];
                if (file_ != juce::File())
                {
                    if (e.file == file_) return i;
                }
                else if (name_.isNotEmpty() && (e.name.equalsIgnoreCase (name_)
                         || e.name.fromLastOccurrenceOf ("/", false, false).equalsIgnoreCase (name_)))
                {
                    if (match >= 0) return -1; // Ambiguous project or external patch.
                    match = i;
                }
            }
            return match;
        }

        const juce::String& name() const { return name_; }
        unsigned revision() const { return revision_; }

    private:
        void remember (ErraSynthAudioProcessor& proc, const juce::File& file)
        {
            sequence_ = proc.lastImportSeq.load();
            set (proc.engine().getPresetName(), file);
        }

        void set (const juce::String& name, const juce::File& file)
        {
            if (name == name_ && file == file_) return;
            name_ = name;
            file_ = file;
            ++revision_;
        }

        juce::String name_;
        juce::File file_;
        std::uint32_t sequence_ = 0;
        unsigned revision_ = 0;
    };

    class PresetBrowserPage : public juce::Component,
                              public ostheme::SkinAware,
                              public juce::SettableTooltipClient
    {
    public:
        explicit PresetBrowserPage (ErraSynthAudioProcessor& p,
                                    std::shared_ptr<PresetSelection> selection = std::make_shared<PresetSelection>(),
                                    std::shared_ptr<DemoTransport> transport = {});

        ~PresetBrowserPage() override { if (list_) list_->cancelHold(); }
        void syncFromEngine();
        void setLibraryEditing (bool editing)
        {
            if (editingPaths_ == editing) return;
            editingPaths_ = editing;
            if (! editing && isShowing()) syncFromEngine();
        }

        std::function<void()> onImport;
        void visibilityChanged() override;
        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key.getModifiers().withoutMouseButtons().getRawFlags() != juce::ModifierKeys::commandModifier)
                return false;
            const int code = key.getKeyCode();
            if (code != 'F' && code != 'f' && code != 6) return false;
            restoreListFocus_ = false;
            search_.grabKeyboardFocus();
            search_.selectAll();
            return true;
        }
        void refreshSkinColours() override;
        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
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
        static constexpr int kFooterH = 68;
        static constexpr const char* kSerum2Library = "Serum 2";

        // Keep the actual button names for accessibility and keyboard operation.
        static bool isPrimaryClick (const juce::MouseEvent& e)
        {
            // JUCE also classifies Control-click on macOS as a popup gesture.
            return ! e.mods.isPopupMenu()
                && e.mods.withOnlyMouseButtons().getRawFlags() == juce::ModifierKeys::leftButtonModifier;
        }

        struct PrimaryButton : juce::TextButton
        {
            using juce::TextButton::TextButton;
            void mouseDown (const juce::MouseEvent& e) override
            {
                if (isPrimaryClick (e)) juce::TextButton::mouseDown (e);
            }
            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (isPrimaryClick (e)) juce::TextButton::mouseDrag (e);
            }
        };

        class BrowserButton : public PrimaryButton
        {
        public:
            enum Kind { menu, favorites, previous, play, next, clear };
            BrowserButton (const char* text, Kind kind) : PrimaryButton (text), kind_ (kind) {}
            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                ostheme::SectionScope scope (*this);
                const bool active = getToggleState();
                const auto face = findColour (active ? buttonOnColourId : buttonColourId);
                auto ink = findColour (active ? textColourOnId : textColourOffId);
                if (kind_ == play)
                {
                    const auto fill = ! isEnabled() ? juce::Colour (kWidgetBg) : juce::Colour (kAccentOsc.base).interpolatedWith (kHeadingText, down ? 0.24f : over ? 0.10f : 0.0f);
                    g.setColour (fill);
                    g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 4.0f);
                    ink = ostheme::captionOn (fill, kWidgetBg);
                }
                else if (kind_ != clear)
                    getLookAndFeel().drawButtonBackground (g, *this, face, over, down);
                if (over && ! active && kind_ != play) ink = ostheme::captionOn (face, kAccentOsc.base);
                g.setColour (ink.withMultipliedAlpha (isEnabled() ? 1.0f : 0.4f));
                const float cx = getWidth() * 0.5f, cy = getHeight() * 0.5f + (down ? 0.6f : 0.0f);
                auto area = getLocalBounds().reduced (5, 0).translated (0, down ? 1 : 0);
                juce::Path path;
                if (kind_ == previous || kind_ == next)
                {
                    const float d = kind_ == previous ? -2.0f : 2.0f;
                    path.startNewSubPath (cx - d, cy - 4);
                    path.lineTo (cx + d, cy);
                    path.lineTo (cx - d, cy + 4);
                    g.strokePath (path, juce::PathStrokeType (1.5f));
                    return;
                }
                if (kind_ == clear)
                {
                    g.drawLine (cx - 3, cy - 3, cx + 3, cy + 3, 1.2f);
                    g.drawLine (cx - 3, cy + 3, cx + 3, cy - 3, 1.2f);
                    return;
                }
                if (kind_ == menu)
                {
                    const float right = (float) area.removeFromRight (13).getCentreX();
                    path.addTriangle (right - 3.5f, cy - 2, right + 3.5f, cy - 2, right, cy + 2);
                    g.fillPath (path);
                }
                if (kind_ == favorites)
                {
                    path.addStar ({ 14.0f, cy }, 5, 2.9f, 6.2f);
                    if (active) g.fillPath (path);
                    else g.strokePath (path, juce::PathStrokeType (1.0f));
                    area.removeFromLeft (16);
                }
                if (kind_ == play)
                {
                    if (active) path.addRectangle (11.f, cy - 4, 8.f, 8.f);
                    else path.addTriangle (12, cy - 5, 12, cy + 5, 20, cy);
                    g.fillPath (path);
                    area.removeFromLeft (15);
                }
                g.setFont (valueFont (11.5f));
                g.drawText (getButtonText(), area, juce::Justification::centred, true);
            }
        private:
            Kind kind_;
        };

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
        class List : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
        {
        public:
            explicit List (PresetBrowserPage& owner) : owner_ (owner)
            {
                setComponentID ("presetResults");
                setWantsKeyboardFocus (true);
            }
            void clearHover() { hover_ = -1; }
            void cancelHold();
            // Once armed, even a scroll away and back between timer ticks cancels.
            void moved() override { cancelHold(); }
            void mouseUp (const juce::MouseEvent& e) override
            {
                if (hold_ && e.source == hold_->source && e.mouseDownTime >= hold_->down) cancelHold();
            }
            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (hold_ && (e.source != hold_->source || ! isPrimaryClick (e) || e.mods.isAnyModifierKeyDown()
                              || e.getDistanceFromDragStart() > 5 || e.x < 30 || rowAt (e.getPosition()) != hold_->row))
                    cancelHold();
            }
            void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
            {
                cancelHold();
                juce::Component::mouseWheelMove (e, wheel);
            }
            void focusLost (FocusChangeType) override { cancelHold(); }
            void focusGained (FocusChangeType) override { owner_.restoreListFocus_ = true; }
            bool keyPressed (const juce::KeyPress& key) override
            {
                if (hold_ && key == juce::KeyPress::escapeKey)
                {
                    cancelHold();
                    return true;
                }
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
            struct Hold
            {
                juce::MouseInputSource source;
                juce::Time down;
                juce::uint32 started;
                int row, scroll;
                juce::File file;
                std::shared_ptr<const ErraSynthAudioProcessor::PresetDemo> data;
                std::uint64_t epoch, request;
                bool playing = false;
            };
            std::optional<Hold> hold_;
            void timerCallback() override;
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
        void rescan (bool reread = false);                 // the only writer of all_ and dupOf_
        void markDuplicates();         // all_ -> dupOf_, dupCount_ (called by rescan)
        void refilter (bool checkFolder = false);
        void updateStatus();           // the foot line: counts, or the hovered path
        void setHoverDetail (const juce::String& detail);
        void setLibraryFilter (const juce::String& library);
        void setFolderFilter (const juce::String& folder);
        void setStyleFilter (const juce::String& style);
        void showStyleMenu();          // built from what the other filters left
        const Entry* loadedEntry() const;   // the one the foot line describes
        void showLibraryMenu();
        void showOptionsMenu();
        void openPresetsFolder();
       #if JUCE_LINUX || JUCE_BSD
        std::unique_ptr<juce::ChildProcess> folderOpener_;
       #endif
        void resetFilters (bool locateLoaded);
        void updateEmptyState();
        void toggleRailMode();
        void finishRow (const juce::File&, bool loaded);
        bool loadRow (int row, bool reviewBank = false);
        bool loadFile (const juce::File&, ErraSynthAudioProcessor::BankApproval = {});
        void keepLoadedRowVisible();
        void sizeResults();

        bool showsSerum2() const { return showSerum2_; }

        //  The columns of a row, in one place so the header drawn above the list
        //  and the rows inside it cannot drift apart.
        static void columnsOf (juce::Rectangle<int> strip,
                               juce::Rectangle<int>& nameCell,
                               juce::Rectangle<int>& styleCell,
                               juce::Rectangle<int>& folderCell,
                               juce::Rectangle<int>& authorCell,
                               juce::Rectangle<int>& dateCell);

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

        PrimaryButton folderMode_ { "Folders" }, recent_ { "Recent" };
        BrowserButton previous_ { "PREV", BrowserButton::previous }, audition_ { "DEMO", BrowserButton::play },
                      next_ { "NEXT", BrowserButton::next };
        bool browseStyles_ = false, restoreListFocus_ = false;
        bool outsideResults_ = false, mixedLibraries_ = false;
        int folderTotal_ = 0;
        bool groupSessions_ = true;
        static constexpr char sessionsRoot[] = "ErraSynth Sessions/";

        std::set<juce::String> expandable_, otherNames_;

        // Index paths are relative. Reserve a leading slash for lookalike paths
        // from external banks, and a trailing slash for a Sessions series.
        static juce::String folderKey (const Entry& e)
        {
            const auto folder = folderOf (e.relPath);
            if (folder.startsWith (sessionsRoot)
                && (e.library != "ErraSynth" || ! e.file.hasFileExtension ("errasynth")))
                return "/" + e.library + "/" + folder;
            return folder;
        }

        static juce::String folderPath (const juce::String& key)
        {
            return key.startsWithChar ('/') ? key.substring (1) : key;
        }

        static juce::String seriesKey (const juce::String& folder)
        {
            if (! folder.startsWith (sessionsRoot)) return {};
            const auto split = folder.indexOfChar ((int) sizeof (sessionsRoot) - 1, '/');
            return split < 0 ? folder + "/" : folder.substring (0, split + 1);
        }

        juce::String folderLabel (const juce::String& key) const
        {
            if (key.startsWithChar ('/'))
                return folderPath (key).replace ("/ErraSynth Sessions/", " / ");
            if (! groupSessions_) return key;
            const auto parent = seriesKey (key);
            if (parent.isEmpty()) return key;
            if (key != parent) return key.substring (parent.length());
            const auto name = leafName (key.dropLastCharacters (1));
            return otherNames_.count (name.toLowerCase()) ? "Sessions / " + name : name;
        }

        void toggleSessionGrouping()
        {
            groupSessions_ = ! groupSessions_;
            if (folderFilter_.endsWithChar ('/')) folderFilter_.clear();
            else if (groupSessions_ && folderFilter_.startsWith (sessionsRoot))
            {
                // A flat selection can point directly at a series with no genre folder.
                const auto parent = folderFilter_ + "/";
                for (const auto& e : all_)
                    if ((libraryFilter_.isEmpty() || libraryFilter_ == e.library)
                        && seriesKey (folderKey (e)) == parent)
                    {
                        folderFilter_ = parent;
                        break;
                    }
            }
            refilter();
        }
        std::map<juce::String, int> folderCounts_;
        std::shared_ptr<DemoTransport> transport_;
        struct Phrase : juce::Component, juce::SettableTooltipClient
        {
            std::shared_ptr<const ErraSynthAudioProcessor::PresetDemo> data;
            float progress = -1;
            juce::String message;
            void paint (juce::Graphics& g) override
            {
                ostheme::SectionScope scope (*this);
                auto r = getLocalBounds().reduced (2, 1);
                if (! data || message.isNotEmpty())
                {
                    g.setFont (labelFont (11.f));
                    g.setColour (kBodyText);
                    g.drawFittedText (! data ? "No demo\nUse keyboard below" : message,
                                      r, juce::Justification::centredLeft, 3, .85f);
                    return;
                }
                const auto& pat = data->pattern;
                const auto ticks = (float) pat.clampedLength();
                int lo = 127, hi = 0;
                for (int i = 0; i < pat.count; ++i)
                {
                    lo = juce::jmin (lo, pat.notes[i].pitch);
                    hi = juce::jmax (hi, pat.notes[i].pitch);
                }
                const auto box = r.toFloat();
                const auto accent = juce::Colour (kAccentOsc.base);
                const float head = box.getX() + progress * box.getWidth();
                g.reduceClipRegion (r);
                for (int i = 0; i < pat.count; ++i)
                {
                    const auto& n = pat.notes[i];
                    const float x = box.getX() + box.getWidth() * n.start / ticks;
                    const float y = hi == lo ? box.getCentreY() - 1.f
                        : box.getY() + (box.getHeight()-2.f) * (hi - n.pitch) / (hi - lo);
                    g.setColour (x <= head ? accent : kBodyText.withAlpha (.68f));
                    g.fillRect (x, y, juce::jmax (1.5f, box.getWidth() * n.length / ticks - .8f), 2.f);
                }
                if (progress >= 0)
                {
                    g.setColour (accent);
                    g.fillRect (juce::jmin (box.getRight()-1.5f, head), box.getY(), 1.5f, box.getHeight());
                }
            }
        } phrase_;

        void syncDemo()
        {
            const auto data = proc_.presetDemo();
            const bool active = proc_.demoPreviewActive();
            const double ppq = active ? proc_.demoPreviewPpq() : -1.;
            const float progress = data && ppq >= 0 ? DemoTransport::fraction (*data, ppq) : -1.f;
            const auto message = ppq < 0 && data ? transport_->status() : juce::String();
            audition_.setEnabled (data != nullptr || active);
            if (active != audition_.getToggleState() || phrase_.data != data || audition_.getTooltip().isEmpty())
            {
                audition_.setToggleState (active, juce::dontSendNotification);
                audition_.setButtonText (active ? "STOP" : "DEMO");
                audition_.setTooltip (active ? "Stop demo (Esc)" : data ? "Play the loaded preset's MIDI demo once"
                                                                         : "No demo. Play the keyboard below.");
            }
            if (phrase_.data == data && phrase_.message == message && phrase_.progress == progress) return;
            phrase_.data = data;
            phrase_.progress = progress;
            phrase_.message = message;
            phrase_.setTooltip (message.isNotEmpty() ? message : data ? "Notes in the loaded preset's demo"
                                                                       : "Play the keyboard below");
            phrase_.repaint();
        }

        juce::StringArray history_, recentOrder_, styles_;
        std::map<juce::String, int> styleCounts_;
        int unstyled_ = 0;

        PrimaryButton clearSearch_ { "Clear search" }, allFolders_ { "Search all folders" };
        BrowserButton favoritesOnly_ { "FAVORITES", BrowserButton::favorites }, clearField_ { "Clear", BrowserButton::clear };
        PrimaryButton reset_ { "RESET" }, locate_ { "Show loaded" }, import_ { "Import preset" },
                         refresh_ { "Refresh library" }, clearFilters_ { "Reset filters" };
        std::set<juce::String> favorites_;
        std::shared_ptr<PresetSelection> selection_;
        unsigned seenRevision_ = 0;
        juce::String error_;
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
                    && ! e.relPath.containsIgnoreCase (term) && ! e.tags.contains (term, true)
                    && ! e.nativeTagContains (term.unquoted()))
                    return false;
            return true;
        }

        void resolveLoaded()
        {
            loadedIndex_ = selection_->indexIn (all_);
            seenRevision_ = selection_->revision();
        }

        void step (int delta)
        {
            if (shown_.empty()) return;
            const auto it = std::find (shown_.begin(), shown_.end(), loadedIndex_);
            const int row = it == shown_.end() ? (delta > 0 ? 0 : (int) shown_.size() - 1)
                                               : (int) (it - shown_.begin()) + delta;
            loadRow (row);
        }

        // TextEditor posts its focus-lost callback asynchronously. Remember
        // explicit search focus here so a late callback cannot undo a row click.
        struct SearchField : juce::TextEditor
        {
            explicit SearchField (bool& restore) : restoreList (restore) {}
            void focusGained (FocusChangeType cause) override
            {
                if (cause != focusChangedDirectly) restoreList = false;
                juce::TextEditor::focusGained (cause);
            }
            bool& restoreList;
        };
        SearchField search_ { restoreListFocus_ };
        BrowserButton libraryButton_ { "All libraries", BrowserButton::menu },
                      styleButton_ { "All styles", BrowserButton::menu },
                      options_ { "Options", BrowserButton::menu };
        bool hideDups_ = true, showSerum2_ = false;

        juce::Rectangle<int> headerArea_;   // the column titles, over the list only

        juce::Viewport      railView_;
        juce::Viewport      listView_;
        std::unique_ptr<Rail> rail_;
        std::unique_ptr<List> list_;
        std::unique_ptr<Detail> detail_;    // the foot line

        // The library as it was when the page was last opened. Held rather than
        // re-asked, because asking means either the 750 ms walk or a copy of
        // every entry - see the banner.
        std::vector<Entry>  all_;
        std::vector<int>    shown_;       // indices into all_, after the filters
        juce::StringArray   folders_;     // the rail, after the same filters

        juce::String query_;              // search_, trimmed
        juce::String libraryFilter_;      // empty = all four roots
        juce::String folderFilter_;       // empty = every folder; trailing slash = Sessions series
        juce::String styleFilter_;        // empty = every style; "none" = unlabelled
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

        static std::array<juce::String, 4> libraryPaths()
        {
            const auto& s = UiSettings::get();
            return { s.contentDir(), s.serumDir(), s.serum2Dir(), s.vitalDir() };
        }

        // SETTINGS persists every keystroke. Never resolve a half-typed path.
        bool needsRescan() const
        {
            if (editingPaths_) return false;
            if (! scanned_ || generation_ != ErraSynthAudioProcessor::presetLibraryGeneration()) return true;
            if (scannedPaths_ == libraryPaths()) return false;
            // Another open editor can be editing the same preferences.
            auto* focused = juce::Component::getCurrentlyFocusedComponent();
            return ! focused || focused->getComponentID() != "presetLibraryPath";
        }

       #if JUCE_WINDOWS
        std::shared_ptr<erraindex::Client> libraryIndex_;
        unsigned indexRevision_ = 0;
        bool indexPending_ = false, indexFailed_ = false, indexLimited_ = false;
        void pollIndex (bool start, bool reread = false);
       #endif
        bool editingPaths_ = false;
        int generation_ = 0;
        std::array<juce::String, 4> scannedPaths_;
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

    inline PresetBrowserPage::PresetBrowserPage (ErraSynthAudioProcessor& p,
                                                   std::shared_ptr<PresetSelection> selection,
                                                   std::shared_ptr<DemoTransport> transport)
        : proc_ (p), transport_ (transport ? std::move (transport) : std::make_shared<DemoTransport> (p)),
          selection_ (std::move (selection))
    {
        addAndMakeVisible (search_);
        search_.setComponentID ("presetSearch");
       #if JUCE_MAC
        const auto findKey = "Command+F";
       #else
        const auto findKey = "Ctrl+F";
       #endif
        search_.setTooltip (juce::String (findKey) + " to search by name, folder, tag, style, author or description. Enter loads the first result. Esc clears search.");
        search_.onEscapeKey = [this] { search_.clear(); };
        search_.onReturnKey = [this] {
            if (shown_.empty()) return;
            loadRow (0);
            if (list_->isShowing()) list_->grabKeyboardFocus();
        };
        addAndMakeVisible (folderMode_);
        addAndMakeVisible (recent_);
        addAndMakeVisible (audition_);
        addAndMakeVisible (phrase_);
        audition_.setComponentID ("presetDemoPlay");
        previous_.setComponentID ("presetDemoPrev");
        next_.setComponentID ("presetDemoNext");
        phrase_.setComponentID ("presetDemoNotes");
        folderMode_.setToggleState (true, juce::dontSendNotification);
        folderMode_.setTooltip ("Switch the sidebar between folders and styles");
        folderMode_.onClick = [this] { toggleRailMode(); };
        recent_.setClickingTogglesState (true);
        recent_.setTooltip ("Last 32 presets loaded here during this editor session. Reopen Recent to refresh the order.");
        recent_.onClick = [this] {
            // Freeze order while browsing so the arrow keys do not chase a moving row.
            recentOrder_ = history_;
            refilter();
        };
        for (juce::TextButton* b : std::array<juce::TextButton*, 2> { &previous_, &next_ })
        {
            addAndMakeVisible (*b);
            b->setMouseClickGrabsKeyboardFocus (false);
        }
        previous_.setTooltip ("Previous filtered result (Up)");
        next_.setTooltip ("Next filtered result (Down)");
        previous_.onClick = [this] { step (-1); };
        next_.onClick = [this] { step (1); };
        audition_.setWantsKeyboardFocus (false);
        audition_.setMouseClickGrabsKeyboardFocus (false);
        audition_.onClick = [this]
        {
            if (isVisible()) transport_->toggle (phrase_.data);
            syncDemo();
        };
        syncDemo();
        addChildComponent (clearField_);
        clearField_.setTooltip ("Clear search (Esc)");
        addChildComponent (clearSearch_);
        addChildComponent (allFolders_);
        clearSearch_.onClick = [this] {
            search_.setText ({}, false);
            search_.onTextChange();
            if (search_.isShowing()) search_.grabKeyboardFocus();
        };
        clearField_.onClick = clearSearch_.onClick;
        allFolders_.onClick = [this] { setFolderFilter ({}); };
        addAndMakeVisible (favoritesOnly_);
        favoritesOnly_.setClickingTogglesState (true);
        favoritesOnly_.setTooltip ("Show starred presets. Click a row star to save a favorite without loading it.");
        favoritesOnly_.onClick = [this] { readFavorites(); refilter(); };
        addAndMakeVisible (reset_);
        reset_.setTooltip ("Clear filters and search. Keep saved favorites.");
        reset_.onClick = [this] { resetFilters (false); };
        locate_.setTooltip ("Clear filters to show the loaded preset without reloading it");
        locate_.onClick = [this] {
            resetFilters (true);
            if (list_->isShowing()) list_->grabKeyboardFocus();
        };
        clearFilters_.onClick = reset_.onClick;
        import_.onClick = [this] { if (onImport) onImport(); };
        refresh_.onClick = [this] {
            ErraSynthAudioProcessor::invalidatePresetLibraryCache();
            rescan (true);
        };
        search_.setFont (labelFont (metrics::kFontTitle));
        search_.setIndents (26, 3);
        search_.setBorder ({ 0, 0, 0, 24 });
        search_.onTextChange = [this] {
            restoreListFocus_ = false;
            clearField_.setVisible (search_.getText().isNotEmpty());
            query_ = search_.getText().trim();
            refilter();
        };
        addAndMakeVisible (libraryButton_);
        addAndMakeVisible (styleButton_);
        addAndMakeVisible (options_);
        libraryButton_.setComponentID ("presetSource");
        styleButton_.setComponentID ("presetStyle");
        options_.setComponentID ("presetOptions");
        libraryButton_.setTooltip ("Filter by library");
        styleButton_.setTooltip ("Filter by style or browse styles. In Sessions, styles are sound types. Search all folders for a genre.");
        options_.setTooltip ("Duplicates, Serum 2, presets folder and library refresh");
        libraryButton_.onClick = [this] { showLibraryMenu(); };
        styleButton_.onClick = [this] { showStyleMenu(); };
        options_.onClick = [this] { showOptionsMenu(); };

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
        addChildComponent (import_);
        addChildComponent (refresh_);
        addChildComponent (clearFilters_);
        addChildComponent (locate_);
        clearSearch_.toFront (false);
        allFolders_.toFront (false);
        railView_.setScrollBarsShown (true, false);
        listView_.setScrollBarsShown (true, false);

        refreshSkinColours();
    }

    inline void PresetBrowserPage::refreshSkinColours()
    {
        // skinColour records the slot for the designer and live skin changes.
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

        // Flat light skins otherwise inherit the dark JUCE button face.
        // Keep both sides of the pair in the same palette, including after a skin change.
        for (auto* child : getChildren())
            if (auto* b = dynamic_cast<juce::TextButton*> (child))
            {
                ostheme::skinColour (*b, juce::TextButton::buttonColourId, kWidgetBg);
                ostheme::skinColour (*b, juce::TextButton::textColourOffId, neu::on() ? kBodyText : kHeadingText);
            }

        for (auto* b : std::array<juce::TextButton*, 3> { &favoritesOnly_, &folderMode_, &recent_ })
        {
            ostheme::skinColour (*b, juce::TextButton::buttonOnColourId, kHeadingText);
            ostheme::skinColour (*b, juce::TextButton::textColourOnId, kHeadingBg);
        }
        const auto face = juce::Colour (kAccentOsc.base);
        audition_.setColour (juce::TextButton::buttonColourId, face);
        audition_.setColour (juce::TextButton::textColourOffId, ostheme::captionOn (face, kWidgetBg));
        repaint();
    }

    inline void PresetBrowserPage::visibilityChanged()
    {
        if (! isShowing() && list_) list_->cancelHold();
        if (isVisible()) syncDemo();
        //  The scan is 750 ms, so it is paid where a user asked for the page
        //  rather than on a timer. Switching tabs hides and shows the content
        //  component, so this fires on every return to the tab - which is also
        //  the moment the list may have gone stale under it (a preset saved
        //  from the top bar or a file added outside the editor).
        if (isShowing() && needsRescan())
            rescan();
        else if (isShowing())
        {
            const auto previous = favorites_;
            if (readFavorites() && previous != favorites_) refilter();
        }

        // TabbedComponent::toFront(true) focuses the first field after this
        // callback. Restore a previously active list after that traversal.
        if (isShowing() && restoreListFocus_ && list_)
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<PresetBrowserPage> (this)] {
                if (! safe || ! safe->isShowing() || ! safe->restoreListFocus_) return;
                auto* peer = safe->getPeer();
                if (! peer || ! peer->isFocused() || safe->search_.isMouseButtonDown()
                    || safe->isCurrentlyBlockedByAnotherModalComponent()) return;
                safe->list_->grabKeyboardFocus();
            });
    }

   #if JUCE_WINDOWS
    inline void PresetBrowserPage::pollIndex (bool start, bool reread)
    {
        if (! libraryIndex_) libraryIndex_ = erraindex::Client::acquire();
        libraryIndex_->poll (start, reread);
        if (indexPending_ != libraryIndex_->pending || indexFailed_ != libraryIndex_->failed
            || indexLimited_ != libraryIndex_->limited)
        {
            indexPending_ = libraryIndex_->pending;
            indexFailed_ = libraryIndex_->failed;
            indexLimited_ = libraryIndex_->limited;
            updateEmptyState();
            list_->repaint();
            repaint();
        }
        if (indexRevision_ == libraryIndex_->revision) return;
        if (juce::ModifierKeys::getCurrentModifiers().isAnyMouseButtonDown()
            && libraryIndex_->ready && scanned_) return;
        const int y = listView_.getViewPositionY();
        const auto railY = railView_.getViewPositionY();
        const auto row = (size_t) (y / kRowH);
        const auto anchor = row < shown_.size() ? all_[(size_t) shown_[row]].file : juce::File();
        all_ = libraryIndex_->rows;
        scanned_ = libraryIndex_->ready;
        indexRevision_ = libraryIndex_->revision;
        selection_->sync (proc_);
        resolveLoaded();
        dupOf_ = libraryIndex_->duplicates;
        dupCount_ = (int) std::count_if (dupOf_.begin(), dupOf_.end(), [] (int i) { return i >= 0; });
        refilter (libraryIndex_->complete);
        auto item = std::find_if (shown_.begin(), shown_.end(),
                                  [&] (int i) { return all_[(size_t) i].file == anchor; });
        listView_.setViewPosition (0, item == shown_.end() ? y : (int) (item - shown_.begin()) * kRowH + y % kRowH);
        railView_.setViewPosition (0, railY);
        repaint();
    }
   #endif

    inline void PresetBrowserPage::rescan (bool reread)
    {
        // Sample before scanning so a concurrent save cannot be lost.
        generation_ = ErraSynthAudioProcessor::presetLibraryGeneration();
       #if JUCE_WINDOWS
        if (scannedPaths_ != libraryPaths()) scanned_ = false;
       #endif
        scannedPaths_ = libraryPaths();
       #if JUCE_WINDOWS
        readFavorites();
        pollIndex (true, reread);
       #else
        all_ = ErraSynthAudioProcessor::scanPresetLibrary (false, reread);
        scanned_ = true;

        readFavorites();
        selection_->sync (proc_);
        resolveLoaded();
        markDuplicates();

        // Only a real scan or a source change can retire a folder. Search,
        // favorites and style filters can temporarily hide all of its children.
        refilter (true);
       #endif
    }

    inline void PresetBrowserPage::markDuplicates()
    {
        erraindex::duplicates (all_, dupOf_, dupCount_);
    }

    inline void PresetBrowserPage::refilter (bool checkFolder)
    {
        const auto terms = Entry::searchTerms (query_, false);
        if (list_) { list_->cancelHold(); list_->clearHover(); }
        hoverDetail_.clear();
        error_.clear();

        styles_.clear();
        styleCounts_.clear();
        folderCounts_.clear();
        expandable_.clear();
        otherNames_.clear();
        folderTotal_ = 0;
        mixedLibraries_ = false;
        unstyled_ = 0;
        folders_.clear();
        shown_.clear();
        serum2Hidden_ = 0;
        bool folderExists = false;

        for (int i = 0; i < (int) all_.size(); ++i)
        {
            const auto& e = all_[(size_t) i];

            if (libraryFilter_.isNotEmpty() && e.library != libraryFilter_)
                continue;
            //  Folded away when the switch is on. Skipped here rather than at the
            //  scan so that turning the switch off is instant, and so the rail is
            //  built from what is actually on screen - otherwise it would list
            //  the junction's folders beside their originals with nothing in them.
            if (hideDups_ && (size_t) i < dupOf_.size() && dupOf_[(size_t) i] >= 0)
                continue;
            const bool checkScope = checkFolder && ! folderExists && folderFilter_.isNotEmpty();
            const bool hit = matchesSearch (e, terms);
            if (! hit && ! checkScope) continue;
            const auto folder = folderKey (e);
            const auto series = groupSessions_ ? seriesKey (folder) : juce::String();
            const bool matchesFolder = folderFilter_.isEmpty() || folder == folderFilter_ || series == folderFilter_;
            if (checkScope && matchesFolder && (e.library != kSerum2Library || showsSerum2()))
                folderExists = true;
            if (! hit) continue;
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

            // Keep sibling folders and series visible when narrowing the results.
            ++folderTotal_;
            if (series.isNotEmpty())
            {
                if (++folderCounts_[series] == 1) folders_.add (series);
                if (folder.length() >= series.length())
                {
                    expandable_.insert (series);
                    if (folderFilter_.startsWith (series) && ++folderCounts_[folder] == 1)
                        folders_.add (folder);
                }
            }
            else if (folder.isNotEmpty() && ++folderCounts_[folder] == 1)
            {
                folders_.add (folder);
                if (groupSessions_)
                {
                    const auto name = folder.startsWithChar ('/')
                        ? folder.fromFirstOccurrenceOf ("/ErraSynth Sessions/", false, false)
                                .upToFirstOccurrenceOf ("/", false, false)
                        : leafName (folder);
                    otherNames_.insert (name.toLowerCase());
                }
            }

            if (! matchesFolder) continue;

            if (! shown_.empty() && all_[(size_t) shown_.front()].library != e.library)
                mixedLibraries_ = true;
            shown_.push_back (i);
        }

        if (folderFilter_.isNotEmpty() && ! folders_.contains (folderFilter_))
        {
            if (checkFolder && ! folderExists)
            {
                folderFilter_.clear();
                refilter();
                return;
            }
            folders_.add (folderFilter_); // Keep the selected scope visible even with zero hits.
        }

        //  Sorted so the rail reads as a table of contents rather than in scan
        //  order, which follows the filesystem.
        if (groupSessions_ && folders_.size() > 1)
        {
            // Sort by the visible top row. A direct bank like Reed belongs
            // beside Reef; all genre rows travel with their own parent.
            const auto top = [] (const juce::String& key)
            {
                const auto parent = seriesKey (key);
                return parent.isEmpty() ? key : parent;
            };
            std::sort (folders_.begin(), folders_.end(), [this, &top] (const auto& a, const auto& b)
            {
                const auto left = top (a), right = top (b);
                if (left == right) return a.compareIgnoreCase (b) < 0;
                const int order = folderLabel (left).compareIgnoreCase (folderLabel (right));
                return order != 0 ? order < 0 : left < right;
            });
        }
        else
            folders_.sort (true);
        for (const auto& entry : styleCounts_) styles_.add (entry.first);
        if (unstyled_ > 0) styles_.add ("none");
        if (recent_.getToggleState())
            std::stable_sort (shown_.begin(), shown_.end(), [this] (int a, int b) {
                return recentOrder_.indexOf (all_[(size_t) a].file.getFullPathName())
                     < recentOrder_.indexOf (all_[(size_t) b].file.getFullPathName());
            });

        updateStatus();
        options_.setTooltip ("Duplicates, Serum 2, presets folder and library refresh. " + statusText_);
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
        updateEmptyState();
        repaint (headerArea_);
        repaint (kEdge, getHeight() - kEdge - kFooterH, kRailW, kFooterH);
    }

    inline void PresetBrowserPage::updateEmptyState()
    {
        bool available = scanned_;
       #if JUCE_WINDOWS
        available = available || indexFailed_;
       #endif
        const bool empty = available && shown_.empty() && listView_.getHeight() >= 2 * kRowH + 6;
        const bool noFiles = empty && all_.empty();
        const bool miss = empty && ! noFiles && query_.isNotEmpty();
        const bool scoped = miss && folderFilter_.isNotEmpty();
        clearSearch_.setVisible (miss);
        allFolders_.setVisible (scoped);
        clearFilters_.setVisible (empty && ! noFiles && ! miss);
        refresh_.setVisible (noFiles);
        import_.setVisible (noFiles && (bool) onImport);
        const bool pair = scoped || import_.isVisible();
        auto row = listView_.getBounds().withSizeKeepingCentre (pair ? 248 : 128, kRowH)
                            .withY (listView_.getY() + kRowH + 6);
        const auto first = pair ? row.removeFromLeft (110) : row;
        clearSearch_.setBounds (first);
        clearFilters_.setBounds (first);
        import_.setBounds (first);
        allFolders_.setBounds (row.withTrimmedLeft (6));
        refresh_.setBounds (row.withTrimmedLeft (pair ? 6 : 0));
    }

    inline void PresetBrowserPage::toggleRailMode()
    {
        browseStyles_ = ! browseStyles_;
        folderMode_.setButtonText (browseStyles_ ? "Styles" : "Folders");
        railView_.setViewPosition (0, 0);
        sizeResults();
    }

    inline void PresetBrowserPage::resetFilters (bool locateLoaded)
    {
        const auto* loaded = locateLoaded ? loadedEntry() : nullptr;
        search_.setText ({}, false);
        clearField_.setVisible (false);
        query_.clear();
        folderFilter_.clear();
        libraryFilter_.clear();
        libraryButton_.setButtonText ("All libraries");
        recent_.setToggleState (false, juce::dontSendNotification);
        browseStyles_ = false;
        folderMode_.setButtonText ("Folders");
        favoritesOnly_.setToggleState (false, juce::dontSendNotification);
        showSerum2_ = loaded && loaded->library == kSerum2Library;
        hideDups_ = ! loaded || (size_t) loadedIndex_ >= dupOf_.size() || dupOf_[(size_t) loadedIndex_] < 0;
        setStyleFilter ({});
    }

    inline void PresetBrowserPage::setLibraryFilter (const juce::String& library)
    {
        libraryFilter_ = library;
        if (library == kSerum2Library) showSerum2_ = true;
        libraryButton_.setButtonText (library.isEmpty() ? "All libraries" : library);
        refilter (true);
    }

    inline void PresetBrowserPage::showLibraryMenu()
    {
        const juce::StringArray labels { "All libraries", "ErraSynth", "Vital", "Serum", kSerum2Library };
        juce::PopupMenu menu;
        for (int i = 0; i < labels.size(); ++i)
            menu.addItem (i + 1, i == 4 ? "Serum 2 (partial support)" : labels[i], true,
                          i == 0 ? libraryFilter_.isEmpty() : libraryFilter_ == labels[i]);
        osui::menu::show (menu, libraryButton_, [safe = juce::Component::SafePointer<PresetBrowserPage> (this), labels] (int id) {
            if (safe && id > 0 && id <= labels.size())
                safe->setLibraryFilter (id == 1 ? juce::String() : labels[id - 1]);
        });
    }

    inline void PresetBrowserPage::openPresetsFolder()
    {
       #if JUCE_LINUX || JUCE_BSD
        // Pass one literal path argument. JUCE's Linux startAsProcess uses a shell
        // and reports fork success even when the desktop opener subsequently fails.
        if (folderOpener_ && folderOpener_->isRunning()) return;
        auto launch = [this] (const juce::File& folder) {
            folderOpener_ = std::make_unique<juce::ChildProcess>();
            if (folderOpener_->start (juce::StringArray { "xdg-open", folder.getFullPathName() }, 0))
                return true;
            folderOpener_.reset();
            return false;
        };
       #else
        auto launch = [] (const juce::File& folder) { return folder.startAsProcess(); };
       #endif
        error_ = presetfolder::open (UiSettings::get().contentDir(),
                                     juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_CONTENT_DIR", {}),
                                     juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), launch);
        detail_->repaint();
    }

    inline void PresetBrowserPage::showOptionsMenu()
    {
        juce::PopupMenu menu;
        menu.addItem (1, "Hide duplicates", true, hideDups_);
        menu.addItem (7, "Group Sessions by series", true, groupSessions_);
        menu.addItem (2, "Show Serum 2 presets", true, showSerum2_);
        menu.addItem (4, "Partial support. Some sounds may differ.", false);
        if (showsSerum2())
            menu.addItem (5, "Shift-click a Serum 2 row to check larger samples", false);
        menu.addSeparator();
        if (onImport) menu.addItem (6, "Import preset...");
        menu.addItem (8, "Open presets folder");
        menu.addItem (3, "Refresh library");
        osui::menu::show (menu, options_, [safe = juce::Component::SafePointer<PresetBrowserPage> (this)] (int id) {
            if (! safe) return;
            if (id == 1) { safe->hideDups_ = ! safe->hideDups_; safe->refilter (true); }
            if (id == 2)
            {
                safe->showSerum2_ = ! safe->showSerum2_;
                if (! safe->showSerum2_ && safe->libraryFilter_ == kSerum2Library)
                    safe->setLibraryFilter ({});
                else safe->refilter (true);
            }
            if (id == 7) safe->toggleSessionGrouping();
            if (id == 8) safe->openPresetsFolder();
            if (id == 3) safe->refresh_.onClick();
            if (id == 6 && safe->onImport) safe->onImport();
        });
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
                 << (hideDups_ ? " dups hidden" : " dups shown");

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
                     + " - see Options > Show Serum 2 presets";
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
                                              juce::Rectangle<int>& dateCell)
    {
        auto cells = strip.reduced (8, 0).withTrimmedLeft (24);
        const bool narrow = strip.getWidth() < 730;
        dateCell = cells.removeFromRight (narrow ? 0 : 84);
        authorCell = cells.removeFromRight (narrow ? 88 : 122).withTrimmedRight (6);
        const int reserved = narrow ? 204 : 270;
        nameCell = cells.removeFromLeft (juce::jmax (0, cells.getWidth() - reserved)).withTrimmedRight (8);
        styleCell = cells.removeFromLeft (narrow ? 80 : 96).withTrimmedRight (6);
        folderCell = cells.withTrimmedRight (8);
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
        // Font::getStringWidthFloat measures the primary face only. Use the
        // same fallback glyphs as drawText so mixed-script suffixes survive.
        const auto widthOf = [&font] (const juce::String& s)
        {
            return juce::GlyphArrangement::getStringWidth (font, s);
        };

        if (text.isEmpty() || widthOf (text) <= maxWidth)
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
            const auto gapAndLeaf = widthOf (gap + leaf);

            //  The head gets a fixed share of the width, not everything the leaf
            //  leaves over. Given the leftover, two folders in the same library
            //  cut their common prefix at two different places - "Halcyon
            //  Futur.../Aweminus" above "Halcyon Future .../Oolacile" - and a
            //  column that ragged reads as a layout fault rather than as two
            //  names. A fixed share also means a short library name is shown
            //  whole instead of being cut short to make room it does not need.
            const auto room = juce::jmin (maxWidth * 0.48f, maxWidth - gapAndLeaf);

            if (room > widthOf (ellipsis))
            {
                //  Whole segment when it fits, otherwise a tail-cut of it: a
                //  library is recognised from its start, unlike a leaf.
                if (widthOf (parts[0]) <= room)
                    return parts[0] + gap + leaf;

                int lo = 1, hi = parts[0].length();
                int best = 0;

                while (lo <= hi)
                {
                    const int mid = (lo + hi) / 2;

                    if (widthOf (parts[0].substring (0, mid) + ellipsis)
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

            if (widthOf (candidate) <= maxWidth)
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
        styleButton_.setButtonText (style.isEmpty() ? "All styles"
                                  : style.equalsIgnoreCase ("none") ? "No style" : style);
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
        menu.addItem (1, "All styles", true, styleFilter_.isEmpty());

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
            menu.addItem (999, "No style   (" + juce::String (unstyled) + ")", true,
                          styleFilter_.equalsIgnoreCase ("none"));
        }

        menu.addSeparator();
        menu.addItem (1000, browseStyles_ ? "Browse folders in sidebar" : "Browse styles in sidebar");
        osui::menu::show (menu, styleButton_, [safe = juce::Component::SafePointer<PresetBrowserPage> (this), names] (int id) {
            if (! safe) return;
            if (id == 1000) safe->toggleRailMode();
            else if (id == 1) safe->setStyleFilter ({});
            else if (id == 999) safe->setStyleFilter ("none");
            else if (id >= 2 && id - 2 < (int) names.size()) safe->setStyleFilter (names[(size_t) (id - 2)]);
        });
    }

    inline const ErraSynthAudioProcessor::PresetEntry* PresetBrowserPage::loadedEntry() const
    {
        return loadedIndex_ >= 0 ? &all_[(size_t) loadedIndex_] : nullptr;
    }

    inline bool PresetBrowserPage::loadRow (int row, bool reviewBank)
    {
        if (list_) list_->cancelHold();
        // A row index from the previous root must never select a different file.
        if (editingPaths_ || scannedPaths_ != libraryPaths())
        {
            if (needsRescan()) rescan();
            return false;
        }
        if (row < 0 || row >= (int) shown_.size())
            return false;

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
        if (reviewBank && all_[(size_t) index].library == kSerum2Library)
        {
            if (! proc_.canQueueSerum2 (file)) return false;
            auto safe = juce::Component::SafePointer<PresetBrowserPage> (this);
            proc_.requestSerum2 (file, {}, {}, [safe, file] (ErraSynthAudioProcessor::BankApproval offer)
            {
                if (! safe || safe->editingPaths_ || safe->scannedPaths_ != safe->libraryPaths()) return;
                const auto title = file.getFileNameWithoutExtension();
                if (! offer)
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, title,
                        "No larger sample bank available. Click the row for the standard import.", "OK", safe.getComponent());
                    return;
                }
                auto mib = [] (uint64_t n) { return juce::String ((double) n / 1048576.0, 1) + " MiB"; };
                juce::String text;
                text << "Use " << offer->zones << " one-shot zones for oscillator " << offer->oscillator
                     << " instead of its wavetable approximation?\n\n"
                     << "Playback buffers up to " << mib (offer->playback)
                     << "\nEmbedded sample data about " << mib (offer->encoded)
                     << " before host compression\n\n"
                     << (offer->replacesNoise ? "Replaces the noise layer in this preset."
                                              : "No noise layer will be replaced.")
                     << "\nApplies to this import only.";
                juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon,
                    title, text, "Import larger bank", "Cancel", safe.getComponent(),
                    juce::ModalCallbackFunction::create ([safe, offer] (int answer)
                    {
                        if (answer == 1 && safe && ! safe->editingPaths_ && safe->scannedPaths_ == safe->libraryPaths())
                            safe->loadFile (offer->file, offer);
                    }));
            });
            return false;
        }
        return loadFile (file);
    }

    inline bool PresetBrowserPage::loadFile (const juce::File& file, ErraSynthAudioProcessor::BankApproval approved)
    {
        return selection_->load (proc_, file, [safe = juce::Component::SafePointer<PresetBrowserPage> (this), file]
                          (bool loaded, bool cancelled)
        {
            if (safe && ! cancelled) safe->finishRow (file, loaded);
        }, std::move (approved));
    }

    inline void PresetBrowserPage::finishRow (const juce::File& file, bool loaded)
    {
        if (! loaded)
        {
            error_ = proc_.presetWriteRefusedAt() ? proc_.presetWriteReason()
                : "Could not load " + file.getFileName() + ". Check the file or refresh the library.";
            detail_->repaint();
            return;
        }
        error_.clear();
        syncDemo();
        const auto path = file.getFullPathName();
        history_.removeString (path);
        history_.insert (0, path);
        if (history_.size() > 32) history_.remove (32);
        loadedIndex_ = selection_->indexIn (all_);
        seenRevision_ = selection_->revision();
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
        outsideResults_ = loadedIndex_ >= 0 && it == shown_.end();
        locate_.setVisible (outsideResults_ && detail_->getWidth() >= 300);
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
       #if JUCE_LINUX || JUCE_BSD
        if (folderOpener_ && ! folderOpener_->isRunning())
        {
            if (folderOpener_->getExitCode() != 0)
            {
                error_ = presetfolder::launchFailed;
                detail_->repaint();
            }
            folderOpener_.reset();
        }
       #endif
        if (isVisible()) syncDemo();
        //  The scan is owed until it is paid, and visibilityChanged() is not
        //  enough on its own to notice that it is owed. It fires when *this*
        //  component's visibility changes - which covers a tab switch - but a
        //  page opened before the window is on screen (ERRA_SYNTH_TAB selects
        //  the tab during construction) sees isShowing() false at that moment
        //  and is never called again, because what changed afterwards was an
        //  ancestor's visibility, not this page's. Without the poll below the
        //  page sits on "opening the library..." for ever.
        //
        // Only compare in-memory state here. No filesystem polling.
       #if JUCE_WINDOWS
        if (! editingPaths_ && isShowing())
        {
            if (! libraryIndex_ || generation_ != ErraSynthAudioProcessor::presetLibraryGeneration()
                || scannedPaths_ != libraryPaths())
            {
                if (needsRescan()) rescan();
            }
            else pollIndex (true);
        }
        else if (libraryIndex_ && libraryIndex_->pending)
            pollIndex (false);
       #else
        if (isShowing() && needsRescan()) rescan();
       #endif

        selection_->sync (proc_);
        if (seenRevision_ == selection_->revision()) return;

        error_.clear();
        resolveLoaded();
        keepLoadedRowVisible();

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
        auto foot = getLocalBounds().reduced (kEdge).removeFromBottom (kFooterH);
        g.setColour (kBorder);
        g.fillRect (foot.removeFromTop (1));
        g.fillRect (detail_->getX() - 12, foot.getCentreY() - 19, 1, 38);
        auto count = foot.removeFromLeft (kRailW).reduced (5, 13);
        g.setColour (kBodyText);
        g.setFont (labelFont (10.5f));
        const char* heading = "RESULTS";
       #if JUCE_WINDOWS
        if (indexPending_) heading = "UPDATING";
        if (indexFailed_) heading = "REFRESH FAILED";
        if (indexLimited_) heading = "PARTIAL LIST";
       #endif
        g.drawText (heading, count.removeFromTop (18), juce::Justification::centredLeft);
        g.setFont (valueFont (13.0f));
        g.drawText (juce::String ((int) shown_.size()) + " of " + juce::String ((int) all_.size()),
                    count, juce::Justification::centredLeft);
        if (! headerArea_.isEmpty() && listView_.getHeight() > 0)
        {
            const float y = (float) listView_.getY() + 5.0f;
            g.setColour (kBorder.withAlpha (0.36f));
            g.fillRect ((float) railView_.getRight() + 3.0f, y, 1.0f, (float) railView_.getHeight() - 5.0f);
        }

        if (! headerArea_.isEmpty())
        {
            juce::Rectangle<int> nameCell, styleCell, folderCell, authorCell, dateCell;
            columnsOf (headerArea_.withWidth (list_->getWidth()), nameCell, styleCell, folderCell, authorCell, dateCell);

            const auto titleFont = labelFont (10.5f);
            const float track = 0.5f;

            g.setColour (kBodyText.withAlpha (0.95f));

            drawTracked (g, "NAME",    nameCell,   titleFont, track);
            drawTracked (g, "STYLE",   styleCell,  titleFont, track);
            drawTracked (g, "FOLDER",  folderCell, titleFont, track);
            drawTracked (g, "AUTHOR",  authorCell, titleFont, track);
            drawTracked (g, "DATE",    dateCell,   titleFont, track, true);
        }

    }

    inline void PresetBrowserPage::paintOverChildren (juce::Graphics& g)
    {
        ostheme::SectionScope scope (*this);
        const auto c = search_.getBounds().toFloat().getCentre().withX ((float) search_.getX() + 13.0f);
        g.setColour (kBodyText.withAlpha (0.85f));
        g.drawEllipse (c.x - 5, c.y - 5, 8, 8, 1.3f);
        g.drawLine (c.x + 2, c.y + 2, c.x + 6, c.y + 6, 1.4f);
    }

    inline void PresetBrowserPage::resized()
    {
        auto r = getLocalBounds().reduced (kEdge);
        auto tool = r.removeFromTop (kToolH);
        auto filters = getWidth() < 700 ? r.removeFromTop (kToolH) : tool.removeFromRight (405);
        options_.setBounds (filters.removeFromRight (100).reduced (3, 2));
        reset_.setBounds (filters.removeFromRight (64).reduced (3, 2));
        filters.removeFromRight (8);
        styleButton_.setBounds (filters.removeFromRight (108).reduced (3, 2));
        libraryButton_.setBounds (filters.removeFromRight (125).reduced (3, 2));
        tool.removeFromRight (8);
        favoritesOnly_.setBounds (tool.removeFromRight (105).reduced (3, 2));
        search_.setBounds (tool.reduced (2, 2));
        clearField_.setBounds (search_.getBounds().removeFromRight (24));
        r.removeFromTop (8);

        // At the 1060 x 567 design size this leaves exactly 17 complete rows.
        auto foot = r.removeFromBottom (kFooterH);
        foot.removeFromLeft (kRailW + 8);
        const bool compact = getWidth() < 920;
        auto controls = foot.withHeight (28).withCentre (foot.getCentre());
        const int side = compact ? 29 : 36;
        previous_.setBounds (controls.removeFromLeft (side).reduced (2, 0));
        audition_.setBounds (controls.removeFromLeft (78).reduced (2, 0));
        next_.setBounds (controls.removeFromLeft (side).reduced (2, 0));
        controls.removeFromLeft (compact ? 4 : 11);
        phrase_.setBounds (controls.removeFromLeft (compact ? 102 : 122).withSizeKeepingCentre (compact ? 102 : 122, 40));
        detail_->setBounds (foot.withLeft (controls.getX() + (compact ? 14 : 26)));
        locate_.setBounds (controls.removeFromRight (99).reduced (2, 1));

        r.removeFromBottom (4);
        auto rail = r.removeFromLeft (kRailW);
        auto tabs = rail.removeFromTop (28);
        folderMode_.setBounds (tabs.removeFromLeft (kRailW / 2).reduced (1, 2));
        recent_.setBounds (tabs.reduced (1, 2));
        railView_.setBounds (rail);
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
        return (owner_.browseStyles_ ? owner_.styles_ : owner_.folders_).size() + 1;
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
            const bool byStyle = owner_.browseStyles_;
            const auto& filter = byStyle ? owner_.styleFilter_ : owner_.folderFilter_;
            const auto& entries = byStyle ? owner_.styles_ : owner_.folders_;
            const auto key = isAll ? juce::String() : entries[i - 1];
            const bool series = ! byStyle && key.endsWithChar ('/');
            const bool child = ! byStyle && ! series && owner_.groupSessions_ && key.startsWith (sessionsRoot);
            const auto folder = isAll ? juce::String (byStyle ? "ALL STYLES" : "ALL FOLDERS")
                              : ! byStyle ? owner_.folderLabel (key)
                              : key == "none" ? juce::String ("No style") : key;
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

            auto text = row.reduced (8, 0);
            if (! byStyle && ! isAll)
            {
                if (child) text.removeFromLeft (12);
                auto icon = text.removeFromLeft (19).toFloat();
                const float x = icon.getX(), y = icon.getCentreY() - 4.5f;
                if (series && owner_.expandable_.count (key))
                {
                    juce::Path arrow;
                    arrow.startNewSubPath (x + 4, y);
                    arrow.lineTo (x + 9, y + 4.5f);
                    arrow.lineTo (x + 4, y + 9);
                    if (owner_.folderFilter_.startsWith (key))
                        arrow.applyTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::halfPi, x + 6.5f, y + 4.5f));
                    g.strokePath (arrow, juce::PathStrokeType (1.6f));
                }
                else
                {
                    juce::Path folderIcon;
                    folderIcon.startNewSubPath (x, y);
                    folderIcon.lineTo (x + 5, y);
                    folderIcon.lineTo (x + 7, y + 2);
                    folderIcon.lineTo (x + 13, y + 2);
                    folderIcon.lineTo (x + 13, y + 9);
                    folderIcon.lineTo (x, y + 9);
                    folderIcon.closeSubPath();
                    g.strokePath (folderIcon, juce::PathStrokeType (1.0f));
                }
            }
            if (! byStyle || ! isAll)
            {
                const auto it = owner_.folderCounts_.find (key);
                const int total = byStyle ? (key == "none" ? owner_.unstyled_ : owner_.styleCounts_.at (key))
                                  : isAll ? owner_.folderTotal_
                                  : it == owner_.folderCounts_.end() ? 0 : it->second;
                const auto number = juce::String (total);
                const auto font = labelFont (10.5f);
                g.setFont (font);
                g.drawText (number, text.removeFromRight (8 + font.getStringWidth (number)), juce::Justification::centredRight);
                g.setFont (rowFont);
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
        if (! isPrimaryClick (e))
            return;
        const int i = rowAt (e.getPosition());
        if (i < 0 || i >= rows())
            return;

        if (owner_.browseStyles_)
            owner_.setStyleFilter (i == 0 ? juce::String() : owner_.styles_[i - 1]);
        else
        {
            const auto key = i == 0 ? juce::String() : owner_.folders_[i - 1];
            const int y = owner_.railView_.getViewPositionY();
            owner_.setFolderFilter (key);
            // Collapsing the previous branch may have moved the clicked row.
            if (i > 0)
                owner_.railView_.setViewPosition (0, y + (owner_.folders_.indexOf (key) + 1 - i) * kRowH);
        }
        repaint();
        if (owner_.list_->isShowing()) owner_.list_->grabKeyboardFocus();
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
        if (owner_.browseStyles_)
        {
            owner_.setHoverDetail ({});
            return;
        }
        const bool onAFolder = (hover_ > 0 && hover_ <= owner_.folders_.size());
        const auto key = onAFolder ? owner_.folders_[hover_ - 1] : juce::String();
        owner_.setHoverDetail (onAFolder && owner_.libraryFilter_.isNotEmpty() && ! key.startsWithChar ('/')
                                 ? owner_.libraryFilter_ + "  /  " + key : folderPath (key));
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
            g.setFont (valueFont (13.0f));
            g.setColour (kBodyText);
            juce::String message;
           #if JUCE_WINDOWS
            if (owner_.indexPending_)
                message = "Updating library...";
            else if (! owner_.scanned_ && owner_.indexFailed_)
                message = "Index unavailable. Import a preset or refresh.";
            else
           #endif
            if (! owner_.scanned_) message = "Opening the library...";
            else if (owner_.all_.empty()) message = "No presets in the library";
            else if (owner_.folderFilter_.isNotEmpty())
                message = "No matches in " + elideMiddle (g.getCurrentFont(), folderPath (owner_.folderFilter_), getWidth() * 0.65f);
            else if (owner_.recent_.getToggleState() && owner_.recentOrder_.isEmpty()) message = "No recent presets";
            else if (owner_.favoritesOnly_.getToggleState() && owner_.favorites_.empty()) message = "No favorites yet";
            else if (owner_.serum2Hidden_ > 0 && ! owner_.showsSerum2()) message = "Only hidden Serum 2 presets match";
            else message = owner_.query_.isEmpty() ? "No presets match these filters" : "No matching presets";
            g.drawText (message, getLocalBounds(), juce::Justification::centred, true);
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

            juce::Rectangle<int> nameCell, styleCell, folderCell, authorCell, dateCell;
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
            columnsOf (row, nameCell, styleCell, folderCell, authorCell, dateCell);

            const auto fieldFont = labelFont (11.5f);
            const auto fieldInk  = kBodyText.withAlpha (0.86f);

            g.setFont (fieldFont);
            g.setColour (fieldInk);
            auto folder = folderOf (e.relPath);
            if (owner_.mixedLibraries_ || folder.isEmpty())
                folder = e.library + (folder.isEmpty() ? juce::String() : "/" + folder);
            g.drawText (elideMiddle (fieldFont, folder, (float) folderCell.getWidth() - 2),
                        folderCell, juce::Justification::centredLeft, false);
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
            if (const auto dt = dateText (e.modifiedMs); dt.isNotEmpty() && ! dateCell.isEmpty())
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

            // The leading bar and row tint identify the loaded preset.
            g.setFont (labelFont (metrics::kFontTitle));
            g.setColour (loaded ? kBodyText : kBodyText.withAlpha (0.9f));
            g.drawText (elideMiddle (g.getCurrentFont(), leafName (e.name), (float) nameCell.getWidth() - 3.0f),
                        nameCell, juce::Justification::centredLeft, false);
        }
    }

    inline void PresetBrowserPage::List::mouseDown (const juce::MouseEvent& e)
    {
        cancelHold();
        if (! isPrimaryClick (e))
            return;
        const int row = rowAt (e.getPosition());
        if (row < 0 || row >= rows()) return;
        if (isShowing()) grabKeyboardFocus();
        owner_.restoreListFocus_ = true;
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
        const auto started = juce::Time::getMillisecondCounter();
        const auto file = owner_.all_[(size_t) owner_.shown_[(size_t) row]].file;
        const int pressY = e.y - owner_.listView_.getViewPositionY();
        const bool eligible = ! e.mods.isAnyModifierKeyDown() && ! owner_.proc_.canQueueSerum2 (file);
        juce::Component::SafePointer<List> safe (this);
        if (! owner_.loadRow (row, e.mods.isShiftDown()) || ! safe || ! eligible) return;

        // finishRow may have revealed a clipped row. Anchor the hold to
        // the settled viewport only if the press still hits the same row.
        const int scroll = owner_.listView_.getViewPositionY();
        if ((pressY + scroll) / kRowH != row) return;

        // Arm only after synchronous import succeeded. A failed or queued bank
        // must never inherit the previous preset's demo.
        const auto data = owner_.proc_.presetDemo();
        if (! data || owner_.proc_.demoPreviewActive() || ! isShowing()) return;
        hold_.emplace (Hold { e.source, e.mouseDownTime, started, row, scroll, file, data,
                              owner_.proc_.previewEditEpoch(), owner_.transport_->requestId() });
        startTimer (20);
    }

    inline void PresetBrowserPage::List::cancelHold()
    {
        if (! hold_) return;
        stopTimer();
        const bool ours = hold_->playing && hold_->request == owner_.transport_->requestId();
        hold_.reset();
        // An expired retry already stopped. Preserve its status in the footer.
        if (ours && owner_.proc_.demoPreviewActive()) owner_.transport_->stop (true);
    }

    inline void PresetBrowserPage::List::timerCallback()
    {
        if (! hold_) return;
        auto& h = *hold_;
        const auto mods = h.source.getCurrentModifiers();
        if (! isShowing() || isCurrentlyBlockedByAnotherModalComponent()
            || ! h.source.isDragging() || h.source.getComponentUnderMouse() != this
            || mods.withOnlyMouseButtons().getRawFlags() != juce::ModifierKeys::leftButtonModifier
            || mods.isAnyModifierKeyDown() || owner_.editingPaths_
            || owner_.listView_.getViewPositionY() != h.scroll || h.row >= rows()
            || owner_.loadedIndex_ != owner_.shown_[(size_t) h.row]
            || owner_.all_[(size_t) owner_.loadedIndex_].file != h.file
            || owner_.proc_.presetDemo() != h.data || owner_.proc_.previewEditEpoch() != h.epoch
            || owner_.transport_->requestId() != h.request)
            return cancelHold();

        if (h.playing)
        {
            if (! owner_.proc_.demoPreviewActive()) cancelHold();
            return;
        }
        if (owner_.proc_.demoPreviewActive()) return cancelHold();
        if (juce::Time::getMillisecondCounter() - h.started < 350) return;
        owner_.transport_->toggle (h.data);
        h.request = owner_.transport_->requestId();
        h.playing = owner_.transport_->requestedHere();
        if (! h.playing) cancelHold();
        owner_.syncDemo();
    }

    inline void PresetBrowserPage::List::mouseMove (const juce::MouseEvent& e)
    {
        const int i = rowAt (e.getPosition());
        if (i != hover_)
        {
            hover_ = (i >= 0 && i < rows()) ? i : -1;
            repaint();
        }

        setTooltip (hover_ < 0 ? juce::String() : e.x < 30 ? juce::String ("Toggle favorite without loading")
            : owner_.all_[(size_t) owner_.shown_[(size_t) hover_]].name
                + (owner_.all_[(size_t) owner_.shown_[(size_t) hover_]].library == kSerum2Library
                    ? "\nClick to load. Shift-click to check larger sample banks."
                    : "\nClick to load. Hold to hear the demo if available. Use Up and Down to step through results."));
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
        ostheme::SectionScope scope (*this);
        const auto* entry = owner_.loadedEntry();
        auto area = getLocalBounds().reduced (0, 4);
        if (owner_.locate_.isVisible()) area.removeFromRight (104);
        const auto caption = labelFont (11.0f);
        const auto title = uifont::font (14.75f, true);
        const auto& selection = *owner_.selection_;
        const auto name = entry ? leafName (entry->name) : selection.name();
        if (name.isEmpty() && owner_.error_.isEmpty())
        {
            g.setColour (kBodyText);
            g.setFont (caption);
            if (! owner_.all_.empty()) g.drawText (owner_.statusText_, area, juce::Justification::centredLeft);
            return;
        }

        juce::StringArray fields, tags;
        if (entry)
        {
            if (entry->styleFrom != Entry::styleNone)
                fields.add ((entry->styleFrom == Entry::styleFromPath ? "~" : "") + entry->style);
            const auto folder = folderOf (entry->relPath);
            fields.add (entry->library + (folder.isEmpty() ? juce::String() : "/" + elideMiddle (caption, folder, 145)));
            fields.add (entry->author);
            fields.add (sizeText (entry->size));
            fields.add (dateText (entry->modifiedMs));
            fields.removeEmptyStrings();
            for (const auto& t : entry->tags)
                if (! t.equalsIgnoreCase ("Preview")) tags.add (t);
        }
        const auto separator = "  " + juce::String::charToString (0xb7) + "  ";
        const auto extra = owner_.hoverDetail_.isNotEmpty() ? owner_.hoverDetail_
                         : entry != nullptr ? entry->description : juce::String();
        // Hovering a row must not move the loaded title or audition controls.
        if (! entry || entry->description.isEmpty()) area.removeFromTop (9);
        auto top = area.removeFromTop (21);
        g.setFont (caption);
        g.setColour (kBodyText);
        g.drawText ("LOADED", top.removeFromLeft (53), juce::Justification::centredLeft);
        if (entry && owner_.favorites_.count (entry->file.getFullPathName()))
        {
            juce::Path star;
            star.addStar (top.removeFromLeft (18).toFloat().getCentre(), 5, 3, 6);
            g.setColour (kAccentOsc.base);
            g.fillPath (star);
        }
        const auto state = owner_.outsideResults_ ? "Outside results" : ! entry && owner_.scanned_ ? "Outside library" : "";
        if (*state && top.getWidth() >= 175)
        {
            const int labelX = juce::jmin (top.getWidth() - 96, title.getStringWidth (name) + 14);
            auto stateArea = top.withTrimmedLeft (labelX);
            top.setWidth (labelX - 8);
            g.setColour (ostheme::captionOn (kPageBg, kAccentOsc.base));
            g.drawText (state, stateArea, juce::Justification::centredLeft);
        }
        else if (! tags.isEmpty() && top.getWidth() >= 230)
            g.drawText (tags.joinIntoString (separator), top.removeFromRight (top.getWidth() / 3), juce::Justification::centredRight);
        g.setColour (kHeadingText);
        g.setFont (title);
        g.drawText (elideMiddle (title, name, (float) top.getWidth() - 3), top, juce::Justification::centredLeft, false);
        g.setFont (caption);
        g.setColour (kBodyText);
        if (owner_.error_.isNotEmpty())
        {
            g.drawFittedText (owner_.error_, area, juce::Justification::centredLeft, 2);
            return;
        }
        const bool hoverInstead = owner_.hoverDetail_.isNotEmpty() && (! entry || entry->description.isEmpty());
        if (! hoverInstead)
            g.drawText (fields.joinIntoString (separator), area.removeFromTop (17), juce::Justification::centredLeft);
        if (extra.isNotEmpty())
        {
            const auto text = owner_.hoverDetail_.isEmpty() ? extra : elideMiddle (caption, extra, (float) area.getWidth() - 3);
            g.drawText (text, area.removeFromTop (18), juce::Justification::centredLeft);
        }
    }

    inline juce::String PresetBrowserPage::Detail::getTooltip()
    {
        const auto* e = owner_.loadedEntry();
        if (e == nullptr) return owner_.selection_->name();
        juce::StringArray lines { e->name, e->author, e->tags.joinIntoString (", "), e->description };
        lines.removeEmptyStrings();
        return lines.joinIntoString ("\n");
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
