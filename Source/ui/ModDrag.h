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
#if ! JUCE_WINDOWS
 #include <unistd.h>        // getpid(); see currentProcessId() further down
#endif
#include "PluginProcessor.h"
#include "ErraSynthTheme.h"

// ============================================================================
//  Modulation by drag and drop - the mechanism.
//
//  The engine has been able to modulate one parameter from another all along:
//  connectModulation() is what the control port's `mod connect` calls, and the
//  matrix page has been showing the results read-only. What was missing is a
//  way to say "this one drives that one" without leaving the control you are
//  looking at, which is the gesture Vital is built around.
//
//  The transport is juce::DragAndDropContainer rather than a port of Vital's
//  ModulationManager. That class is 2000 lines of OpenGL and what is worth
//  taking from it is the arithmetic in defaultAmount() below, not the drawing:
//  the container already knows how to find the deepest component under the
//  pointer, ask it whether it wants the drop, and keep the drag alive across
//  windows.
//
//  A control opts in by inheriting ModDropTarget. Because that is a mixin, a
//  cell keeps juce::Component as its base and gains only the drop handling.
// ============================================================================
namespace osui
{
namespace moddrag
{
    // ---- telling our drags apart from anyone else's -------------------------
    //  The window already accepts file drops, and a drop target that answered
    //  every drag it saw would react to those too. Tagging the description is
    //  cheaper than comparing source components.
    inline const char* tagPrefix = "osmod:";

    inline juce::String tagFor (const std::string& source)
    {
        return juce::String (tagPrefix) + juce::String (source);
    }

    inline juce::String sourceIn (const juce::var& description)
    {
        const juce::String text = description.toString();
        const juce::String prefix (tagPrefix);
        return text.startsWith (prefix) ? text.substring (prefix.length()) : juce::String();
    }

    // ---- a breadcrumb trail for the drag, when it is asked for --------------
    //  A drag is one gesture made of a dozen callbacks, and when it does not
    //  arrive the useful question is which of them never ran - which a
    //  screenshot cannot answer and a debugger makes awkward. Set
    //  ERRA_SYNTH_TRACE_DRAG=1 and the whole sequence lands in
    //  %APPDATA%/ErraSynth/drag_trace_<pid>.log, including the screen rectangle
    //  of every chip, which is also how a test finds them without guessing.
    //
    //  One process, one file. Every instance on the machine writes the same
    //  lines - a standalone and a VST3 inside a DAW are both "the editor" - and
    //  with a shared path the two interleave, so a test that reads the log gets
    //  whichever instance last wrote a line. That is not a rare setup here: the
    //  DAW is usually open while the standalone is being driven, and both are
    //  polling at 30Hz, so the file is a blend of two windows' rectangles and
    //  aiming at one of them lands in the other. The pid goes in the name for
    //  the same reason the control port is per-instance: the file belongs to the
    //  process that wrote it.

    // JUCE 8 dropped Process::getCurrentProcessId(), and <windows.h> is not worth
    // bringing into a header every UI translation unit includes - vital has
    // enough of its own. Declare the one entry point instead.
    #if JUCE_WINDOWS
    extern "C" __declspec (dllimport) unsigned long __stdcall GetCurrentProcessId();
    #endif

    // Never 0. The pid is in the file name precisely so two instances cannot
    // interleave into one log (see the note above); a constant would collapse
    // that separation and blend both windows' rectangles into the same file.
    inline int currentProcessId()
    {
    #if JUCE_WINDOWS
        return (int) GetCurrentProcessId();
    #else
        return (int) ::getpid();
    #endif
    }

    inline bool traceEnabled()
    {
        static const bool on =
            juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_TRACE_DRAG", "").isNotEmpty();
        return on;
    }

    // The trail's path. Exposed because the test has to read the same file the
    // app wrote, and re-deriving the naming rule in Python is how the two
    // versions of it drift apart.
    //
    // JUCE 8 dropped Process::getCurrentProcessId(), so the one Win32 entry
    // point is declared here rather than pulling <windows.h> into a header that
    // every UI translation unit includes (vital brings enough of its own).
    inline juce::File traceFile()
    {
        static const auto file = []
        {
            auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                           .getChildFile ("ErraSynth");
            dir.createDirectory();

            return dir.getChildFile ("drag_trace_" + juce::String (currentProcessId()) + ".log");
        }();

        return file;
    }

    inline void trace (const juce::String& line)
    {
        if (! traceEnabled())
            return;

        traceFile().appendText (line + juce::newLine);
    }

    // ---- does a caption fit in the width its cell gave it -------------------
    //  A Label narrower than its own text squeezes the text horizontally, and
    //  keeps squeezing it down to setMinimumHorizontalScale (0.5f in this
    //  interface). That squeeze is invisible twice over: the string is the same
    //  either way, so reading the source finds nothing wrong with it; and
    //  whether it happens at all depends on the width a cell happened to get,
    //  which is layout arithmetic spread over several files.
    //
    //  So the arithmetic is written down rather than estimated. `need` is
    //  textWidth / width, so over 1 means the label has to squeeze; `shown` is
    //  the horizontal scale that was actually drawn.
    //
    //  Read the *last* line per key. A layout settles over several resized()
    //  passes and the window's own scale is one of the things that settles
    //  late, so an early line can describe a size the page never had.
    inline void traceFit (const juce::Label& label, const juce::String& key)
    {
        if (! traceEnabled())
            return;

        const juce::String text = label.getText();
        const float width = (float) label.getWidth();
        if (text.isEmpty() || width <= 1.0f)
            return;

        const juce::Font font = label.getFont();
        const float textWidth = font.getStringWidthFloat (text);
        if (textWidth <= 1.0f)
            return;

        const float minScale = label.getMinimumHorizontalScale();

        trace ("caption  key " + key
               + "  text " + text
               + "  w " + juce::String (width, 1)
               + "  tw " + juce::String (textWidth, 1)
               + "  need " + juce::String (textWidth / width, 3)
               + "  shown " + juce::String (juce::jlimit (minScale, 1.0f, width / textWidth), 3)
               + "  min " + juce::String (minScale, 2)
               + "  fs " + juce::String (font.getHeight(), 1));
    }

    // ---- how deep a connection goes when it is made by dragging -------------
    //  A knob is rarely sitting at zero when a source lands on it, so "how much"
    //  has an obvious answer available for free: spend the travel that is left.
    //  Drop an LFO on a cutoff parked at 30% and the modulation takes the other
    //  70%, which is the connection the user was reaching for.
    //
    //  The floor matters more than it looks. Without it, dropping onto a knob
    //  already at the top makes a connection that does nothing at all, and the
    //  first impression of the feature is that it silently failed. Vital pays
    //  the same price with kDefaultModulationRatio; 0.25 is its number.
    //
    //  A negative anchor means the control has no travel of its own to give -
    //  a dropdown or a switch - and gets the floor exactly.
    inline double defaultAmount (double anchor01)
    {
        constexpr double kFloor = 0.25;
        if (anchor01 < 0.0)
            return kFloor;
        return std::max (kFloor, 1.0 - juce::jlimit (0.0, 1.0, anchor01));
    }

    // ---- what a source looks like -------------------------------------------
    //  Keyed by the engine's own names. The families are the ones the source
    //  strip groups by, so a chip and the band it draws across a control read as
    //  the same thing - which is the whole point of colouring them at all.
    inline const char* familyOf (const std::string& source)
    {
        if (source.compare (0, 4, "lfo_") == 0)    return "LFO";
        if (source.compare (0, 4, "env_") == 0)    return "ENV";
        if (source.compare (0, 6, "random") == 0)  return "RND";
        if (source.compare (0, 6, "macro_") == 0)  return "MACRO";
        return "PERF";
    }

