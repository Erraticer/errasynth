#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>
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

    inline int currentProcessId()
    {
    #if JUCE_WINDOWS
        return (int) GetCurrentProcessId();
    #else
        return 0;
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

    inline juce::Colour colourForSource (const std::string& source)
    {
        const juce::String family (familyOf (source));
        if (family == "LFO")   return osui::kAccentLfo.base;
        if (family == "ENV")   return osui::kAccentEnv.base;
        if (family == "RND")   return osui::kAccentRandom.base;
        if (family == "MACRO") return osui::kAccentVoice.base;
        return juce::Colour (0xff7fb6cc);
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

    // ---- a control a source can be dropped on -------------------------------
    class ModDropTarget : public juce::DragAndDropTarget
    {
    public:
        ModDropTarget (ErraSynthAudioProcessor& proc, juce::Component& host,
                       std::string paramName, juce::Colour accent)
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
            return sourceIn (d.description).isNotEmpty() && isDestination();
        }

        // Whether the engine would take a modulation on this control, which is
        // the same question the drop target answers. Public because a test wants
        // to know where the drops can land without starting a drag.
        bool acceptsDrop() { return isDestination(); }

        void itemDragEnter (const SourceDetails&) override
        {
            trace ("  enter      " + juce::String (paramName_) + " (hot)");
            setHot (true);
        }

        void itemDragMove (const SourceDetails&) override { setHot (true); }
        void itemDragExit (const SourceDetails&) override { setHot (false); }

        void itemDropped (const SourceDetails& d) override
        {
            setHot (false);

            const juce::String source = sourceIn (d.description);
            if (source.isEmpty() || ! isDestination())
            {
                trace ("  dropped    REJECTED source=" + source + " dest=" + juce::String (paramName_));
                return;
            }

            const int slot = connect (source.toStdString(), defaultAmountFor());
            if (slot <= 0)                       // all 64 slots taken
            {
                trace ("  dropped    NO SLOT for " + source + " -> " + juce::String (paramName_));
                return;
            }

            trace ("  dropped    " + source + " -> " + juce::String (paramName_)
                   + "  slot " + juce::String (slot));

            if (onDropped_)
                onDropped_ (source.toStdString(), slot);
        }

        // The connection a drop makes, split out because the menu offers the
        // same thing for a control that is awkward to drag onto. Returns the
        // parameter slot it landed in, or 0 when the engine is full.
        int connect (const std::string& source, double amount)
        {
            if (! isDestination())
                return 0;

            const int slot = proc_.connectModulation (source, paramName_);
            if (slot <= 0)
                return 0;

            const std::string slotName = "modulation_" + std::to_string (slot);
            proc_.setControlValue (slotName + "_amount", (vital::mono_float) amount);

            // One direction, explicitly. The engine leaves a fresh connection
            // bipolar, which would turn "spend the remaining travel" into a
            // symmetric +/- of half that - the wrong shape, and not what the
            // amount next to it says. Bipolar is a deliberate choice, and the
            // place to make it is the control's own menu, not a side effect of
            // having dragged something onto it.
            proc_.setControlValue (slotName + "_bipolar", 0.0f);
            return slot;
        }

        // How much a fresh connection should take: the travel the control has
        // left. See defaultAmount().
        double defaultAmountFor() const
        {
            return defaultAmount (anchor_ ? anchor_() : -1.0);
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
                             [write, slotName, v] { write (slotName, "amount", v); });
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

            juce::PopupMenu::Options options;
            if (safeAnchor != nullptr)
                options = options.withTargetComponent (safeAnchor);

            root.showMenuAsync (options, [actions] (int result)
            {
                if (result >= 1 && result <= (int) actions->size())
                    (*actions)[(size_t) result - 1]();
            });
        }

        // ---- the state a cell draws with ------------------------------------
        //  Hot is the one control under the pointer during a drag. Hint is the
        //  quieter mark every other reachable control carries for the duration,
        //  which is the only thing that tells the user where a drop could land
        //  before they have committed to one.
        bool dropHot() const { return hot_; }
        bool dropHint() const { return hint_; }
        juce::Colour dropAccent() const { return accent_; }
        const std::string& destination() const { return paramName_; }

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

    private:
        bool isDestination() { return proc_.isModulationDestination (paramName_); }

        void setHot (bool on)
        {
            if (hot_ == on)
                return;
            hot_ = on;
            host_.repaint();
        }

        void setHint (bool on)
        {
            if (hint_ == on)
                return;
            hint_ = on;
            host_.repaint();
        }

        ErraSynthAudioProcessor& proc_;
        juce::Component& host_;
        std::string paramName_;
        juce::Colour accent_;
        std::function<double()> anchor_;
        std::function<void (const std::string&, int)> onDropped_;
        std::function<void()> changed_;
        std::function<void()> showInMatrix_;
        bool hot_ = false;
        bool hint_ = false;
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

        bool operator== (const ModRing& o) const
        {
            return colour == o.colour && from == o.from && to == o.to
                && bypassed == o.bypassed;
        }
        bool operator!= (const ModRing& o) const { return ! (*this == o); }
    };

    // Where a source would take the control it is sitting on.
    //  anchor01 is where the dial is now, amount is the engine's -1..1.
    inline ModRing makeModRing (juce::Colour colour, double anchor01, double amount,
                                bool bipolar, bool bypassed)
    {
        ModRing ring;
        ring.colour = colour;
        ring.bypassed = bypassed;

        const double anchor = juce::jlimit (0.0, 1.0, anchor01);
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

        const float size = juce::jmin (juce::jmin ((float) knobArea.getWidth(),
                                                  (float) knobArea.getHeight()), 94.0f);
        if (size < 14.0f)
            return;

        // Mirrors ErraSynthLookAndFeel::drawRotarySlider, because the collar has
        // to fit inside a body that call has already painted.
        const float centreX = (float) knobArea.getCentreX();
        const float centreY = (float) knobArea.getCentreY();
        const float thickness = juce::jmax (2.0f, size * 0.052f);
        const float arcRadius = size * 0.5f - thickness * 0.5f;
        const float bodyRadius = arcRadius - thickness * 0.5f
                               - juce::jmax (1.5f, size * 0.02f);
        const float span = endAngle - startAngle;

        // Resolved before the lanes are counted, so every band drawn is the
        // same width. A connection clamped hard against an end of the travel
        // has nothing left to say, and a two-pixel stub for it would read as a
        // rendering fault rather than as a limit.
        struct Band { float a0 = 0.0f, a1 = 0.0f; const ModRing* ring = nullptr; };
        std::vector<Band> bands;
        bands.reserve (rings.size());

        for (const auto& ring : rings)
        {
            const float a0 = startAngle + juce::jlimit (0.0f, 1.0f, ring.from) * span;
            const float a1 = startAngle + juce::jlimit (0.0f, 1.0f, ring.to) * span;
            if (std::abs (a1 - a0) < 0.02f)
                continue;

            bands.push_back ({ juce::jmin (a0, a1), juce::jmax (a0, a1), &ring });
        }

        if (bands.empty())
            return;

        // The collar runs from just under the body's border down to just above
        // the tip of the hand.
        const float rim   = bodyRadius - juce::jmax (1.4f, size * 0.018f);
        const float hub   = bodyRadius * 0.78f;
        const int   lanes = juce::jlimit (1, 3, (int) bands.size());
        const float laneW = (rim - hub) / (float) lanes;

        // Thin enough to leave the recess showing between lanes, thick enough to
        // read as a mark rather than as a seam.
        const float bandW = juce::jmax (1.4f, juce::jmin (laneW * 0.62f, thickness * 0.86f));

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
            const float r = juce::jmax (hub + bandW * 0.5f,
                                        rim - ((float) i + 0.5f) * laneW);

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

            g.setColour (ink.withAlpha (ring.bypassed ? 0.42f : 0.95f));
            g.strokePath (p, juce::PathStrokeType (bandW, juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }
    }

    //  Two states, because they answer different questions. The outline says
    //  "this one takes a drop"; only one control carries the filled version, and
    //  it is the one that will get it. Drawn as an overlay so it sits above the
    //  dial without any control having to know it might be a drop target.
    inline void paintDropMark (juce::Graphics& g, juce::Rectangle<int> bounds,
                               bool hot, bool hint, juce::Colour accent)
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