    // ---- does this source hold still? ---------------------------------------
    //  Most of what drives a control moves on its own: an LFO, an envelope, the
    //  random source. The band those draw is an *interval* - everywhere the
    //  value could be a moment from now - and that is the honest picture,
    //  because the thing pushing will visit every point of it.
    //
    //  A macro is not one of those. It is a number the user sets and nothing
    //  else ever moves, so the only place it pushes to is where it is right now.
    //  Drawing it the full interval claims the knob will travel somewhere it
    //  never goes, and a macro sitting at zero - its default - drew a collar at
    //  full depth over a connection that was contributing nothing at all. That
    //  reads as "the band did not follow the macro", and it was the band telling
    //  the truth about a different question.
    //
    //  The performance sources hold a value too, but they hold *zero* between
    //  notes. Shrinking their bands to nothing whenever the hand is off the
    //  keyboard would be the opposite mistake, so they are left alone.
    inline bool isStaticSource (const std::string& source)
    {
        return source.compare (0, 14, "macro_control_") == 0;
    }

    //  What that source is worth right now, 0..1, or -1 for a source whose band
    //  means "the whole interval". The callers hand this straight to
    //  makeModRing(), so the sentinel has to live here rather than being spelled
    //  out at each call site.
    inline float staticSourceLevel (ErraSynthAudioProcessor& proc, const std::string& source)
    {
        if (! isStaticSource (source))
            return -1.0f;

        const auto& controls = proc.engine().getControls();
        auto it = controls.find (source);
        if (it == controls.end() || it->second == nullptr)
            return -1.0f;

        return juce::jlimit (0.0f, 1.0f, it->second->value());
    }

    //  The *handle* form. A caller that stores what this returns keeps following
    //  the skin; one that only wants a colour for right now uses the resolved
    //  wrapper below. Both exist because both callers exist, and because the two
    //  are not interchangeable: the dock keeps its family colours for the life
    //  of the window, so storing the resolved form there froze the whole source
    //  strip at the skin it was built with.
    inline ostheme::ThemeColour accentHandleForSource (const std::string& source)
    {
        const juce::String family (familyOf (source));
        if (family == "LFO")   return osui::kAccentLfo.base;
        if (family == "ENV")   return osui::kAccentEnv.base;
        if (family == "RND")   return osui::kAccentRandom.base;
        if (family == "MACRO") return osui::kAccentVoice.base;
        // Not a module: a performance source is the engine's own thing, so it
        // gets the engine accent rather than borrowing a module's.
        return osui::kAccentEngine.base;
    }

    inline juce::Colour colourForSource (const std::string& source)
    {
        return (juce::Colour) accentHandleForSource (source);
    }

    // "lfo_3" is not a caption, and neither is "macro_control_1" - which is what
    // the engine actually calls its four macros, and which does not fit in the
    // 88px source strip. The engine names its own sources, so the shortening has
    // to happen on display rather than by renaming anything.
    //
    // Here rather than in the strip so that a connection is named the same
    // wherever it is named: the chip it was dragged from, the menu that edits it
    // and the matrix row that lists it.
    inline juce::String sourceLabel (const std::string& source)
    {
        static const std::pair<const char*, const char*> fixed[] = {
            { "random",         "RND ALL" },
            { "note",           "NOTE"    },
            { "velocity",       "VEL"     },
            { "aftertouch",     "AFTER"   },
            { "mod_wheel",      "MOD WHL" },
            { "pitch_wheel",    "PITCH"   },
            { "slide",          "SLIDE"   },
            { "lift",           "LIFT"    },
            { "note_in_octave", "OCTAVE"  },
            { "stereo",         "STEREO"  },
        };

        for (const auto& entry : fixed)
            if (source == entry.first)
                return juce::String (entry.second);

        // "<family>_<number>", where the family may be more than one word.
        // Taking the last underscore rather than the first is what turns
        // macro_control_1 into "MACRO 1" instead of an ellipsis.
        const auto lastUnderscore = source.rfind ('_');
        if (lastUnderscore != std::string::npos && lastUnderscore + 1 < source.size()
            && source.find_first_not_of ("0123456789", lastUnderscore + 1) == std::string::npos)
            return juce::String (familyOf (source)) + " " + juce::String (source.substr (lastUnderscore + 1));

        return juce::String (source).toUpperCase();
    }

    // The same source in the dock's chip strip, where thirteen of them share one
    // 1048px row and a performance control gets about 59 of those pixels. Four
    // or five characters at 9.5px, so "MOD WHL" becomes "MW" and "OCTAVE" becomes
    // "OCT" - and the full name is one hover away, because sourceLabel() is what
    // the tooltip and the matrix row still use. A chip is a handle for a drag
    // more than it is a caption, which is what makes the abbreviation fair.
    inline juce::String chipLabel (const std::string& source)
    {
        static const std::pair<const char*, const char*> short_[] = {
            { "random",         "RND"   },
            { "note",           "NOTE"  },
            { "velocity",       "VEL"   },
            { "aftertouch",     "AFT"   },
            { "mod_wheel",      "MW"    },
            { "pitch_wheel",    "PW"    },
            { "slide",          "SLD"   },
            { "lift",           "LFT"   },
            { "note_in_octave", "OCT"   },
            { "stereo",         "ST"    },
            { "expr",           "EXP"   },
        };

        for (const auto& entry : short_)
            if (source == entry.first)
                return juce::String (entry.second);

        // "macro_control_1" -> "MAC 1", so four macros still say which is which
        // at the width a macro gets. Written out rather than shared with
        // sourceIndex() in ModDock.h, because this header is the one the dock
        // includes and not the other way round.
        if (source.compare (0, 6, "macro_") == 0)
        {
            const auto lastUnderscore = source.rfind ('_');
            const int number = lastUnderscore == std::string::npos
                             ? 0
                             : juce::String (source.substr (lastUnderscore + 1)).getIntValue();
            return "MAC " + juce::String (number);
        }

        return sourceLabel (source);
    }

    // ---- B: how deep a connection goes, decided in the same gesture ---------
    //  A drag that ends on a control has already travelled half the window to get
    //  there, and that travel says nothing about how deep the modulation should
    //  be. What does say something is the travel *after* the source lands: keep
    //  pulling once it is on the dial and the depth answers the hand, let go and
    //  it is committed. Vital charges the same idea to a second knob; this
    //  charges it to the gesture that was already in the air.
    //
    //  The midband is what keeps it honest. The cell's midline is the engine's
    //  own default, so a hand that lands on a control and stops - which is what
    //  aiming at one looks like - releases exactly the depth the control would
    //  have had without any of this. Only the half-cell above and below the
    //  midline is a reading.
    //
    //  Note what bounds this gesture from above, because it is not a taste
    //  decision: the depth can only be set while the pointer is still inside the
    //  target, and the target is one cell. A drag that leaves the cell before
    //  the button comes up dropped nothing, exactly as it would have without any
    //  of this. So the whole tuning range is half a cell in each direction, and
    //  the sensitivity below is chosen to make that span worth having rather
    //  than to make a pixel mean a fixed amount of anything.
    //
    //  Declared here, above ModDropTarget, because that class is the one that
    //  reads them; the geometry below could not see them yet.
    static constexpr float kAmountDeadZonePixels = 6.0f;

    //  One whole unit of amount per this many pixels either side of the midline.
    //  40 makes the half-cell a page dial has to give worth about 0.45 either
    //  way, and the half-cell a dock cell has worth about 0.22. Halving it to 80
    //  was tried first - the gesture ran out of cell before it ran out of hand.
    static constexpr float kAmountPixelsPerUnit = 40.0f;

    // ---- a control a source can be dropped on -------------------------------
    class ModDropTarget : public juce::DragAndDropTarget
    {
    public:
        // A handle, not a colour. This is the module's accent as the drop mark
        // wears it, and the mark is drawn during paint - so a resolved copy
        // would leave the one highlight that says "you can drop here" lit for
        // the previous skin.
        ModDropTarget (ErraSynthAudioProcessor& proc, juce::Component& host,
                       std::string paramName, ostheme::ThemeColour accent)
            : proc_ (proc), host_ (host), paramName_ (std::move (paramName)), accent_ (accent)
        {
        }

        // The engine's own destination tables are the authority on what can be
        // modulated. Asking them rather than keeping a list here means a
        // parameter that gains a modulation input starts accepting drops with no
        // change to this file, and that a structural parameter - an effect's
        // place in the chain, a filter type - never lights up with a promise it
        // cannot keep.
        bool isInterestedInDragSource (const SourceDetails& d) override
        {
            return sourceIn (d.description).isNotEmpty() && wantsDragAt (d.localPosition);
        }

        //  ---- one control, several destinations -------------------------------
        //  用户模块页的谱窗不是一颗旋钮：一个组件里装着五样东西（lo、hi 两条
        //  边界线 + EQ 节点的频率/增益/Q）。它既要回答"手在这个位置落下来，
        //  算给哪个参数"，也要在还真说不出目标的时候先把拖动收进来（好把可选
        //  的那几个摆出来给用户挑）。所以是两个问题、两个钩子：
        //
        //    destinationAt()  「落在这里 = 哪个目标」，空串 = 这里不接。
        //    wantsDragAt()    「要不要让这次拖动进入本组件」，默认 = 上面那个
        //                     有答案。组件需要先展开再让用户选，就覆写它。
        //
        //  ★ 单目标的控件一个字都不用改：默认实现返回构造时那个名字。
        virtual std::string destinationAt (juce::Point<int> localPos) const
        {
            juce::ignoreUnused (localPos);
            return paramName_;
        }

        //  Non-const on purpose: the answer comes from the engine's own tables,
        //  and asking them is not a const operation (isModulationDestination).
        virtual bool wantsDragAt (juce::Point<int> localPos)
        {
            return proc_.isModulationDestination (destinationAt (localPos));
        }

        // Whether the engine would take a modulation on this control, which is
        // the same question the drop target answers. Public because a test wants
        // to know where the drops can land without starting a drag.
        bool acceptsDrop() { return isDestination(); }

        void itemDragEnter (const SourceDetails& d) override
        {
            trace ("  enter      " + juce::String (paramName_) + " (hot)");
            setHot (true);
            beginIncoming (d);
        }

        void itemDragMove (const SourceDetails& d) override
        {
            setHot (true);
            updateIncoming (d);
        }

        void itemDragExit (const SourceDetails&) override
        {
            setHot (false);
            clearIncoming();
        }

        void itemDropped (const SourceDetails& d) override
        {
            setHot (false);

            const juce::String source = sourceIn (d.description);
            //  Which of this component's destinations the hand came down on.
            //  A single-target control answers with the one name it was built
            //  with; the spectrum window answers with whichever handle is under
            //  the pointer, and with nothing at all for the rest of the plate.
            const std::string dest = destinationAt (d.localPosition);

            if (source.isEmpty() || dest.empty() || ! proc_.isModulationDestination (dest))
            {
                clearIncoming();
                trace ("  dropped    REJECTED source=" + source + " dest=" + juce::String (dest));
                return;
            }

            if (existingSlot (source.toStdString(), dest) > 0)
            {
                clearIncoming();
                trace ("  dropped    unchanged " + source + " -> " + juce::String (dest));
                return;
            }

            // How deep it lands is the base unless the hand kept travelling
            // after the source arrived; then it is what that travel asked for.
            // See kAmountArmPixels.
            const double amount = incoming_ ? incomingAmount_ : defaultAmountFor();
            const bool tuned = incomingArmed_;
            clearIncoming();

            const int slot = connectTo (source.toStdString(), amount, dest);
            if (slot <= 0)                       // all 64 slots taken
            {
                trace ("  dropped    NO SLOT for " + source + " -> " + juce::String (dest));
                return;
            }

            trace ("  dropped    " + source + " -> " + juce::String (dest)
                   + "  slot " + juce::String (slot)
                   + "  amount " + juce::String (amount, 3)
                   + "  base " + juce::String (incomingBase_, 3)
                   + "  dead " + juce::String (kAmountDeadZonePixels, 1)
                   + "  unit " + juce::String (kAmountPixelsPerUnit, 1)
                   + "  off " + juce::String (incomingTravel_, 1)
                   + "  armed " + juce::String (tuned ? 1 : 0));

            // The connection is finished now - amount written, bipolar undone -
            // so this is the first moment a refresh can be trusted to see it.
            if (changed_)
                changed_();

            if (onDropped_)
                onDropped_ (source.toStdString(), slot);
        }

        // The connection a drop makes, split out because the menu offers the
        // same thing for a control that is awkward to drag onto. Returns the
        // parameter slot it landed in, or 0 when the engine is full.
        int connect (const std::string& source, double amount)
        {
            return connectTo (source, amount, paramName_);
        }

        // The same, aimed at a named destination. A component with more than one
        // control inside it has to say *which* one a drop meant, and it must say
        // it at the moment of the drop rather than by writing this->paramName_
        // first - the menu is still built from that field.
        int connectTo (const std::string& source, double amount, const std::string& dest)
        {
            if (dest.empty() || ! proc_.isModulationDestination (dest))
                return 0;

            // Re-dropping an existing route must not initialise its slot again.
            if (const int existing = existingSlot (source, dest); existing > 0)
                return existing;

            // Flush the preceding edit. connectModulation records the topology
            // immediately, so fold the initial slot values into that same entry.
            proc_.beginUndoGesture();
            const int slot = proc_.connectModulation (source, dest);
            if (slot <= 0)
            {
                proc_.endUndoGesture();
                return 0;
            }

            const std::string slotName = "modulation_" + std::to_string (slot);

            // Silent on purpose. The notification belongs to whoever finishes the
            // connection, because the engine hands a fresh one over bipolar and
            // this function undoes that two lines down: notifying from here would
            // rebuild the cell from a connection that still reads bipolar, and
            // draw it that way until the next 20Hz tick.
            setAmount (slot, amount, false);

            // One direction, explicitly. The engine leaves a fresh connection
            // bipolar, which would turn "spend the remaining travel" into a
            // symmetric +/- of half that - the wrong shape, and not what the
            // amount next to it says. Bipolar is a deliberate choice, and the
            // place to make it is the control's own menu, not a side effect of
            // having dragged something onto it.
            proc_.setControlValue (slotName + "_bipolar", 0.0f);
            proc_.absorbUndoTop();
            proc_.endUndoGesture();
            return slot;
        }

        // How much a fresh connection should take: the travel the control has
        // left. See defaultAmount().
        double defaultAmountFor() const
        {
            return defaultAmount (anchor_ ? anchor_() : -1.0);
        }

        // ---- writing a connection's depth -----------------------------------
        //  The one place that knows how a modulation amount is named. The menu,
        //  a fresh drop and a drag of the collar all come through here, so none
        //  of them can drift from the engine's spelling of it.
        //
        //  `notify` exists for the collar: while a hand is on it the band has to
        //  follow the hand, and a change handler that rebuilds this cell from the
        //  engine would pull the band back to whatever the poll last saw. The
        //  cell holds its own copy for the duration and lets the 20Hz tick
        //  settle it afterwards.
        void setAmount (int slot, double amount, bool notify = true)
        {
            const std::string slotName = "modulation_" + std::to_string (slot);
            proc_.setControlValue (slotName + "_amount",
                                   (vital::mono_float) juce::jlimit (-1.0, 1.0, amount));
            if (notify && changed_)
                changed_();
        }

        // ---- right click ----------------------------------------------------
        //  A drag is how a connection is made; this is how it is read back,
        //  retuned and taken off again. Without it, undoing a mis-drop would mean
        //  finding the matrix page first - and "how do I get rid of this" is the
        //  first question the gesture raises.
        //
        //  It also answers the one a band cannot: what is already on this control,
        //  which is unreadable when the band is a hairline because the knob is
        //  parked at the end of its travel.
        //
        //  Amounts are a short list of stops rather than a field to type in. How
        //  deep a modulation goes is decided by ear and by the second, and eight
        //  stops settle it in one click; an entry box would cost more room in the
        //  menu than it buys. Finer work, and anything that wants to be seen as a
        //  curve, belongs on the matrix page.
        void showMenu (juce::Component* anchor)
        {
            // Panels are the only thing that can run a menu here, and the menu
            // outlives this call, so the anchor has to be watched rather than
            // held.
            juce::Component::SafePointer<juce::Component> safeAnchor (anchor);

            // Item IDs are indices into this list, and the list has to outlive
            // the menu - which it does, because the callback below is the only
            // owner.
            auto actions = std::make_shared<std::vector<std::function<void()>>>();

            auto add = [&actions] (juce::PopupMenu& parent, const juce::String& text,
                                   bool enabled, bool ticked, std::function<void()> fn)
            {
                parent.addItem (juce::PopupMenu::Item (text).setEnabled (enabled)
                                    .setTicked (ticked)
                                    .setID ((int) actions->size() + 1));
                actions->push_back (std::move (fn));
            };

            auto write = [this] (const std::string& slotName, const char* field, float value)
            {
                proc_.setControlValue (slotName + "_" + field, value);
                if (changed_)
                    changed_();
            };

            std::vector<ErraSynthAudioProcessor::ModulationLink> mine;
            for (const auto& link : proc_.modulationLinks())
                if (link.destination == paramName_)
                    mine.push_back (link);

            // Which control the menu was actually built for, and for how many
            // connections - the two things a screenshot of a popup cannot say,
            // because a popup is its own window and lands wherever it likes.
            trace ("menu       " + juce::String (paramName_) + "  connections "
                   + juce::String ((int) mine.size()) + "  at "
                   + (safeAnchor != nullptr ? safeAnchor->getScreenBounds().toString()
                                            : juce::String ("no anchor")));

            juce::PopupMenu root;

            //  The two commands the double-click no longer carries (2026-11-09):
            //  "type this value" and "back to the parameter's default". Above
            //  everything else because they are about the control itself, and
            //  the rest of the menu is about what is driving it.
            if (setValueRequest_ != nullptr || resetRequest_ != nullptr)
            {
                add (root, "Set value...", setValueRequest_ != nullptr, false,
                     [this] { if (setValueRequest_) setValueRequest_(); });
                add (root, "Reset to default", resetRequest_ != nullptr, false,
                     [this] { if (resetRequest_) resetRequest_(); });
                root.addSeparator();
            }

            if (mine.empty())
            {
                add (root, "nothing is driving this yet", false, false, [] {});
            }
            else
            {
                // Four up, four down, and a separator between them so that the
                // negative half reads as "inverted" rather than as a typo.
                static const float stops[] = { 1.0f, 0.75f, 0.5f, 0.25f,
                                               -0.25f, -0.5f, -0.75f, -1.0f };

                for (const auto& link : mine)
                {
                    const std::string slotName = "modulation_" + std::to_string (link.slot);
                    const bool bipolar = link.bipolar;
                    const bool stereo = link.stereo;
                    const bool bypassed = link.bypassed;

                    juce::PopupMenu sub;

                    juce::PopupMenu amounts;
                    for (int i = 0; i < 8; ++i)
                    {
                        if (i == 4)
                            amounts.addSeparator();
                        const float v = stops[i];
                        add (amounts, juce::String (v, 2), true,
                             std::abs (link.amount - v) < 0.005f,
                             [this, slot = link.slot, v] { setAmount (slot, (double) v); });
                    }
                    sub.addSubMenu ("Amount", amounts);

                    sub.addSeparator();
                    add (sub, "Bipolar", true, bipolar,
                         [write, slotName, bipolar] { write (slotName, "bipolar", bipolar ? 0.0f : 1.0f); });
                    add (sub, "Stereo", true, stereo,
                         [write, slotName, stereo] { write (slotName, "stereo", stereo ? 0.0f : 1.0f); });
                    add (sub, "Bypass", true, bypassed,
                         [write, slotName, bypassed] { write (slotName, "bypass", bypassed ? 0.0f : 1.0f); });

                    sub.addSeparator();
                    add (sub, "Disconnect", true, false,
                         [this, link] { proc_.disconnectModulation (link.source, link.destination);
                                        if (changed_) changed_(); });

                    root.addSubMenu (sourceLabel (link.source), sub);
                }

                root.addSeparator();
                add (root, "Disconnect everything", true, false,
                     [this] { for (const auto& link : proc_.modulationLinks())
                                  if (link.destination == paramName_)
                                      proc_.disconnectModulation (link.source, link.destination);
                              if (changed_) changed_(); });
            }

            // The other half of a drag that is hard to perform: a control inside
            // a scrolled page, or one whose cell is too narrow to aim at. Grouped
            // exactly as the source strip groups its chips, so the two read as
            // the same list.
            {
                juce::PopupMenu sources;
                static const char* const kOrder[] = { "LFO", "ENV", "RND", "MACRO", "PERF" };

                for (const char* family : kOrder)
                {
                    juce::PopupMenu group;
                    for (const auto& name : proc_.modulationSources())
                        if (juce::String (familyOf (name)) == family)
                            add (group, sourceLabel (name), true, false,
                                 [this, name] { connect (name, defaultAmountFor());
                                                if (changed_) changed_(); });

                    if (group.getNumItems() > 0)
                        sources.addSubMenu (family, group);
                }

                root.addSubMenu ("Connect to", sources);
            }

            if (showInMatrix_)
            {
                root.addSeparator();
                add (root, "Show in matrix", true, false, showInMatrix_);
            }

            auto onResult = [actions] (int result)
            {
                if (result >= 1 && result <= (int) actions->size())
                    (*actions)[(size_t) result - 1]();
            };

            //  Under the cell that was right-clicked. When there is no anchor
            //  at all - a menu built before the target was known - it still has
            //  to open, so the unanchored path stays; see ui/Menu.h for why the
            //  anchoring call also carries the LookAndFeel.
            if (safeAnchor != nullptr)
                osui::menu::show (root, *safeAnchor, onResult);
            else
                root.showMenuAsync (juce::PopupMenu::Options(), onResult);
        }

        // ---- the state a cell draws with ------------------------------------
        //  Hot is the one control under the pointer during a drag. Hint is the
        //  quieter mark every other reachable control carries for the duration,
        //  which is the only thing that tells the user where a drop could land
        //  before they have committed to one.
        bool dropHot() const { return hot_; }
        bool dropHint() const { return hint_; }
        ostheme::ThemeColour dropAccent() const { return accent_; }
        const std::string& destination() const { return paramName_; }

        //  A control whose parameter follows a tab (the merged FILTER column's
        //  cutoff: filter_1_cutoff on one tab, filter_2_cutoff on the other) is
        //  one target with two destinations, not two controls taking turns -
        //  the destination has to move where the value does. Without this the
        //  bar kept accepting drops for the filter it was no longer editing.
        void setDestination (std::string name) { paramName_ = std::move (name); }

        // What a source currently in the air over this control would land as.
        // Only meaningful while the drag is over it - the cell uses it to draw
        // the connection that has not been made yet, which is the only way the
        // depth can be read before the hand lets go.
        bool hasIncoming() const { return incoming_; }
        const std::string& incomingSource() const { return incomingSource_; }
        double incomingAmount() const { return incomingAmount_; }

        // The cell needs the engine back to read the connections that point at
        // it; holding a second reference in the cell would be a second thing to
        // keep in step.
        ErraSynthAudioProcessor& processor() const { return proc_; }

        void beginDragHint() { setHint (true); }
        void endDragHint() { setHint (false); setHot (false); }

        // 0..1 where the dial sits, or negative when there is no dial.
        void setAnchor (std::function<double()> fn) { anchor_ = std::move (fn); }
        void onDropped (std::function<void (const std::string&, int)> fn) { onDropped_ = std::move (fn); }

        // Called after the menu changes anything, so the cell can redraw before
        // the poll gets round to it.
        void setChangeHandler (std::function<void()> fn) { changed_ = std::move (fn); }

        // Where "Show in matrix" goes. Installed by the editor once the pages
        // exist, so a cell never has to know which tab index the matrix is.
        void setShowInMatrixHandler (std::function<void()> fn) { showInMatrix_ = std::move (fn); }

        //  The two value commands a double-click used to cover. Installed only by
        //  a cell that holds a number (KnobCell); a dropdown leaves them empty
        //  and the menu shows neither, because a list's "default" is a word and
        //  typing one is a different feature (see ValueEntry.h).
        void setValueEntryRequests (std::function<void()> openEntry,
                                    std::function<void()> resetToDefault)
        {
            setValueRequest_ = std::move (openEntry);
            resetRequest_ = std::move (resetToDefault);
        }

    private:
        bool isDestination() { return proc_.isModulationDestination (paramName_); }

        int existingSlot (const std::string& source, const std::string& dest) const
        {
            return proc_.engine().getConnectionIndex (source, dest) + 1;
        }

        // ---- the drag in the air over this control --------------------------
        void beginIncoming (const SourceDetails& d)
        {
            const juce::String source = sourceIn (d.description);
            if (source.isEmpty() || ! isDestination())
                return;

            // The existing ring already shows exactly what will survive the drop.
            if (existingSlot (source.toStdString(), paramName_) > 0)
                return;
            incoming_ = true;
            incomingSource_ = source.toStdString();
            incomingBase_ = defaultAmountFor();
            incomingMidline_ = (float) host_.getHeight() * 0.5f;
            incomingTravel_ = 0.0f;
            incomingAmount_ = incomingBase_;
            incomingArmed_ = false;
            updateIncoming (d);
        }

        void updateIncoming (const SourceDetails& d)
        {
            if (! incoming_)
                return;

            // Where the pointer is *inside the cell*, not how far it has come
            // since it crossed the edge. The chips are in the dock and the
            // controls are above them, but not directly above: a drag crosses a
            // cell's edge at whatever height its diagonal happens to reach it,
            // and that bearing says nothing at all about how deep the modulation
            // should be. Measuring from the midline is the same reading for the
            // same landing, whichever way the hand came in.
            //
            // Up is deeper, the same way round as every dial in the plugin and
            // the same way round as a RotaryVerticalDrag turns its value.
            const float past = incomingMidline_ - (float) d.localPosition.y;
            incomingTravel_ = past;

            if (std::abs (past) < kAmountDeadZonePixels)
            {
                // Aiming, not asking: put it back to the default rather than
                // leaving the last reading showing.
                if (incomingArmed_)
                {
                    incomingArmed_ = false;
                    incomingAmount_ = incomingBase_;
                    repaintHost();
                }
                return;
            }

            const double amount = incomingBase_ + (double) past / kAmountPixelsPerUnit;
            const double clamped = juce::jlimit (-1.0, 1.0, amount);
            if (incomingArmed_ && std::abs (clamped - incomingAmount_) < 1.0e-4)
                return;

            incomingArmed_ = true;
            incomingAmount_ = clamped;
            repaintHost();
        }

        void clearIncoming()
        {
            if (! incoming_)
                return;
            incoming_ = false;
            incomingSource_.clear();
            incomingArmed_ = false;
            repaintHost();
        }

        // A cell that is not on screen has nothing to redraw, and a repaint on
        // one that is invisible is how a drag across a scrolled-away page would
        // still cost a frame each time.
        void repaintHost()
        {
            if (host_.isShowing())
                host_.repaint();
        }

        void setHot (bool on)
        {
            if (hot_ == on)
                return;
            hot_ = on;
            repaintHost();
        }

        void setHint (bool on)
        {
            if (hint_ == on)
                return;
            hint_ = on;
            repaintHost();
        }

        ErraSynthAudioProcessor& proc_;
        juce::Component& host_;
        std::string paramName_;
        ostheme::ThemeColour accent_;
        std::function<double()> anchor_;
        std::function<void (const std::string&, int)> onDropped_;
        std::function<void()> changed_;
        std::function<void()> showInMatrix_;
        std::function<void()> setValueRequest_;   // "Set value..." - see setValueEntryRequests
        std::function<void()> resetRequest_;      // "Reset to default"
        bool hot_ = false;
        bool hint_ = false;

        // The source currently in the air over this control, and the depth the
        // travel since it arrived has asked for. See kAmountArmPixels.
        bool incoming_ = false;
        std::string incomingSource_;
        double incomingBase_ = 0.0;     // the engine's default for this anchor
        float incomingMidline_ = 0.0f;  // the cell's half height
        float incomingTravel_ = 0.0f;   // signed: + is above the midline, deeper
        double incomingAmount_ = 0.0;
        bool incomingArmed_ = false;
    };

    // ---- one connection, as a control keeps its own copy of it --------------
    //  Both places that let a connection be retuned without leaving the control
    //  - a dial's collar and the FX strip's mix bar - need the same five things
    //  about it: where it is addressed, what it is called, what colour it wears,
    //  how deep it goes, and which of the two shapes it has. None of them can be
    //  recovered from a ModRing, which is a *picture*: it holds the two ends of
    //  a journey and nothing that can be written back.
    //
    //  So a control holds one of these per connection and derives the picture
    //  from it. Here rather than in either control, for the same reason
    //  makeModRing() is here: the two must not be able to disagree about what a
    //  connection *is*.
    struct ModConnection
    {
        int slot = 0;                   // the engine's slot - how the amount is addressed
        std::string source;             // the modulator's name, for the label and the menu
        juce::Colour colour;
        double amount = 0.0;            // -1..1
        bool bipolar = false;
        bool bypassed = false;

        bool operator== (const ModConnection& o) const
        {
            return slot == o.slot && source == o.source && colour == o.colour
                && amount == o.amount && bipolar == o.bipolar && bypassed == o.bypassed;
        }
        bool operator!= (const ModConnection& o) const { return ! (*this == o); }
    };

    // ---- the band a connection draws on its control --------------------------
    //  Here rather than in the cell so that what a connection looks like is
    //  decided in one place; the cell supplies the control's position and
    //  nothing else.
    //
    //  Held as the two ends of a journey along the dial's travel rather than as
    //  the raw amount, because that is the only form the painter needs, and
    //  because unipolar and bipolar differ in nothing else: one kind starts
    //  where the knob is and runs the amount in one direction, the other spreads
    //  it either side. makeModRing() is where that difference lives.
    struct ModRing
    {
        juce::Colour colour;
        float from = 0.0f;              // 0..1 across the dial's travel
        float to = 0.0f;
        bool bypassed = false;

        //  Where the source sits, when it sits anywhere. -1 for a source that
        //  sweeps by itself, which is every one of them but a macro: those are
        //  drawn as the interval they cover, and this is what tells the painter
        //  the difference. See isStaticSource().
        float drive = -1.0f;

        // A connection that has not been made yet - what a source being dragged
        // over this control would land as, if the hand let go here. Drawn
        // quieter, because "would" and "does" must not look the same.
        bool preview = false;

        // The band under the pointer, i.e. the one a press here would take hold
        // of. Drawn heavier, because a collar two pixels wide has no other way
        // of saying "this one".
        bool hot = false;

        bool operator== (const ModRing& o) const
        {
            return colour == o.colour && from == o.from && to == o.to
                && bypassed == o.bypassed && preview == o.preview && hot == o.hot
                && drive == o.drive;
        }
        bool operator!= (const ModRing& o) const { return ! (*this == o); }
    };

    // ---- the collar a connection is drawn in, and grabbed in ----------------
    //  One place resolves this, and it has to be one: it used to be two - the
    //  painter and the base tick - and that is how a band ended up drawn outside
    //  a dial that was never that big, twice. Adding a third caller (the hit
    //  test that lets the collar be dragged) would have made it three.
    //
    //  Mirrors ErraSynthLookAndFeel::drawRotarySlider, because everything here
    //  has to fit inside a body that call has already painted.
    struct CollarGeometry
    {
        juce::Point<float> centre;
        float size = 0.0f;              // the dial's resolved diameter
        float thickness = 0.0f;         // the value arc's stroke width
        float arcRadius = 0.0f;         // where the value arc runs
        float body = 0.0f;              // the painted body's radius
        float rim = 0.0f;               // outer edge of the collar
        float hub = 0.0f;               // inner edge of the collar
        bool valid = false;
    };

    inline CollarGeometry collarOf (juce::Rectangle<int> knobArea)
    {
        CollarGeometry c;
        c.size = juce::jmin (juce::jmin ((float) knobArea.getWidth(),
                                         (float) knobArea.getHeight()), 94.0f);
        if (c.size < 14.0f)
            return c;

        c.centre    = knobArea.getCentre().toFloat();
        c.thickness = juce::jmax (2.0f, c.size * 0.052f);
        c.arcRadius = c.size * 0.5f - c.thickness * 0.5f;
        c.body      = c.arcRadius - c.thickness * 0.5f
                    - juce::jmax (1.5f, c.size * 0.02f);
        c.rim       = c.body - juce::jmax (1.4f, c.size * 0.018f);
        c.hub       = c.body * 0.78f;
        c.valid     = c.rim > c.hub;
        return c;
    }

    // Below this the collar is not worth offering a gesture on.
    //
    // It used to be 26, on the reading that the 23 tier's collar was "under a
    // pixel, which is a band nobody can aim at". That reading was wrong twice
    // over. The pixel count was the *ink* - rim minus hub, 0.36px - while what
    // a press has to land in is the grab band, and the trace says that is 1.67px
    // (grab 6.33 8.00). And 23 is not a corner of the editor: a census of the
    // OSC page, taken off the `dest` dump the app publishes, puts 35 of its 50
    // dials in the 23 and 15 tiers - every TRANSPOSE, TUNE, PAN, LEVEL, UNISON
    // and every filter dial among them. A gate at 26 handed the gesture to the
    // envelope, LFO and RANDOM knobs alone, and made the small dials read as a
    // feature that does not work.
    //
    // What sets the floor is not taste, it is collarOf(): rim only overtakes hub
    // down to about 19 across, below which the collar has no width to have.
    // 22 admits the 23 tier and still refuses the 15 one.
    static constexpr float kCollarMinDialSize = 22.0f;

    // How far off a band a press may land and still count as aimed at it -
    // held as a length along the ring, not as an angle.
    //
    // The collar is a ring and a band occupies only part of it, so without this
    // a press on the empty stretch - where nothing is drawn and nothing was
    // meant - would be taken as a grab merely for being nearer to one band than
    // to another. That is why the probe measures a distance rather than letting
    // "nearest wins" decide: nearest is not the same as aimed at.
    //
    // An angle is not a length, though. The 17 degrees this used to be is 2.8px
    // of arc at the radius a page dial draws its bands at, and 2.1px at the
    // radius a 23px dial does - so a fixed angle made the small dials the gate
    // above had just admitted the *harder* ones to hit, which is the opposite of
    // what admitting them was for. A fixed arc length gives every dial the same
    // pointing error in the units the hand works in.
    //
    // 2.8px is the old 0.30 radians re-expressed at the page dial's band radius
    // (2.8 / 9.28 = 0.302), so nothing the large dials already do moves.
    static constexpr float kCollarAimArcPixels = 2.8f;

    inline float collarAimRadians (float bandRadius)
    {
        if (bandRadius < 1.0f)
            return juce::MathConstants<float>::pi;

        return juce::jlimit (0.12f, juce::MathConstants<float>::halfPi,
                             kCollarAimArcPixels / bandRadius);
    }

    // Give both sides of the fine stroke some tolerance while reserving
    // the central two thirds of the radius for base-value editing.
    inline float collarGrabInner (const CollarGeometry& c)
    {
        return juce::jmax (c.body * 0.66f, c.hub - 1.5f);
    }

    inline float collarGrabOuter (const CollarGeometry& c)
    {
        return juce::jmin (c.size * 0.5f, c.body + 1.5f);
    }

    // Where each band sits across the collar. Outermost first, so a band's index
    // is its lane.
    inline float collarLaneRadius (const CollarGeometry& c, int index, int count)
    {
        const int lanes = juce::jlimit (1, 3, count);
        const float centre = c.rim - c.hub < lanes * 1.55f
                           ? (collarGrabOuter (c) + collarGrabInner (c)) * 0.5f
                           : (c.rim + c.hub) * 0.5f;
        // Leave enough separation for integer pointer coordinates on small dials.
        const float spacing = juce::jmax (1.55f, (c.rim - c.hub) / (float) lanes);
        const float offset = (lanes - 1) * 0.5f - (float) juce::jmin (index, lanes - 1);
        return juce::jlimit (collarGrabInner (c) + 0.25f, collarGrabOuter (c) - 0.25f,
                             centre + offset * spacing);
    }

    // ---- A: which connection a press in the collar takes hold of ------------
    //  `index` is into whatever list the cell keeps, -1 for "nothing here", and
    //  `amount` is where that connection sits now - the number a drag from here
    //  starts from.
    struct CollarHit
    {
        int index = -1;
        double amount = 0.0;

        bool found() const { return index >= 0; }
    };

    // Where a source would take the control it is sitting on.
    //  anchor01 is where the dial is now, amount is the engine's -1..1, and
    //  `drive` is staticSourceLevel(): the source's own position for one that
    //  holds still, or -1 for one that sweeps.
    //
    //  The two shapes are the engine's own arithmetic. A connection contributes
    //  (source + bipolar_offset) * amount * destination_scale, and
    //  destination_scale is the parameter's max - min - i.e. one amount unit
    //  spans the whole range, which is why the number can be used as a fraction
    //  of the travel directly. A source at full throw therefore lands on
    //  anchor + amount, a source at zero lands on the anchor, and a bipolar one
    //  is the same sum about the middle of the source's range.
    //
    //  With no drive, "where it can go" is that sum's envelope over source 0..1,
    //  which is what a sweeping source actually covers. With a drive, it is the
    //  single point the source reaches now - and the two must not be confused,
    //  because one is a destination and the other is a fact.
    inline ModRing makeModRing (juce::Colour colour, double anchor01, double amount,
                                bool bipolar, bool bypassed, float drive = -1.0f)
    {
        ModRing ring;
        ring.colour = colour;
        ring.bypassed = bypassed;
        ring.drive = drive;

        const double anchor = juce::jlimit (0.0, 1.0, anchor01);
        if (drive >= 0.0f)
        {
            const double at = juce::jlimit (0.0, 1.0, (double) drive);
            const double push = (bipolar ? at - 0.5 : at) * amount;
            ring.from = (float) anchor;
            ring.to   = (float) juce::jlimit (0.0, 1.0, anchor + push);
            return ring;
        }

        if (bipolar)
        {
            const double half = std::abs (amount) * 0.5;
            ring.from = (float) juce::jlimit (0.0, 1.0, anchor - half);
            ring.to   = (float) juce::jlimit (0.0, 1.0, anchor + half);
        }
        else
        {
            ring.from = (float) anchor;
            ring.to   = (float) juce::jlimit (0.0, 1.0, anchor + amount);
        }
        return ring;
    }

    // ---- the band a connection is drawn as on a bar -------------------------
    //  A bar is one axis, so the interval a modulator pulls it through is a
    //  length on that axis rather than an arc: drawn as a wide block across the
    //  full height of the track.
    //
    //  Under the handle, not over it: the handle is where the value *is*, the
    //  band is where it could go, and the one place the two overlap has to say
    //  which is which.
    //
    //  Nothing is drawn at all when there is no connection. That matters: this
    //  is the only thing on the control that comes and goes, so a quiet empty
    //  band left behind would read as a connection that had been switched off.
    // Use the same radii as paintModulationRing. The grab area extends
    // past both edges of the painted lanes, so equal slices miss the inner arcs.
    template <typename Links>
    inline CollarHit pickCollar (const Links& links, double anchor, float sweep01,
                                 float radius, const CollarGeometry& geo,
                                 ErraSynthAudioProcessor& proc)
    {
        CollarHit hit;
        float bestGap = 2.f, bestRadius = 0.f;
        for (int i = 0; i < (int) links.size(); ++i)
        {
            const auto& link = links[(size_t) i];
            if (link.bypassed) continue;
            const auto ring = makeModRing (link.colour, anchor, link.amount, link.bipolar, false,
                                           staticSourceLevel (proc, link.source));
            const float gap = std::abs (sweep01 - juce::jlimit (juce::jmin (ring.from, ring.to),
                                                                juce::jmax (ring.from, ring.to), sweep01));
            const float distance = std::abs (radius - collarLaneRadius (geo, i, (int) links.size()));
            if (gap < bestGap || (gap == bestGap && distance < bestRadius))
            {
                bestGap = gap;
                bestRadius = distance;
                hit.index = i;
                hit.amount = link.amount;
            }
        }
        return hit;
    }

    inline juce::String depthText (double amount)
    {
        return (amount > 0.0 ? "+" : "") + juce::String (amount * 100.0, 1) + "%";
    }

    inline int bandAtPoint (const std::vector<ModConnection>& links, double anchor,
                            juce::Rectangle<float> track, juce::Point<float> p)
    {
        if (! track.contains (p) || track.getWidth() <= 2.0f) return -1;
        const float at = (p.x - track.getX()) / track.getWidth();
        const float row = (p.y - track.getY()) / track.getHeight();
        const int count = (int) std::count_if (links.begin(), links.end(),
                                               [] (const auto& c) { return ! c.bypassed; });
        int lane = 0, best = -1;
        float distance = 2.0f;
        for (int i = 0; i < (int) links.size(); ++i)
        {
            const auto& c = links[(size_t) i];
            if (c.bypassed) continue;
            const auto ring = makeModRing (c.colour, anchor, c.amount, c.bipolar, false);
            const float d = std::abs (row - (lane++ + 0.5f) / count);
            if (at >= juce::jmin (ring.from, ring.to) - 0.02f
                && at <= juce::jmax (ring.from, ring.to) + 0.02f && d < distance)
            {
                best = i;
                distance = d;
            }
        }
        return best;
    }

    inline void paintModBands (juce::Graphics& g, juce::Rectangle<float> track,
                               const std::vector<ModConnection>& connections,
                               double anchor01)
    {
        const int count = (int) std::count_if (connections.begin(), connections.end(),
                                               [] (const auto& c) { return ! c.bypassed; });
        if (count == 0) return;
        const float height = track.getHeight() / count;
        int lane = 0;
        for (const auto& c : connections)
        {
            if (c.bypassed)
                continue;

            const auto ring = makeModRing (c.colour, anchor01, c.amount, c.bipolar, false);
            const float x0 = track.getX() + ring.from * track.getWidth();
            const float x1 = track.getX() + ring.to   * track.getWidth();

            g.setColour (c.colour.withAlpha (0.30f));
            g.fillRoundedRectangle (juce::Rectangle<float> (
                juce::jmin (x0, x1), track.getY() + lane++ * height,
                juce::jmax (2.0f, std::abs (x1 - x0)), height), 1.5f);
        }
    }

    // ---- a press that may mean two things -----------------------------------
    //  A bar carries a value along its own axis and, once a connection exists, a
    //  depth on the other one. Both live in the same pixels, so which one the
    //  hand means cannot be read from the press - it is the axis of the first
    //  movement. Held until then, which is also what makes a press with no
    //  movement a click rather than a one-pixel drag.
    struct BarPress
    {
        enum class Intent { pending, value, amount };

        Intent intent = Intent::pending;
        juce::Point<float> origin;

        void begin (juce::Point<float> p)
        {
            intent = Intent::pending;
            origin = p;
        }

        //  Vertical has to be strictly the larger of the two: a diagonal is a
        //  value drag. That is the axis the bar had before any connection
        //  existed, and the one a hand is more likely to mean.
        Intent resolve (juce::Point<float> p)
        {
            if (intent != Intent::pending)
                return intent;

            const float dx = std::abs (p.x - origin.x);
            const float dy = std::abs (p.y - origin.y);
            if (dx < kSlop && dy < kSlop)
                return intent;

            intent = dy > dx ? Intent::amount : Intent::value;
            return intent;
        }

        static constexpr float kSlop = 2.5f;
    };

    // Draws one arc per connection in the collar of the dial, just inside its
    // rim.
    //
    // Inside rather than on the track, which is where this started and which
    // cannot work: drawRotarySlider() strokes the travelled arc at arcRadius
    // with the whole track width, so a band drawn there lands on top of the
    // parameter's own value and neither of the two is readable. Outside is not
    // available either - the dial is sized min(cellWidth, cellHeight, 94) and
    // the track already reaches the edge of that square.
    //
    // What is left is the ring between the hand and the rim, and that ring is
    // nobody's: the hand was shortened to leave it, the way a hardware knob
    // keeps a collar around a short spindle. The collar is recessed into the
    // body and connections take lanes of it, outermost first, so the recess
    // shows between two bands and they read as two marks rather than as one
    // smear.
    //
    // Colour alone would not do it here. Three of the source families - OSC,
    // ENV and LFO - are all teal, so an LFO band on an oscillator's own dial is
    // the same hue as the value arc next to it; what separates them is that the
    // value arc is stroked outside the body and this is inside it.
    //
    // Three lanes is the cap. A fourth would leave under a pixel of recess
    // between neighbours at the smallest dial this draws, which is the same as
    // no separation at all - and a parameter with four things driving it is
    // better served by the matrix page than by a seven-pixel collar.
    //
    // The sweep arrives as two angles rather than as a RotaryParameters, which
    // keeps this file independent of what JUCE calls those fields today; it is
    // the same pair drawRotarySlider() is handed.
    inline void paintModulationRing (juce::Graphics& g, juce::Rectangle<int> knobArea,
                                     float startAngle, float endAngle,
                                     const std::vector<ModRing>& rings)
    {
        if (rings.empty())
            return;

        const auto geo = collarOf (knobArea);
        if (! geo.valid)
            return;

        const float centreX = geo.centre.x;
        const float centreY = geo.centre.y;
        const float span = endAngle - startAngle;

        // Keep lane indices stable even when a clipped arc disappears.
        // A connection clamped hard against an end of the travel
        // has nothing left to say, and a two-pixel stub for it would read as a
        // rendering fault rather than as a limit.
        struct Band
        {
            float a0 = 0.0f, a1 = 0.0f;
            const ModRing* ring = nullptr;
            int lane = 0;

            //  Leaving the source where it is pushes the value nowhere: a macro
            //  at zero, or a bipolar one at the middle of its range. Still
            //  connected, but with nothing to say about where the value goes,
            //  so it is drawn as a mark where it stands rather than as a band.
            bool idle = false;
        };
        std::vector<Band> bands;
        bands.reserve (rings.size());

        for (int lane = 0; lane < (int) rings.size(); ++lane)
        {
            const auto& ring = rings[(size_t) lane];
            const float a0 = startAngle + juce::jlimit (0.0f, 1.0f, ring.from) * span;
            const float a1 = startAngle + juce::jlimit (0.0f, 1.0f, ring.to) * span;
            if (std::abs (a1 - a0) < 0.02f)
            {
                //  A sweeping source that happens to be flat has nothing to
                //  draw and will have something again in a moment - dropped, as
                //  it always was. A *fixed* source with no push is a state, and
                //  a state that draws nothing is indistinguishable from a
                //  connection that has been taken off.
                if (ring.drive < 0.0f)
                    continue;

                bands.push_back ({ a0 - 0.16f, a0 + 0.16f, &ring, lane, true });
                continue;
            }

            bands.push_back ({ juce::jmin (a0, a1), juce::jmax (a0, a1), &ring, lane, false });
        }

        if (bands.empty())
            return;

        // The collar runs from just under the body's border down to just above
        // the tip of the hand. Its geometry - and the grab band the hit test
        // uses - comes from collarOf(), so the two can only agree.
        const float rim   = geo.rim;
        const float hub   = geo.hub;
        const int   lanes = juce::jlimit (1, 3, (int) rings.size());

        // Thin enough to leave the recess showing between lanes, thick enough to
        // read as a mark rather than as a seam.
        const float laneW = (rim - hub) / (float) lanes;
        const float bandW = juce::jmax (1.4f, juce::jmin (laneW * 0.62f, geo.thickness * 0.86f));

        const juce::Colour recess (oslaf::kRotaryBody.darker (0.5f));

        // The collar itself, drawn the moment anything drives this dial and not
        // before: an unmodulated knob keeps the plain face it had, and a
        // modulated one gains a ring inside its rim that cannot be read as its
        // value.
        {
            juce::Path collar;
            collar.addCentredArc (centreX, centreY, (rim + hub) * 0.5f, (rim + hub) * 0.5f,
                                  0.0f, startAngle, endAngle, true);
            g.setColour (recess.withAlpha (0.75f));
            g.strokePath (collar, juce::PathStrokeType (rim - hub, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));
        }

        for (int i = 0; i < (int) bands.size(); ++i)
        {
            const auto& band = bands[i];

            // Outermost first. Anything past the cap stacks against the hub
            // rather than running off the dial: nothing is hidden, and a count
            // that high is what the matrix page is for.
            const float r = collarLaneRadius (geo, band.lane, (int) rings.size());

            juce::Path p;
            p.addCentredArc (centreX, centreY, r, r, 0.0f, band.a0, band.a1, true);

            const auto& ring = *band.ring;

            // A bypassed connection is still drawn - on this dial it is the only
            // sign that something was switched off rather than taken off - but
            // drained of saturation so it cannot pass for a live one.
            const juce::Colour ink = ring.bypassed
                                   ? ring.colour.withMultipliedSaturation (0.35f)
                                                .withMultipliedBrightness (0.85f)
                                   : ring.colour.withMultipliedBrightness (1.12f);

            //  A dot where the source stands, instead of a band it does not
            //  have. Sized off the lane rather than off a constant so it keeps
            //  the weight of the band it replaces - but with a floor, because
            //  the smallest dials give the lane 1.4px and a 1.4px dot on a 23px
            //  knob is not a mark, it is a smudge. Filled rather than stroked:
            //  a hollow ring this small reads as a rendering fault.
            if (band.idle)
            {
                const float dotSize = juce::jmax (3.2f, bandW * 1.8f);
                const auto at = juce::Point<float> (centreX, centreY)
                                    .getPointOnCircumference (r, (band.a0 + band.a1) * 0.5f);
                g.setColour (ink.withAlpha (ring.bypassed ? 0.45f : 0.90f));
                g.fillEllipse (juce::Rectangle<float> (dotSize, dotSize).withCentre (at));
                continue;
            }

            // And a preview is quieter still: it is a connection that does not
            // exist yet, and it must not read as one that does.
            const float w = ring.hot ? bandW * 1.7f : bandW;
            const float alpha = ring.preview ? 0.40f : (ring.bypassed ? 0.42f : 0.95f);
            g.setColour (ink.withAlpha (alpha));
            g.strokePath (p, juce::PathStrokeType (w, juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }
    }

    //  Two states, because they answer different questions. The outline says
    //  "this one takes a drop"; only one control carries the filled version, and
    //  it is the one that will get it. Drawn as an overlay so it sits above the
    //  dial without any control having to know it might be a drop target.
    inline void paintDropMark (juce::Graphics& g, juce::Rectangle<int> bounds,
                               bool hot, bool hint, ostheme::ThemeColour accent)
    {
        if (! hot && ! hint)
            return;

        auto r = bounds.toFloat().reduced (1.5f);
        if (hot)
        {
            g.setColour (accent.withAlpha (0.20f));
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (accent.withAlpha (0.95f));
            g.drawRoundedRectangle (r, 5.0f, 1.6f);
        }
        else
        {
            g.setColour (accent.withAlpha (0.28f));
            g.drawRoundedRectangle (r, 5.0f, 1.0f);
        }
    }
}
}
