#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "PluginProcessor.h"
#include "Diagnostics.h"            // the SETTINGS page's bundle preview needs Options
#include "ErraSynthLookAndFeel.h"
#include "ErraSynthTheme.h"
#include "DemoTransport.h"
#include "ImportReportPanel.h"
#include "MascotPack.h"
#include "ModDock.h"
#include "ModuleTrain.h"
#include "PerformanceKeyboard.h"
#include "ParamPanel.h"
#include "RemapCurvePanel.h"
#include "SkinDesigner.h"
#include "StartupCard.h"
#include "SubTabs.h"
#include "ValueBubble.h"
#include "ValueEntry.h"
// osui::kUiScales and the preference behind it. Included rather than reached
// through whichever header happened to pull it in: the one thing this file must
// not do is depend on a chain of includes it does not name.
#include "UiSettings.h"
#include "../PresetIndex.h"

namespace osui
{
class AiPage;   // defined in AiPage.h, owned by the tabs
class FxPedalsPage;   // defined in FxPedals.h, owned by the tabs
class RecordingPage;   // defined in RecordingPage.h, owned by the tabs
class PianoRollPage;   // defined in PianoRollPage.h, owned by the tabs
class PresetSelection;
class PresetBrowserPage;   // defined in PresetBrowserPage.h, owned by the tabs
class TranscribePage;   // defined in TranscribePage.h, owned by the tabs
class UserModulesPage;   // defined in UserModulesPage.h, owned by the tabs
class WavetableEditorOverlay;   // see WavetableEditorOverlay.h
class SampleZoneOverlay;        // see SampleZoneOverlay.h
class WavetableEditorPage;   // see WavetableEditorPage.h
class SampleView;            // see Visualisers.h
}

// ============================================================================
//  The ErraSynth editor.
//
//  Top to bottom: a preset bar, the tabs, the standing source dock, and the
//  engine's own MIDI keyboard. The tabs hold the things that get modulated;
//  the dock holds the things that do the modulating, because those are what
//  you drag and they have to be reachable from every page.
//
//  Every control on every page is generated from the engine's parameter table,
//  so the plugin cannot end up with a parameter that has no way to reach it.
//
//  Synchronisation runs one way: a timer polls the engine and pushes values
//  into the controls. Edits travel the other way through
//  ErraSynthAudioProcessor::setControlValue(). Nothing here holds state of its
//  own, which is why a preset load or an edit made by an external AI agent
//  appears in the UI without any notification plumbing.
// ============================================================================
namespace osui
{
    // ---- collect the parameter names belonging to a module ------------------
    inline std::vector<std::string> namesWithPrefix (ErraSynthAudioProcessor& proc,
                                                     const std::string& prefix)
    {
        std::vector<std::string> out;
        for (const auto& kv : proc.engine().getControls())
            if (kv.first.compare (0, prefix.size(), prefix) == 0)
                out.push_back (kv.first);
        return out;                      // getControls() is a std::map, so sorted
    }

    // ---- the face under the bar's three small controls -----------------------
    //  At rest these three were bare shapes on the strip. erra asked for what
    //  Serum has there (2026-12-06): a plate you can see is a target before the
    //  pointer reaches it. The plate is *derived*, not added to the skin table -
    //  it is a step off the row it sits on, so a skin should not have to state
    //  it, and mixing towards the text colour rather than washing with black
    //  keeps the step the same size on a light skin and a dark one (4% black on
    //  #1d2125 is nothing; the same 4% in white on a light strip is less).
    //
    //  Three depths in one currency: rest 0.045, hover 0.10, held 0.16. That is
    //  monotonic on both skins, which brighter() is not - brighter() moves a
    //  light face and a dark face in opposite directions *relative to the row*,
    //  so a hover that reads as "lifted" on the dark skin reads as "sunk" on the
    //  light one.
    inline void paintBarButtonFace (juce::Graphics& g, juce::Rectangle<int> box,
                                    bool over, bool down)
    {
        const auto bar = juce::Colour (osui::kWidgetBg);
        const auto ink = juce::Colour (osui::kHeadingText);
        const auto depth = down ? 0.16f : (over ? 0.10f : 0.045f);

        const auto r = box.toFloat().reduced (0.5f);
        g.setColour (bar.interpolatedWith (ink, depth));
        g.fillRoundedRectangle (r, 5.0f);

        //  The outline is what makes this read as a control at 22px: the fill
        //  alone is four levels off the bar, which is the difference you only
        //  see once you already know it is there. 1px, as asked.
        g.setColour (bar.interpolatedWith (ink, depth + 0.07f));
        g.drawRoundedRectangle (r, 5.0f, 1.0f);
    }

    // ---- undo / redo: the bar's one pair of controls that says a shape -------
    //  A Button rather than a TextButton, because there is no word for this at
    //  the width the bar can give it. "UNDO" at this face is 30px and its
    //  padding 14, so a cell that holds it is wider than SKIN's and wider than
    //  the preset arrows beside it - and a row where the two least-used
    //  controls are the widest is the wrong row. Drawn as arcs instead, each is
    //  a 22px cell holding a shape, which is what Serum does and what the hand
    //  already knows: two circular arrows, pointing back and forward.
    //
    //  The colour is not passed in. paint() reads the slots every time, so a
    //  skin change needs no refresh path here - and there is no per-button
    //  colour to keep in step with applyButtonFaces(), which is the failure the
    //  preset arrows already cost once.
    //
    //  Disabled is drawn, not hidden: "nothing to undo" is a thing the user
    //  wants to see at rest, and a button that disappears when it cannot act is
    //  a button that moves the row under the pointer.
    class UndoArrowButton : public juce::Button
    {
    public:
        explicit UndoArrowButton (bool redo)
            : juce::Button (redo ? "redo" : "undo"), redo_ (redo) {}

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const bool live = isEnabled();

            //  The bar's own three steps for "under the pointer", now starting
            //  from the face the control has at rest - see paintBarButtonFace.
            //  They used to start from nothing, so the row had to grow a button
            //  the moment the pointer arrived.
            paintBarButtonFace (g, getLocalBounds(), over, down);

            auto arrow = makeArrow();

            if (redo_)
                arrow.applyTransform (juce::AffineTransform::scale (-1.0f, 1.0f));
            arrow.applyTransform (juce::AffineTransform::translation (
                                      (float) getWidth() * 0.5f, (float) getHeight() * 0.5f));

            //  0.85 is the preset arrows' weight, and these sit on the same
            //  row doing a comparable job. A stack with nothing in it is drawn
            //  at 0.30 - measured: 0.24 at this face came out at #c8cdd6 on
            //  #eef1f6, which is a shape you have to look for. A control that
            //  cannot act yet still has to be found, or the row grows a hole
            //  the day the stack fills.
            const auto ink = juce::Colour (osui::kHeadingText);
            g.setColour (live ? ink.withAlpha (0.85f) : ink.withAlpha (0.30f));
            g.fillPath (arrow);
        }

    private:
        //  One path, mirrored for redo. Angles here are JUCE's: radians from 3
        //  o'clock, growing clockwise (y is down). The arc starts at 3 o'clock
        //  and runs to about 8:30, so the gap is upper-left and the head lands
        //  low-left pointing down-left - the shape an undo arrow has in every
        //  icon set, which is the only reason it reads without a label.
        //
        //  Measured, not assumed: the first cut put the head at the arc's start
        //  and at 22px the pair read as two refresh buttons.
        juce::Path makeArrow() const
        {
            const float cell = (float) juce::jmin (getWidth(), getHeight());
            const float s = cell * 0.64f;              // the drawing's own box
            const float radius = s * 0.30f;
            const float thick = juce::jmax (1.30f, s * 0.115f);

            const float from = juce::MathConstants<float>::pi * 0.08f;   // just past 3
            //  A 75-degree gap at the upper left. Wider than a real undo glyph
            //  needs, because at 22px the head has to sit in that gap and be
            //  seen - three earlier cuts put it on the stroke, where the ring's
            //  own line swallowed it and the pair read as two clocks.
            const float to = juce::MathConstants<float>::pi * 1.62f;

            juce::Path arc;
            arc.addCentredArc (0.0f, 0.0f, radius, radius, 0.0f, from, to, true);

            juce::Path stroke;
            juce::PathStrokeType (thick, juce::PathStrokeType::curved,
                                  juce::PathStrokeType::rounded)
                .createStrokedPath (stroke, arc);

            //  The head points *against* the direction the arc was wound - an
            //  undo arrow ends pointing back at where it came from, which is
            //  what tells the eye this is a rewind and not a refresh. Tip past
            //  the stroke rather than on it, so the two shapes never overlap.
            const juce::Point<float> at (radius * std::cos (to),
                                         radius * std::sin (to));
            const juce::Point<float> along (-std::sin (to), std::cos (to));  // wound direction
            const juce::Point<float> out (std::cos (to), std::sin (to));     // away from centre

            const float w = thick * 1.55f;
            juce::Path head;
            head.addTriangle (at - along * (thick * 0.4f) - out * w,
                              at - along * (thick * 0.4f) + out * w,
                              at - along * (radius * 0.95f));

            stroke.addPath (head);
            return stroke;
        }

        const bool redo_;
    };

    //  The third cell of that group: a word, because there is no shape anyone
    //  agrees on for "the patch the library starts with". Three letters fit a
    //  26px cell; INIT needs 30 and would be the widest control on the row.
    //
    //  Same three-step hover as the arrows above rather than a TextButton,
    //  so the group has one vocabulary: at rest a word, under the pointer a
    //  face, held a brighter one.
    class BarTextButton : public juce::Button
    {
    public:
        BarTextButton (const juce::String& text, float faceHeight)
            : juce::Button (text), text_ (text), faceHeight_ (faceHeight) {}

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            //  Same plate as the arrows beside it, so the group has one face at
            //  rest and one vocabulary under the pointer (see
            //  paintBarButtonFace).
            paintBarButtonFace (g, getLocalBounds(), over, down);

            g.setColour (juce::Colour (osui::kHeadingText)
                             .withAlpha (isEnabled() ? 0.85f : 0.30f));
            g.setFont (osui::labelFont (faceHeight_));
            g.drawText (text_, getLocalBounds(), juce::Justification::centred, false);
        }

    private:
        juce::String text_;
        float faceHeight_;
    };

    // ---- top bar ------------------------------------------------------------
    class PresetBar : public juce::Component,
                      public ostheme::SkinAware
    {
    public:
        explicit PresetBar (ErraSynthAudioProcessor& proc);
        std::shared_ptr<DemoTransport> demoTransport() const { return demo_; }
        std::shared_ptr<PresetSelection> selection() const { return selection_; }
       #if JUCE_WINDOWS
        bool cancelPendingStep();
       #endif
        void paint (juce::Graphics&) override;
        void resized() override;
        void refresh();

        // SkinAware. Most of the bar's colours go through ostheme::skinColour and
        // are put back from the table on their own; these are the ones that
        // cannot. `neu::on()` picks between two slots, and the status, report and
        // mascot buttons recolour themselves from runtime state - so a recorded
        // slot would freeze whichever branch happened to be live when the window
        // was built. They are recomputed here instead.
        void refreshSkinColours() override;

        // Clicking the preset name opens the library browser (see showBrowser).
        // It is not a juce::Button because the name has to keep the text style
        // it has - the field is drawn behind it by paint() instead.
        void mouseDown (const juce::MouseEvent&) override;
        // Both are for the preset field only, and both arrive here through the
        // listener the field is registered with (see the constructor), so each
        // one has to check which component it came from.
        void mouseEnter (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;

        // Clicking the preset *name* - anywhere but the chevron - opens the
        // library page instead of the two-level menu. The menu is still what the
        // chevron opens: it is the fast path when the target is one or two
        // clicks away, and it keeps its own keyboard handling. But "find and
        // file them" needs a page, because a PopupMenu clamps its columns to the
        // monitor and the Serum 2 library is 209 columns wide - most of it not
        // off screen but unreachable (showBrowser says so itself). The field is
        // already where a user looks to see what is loaded, so that is the way
        // in (2026-10-15).
        std::function<void()> onBrowseLibrary;
        std::function<void()> onImport;
        // Opens the mapping report. The button is always here; the preference
        // only decides whether it flags itself when there is something to say,
        // so switching the flag off never takes the report away.
        std::function<void()> onReport;
        // Opens the SETTINGS overlay: everything that used to be the VOICE and MIX
        // tabs. A button on the bar rather than a tab, because none of those
        // controls are ones a patch edit reaches for every minute.
        std::function<void()> onSetup;
        // Opens the notes editor for the loaded preset. Reached from the SAVE
        // menu rather than from a button of its own: a note is a thing you write
        // while filing a patch, and a fifth button on the bar would be one more
        // caption to read on every launch for something used once a save.
        std::function<void()> onNotes;
        // Toggles the mascot window. It is on the bar rather than inside SETTINGS
        // because the window it controls is not inside this editor anywhere:
        // it is a window of its own on the desktop, and a user who hid it would
        // otherwise have nothing on screen to bring it back with.
        std::function<void()> onMascot;

        // Opens the skin designer: the same overlay shape as SETTINGS, reached
        // from the SKIN menu rather than a button of its own. SKIN is already
        // the control that speaks for the skin, and a designer is what that
        // control means - the menu is where "which one" and "make one" belong
        // together.
        std::function<void()> onOpenDesigner;

        // Choosing a skin from the SKIN menu, put on the window that is already
        // on screen. The name is handed up rather than loaded down here: the
        // thing a skin change has to be re-applied to is the editor's body and
        // the LookAndFeel, and neither belongs to this bar.
        //
        // Returns an empty string when the window is now wearing it, or the
        // reason it is not. The reason is returned instead of shown because the
        // menu is a popup: by the time the load has been attempted the menu is
        // gone, and a bar that alerted on its own would be reporting on a click
        // it did not handle.
        std::function<juce::String (const juce::String&)> onSkinChosen;

        // Picks the editor's own size. It is on the bar because it is about the
        // window rather than about the patch, and it is a button rather than a
        // menu entry somewhere deeper because it is the one control a user
        // reaching for it is trying to read - it cannot be behind something
        // that is itself too small to read.
        std::function<void(float)> onScale;

        // Lights the MASCOT button for as long as the window is up. The editor
        // calls this after it adds or removes the window, so the one thing that
        // decides the button's appearance is the window actually being there.
        void updateMascotButton();

        // Lights the MPE switch for as long as `mpe_enabled` reads on. Unlike
        // MASCOT this is not a UI preference - the value is the engine's, the
        // host's and the control port's, so the button is re-read from the
        // engine on every refresh rather than from a stored flag.
        //
        // `force` re-applies the colours even when the state has not moved.
        // applyButtonFaces() paints every button on the bar with the plain face,
        // so a skin change puts the unlit colour back and only a forced pass can
        // return the lit one. Same argument as updateReportButton's.
        void updateMpeButton (bool force = false);

        // Puts the current step in the button's own text ("SIZE 150%"), so the
        // bar says which one is in force without the menu being opened. The
        // editor calls it after it has changed the size, for the same reason
        // updateMascotButton is called by the editor: a button that reads a
        // preference instead can disagree with the thing it is reporting on.
        void updateSizeButton (float inForce = -1.0f);

        // Puts the current skin's name on its button. Same reason the SIZE
        // button prints the step it is on: the bar should say what is in force
        // without the menu having to be opened to find out.
        void updateSkinButton();

        // Enough of the report for the editor to tell that a new one arrived
        // without rebuilding it a second time. See updateReportButton.
        const juce::String& reportStamp() const { return badgeKey_; }
        int reportTotal() const { return reportTotal_; }

    private:
        std::shared_ptr<PresetSelection> selection_;

        // The one colour in this class that is computed rather than named: the
        // face every bar button is drawn with. Called from the constructor and
        // from refreshSkinColours(), so the two cannot list different buttons.
        void applyButtonFaces();

        // `force` re-applies the colours even when the badge fingerprint has not
        // moved. A skin change moves no fingerprint, so without it the one button
        // whose colour is derived from the report would keep the old one.
        //  The MPE gate reads and writes the engine, and the three places that
        //  do so have to agree on where the number lives: `mpe_enabled` is an
        //  engine control (SerumTables.h), not a UiSetting - the host saves it
        //  with the patch and the control port can move it, so a copy kept here
        //  would be a second truth that goes stale on the first project load.
        bool mpeOn();
        void toggleMpe();

        void updateReportButton (bool force = false);
        //  The strip at the end of the row: silent until a load fails, one word
        //  for four seconds when it does, then silent again. It reads the
        //  message the processor already keeps - no second truth, and nothing to
        //  poll but a sequence number.
        void updateNotice();
        //  The word's colour at full strength: red for a refusal, amber for a
        //  load that landed with something missing. Read from the palette every
        //  time rather than stored, so a skin change moves it with everything
        //  else on this bar.
        juce::Colour noticeBaseColour() const;
        //  Two palette slots and one bool each, read from the stack at the same
        //  20 Hz refresh() already runs at. Cheap enough not to poll anything,
        //  which is why it is not a listener: the stack has no notification and
        //  does not need one, since the editor polls the engine anyway.
        void updateUndoButtons();
        void showSaveMenu();
        void showSizeMenu();
        void showSkinMenu();
        void startSave (int formatChoice);
        //  The factory patch, in one click. Loaded through the same
        //  importPreset() every other path uses, which is what makes the click
        //  one undoable step rather than a reset the stack cannot see.
        void loadDefaultPreset();

        // Every loadable preset in every root - the synth's own tree plus the
        // Serum / Serum 2 / Vital libraries, each scanned recursively - name
        // order. The browser and the prev/next arrows walk the same list, and so
        // does the AI's `preset list`.
       #if JUCE_WINDOWS
        std::shared_ptr<erraindex::Client> libraryIndex_;
        int deferredStep_ = 0;
        juce::uint32 stepNoticeAt_ = 0;
        bool deferredMenu_ = false;
        juce::uint32 deferredAt_ = 0, deferredImport_ = 0;
        std::uint64_t deferredEdit_ = 0;
        int deferredGeneration_ = -1;
        unsigned deferredRestore_ = 0;
        bool retryStep_ = false;
        bool stepTargetCurrent() const;
        bool stepStillCurrent() const;
        std::vector<float> deferredValues_;
        bool controlsUnchanged() const;
       #endif
        std::vector<ErraSynthAudioProcessor::PresetEntry> scanPresets();
        void showBrowser();
        void stepPreset (int delta);

        ErraSynthAudioProcessor& proc_;
        juce::TextButton import_ { "IMPORT" };
        juce::TextButton save_ { "SAVE" };
        juce::TextButton setup_ { "SETTINGS" };
        juce::TextButton prev_ { "<" };
        juce::TextButton next_ { ">" };
        //  The stack's two controls. They live on this bar rather than in a page
        //  because undo is not about a page - the same argument the REPORT button
        //  is here for. The key equivalents stay: a mouse is the discoverable
        //  path, Ctrl+Z is the fast one, and both end in the same processor call.
        //
        //  One pair, adjacent: undo and redo are two halves of one move and the
        //  only thing that says so is their being flush against each other. DEF
        //  used to sit between them, which put a whole-patch jump in the middle
        //  of a history pair and split it into "something, something else,
        //  something"; it is now the outer end of the run (erra, 2026-12-06).
        //  It is a word rather than a shape because "default" has no agreed
        //  glyph, and it is next to the preset group because it *is* a preset -
        //  Default.errasynth, loaded the way every other preset is.
        UndoArrowButton undo_ { false }, redo_ { true };
        BarTextButton default_ { "DEF", 9.5f };
        //  The bar's trailing strip: empty at rest, and for four seconds after a
        //  load that failed or landed incomplete it says one word in the colour
        //  of how bad it was. See updateNotice.
        std::shared_ptr<DemoTransport> demo_ { std::make_shared<DemoTransport> (proc_) };
        DemoStop demoStop_;
        juce::Label notice_;
        juce::TextButton report_ { "REPORT" };
        juce::TextButton mascot_ { "MASCOT" };
        // Its text is the current step ("SIZE 150%"), so it is both the control
        // and the readout - see updateSizeButton.
        juce::TextButton size_ { "SIZE 100%" };
        // The skin picker. It sits beside SIZE because it is the same kind of
        // control: a property of the window rather than of the patch, which is
        // why it is stored in the settings file and not in a preset.
        juce::TextButton skin_ { "SKIN" };
        //  MPE, to the left of SKIN. It was a switch inside SETTINGS' second tab
        //  (OUTPUT & ROUTING ▸ SYSTEM) until 2026-10-24, which is the wrong
        //  distance for the decision: whether the input is an MPE controller is
        //  settled while playing, and nobody opens a settings overlay to play.
        //  Here it is also visible at rest - "is MPE on" is the one thing about
        //  this switch you need to know before touching a controller, and the
        //  overlay could only answer it after two clicks.
        juce::TextButton mpe_ { "MPE" };
        // The name is a label rather than a button so it keeps the text style,
        // but it is drawn inside a field of its own - see presetField_.
        //  There is no port_ any more: the control address moved to SETTINGS ▸
        //  DIAGNOSTICS on 2026-11-15 (see SettingsOverlay::controlPort_). It was
        //  a 13-character monospace readout at the end of the busiest row in the
        //  window, and it is the one number here that nobody reads while making
        //  music.
        juce::Label preset_;
        // Where the field behind preset_ is. resized() works it out and paint()
        // reads it, so the two can never disagree about where the box is.
        juce::Rectangle<int> presetField_;
        // The body around the field *and* both step arrows: one recessed strip
        // with two hairlines in it, so the three read as one control. Same
        // contract as presetField_ - resized() unions the three sets of bounds
        // it has just laid out, and paint() draws whatever came out.
        juce::Rectangle<int> presetGroup_;
        // Whether the pointer is over that field, which is the only difference
        // between the field at rest and the field under the mouse.
        bool presetHover_ = false;
        // The MPE button's last painted state, so refresh() - which runs at
        // 20 Hz - only touches the button when the value actually moved.
        bool mpeLit_ = false;
        std::unique_ptr<juce::FileChooser> saveChooser_;
        juce::String badgeKey_;              // cheap fingerprint, see updateReportButton
        int reportTotal_ = 0;
        //  How much of the last import was *lost* rather than merely mapped
        //  differently - see updateNotice. Kept beside the total because both
        //  come out of the one rebuild.
        int reportMajor_ = 0;
        //  Whether the word on screen is the amber one. Stored rather than read
        //  back off the label, because the fade recolours from this every tick.
        bool noticePartial_ = false;
        //  The last message sequence this bar has reacted to. Seeded from the
        //  processor at construction, so a project that restored an import
        //  message before the window opened does not come up flashing about it.
        std::uint32_t noticeSeq_ = 0;
        //  When the word on screen was put there, in milliseconds. Zero means
        //  the strip is at rest; anything else is the start of its four seconds.
        juce::uint32 noticeStart_ = 0;
        //  The colour the word carries at full strength, kept so the fade out can
        //  re-derive it each tick instead of withering the previous tick's alpha.
        juce::Colour noticeColour_;
    };

    // ---- the mascot: a character on the desktop that moves with the music ---
    //  A real top-level window rather than an overlay inside the editor. The
    //  whole point is that it is still there when the editor is not the front
    //  window, and an overlay dies with the window it is drawn in.
    //
    //  Vital's skin designer is the same shape coming from the same place - a
    //  DocumentWindow created inside the plugin - and that is where the pattern
    //  is from: a weak reference on one side and a delete on the other, so
    //  neither outlives the other. Ours differs in the one thing that matters
    //  here: the skin designer lives until the user closes it, and this lives
    //  exactly as long as the editor does. So the owner is a unique_ptr and
    //  every close control asks that owner to release it - one deletion path,
    //  in one direction, and no window deleting itself while its holder still
    //  points at it.
    //
    //  What moves it is the host's song position, never a frame counter of its
    //  own; see ErraSynthAudioProcessor::uiPpq() for why a counter is wrong.
    class MascotBody : public juce::Component,
                       private juce::Timer
    {
    public:
        explicit MascotBody (ErraSynthAudioProcessor& proc);
        ~MascotBody() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseEnter (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;

        // Asked for by the x and by the right-click menu. Nothing is deleted
        // here - the window's owner is the only thing that deletes.
        std::function<void()> onCloseRequest;
        // Puts the window back where a new one would start, which is the only
        // way back from a window dragged somewhere that cannot be reached.
        std::function<void()> onResetPosition;
        // A step from osui::kMascotScales, asked for by the Size menu. The
        // window owns the size, so it is the one that resizes and persists.
        std::function<void(float)> onScaleRequest;
        // Switches the level meter beside the character on or off, asked for by
        // its menu item. Same reason it goes through the window as the size does:
        // the meter changes the window's width, and the width is the window's
        // business.
        std::function<void(bool)> onMeterRequest;
        //  The tempo readout, asked for by its own tick. It goes through the
        //  window for the same reason: the readout owns a strip of the window's
        //  height, so switching it on is a resize.
        std::function<void(bool)> onTempoRequest;

        //  The step this body is drawing at. It is the window's size, so the
        //  body cannot derive it and is told instead - one number, one place it
        //  is read (MascotWindow::applyMascotScale), no chance of the padding
        //  and the window disagreeing about which step is in force.
        void setMascotScale (float s) { scale_ = s; closeHot_ = false; }

    private:
        void timerCallback() override;
        juce::Rectangle<int> closeButtonArea() const;

        // A successful load replaces the current character. An empty Default
        // pack is valid here and paints the built-in drawing.
        juce::String loadCharacter (const juce::String& name);
        void openCharactersFolder();
        void selectCharacter (const juce::String& name);
        void paintPack (juce::Graphics&, juce::Rectangle<int> stage, juce::Rectangle<int> reflect);
        void paintVector (juce::Graphics&, juce::Rectangle<int> stage, juce::Rectangle<int> reflect);

        //  Everything this window shows, into whatever context is given. paint()
        //  is not where the window is drawn any more - see blitToWindow - but the
        //  snapshot hook and the non-Windows path still go through here, and one
        //  function that both call is the only way those two cannot drift.
        void paintContent (juce::Graphics&);

        //  The surface the level meter sits on when the character is on the
        //  desktop. Not a plate: there is no card here to separate it from, and a
        //  plate of a synth colour over a wallpaper reads as a sticker (see
        //  EngineView::setPlateVisible). A pane of glass instead - a film, a lit
        //  top edge, a hairline - so what is behind the window still shows
        //  through, which is the same rule the character itself now follows.
        void drawGlassPane (juce::Graphics&, juce::Rectangle<float>) const;

        //  Puts paintContent's output on the screen.
        //
        //  Not through the peer: this window is per-pixel transparent, and a
        //  per-pixel transparent JUCE window paints into a DIB it then hands to
        //  UpdateLayeredWindow - and a bitmap drawn into that DIB never arrives.
        //  Shapes, text and gradients do; a character frame does not. So the
        //  frame is rendered into an image of our own and uploaded here.
        void blitToWindow();

        //  blitToWindow, but after the current message finishes. Used from
        //  paint(), because JUCE uploads its own (transparent) DIB after paint()
        //  returns, and the two uploads have to be in that order.
        void requestBlit();

        //  The last row of a frame that has anything in it. A pack frame is a
        //  canvas, not a silhouette - the author leaves transparent margin under
        //  the character - and a mirror anchored to the frame's edge hangs below
        //  the feet by however much margin there happens to be.
        int contentBottomFor (const juce::Image& frame);

        //  The mirrored, faded copy of one frame that sits under the character.
        //  Built from the frame that is on screen and kept until the animation
        //  moves to the next one - see the definition for why it is not rebuilt
        //  per repaint.
        const juce::Image& reflectionFor (const juce::Image& frame, int contentBottom, int rows);

        osui::mascot::Pack pack_;
        juce::String       characterName_ { osui::mascot::kDefaultPackName };
        juce::String       savedCharacterError_;

        //  The frame the cached answers were derived from, and what they were.
        //  The frame is the key and not enough on its own for the reflection:
        //  the same frame at another scale is a reflection of a different height,
        //  and reusing the old one would draw it at the wrong aspect.
        const void* feetFrame_  = nullptr;
        int         feetRow_    = 0;
        const void* reflFrame_  = nullptr;
        int         reflBottom_ = 0;
        int         reflRows_   = 0;
        juce::Image refl_;

        //  The upload path. The image is ours (a software image, so drawing a
        //  bitmap into it works); the three void* are the GDI objects that carry
        //  it to the window - a DC, a DIB section and its pixels - recreated only
        //  when the window changes size. Kept as void* so this header does not
        //  start needing windows.h.
        juce::Image blitImage_;
        void*       blitDc_     = nullptr;
        void*       blitBitmap_ = nullptr;
        void*       blitBits_   = nullptr;
        int         blitW_      = 0;
        int         blitH_      = 0;
        bool        blitQueued_ = false;

        ErraSynthAudioProcessor& proc_;

        //  The engine's output, beside the character. It reads the engine's own
        //  history through a pointer and is driven from this body's timer - it
        //  was a scope and a spectrogram under the character until those were
        //  replaced by this (see LevelMeterView for the arithmetic that decided
        //  it: the pair cost the window 76px of height, this costs 18 of width).
        osui::LevelMeterView meter_;
        // An impossible position, so the first tick already reads as movement
        // and a freshly opened window does not start out looking stopped.
        double lastPpq_ = 1.0e18;
        // How many pointer moves have been written to the trace. Bounded, so
        // leaving ERRA_SYNTH_TRACE_DRAG on does not turn a hover into a megabyte.
        int movesLogged_ = 0;
        // The same bound for the beat trace, plus the previous verdict so a
        // change of state is written the moment it happens rather than up to
        // half a second later. Which state it changed *to* is the fact worth
        // keeping; the steady state is only there to date it.
        int  beatTicks_  = 0;
        bool lastMoving_ = false;
        double beatPhase_ = 0.0;    // 0..1 inside one beat, read off the host
        double idlePhase_ = 0.0;    // free-running, for a stopped transport
        bool   moving_ = false;     // did the song position change this tick
        bool   closeHot_ = false;   // is the pointer over the x
        //  Is the pointer anywhere in this window's rectangle. Separate from
        //  closeHot_, which is about one small box: everything the body has to
        //  say about the window - the x and the tempo - is said on hover, because
        //  a character sitting on the desktop should be a character and not a
        //  panel.
        //
        //  Read off the cursor in blitToWindow rather than from mouse events,
        //  because most of this window is transparent and the pointer crossing
        //  the empty parts produces no events at all.
        bool   hover_    = false;
        float  scale_  = 1.0f;      // one of osui::kMascotScales; see setMascotScale
        juce::Point<int> dragFrom_, windowAt_;
    };

    class MascotWindow : public juce::DocumentWindow
    {
    public:
        explicit MascotWindow (ErraSynthAudioProcessor& proc);
        ~MascotWindow() override;

        // Alt+F4 and the system menu land here rather than on the x.
        void closeButtonPressed() override;

        std::function<void()> onCloseRequest;

        // Writes the current position into UiSettings. Called when a drag ends
        // and once more as the window dies - not on every moved(), which fires
        // once a frame and would rewrite the file just as often.
        void savePosition() const;

        // Where a new window goes: the remembered spot, or a corner of the
        // primary display when there is none or it no longer lands on a screen.
        static juce::Rectangle<int> restoredBounds (int width, int height);

    private:
        void applyMascotScale (float scale);
        //  Re-sizes from the current settings: the scale step and whether the
        //  two analyse views are on. Both change the height, and both have to go
        //  through the same clamping and off-screen fallback.
        void applyLayout();

       #if JUCE_WINDOWS
        void* standaloneOwner_ = nullptr;
       #endif
        MascotBody* body_ = nullptr;    // owned by setContentOwned
    };

    // ---- a tab page: a scrolling column of module panels --------------------
    //  A page no longer divides a fixed height between its panels. Each panel
    //  asks for the height its own contents need (ParamPanel::naturalHeight) and
    //  the page scrolls when they do not all fit.
    //
    //  This is the difference between a page that reads and one that does not:
    //  the OSC page holds four panels and 570px, so dividing that height put 25px
    //  in each cell - and a knob cell spends 12 on its caption and 13 on its
    //  readout before the dial gets anything, which is why that page drew no
    //  knobs at all. Growing downwards removes the trade rather than moving it.
    class ParamPage : public juce::Component
    {
    public:
        explicit ParamPage (ErraSynthAudioProcessor& proc) : proc_ (proc)
        {
            viewport_.setViewedComponent (&content_, false);
            viewport_.setScrollBarsShown (true, false);
            viewport_.setScrollBarThickness (10);
            addAndMakeVisible (viewport_);
        }

        // The caller passes a Layout (see PanelLayouts.h) and records which
        // parameters it placed; anything left over gets a home on the last tab.
        ParamPanel& addPanel (const juce::String& title,
                              const Layout& layout,
                              Accent accent,
                              const std::string& onParam = std::string());

        // Panels sit in a grid this many across. 1 stacks them vertically, which
        // only makes sense for a page holding a single panel.
        void setGridColumns (int n) { gridCols_ = juce::jmax (1, n); }

        //  How tall a dial cell is on this page. Left alone, every panel asks
        //  metrics::kGoodCellH, which is right for a page that may scroll; the
        //  SETTINGS overlay is a fixed plate and hands its panels
        //  metrics::kOverlayCellH instead. Stored here as well as pushed down so
        //  a panel added after this call - the overlay's OSC ADV panels are added
        //  from a different function than its first six - gets the same number.
        void setKnobCellHeight (int h)
        {
            knobCellH_ = h;

            for (auto* p : panels_)
                p->setKnobCellHeight (h);
        }

        // Grow the last row to reach the bottom of the page. Off by default:
        // most pages are a scroll of panels that should keep their natural
        // height, and stretching them would pull the groups apart for no
        // reason. The sample page wants the opposite - its one panel *is* the
        // page, and the picture inside it should get every pixel the panel is
        // not using.
        void setFillHeight (bool on) { fillHeight_ = on; resized(); }

        int panelCount() const { return (int) entries_.size(); }

        //  How tall the grid actually is, right now, for the page on screen.
        //  The overlay draws a surface behind the table and sizes it from this
        //  rather than from the space it was given: a page with one row of six
        //  controls is a short plate, not a tall one that is 50% empty.
        int contentHeight() const { return content_.getHeight(); }

        //  Whether this page paints the sheet behind the panels itself. True
        //  everywhere it has always been - a tab of the main editor fills its
        //  whole page with kPageBg and that fill *is* the page. The SETTINGS
        //  overlay is the exception: its sheet hugs the grid rather than the
        //  space it was given, so the overlay draws that sheet and the page
        //  must keep its hands off it. Measured before the flag existed: the
        //  plate was laid out correctly (200px for a 196px grid) and painted
        //  with juce::Colours::red, and not one red pixel reached the image,
        //  because this fillAll covered it.
        void setPageFillVisible (bool on) { pageFill_ = on; repaint(); }

        // Paging, for a page whose panels do not fit the height it is given.
        //
        // `groupOfPanel` is a partition of the panels in add order - panel i
        // belongs to page groupOfPanel[i]. Only the active group is laid out
        // and only its panels are visible, so the grid, the row heights and
        // the scroll extent are all computed over the surviving subset rather
        // than over everything with a filter applied afterwards.
        //
        // An empty vector, or one whose length does not match the panel count,
        // means "one page, show everything". That is deliberately the failure
        // mode: a caller that adds a panel after grouping cannot silently lose
        // it off the bottom of a page nobody thought to look at.
        void setPanelGroups (std::vector<int> groupOfPanel);
        void setActiveGroup (int group);
        int groupCount() const { return groupCount_; }

        void syncFromEngine();
        void resized() override;
        void paint (juce::Graphics&) override;

        // A source is being dragged, so mark every control here that could take
        // it. Forwarded to the panels because they are the ones holding the
        // cells; the page itself has nothing to remember.
        void setDropHintVisible (bool on);

        // Same forward, same reason. See ParamPanel::setShowInMatrixHandler.
        void setShowInMatrixHandler (std::function<void()> fn);

    private:
        ErraSynthAudioProcessor& proc_;
        // Declared in this order on purpose. Members are destroyed in reverse, so
        // panels_ goes first (detaching from content_), then viewport_ (clearing
        // the component it views), and only then content_ itself.
        juce::Component content_;
        juce::Viewport viewport_;
        juce::OwnedArray<ParamPanel> panels_;
        std::vector<ParamPanel*> entries_;
        int gridCols_ = 1;
        int knobCellH_ = osui::metrics::kGoodCellH;
        bool pageFill_ = true;
        bool fillHeight_ = false;

        // Empty unless setPanelGroups() was given a list that matches entries_.
        std::vector<int> group_;
        int activeGroup_ = 0;
        int groupCount_ = 1;
    };

    // ---- the SETTINGS overlay ----------------------------------------------------
    //  Everything that is about the patch as a whole rather than about one
    //  sound source: voice management, glide, the wheels, output/system, the
    //  wavetable view switches, and where each source routes. These used to be
    //  two tabs of their own (VOICE and MIX), and both read as half-empty
    //  pages you visit once a session - so they became an overlay behind a
    //  SETTINGS button on the bar, the same shape as the import report.
    class SettingsOverlay : public juce::Component,
                            public ostheme::SkinAware
    {
    public:
        explicit SettingsOverlay (ErraSynthAudioProcessor& proc);
        ~SettingsOverlay() override;

        // SkinAware. CLOSE is drawn with the same computed face as the bar's
        // buttons - `neu::on()` chooses between two slots - so it is re-derived
        // rather than recorded. The overlay's other colours are plain slots and
        // come back from the table.
        void refreshSkinColours() override;

        // The catch-all MORE panel is added by the editor, after every other
        // page has claimed its parameters - the overlay cannot know what is
        // left over on its own.
        ParamPage& page() { return page_; }

        // Splits the page into the three tab strips and shows the first one.
        // Called by the editor once it has finished appending panels, because
        // until then the panel count - and so the partition - is not final.
        // See ParamPage::setPanelGroups for why a stale partition falls back
        // to "show everything" rather than hiding what it does not know about.
        void applyPaging();

        // Brings one partition of the parameter table to the front. Exists for
        // the screenshot probe: this overlay is not a tab, so `page` cannot
        // reach it, and injected clicks never arrive (see the banner in
        // ControlServer_Page.cpp). Without this only page 0 is photographable.
        // Notifies, so the tab strip's onChange runs and the page is partitioned
        // exactly as a click would have partitioned it.
        void selectTab (int index) { setupTabs_.setCurrentIndex (index, true); }

        // Re-answers "does this folder actually resolve, and how much is in it"
        // for the three path boxes.  Called when the overlay opens and when a
        // box is committed (Enter / focus lost) - deliberately *not* on every
        // keystroke: each edit changes the resolved roots, which invalidates the
        // scan cache, and a scan is ~750 ms.
        void updateLibraryState();

        // Re-reads the scaling line under DIAGNOSTICS. Separate from the text
        // set at construction because that runs before a peer exists - and the
        // window's size in the host's pixels is the number that line is for.
        void refreshDiagnosticsLine();

        // Re-reads the control address. Same reason as the line above and one
        // more: the server starts lazily (see ensureControlServer), so the
        // value at construction is whatever was listening at that moment, not
        // necessarily what is listening now.
        void refreshControlPort();

        std::function<void()> onClose;

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        // Held because the diagnostics row needs three things only the processor
        // can answer: which wrapper loaded us, how many parameters this build
        // exposes, and how many controls the engine has. Everything else the row
        // shows comes from the build stamp and the log folder.
        ErraSynthAudioProcessor& proc_;

        //  One control kind on this card was a JUCE default and it showed: a
        //  square tick box beside round knobs. A look-and-feel of this page's
        //  own, rather than a change to the editor's - the editor's is every
        //  page in the app, and this is one card.
        //
        //  Only the switch is drawn here. The buttons keep the editor's own
        //  face, because that face already resolves `neu` against `flat` and a
        //  second drawing of it would be a second answer to the same question -
        //  their hierarchy is done with the accent and with type instead, in
        //  refreshSkinColours().
        struct Controls : public juce::LookAndFeel_V4
        {
            void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool over, bool down) override;
            void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&,
                                       bool over, bool down) override;
        };

        Controls controls_;

        ParamPage page_;
        juce::TextButton close_ { "CLOSE" };
        juce::Rectangle<int> card_, header_;

        //  ---- the header strip's other half --------------------------------
        //  Three facts used to live nowhere on this card: which build this is,
        //  whether a newer one exists, and whether the startup card comes back
        //  next launch. All three are about the *application* rather than about
        //  the patch, all three are read rather than tuned, and the header is the
        //  one row on this card with room - the grid's plate is exactly as tall as
        //  its tallest page (322px), so a new row under the table would make OSC
        //  ADV scroll again.
        //
        //  Left to right: the switch (what this card does), the version (painted,
        //  no widget), the action (leaves the machine), CLOSE.
        juce::ToggleButton startupCard_ { "STARTUP CARD" };
        juce::ToggleButton factsChinese_ { "FACTS IN CHINESE" };
        juce::TextButton checkUpdates_ { "CHECK FOR UPDATES" };
        juce::Rectangle<int> versionArea_;

        //  The check runs on a worker thread and answers here; one at a time, and
        //  abandoned if the overlay dies first (see update::Checker).
        osui::update::Checker updates_;
        osui::update::Result lastUpdate_;

        //  Bumped on every change of the button's face. A delayed "put it back"
        //  compares its own epoch with this one, so a revert that was queued by an
        //  earlier answer cannot overwrite a later one.
        int updateEpoch_ = 0;

        void checkForUpdates();
        void showUpdateResult (const osui::update::Result& r);
        void setUpdateFace (const juce::String& text, ostheme::ThemeColour colour,
                            bool primary = false);

        //  The sheet the parameter table sits on. Its bounds are the page's,
        //  remembered here because paint() cannot ask resized() for arithmetic
        //  and this is the one rectangle on the card that has to be drawn rather
        //  than laid out: it is the page colour panels are raised from, and it
        //  stops where the grid stops instead of filling the card's whole lower
        //  half. See SettingsOverlay::relayout() for how it is measured.
        juce::Rectangle<int> pagePlate_;

        //  The page's own tab strip. Ten panels three across is four rows, and
        //  the tallest of them (VOICE) is taller than the whole page area, so
        //  one column of everything was a 3000px scroll in a 522px window -
        //  which is what "a very long strip with a lot of knobs in it" was.
        //  Three pages of three or four put each one inside the height it is
        //  given, and the strip says which three you are looking at.
        osui::SubTabStrip setupTabs_;

        //  Every number this page is laid out from. They were literals inline in
        //  resized() - 154, 42, 62, 54, 74, 330 - and the next person had to
        //  re-derive what each one meant. One place, named, so an edit to the
        //  page's rhythm is an edit to the page's rhythm rather than to five
        //  separate arithmetic expressions.
        struct Layout
        {
            static constexpr int pad        = 16;   // card edge → content
            static constexpr int header     = 22;
            static constexpr int tabStrip   = 24;
            static constexpr int sectionGap = 8;    // page → LIBRARY
            static constexpr int blockGap   = 7;    // inside one block
            static constexpr int title      = 14;   // a section's own heading row
            static constexpr int row        = 22;   // one path row
            static constexpr int switchRow  = 20;   // a capsule switch and its note
            static constexpr int diagRow    = 22;
            static constexpr int footer     = 12;
            static constexpr int gutter     = 96;   // label column, right aligned
            static constexpr int verdict    = 74;
            static constexpr int libGap     = 12;   // between the two path columns

            //  Tight inside the library block and generous between blocks: six
            //  gaps live in there, and six 8s is where the parameter table's
            //  last row went.
            static constexpr int libRowGap  = 6;
        };

        // The library folders the AI's library_* tools browse. Empty means
        // "the usual Documents location"; edited here, saved by UiSettings.
        //
        // Each box carries a verdict, because a path that is merely typed wrong
        // is silent otherwise: the box looks filled in and the browser is just
        // emptier than it should be. The verdict is per *folder*, not per root
        // name, so pointing two boxes at one folder shows both as resolved
        // rather than calling the second one missing.
        juce::Label libTitle_ { "libtitle", "LIBRARY" };
        juce::Label vitalTag_ { "vitaltag", "VITAL" };
        juce::Label serumTag_ { "serumtag", "SERUM" };
        juce::Label serum2Tag_ { "serum2tag", "SERUM2" };
        // The synth's own tree, not one of the three imported libraries: the
        // same row because it is the same kind of answer (a root the browser
        // reads), a separate tag because it is the only one that is ours.
        juce::Label contentTag_ { "contenttag", "CONTENT" };
        //  Not a library root and not the content tree either: this one names
        //  the folder the synth writes into. Tagged GEN rather than GENERATED so
        //  it lines up with the 54px column the other three use, and named the
        //  same as the sample browser's "Gen" group so one word covers both ends
        //  of the same folder.
        juce::Label generatedTag_ { "gentag", "GEN" };
        juce::TextEditor vitalDir_, serumDir_, serum2Dir_, contentDir_, generatedDir_;
        juce::Label vitalState_, serumState_, serum2State_, contentState_, generatedState_;

        //  The AI's own switch, on a row under the four library roots. Not a
        //  path, so no tag and no verdict - it is the one thing on this card
        //  that says what the page may *do* rather than what it may read, and
        //  putting it with the roots keeps both answers in the block a user
        //  opens SETTINGS for.
        juce::ToggleButton aiAudition_ { "AI MAY PLAY THE KEYBOARD" };
        juce::Label aiAuditionNote_;

        //  The other switch in this block, and the opposite trade: audition is
        //  something the page loses when off, this is something it pays for when
        //  on. It routes the next request through /v1/responses, where the model
        //  thinks before it answers (about five seconds a turn) and can think
        //  while calling a tool - which /v1/chat/completions refuses outright on
        //  the one model a free OpenAI account can call.
        juce::ToggleButton aiDeepThink_ { "AI DEEP THINKING" };
        juce::Label aiDeepThinkNote_;

        // ---- the diagnostics row ------------------------------------------
        //  Where this build came from and where its logs are, plus the two
        //  buttons that make "send me your logs" an instruction a tester can
        //  follow. The folder is a read-only TextEditor rather than a Label
        //  precisely so the path can be selected and copied - it is the thing a
        //  user has to paste into Explorer when the button somehow does not do
        //  it for them.
        //
        //  Everything the export writes lives in Source/ui/Diagnostics.h; this
        //  row is only its face. See that file for what a bundle contains and,
        //  more importantly, what it deliberately does not.
        juce::Label diagTitle_ { "diagtitle", "DIAGNOSTICS" };
        juce::TextEditor logDir_;
        juce::Label diagState_;

        //  The control port, on its own row under the folder. It was on the
        //  toolbar until 2026-11-15, where it read as a debug readout on the one
        //  row the whole window is judged by - but it is not debugging: it is
        //  the address a script dials, which is exactly what this block is for.
        //  A read-only editor rather than a label for the same reason the folder
        //  is one: it has to be selectable and copyable.
        juce::TextEditor controlPort_;
        juce::Label controlPortNote_;
        juce::TextButton agentButton_ { "AI AGENT" };
        std::unique_ptr<juce::Component> agentPanel_;
        juce::TextButton openLogs_ { "OPEN FOLDER" };
        juce::TextButton saveDiag_ { "SAVE BUNDLE..." };
        std::unique_ptr<juce::FileChooser> diagChooser_;
       #if JUCE_MAC
        juce::TextButton pickContent_ { "Choose" }, pickGenerated_ { "Choose" };
        std::unique_ptr<juce::FileChooser> folderChooser_;
        void chooseMacFolder (bool generated);
       #endif

        //  Lays out everything under the header, in flow order. resized() calls
        //  it, and so does anything that changes the visible group: switching
        //  tabs re-lays the grid but not this overlay, and the sections under
        //  the table have to follow the grid's new height.
        void relayout();
        void saveDiagnostics();
        void writeDiagnostics (const juce::File& target);

        // ---- the bundle preview --------------------------------------------
        //  SAVE BUNDLE used to go straight to a file chooser, which meant the
        //  first time anyone saw what was in the archive was after it existed.
        //  A bundle carries the user's paths and - unless they say otherwise -
        //  their settings, so "here is exactly what will go in, and these are
        //  the switches" belongs before the naming, not after.
        //
        //  The second view lives inside this overlay rather than in a window of
        //  its own: CallOutBox and DialogWindow are desktop windows and do not
        //  follow the editor's scale, which is a trap this project has already
        //  paid for once (see SkinDesigner.h). Swapping the card's contents
        //  keeps everything on the same transform.
        bool bundleMode_ = false;
        juce::Label bundleTitle_ { "bundletitle", "DIAGNOSTIC BUNDLE" };
        juce::TextEditor planView_;
        juce::Label bundleSummary_;
        juce::Label logCountTag_ { "logcounttag", "LOGS PER FAMILY" };
        juce::ComboBox logCount_;
        juce::ToggleButton redact_ { "REDACT SECRETS" };
        juce::ToggleButton importTrace_ { "IMPORT TRACE" };
        juce::ToggleButton instanceCards_ { "INSTANCE CARDS" };
        juce::TextButton bundleGo_ { "SAVE..." };
        juce::TextButton bundleBack_ { "BACK" };

        void setBundleMode (bool on);
        void refreshBundlePlan();
        osui::diagnostics::Options bundleOptions() const;
    };

    // ---- the preset notes overlay -------------------------------------------
    //  One multiline field, two buttons. It exists because a preset's notes have
    //  two destinations with very different room in them:
    //
    //    * the document ErraSynth saves (.errasynth / .vital) carries "comments"
    //      as a string, so the note goes there whole and comes back whole - the
    //      browser's foot line reads it, and Vital's own loader round-trips the
    //      same key;
    //    * a Serum 1 .fxp has one free-text slot, 0x49D0, which is 64 bytes on
    //      disk and 62 usable - 20 Chinese characters. The first line of the
    //      note goes there, cut on a character boundary, and that is the whole
    //      of what a .fxp can say about itself beyond its author.
    //
    //  So the note is written once, here, and the two writers take what each
    //  container can hold. Nothing about this is a sidecar file: the .fxp stays
    //  a single self-describing patch.
    //
    //  A component in the editor rather than an AlertWindow, for the reason
    //  spelled out above SettingsOverlay: dialog windows are desktop windows and
    //  do not follow the editor's scale.
    class NotesOverlay : public juce::Component,
                        public ostheme::SkinAware,
                        private juce::TextEditor::Listener
    {
    public:
        NotesOverlay();
        void refreshSkinColours() override;
        void paint (juce::Graphics&) override;
        void resized() override;

        // `notes` is the text the field starts with, `loaded` the preset it
        // belongs to - shown in the header so a note cannot be typed onto the
        // wrong patch without the name being right there.
        void open (const juce::String& notes, const juce::String& loaded);
        void grabFocus();

        std::function<void (const juce::String&)> onSave;
        std::function<void()> onClose;

    private:
        //  The byte counter is drawn by paint(), so it is only ever as fresh as
        //  the last repaint - and typing into a TextEditor repaints the editor,
        //  not its parent. Hence this listener: without it the count sat at
        //  "0 / 62" while the field was being filled in, which is worse than no
        //  counter at all.
        void textEditorTextChanged (juce::TextEditor&) override { repaint (counter_); }

        juce::TextEditor field_;
        juce::Label loaded_;
        juce::TextButton save_ { "SAVE" }, cancel_ { "CANCEL" };
        juce::Rectangle<int> card_, header_, hint_, counter_;
    };

    // ---- a page that keeps its pictures and switches its knobs --------------
    //  The oscillator page has four things worth looking at - three wavetables
    //  and the sample - and room for one set of knobs underneath them. Twenty-
    //  nine knobs times four modules does not fit, so the pictures stay on
    //  screen and the knobs take turns behind a small tab strip.
    //
    //  The page owns both halves, because only the page knows whether the
    //  pictures are there at all: a page whose modules have no view (the FX
    //  page, for now) spends the whole height on knobs instead of reserving a
    //  row of empty boxes.
    class ModulePage : public juce::Component
    {
    public:
        explicit ModulePage (ErraSynthAudioProcessor& proc) : proc_ (proc)
        {
            addAndMakeVisible (tabs_);
            tabs_.onChange = [this] (int index) { showModule (index); };

            viewport_.setViewedComponent (&content_, false);
            viewport_.setScrollBarsShown (true, false);
            viewport_.setScrollBarThickness (10);
            addAndMakeVisible (viewport_);
        }

        // `view` is optional and may be null; a module without one simply does
        // not take a share of the picture row.
        ParamPanel& addModule (const juce::String& title,
                               const Layout& layout,
                               Accent accent,
                               const std::string& onParam,
                               std::unique_ptr<EngineView> view)
        {
            auto* panel = new ParamPanel (proc_, title, layout, accent, onParam);
            panels_.add (panel);
            content_.addChildComponent (*panel);

            views_.push_back (view.get());
            if (view != nullptr)
            {
                views_.back()->addMouseListener (this, false);
                addAndMakeVisible (*view);
                pinned_.add (view.release());
            }

            tabs_.addTab (title, accent.base);
            if (panels_.size() == 1)
                panel->setVisible (true);
            return *panel;
        }

        void syncFromEngine()
        {
            for (auto* view : pinned_)
                view->syncFromEngine();

            if (auto* panel = currentPanel())
                panel->syncFromEngine();
        }

        void setDropHintVisible (bool on)
        {
            if (auto* panel = currentPanel())
                panel->setDropHintVisible (on);
        }

        void setShowInMatrixHandler (std::function<void()> fn)
        {
            // Installed on every panel, not just the visible one: the pages are
            // built once and the tabs move afterwards, so a panel that was in
            // the background when this was called would never get it.
            for (auto* panel : panels_)
                panel->setShowInMatrixHandler (fn);
        }

        void showModule (int index)
        {
            const int clamped = juce::jlimit (0, juce::jmax (0, panels_.size() - 1), index);
            for (int i = 0; i < panels_.size(); ++i)
                panels_[i]->setVisible (i == clamped);
            tabs_.setCurrentIndex (clamped, false);
            resized();
            repaint();
        }

        void resized() override
        {
            auto r = getLocalBounds();

            if (! pinned_.isEmpty())
            {
                auto row = r.removeFromTop (osui::metrics::kModuleViewH);
                const int n = pinned_.size();
                const int gap = 4;
                const int w = juce::jmax (40, (row.getWidth() - gap * (n - 1)) / n);
                for (int i = 0; i < n; ++i)
                    pinned_[i]->setBounds (row.getX() + i * (w + gap), row.getY(), w, row.getHeight());
                r.removeFromTop (osui::metrics::kSubTabGap);
            }

            tabs_.setBounds (r.removeFromTop (osui::metrics::kSubTabHeight));
            viewport_.setBounds (r);

            if (auto* panel = currentPanel())
            {
                const int width = juce::jmax (200, viewport_.getMaximumVisibleWidth());
                const int height = juce::jmax (viewport_.getHeight(),
                                               panel->naturalHeight (width));
                content_.setSize (width, height);
                panel->setBounds (0, 0, width, height);
            }
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (osui::kPageBg);
        }

        // Clicking a picture selects the module it belongs to. The pictures are
        // the largest targets on the page and they already name their owner, so
        // making the tab strip the only way across would be a wasted gesture.
        void mouseDown (const juce::MouseEvent& e) override
        {
            for (int i = 0; i < pinned_.size(); ++i)
            {
                auto* view = pinned_[i];
                auto screenPos = e.getEventRelativeTo (view).getPosition();
                if (view->getLocalBounds().contains (screenPos))
                {
                    showModule (indexOfView (view));
                    return;
                }
            }
        }

    private:
        ParamPanel* currentPanel() const
        {
            for (auto* panel : panels_)
                if (panel->isVisible())
                    return panel;
            return panels_.isEmpty() ? nullptr : panels_.getFirst();
        }

        int indexOfView (const EngineView* view) const
        {
            for (int i = 0; i < (int) views_.size(); ++i)
                if (views_[(size_t) i] == view)
                    return i;
            return 0;
        }

        ErraSynthAudioProcessor& proc_;
        // Declared in this order on purpose. Members are destroyed in reverse,
        // so panels_ goes first (detaching from content_), then the views, then
        // viewport_ (clearing the component it views), and only then content_.
        juce::Component content_;
        juce::Viewport viewport_;
        SubTabStrip tabs_;
        // Panel index -> its picture, so a click on a picture can find its
        // module. Held by pointer because the views are owned by pinned_.
        std::vector<EngineView*> views_;
        juce::OwnedArray<EngineView> pinned_;
        juce::OwnedArray<ParamPanel> panels_;
    };

    // ---- the modulation matrix ---------------------------------------------
    //  64 slots, one row each: which source drives which destination, and the
    //  five parameters that shape it. The source/destination pair is not itself
    //  a parameter - it lives in the engine's connection list - so it is shown
    //  read-only here and edited with the `mod connect` command or in the second
    //  pass of the editor work.
    class MatrixPage : public juce::Component,
                       private juce::Timer
    {
    public:
        explicit MatrixPage (ErraSynthAudioProcessor& proc);
        ~MatrixPage() override;

        void syncFromEngine();
        void resized() override;
        void paint (juce::Graphics&) override;

    private:
        // The header strip's height, shared by resized() and paint(): the rule
        // under it is painted by the page and the labels are placed by resized(),
        // and a page whose rule sits at a different y from its own labels is a
        // page with a crack across it.
        static constexpr int kHeaderHeight = 24;

        // The scrolling part of the table, and the only thing in this page that
        // paints a line under its own content.
        //
        //  A rule between rows was the one piece of table furniture missing, and
        //  it cannot be drawn by MatrixPage: the rows live in a viewport, so a
        //  line painted by the page is a line that stays where it was while the
        //  rows scroll under it. It has to be painted by the component that
        //  scrolls, which is this one. Before it existed content_ was a bare
        //  juce::Component, whose paint() does nothing - which is why an empty
        //  matrix was a header and then several hundred pixels of nothing.
        //
        //  The geometry is written by MatrixPage::resized() rather than computed
        //  here, so there is still exactly one place that decides where a row
        //  starts: the same column walk the cells are placed with.
        struct TableContent : juce::Component
        {
            int rows    = 0;   // rows to rule
            int rowH    = 0;
            int firstY  = 0;   // top of row 1, in content coordinates

            void paint (juce::Graphics& g) override;
        };

        struct Row
        {
            // The row number, and with it the row's one way into its remap
            // curve. It was a plain juce::Label; a MenuCell gives it a click
            // without changing a pixel of how it reads, which is the same trade
            // the two name cells below make.
            //
            //  It is only clickable on a row that has a connection - a row with
            //  no curve to edit says so by keeping the plain cursor - and for
            //  that reason the click both opens the panel and picks the row: a
            //  hand cursor over "#04" and a panel titled "MOD REMAP 04" are the
            //  whole explanation, and neither needs a second control.
            osui::MenuCell* num = nullptr;
            // The two names that say what the row connects - and, since they are
            // the two things in a row a user most wants to change, the two that
            // can be changed from the row. They were plain juce::Labels, which
            // made the dock the only way to build a connection at all. Vital
            // gives both to a ModulationSelector (a slider whose mouseDown opens
            // a popup); this is the same idea, drawn as the label was.
            osui::MenuCell* src = nullptr;   // the source, or "--  empty"
            osui::MenuCell* dst = nullptr;   // the destination
            // The amount is a bar, not a dial: it is the only control in the row
            // whose value is a size, and it is the one the row's leftover width
            // goes to. Power stays a dial, compact, because a full knob cell
            // wants 67px for caption, readout and dial in a 34px row.
            AmountBar* amount = nullptr;
            ControlKnob* power = nullptr;
            // Three different marks, so the three switches can be told apart
            // without reading the header. There is no arrow label any more: with
            // the source and the destination at the two ends of the row, an
            // "->" between them would point at nothing.
            ControlSwitch* bipolar = nullptr;
            ControlSwitch* stereo = nullptr;
            ControlSwitch* bypass = nullptr;
        };

        void timerCallback() override;
        void refreshCaptions();

        // What a row's two name cells do when they are clicked.
        //
        //  Neither of these re-implements connecting: a re-assignment goes
        //  through reassignModulation() and a new one through
        //  connectModulation(), which are the same two calls the dock's drag and
        //  the control port make - so a connection built from the matrix is the
        //  same connection, in the same slot, as one built any other way.
        //
        //  A row with no connection yet has no destination to keep, so choosing
        //  a source there opens the destination menu straight away and the pair
        //  is connected only when both have been picked. That is why
        //  chooseDestination() carries the source: it is either the row's
        //  existing one or the one just chosen.
        void chooseSource (int row);
        void chooseDestination (int row, const juce::String& source);

        // Build what a menu chose. A row with no source gets a new connection;
        // a row that already has one is renamed in place, which is what keeps it
        // in its slot - and therefore keeps its amount, power and switches,
        // because those are named from the slot.
        void assignDestination (int row, const std::string& source,
                                const std::string& destination);

        // The connection a row currently holds, or empty names when it has none.
        void rowPair (int row, std::string& source, std::string& destination) const;

        // How many rows the table shows - Vital's rule, so an empty matrix is one
        // row rather than sixty-four. See the definition.
        int visibleRowCount() const;

        // Show the remap panel for a row, or hide it if that row already had it.
        // A toggle rather than an open, because the panel takes its height off
        // the table: with no close control on the number cell the only way back
        // to a full-height table has to be the same click that left it.
        void toggleCurvePanel (int row);
        void closeCurvePanel();

        ErraSynthAudioProcessor& proc_;
        // The remap curve editor, below the table. Constructed with the
        // processor but only *shown* when curveRow_ >= 0, so a matrix nobody is
        // editing is laid out exactly as it was: the requirement this whole
        // feature is judged against. Declared before the rows because it is
        // built from proc_, and members are built in declaration order.
        osui::RemapCurvePanel curvePanel_;
        // The row the panel is showing, or -1 when it is closed. Kept here
        // rather than in the panel because the panel is also the thing that
        // decides the table's height, and that is this class's job.
        int curveRow_ = -1;
        juce::OwnedArray<juce::Label> columnHeaders_;
        juce::Viewport viewport_;
        TableContent content_;
        // Where the switch cluster's two separators fall, in page coordinates.
        // Written by resized(), read by paint() - the header strip is not inside
        // the viewport, so those two lines are drawn by the page while the ones
        // under them are drawn by content_.
        int flagLeftX_ = 0;
        int flagRightX_ = 0;
        // The strip under the table, in page coordinates, kept for the empty
        // state. A matrix with nothing in it is one 36px row and 240px of blank
        // page, which reads as "this page did not load" rather than as "nothing
        // is routed yet" - so the blank part is where the sentence goes.
        juce::Rectangle<int> spareArea_;
        // Whether that sentence is due: true when the table holds no connection
        // at all. Set in refreshCaptions(), used by paint().
        bool tableEmpty_ = true;
        // Controls are put into content_ for display but owned here, so the
        // teardown order is explicit instead of relying on parent ownership.
        // Rows are held by pointer because juce::Label cannot be copied.
        juce::OwnedArray<juce::Component> controls_;
        std::vector<std::unique_ptr<Row>> rows_;
        std::vector<bool> connected_;     // per slot: is a connection seated
        juce::String lastCaptionText_;
        // What the last cell-rect dump was taken for. A trace line is appended,
        // so dumping on every resize would bury the one a probe is looking for;
        // this keeps it to one dump per geometry. Same reason the dock's layout
        // dump is one-shot.
        int dumpedRows_ = 0;
        int dumpedWidth_ = 0;
    };
}

// ============================================================================
// Loads the skin preference before any member of ErraSynthEditor exists.
//
// It has to be a *base* rather than a line in the editor's own body. The editor
// builds its bar, its dock and its LookAndFeel in the member initialiser list,
// and each of those caches colours as it is constructed - the bar's buttons
// call setColour on themselves, the LookAndFeel sets its whole scheme. Base
// initialisation is the only thing that runs before all of them, so it is the
// only place a skin can be read from and still be the skin they were built
// with. Applied from the body instead, the bar keeps the stock colours until
// the window is reopened.
struct ErraSynthSkinBootstrap
{
    ErraSynthSkinBootstrap();
    ~ErraSynthSkinBootstrap() { --openWindows; }

    // The theme table is shared within this plug-in module, on the UI thread.
    inline static int openWindows = 0;
    inline static juce::uint64 skinRevision = 0;
    juce::uint64 seenSkinRevision = skinRevision;
    juce::String drawnFamily;

};

class ErraSynthEditor : public juce::AudioProcessorEditor,
                        private ErraSynthSkinBootstrap,
                        private juce::Timer,
                        public juce::FileDragAndDropTarget,
                        // Everything on screen is one drag surface: the source
                        // strip starts the modulation drags and the control cells
                        // take them, and those two are not siblings, so their
                        // common ancestor has to be the container. This is the
                        // whole reason the editor derives from it.
                        public juce::DragAndDropContainer,
                        // Which page is on screen decides whether the dock is
                        // part of the window at all - it is not, on the AI page -
                        // and a plain juce::TabbedComponent has no
                        // currentTabChanged to override. Its button bar is a
                        // ChangeBroadcaster, so this is the hook.
                        private juce::ChangeListener
{
public:
    explicit ErraSynthEditor (ErraSynthAudioProcessor&);
    ~ErraSynthEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    //  The standalone's window, not the editor, but the editor is the first
    //  place that can see it: at construction there is no parent yet (see
    //  wantScale() - the first call happens while this has none), and a VST
    //  editor is a child of a host component, so nothing happens at all there.
    //  Here, because a parent can also arrive late or change.
    void parentHierarchyChanged() override;

    // The host's answer to "how big is a point here". Recorded rather than
    // acted on: the base class already turns it into the editor's transform,
    // and JUCE's own note in editorResized says not to touch that. What we keep
    // is the number itself, because "the interface looks soft in host X" is only
    // answerable once the summary can say whether X ever asked (see
    // osui::diagnostics::hostScaleAsked).
    void setScaleFactor (float) override;

    // Draws the whole editor at `s` times its layout, and remembers the choice.
    // Anything that is not a step of osui::kUiScales snaps to the nearest one.
    // Public because the bar's SIZE button calls into it, and because a probe
    // wants to drive it without going through a popup menu.
    void setUiScale (float s);

    //  Undo belongs to the plugin, not the host.
    //
    //  Measured twice before this existed: a knob moved on Serum 2's own GUI was
    //  never recorded in FL Studio's undo stack at all, and Ctrl+Z pressed inside
    //  the plugin window moved only the plugin's history - the host's stayed put.
    //  So the editor claims the shortcut. Claiming it even when the stack is
    //  empty is deliberate: letting it fall through would hand the host a
    //  Ctrl+Z the user aimed at the synth, and the host would undo something of
    //  its own - on a fresh instance, removing the synth from the rack.
    bool keyPressed (const juce::KeyPress& key) override;

    // Opens a page by the name on its tab. Two callers: a connection's menu,
    // which should not have to know which index the matrix happens to be, and
    // the control port's `page` command, which uses it to put a page in front of
    // a screenshot. Public for the second reason - the tab bar itself is the one
    // part of this editor that a click cannot be trusted to reach.
    void showPage (const juce::String& name);

    // The page currently in front, whatever it is. The tab bar's own accessor,
    // exposed so `page ... snapshot=<path>` can render "whatever the router just
    // brought forward" instead of naming one page and being wrong about the rest.
    juce::Component* currentPage() const { return tabs_.getCurrentContentComponent(); }

    // Which tab that is, and what the whole strip holds. `showPage` on a name
    // that does not exist moves nothing and says nothing, so a caller that only
    // believes its own request would photograph the page it was already on and
    // call it a pass.
    juce::String currentPageName() const;
    juce::StringArray pageNames() const;

    // dropping a preset anywhere on the window loads it
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray& files, int x, int y) override;
    void fileDragExit (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    // ---- the skin, reached without a mouse ------------------------------
    //
    // The control port's way in (ControlServer_Skin.cpp) and, through it, the AI
    // page's. Public here for the reason setUiScale is: the caller that needs it
    // is a port, and a port cannot click a swatch.
    //
    // One method rather than "write the table" plus "apply it" as two commands.
    // The designer's onChanged is that pair in that order, the launch flag is
    // that pair again, and a third caller assembling the two itself is how the
    // three would eventually disagree about which comes first - the same argument
    // that made ERRA_SYNTH_SKIN_EDIT call applySkinChange instead of repainting
    // its own way.
    //
    // Returns "" when every name landed, otherwise one line per name that did
    // not, spelled the way it was given: that spelling is the thing the caller
    // has to correct, and it is not recoverable from "unknown colour".
    juce::String applySkinColours (const juce::StringArray& names,
                                   const juce::Array<juce::Colour>& colours);

    // The shape half of the same skin, reached the same way.
    //
    // The split with ControlServer_Skin.cpp is the one applySkinColours already
    // has: the port owns the wire format and decides what a value means; this
    // owns the window - write the global style, carry the sections that inherit
    // each key, then applySkinChange.
    //
    // It returns how many keys landed rather than a refusal string, which is the
    // one difference from applySkinColours: a style value can be tried against a
    // copy of the struct without touching anything, so the port validates first
    // and can name the key and the reason itself. A number here is then the
    // check that the write matched the validation, not the error report.
    int applySkinStyle (const juce::Array<ostheme::StyleKey>& keys,
                        const juce::Array<juce::var>& values);

    // SAVE AS without the dialog: the same ostheme::writeFile the designer
    // calls, obeying the same two rules (a legal file name, and the stock name
    // refused rather than written - the loader answers that name from the table
    // and would never open the file). On success the window is *wearing* the
    // file, which is what the designer's save does too: settings.json names it
    // and the loader's own name moves with it, or REVERT and the SKIN menu would
    // still point at whatever was loaded before.
    //
    // Returns "" or the reason it could not be written.
    juce::String saveSkinAs (const juce::String& name, const juce::String& author,
                             const juce::String& description);

    // The SKIN menu's pick, callable from the port. The body is switchSkin,
    // unchanged - an agent's switch and a click are one path rather than two
    // renderers that have to be kept in agreement.
    juce::String selectSkin (const juce::String& name);

    // "The table changed somewhere else - put the window right." For a caller
    // that wrote ostheme::table() itself and now needs the same apply every
    // designer edit ends in. The control port's reset is the one user: it
    // restores the stock values wholesale, which is not a list of colours
    // applySkinColours could carry.
    void reapplySkin() { applySkinChange(); }

private:
    void timerCallback() override;
    void buildPages();

    // The one place the editor's size and the body's transform are set, so the
    // window and the picture of it cannot disagree. Called on construction and
    // on every change of uiScale_.
    void applyUiScale();

    // Records the sizes the DIAGNOSTICS line reports (ours, and the window's in
    // the host's pixels). Called from resized() and setScaleFactor(), the two
    // moments either can change.
    void noteWindowScaling();

    // The tab changed, and the bottom of the window depends on which one it is.
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    // False only for the AI page: nothing there can take a modulation drag.
    bool dockAppliesToCurrentPage() const;
    bool keyboardAppliesToCurrentPage() const;
    void chooseAndImport();
    void showStatus();
    void openReport();
    void closeReport();
    void openSettings();
    void closeSettings();

    //  The startup card: the logo, the update check and one fact, shown the first
    //  time an editor opens in this process. Once per *process* rather than per
    //  editor, because a host restoring six instances creates six editors and six
    //  copies of a welcome page is a splash that will not go away - see
    //  StartupCard.h. The preference that can suppress it is UiSettings
    //  "startupCard"; ERRA_SYNTH_SPLASH=1/0 forces either answer for a probe.
    void openStartupCard();
    void closeStartupCard();

    // The preset notes editor. Same overlay shape as SETTINGS, with its own
    // lifetime: it reads the loaded preset's comments through the engine and
    // writes them back on SAVE, so a note is the engine's state and both save
    // paths pick it up without knowing this component exists.
    void openNotes();
    void closeNotes();

    // The skin designer. Built with the editor and hidden, exactly like the
    // SETTINGS overlay - and for one more reason than that one has: a change made
    // in it is applied to this editor's body, so the thing that owns the tree
    // has to be the thing that opens the designer.
    void openSkinDesigner();
    void closeSkinDesigner();

    // "The skin table changed - put this window right." The one entry point for
    // that, so the designer's onChanged and the launch-flag path cannot drift
    // into two different definitions of "applied". The .cpp carries the measured
    // split between its two halves and the size of what it does *not* reach.
    void applySkinChange();
    void refreshWindowSkin();

    // Choosing a skin while the window is up: load the file, then the same
    // applySkinChange the designer's every edit goes through.
    //
    // Returns "" when the window is wearing it, or the reason it is not. The
    // reason is a value rather than an alert because this is also reachable
    // without a user (ERRA_SYNTH_SKIN_SWITCH), and a test that pops a modal
    // dialog is a test that hangs. Nothing here is a second renderer: the file
    // goes through the same applyByName a launch does, and the window is fixed
    // up by the same call the designer makes on every colour - which is what
    // makes "live" and "started on it" comparable at all.
    juce::String switchSkin (const juce::String& name);

    // ERRA_SYNTH_SKIN_EDIT, applied at the end of the constructor: the
    // machine-reachable form of "the designer changed a slot", which is what
    // makes the designer testable without a mouse (see the .cpp for the shape of
    // the flag). ERRA_SYNTH_SKIN is deliberately not here - which skin a launch
    // wears is decided in ErraSynthSkinBootstrap, before any widget exists.
    void applySkinOverridesFromEnvironment();

    // Vital's own wavetable editor over the whole editor, on one oscillator.
    // `oscIndex` is 0-based (getWavetableCreator's indexing). `mode` is
    // WavetableEditorOverlay::Mode, spelled as an int so this header does not
    // have to include a Vital header to name the enum; 1 is the real thing and
    // the value every caller wants. Opening when one is already open is a
    // no-op - the overlay belongs to one oscillator at a time.
    //
    // Since O-1d this is no longer what a double click opens: the gesture goes
    // to the page below. The overlay is kept because it is the only thing in
    // the tree that walks Vital's `open_gl_component.cpp` path, which is what
    // the fork patch changes - so `ERRA_SYNTH_WT_EDIT` still drives it and it
    // stays that patch's regression test. See WavetableEditorOverlay.h.
    void openWavetableEditor (int oscIndex, int mode = 1);
    void closeWavetableEditor();

    // The sampler's zone map (M2b). It used to fill the window like the two
    // wavetable editors, and to be one of three things only one of which could
    // be up at a time. It is now the SAMPLE page's own picture: the name
    // strip's dot flips the rectangle the waveform fills over to the table and
    // back, so nothing is ever "up" and the page it belongs to stays on screen
    // around it. See openZoneView.
    //
    // Flipped by that dot (SampleView::onZones), or forced on by
    // ERRA_SYNTH_ZONE_EDIT=1, which is what makes it screenshot-testable
    // without a click.
    void toggleZoneView();
    void openZoneView();
    void closeZoneView();

    // The mascot window is created and destroyed here and nowhere else; its own
    // close controls call back into these rather than deleting themselves.
    void toggleMascot();
    void closeMascot();

    // Our own wavetable editor (O-1d, WavetableEditorPage.h): the page a
    // double click opens. Read-only in this stage - it draws the table, the two
    // spectra, the component list and the frame grid, and writes back nothing
    // but the frame index. `oscIndex` is 0-based.
    void openWavetablePage (int oscIndex);
    void closeWavetablePage();
    void setDropHintVisible (bool on);

    // Installed on every page so a cell can offer "Show in matrix".
    void setShowInMatrixHandler (std::function<void()> fn);

    // ---- DragAndDropContainer ----
    void dragOperationStarted (const juce::DragAndDropTarget::SourceDetails&) override;
    void dragOperationEnded (const juce::DragAndDropTarget::SourceDetails&) override;

    ErraSynthAudioProcessor& proc_;
    ErraSynthLookAndFeel laf_;

    // Everything the user sees hangs off this, and this hangs off the editor.
    //
    // It exists for exactly one reason: the editor can be drawn larger than its
    // layout without the layout knowing. The body is always kWidth x kHeight -
    // the same numbers resized() has always laid out against - and scaling is a
    // transform on the body, so every setBounds in the tree, every metrics
    // constant and every getWidth() inside a page stays exactly what it was.
    // Only the pixels they land on move. The window itself is the scaled size
    // (see applyUiScale), which is the other half: a transform alone would draw
    // the picture bigger inside an unchanged window and leave a margin.
    //
    // Detail tips are editor children, so their text stays readable at small UI scales.
    juce::Component body_;

    // JUCE normally skips the delay when moving between tooltips. Gate the
    // text itself so a fast sweep always leaves the immediate value visible.
    class DetailTip final : public juce::TooltipWindow
    {
    public:
        DetailTip (juce::Component& host, ErraSynthLookAndFeel& style)
            : juce::TooltipWindow (&host, 0), owner (host), theme (style)
        {
            setOpaque (false);
            setInterceptsMouseClicks (false, false);
        }

        juce::String getTipFor (juce::Component& c) override
        {
            auto& desktop = juce::Desktop::getInstance();
            const auto pos = desktop.getMainMouseSource().getScreenPosition().roundToInt();
            auto* target = &c;
            if (auto* cell = c.findParentComponentOfClass<osui::KnobCell>())
                target = cell;
            const auto now = juce::Time::getMillisecondCounter();
            if (last != target || pos.getDistanceFrom (origin) > 4
                || juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown())
            {
                last = target;
                origin = pos;
                since = now;
                return {};
            }
            // JUCE polls at 123 ms and waits one more poll after the
            // text becomes non-empty. Account for that final poll here.
            if (now - since < 700 - 123) return {};
            auto text = juce::TooltipWindow::getTipFor (*target);
            if (text.isEmpty()) return {};
            auto bounds = owner.getLocalArea (target, target->getLocalBounds());
            if (bounds.getHeight() > 90 || bounds.getWidth() > 400) bounds = {};
            juce::Rectangle<int> avoid;
            if (auto* bubble = osui::findValueBubble (*target); bubble && bubble->isVisible())
                avoid = owner.getLocalArea (bubble, bubble->getLocalBounds());
            theme.setTipAnchor (bounds, avoid);
            return text;
        }

    private:
        juce::Component& owner;
        ErraSynthLookAndFeel& theme;
        juce::Component::SafePointer<juce::Component> last;
        juce::Point<int> origin;
        juce::uint32 since = 0;
    };

    DetailTip tooltips_ { *this, laf_ };
    osui::PresetBar bar_;
    // The source dock sits above the keyboard, outside the tabs: dragging a
    // source onto a control is the gesture the whole editor is arranged
    // around, so the things you drag have to stay reachable while the thing
    // you drag onto goes past on a page.
    osui::ModSourceDock dock_;
    juce::TabbedComponent tabs_ { juce::TabbedButtonBar::TabsAtTop };
    osui::PerformanceKeyboard keyboard_;
    std::vector<osui::ParamPage*> pages_;      // tab-owned, plus the SETTINGS overlay's page
    std::vector<osui::ModulePage*> modulePages_;   // owned by the tabs
    std::vector<osui::ModuleTrainPage*> trainPages_;   // owned by the tabs
    std::vector<osui::FxPedalsPage*> fxPedalPages_;    // owned by the tabs
    osui::ParamPage* samplePage_ = nullptr;        // owned by the tabs
    osui::AiPage* aiPage_ = nullptr;               // owned by the tabs
    osui::MatrixPage* matrixPage_ = nullptr;   // owned by the tabs
    osui::UserModulesPage* modulesPage_ = nullptr;   // owned by the tabs
    // The REC page, last in the strip because it is the one tab that is about
    // the synth's output rather than about its settings. It owns the SampleView
    // it edits takes with, and it is on the timer because a take can end without
    // anyone pressing anything - the limit does it.
    osui::RecordingPage* recPage_ = nullptr;   // owned by the tabs
    // The piano roll / step sequencer. Polled like the REC page rather than
    // served from pages_, because its playhead has to follow the transport -
    // which the audio thread moves - and not a click.
    osui::PianoRollPage* rollPage_ = nullptr;  // owned by the tabs
    // The preset browser. Polled on the timer for the one thing that can change
    // without a click in the editor - the loaded preset's name, which the top
    // bar, the AI and a project load can all move. It is not on the timer for
    // anything else on purpose: the scan it paints from is 750 ms, so it is paid
    // when the page is opened instead. See the banner in PresetBrowserPage.h.
    osui::PresetBrowserPage* presetsPage_ = nullptr;   // owned by the tabs
    // The TRANSCRIBE page. Nothing on it is polled yet: its content is a file the
    // user dropped and notes an engine produced, both of which arrive on a click.
    // It will be polled when the transcription moves to a pool and the page draws
    // its progress - the point of wiring it now is that the call site exists.
    osui::TranscribePage* transcribePage_ = nullptr;   // owned by the tabs
    // The mapping report is an overlay inside the editor's own bounds rather
    // than a window of its own - see the note in ImportReportPanel.h.
    std::unique_ptr<osui::ImportReportPanel> reportPanel_;
    // Same overlay shape, for the former VOICE and MIX tab contents.
    std::unique_ptr<osui::SettingsOverlay> settingsPanel_;
    // The startup card. Added last of the overlays, so it sits above them: it is
    // the first thing on screen, and nothing has been opened underneath it yet.
    std::unique_ptr<osui::StartupCard> startupCard_;
    std::unique_ptr<osui::NotesOverlay> notesPanel_;
    // The skin designer. Same overlay shape, reached from the SKIN menu; its
    // onChanged is the one caller of ostheme::refreshSkinTree, which is what
    // makes an edit visible without a restart (Theme.h).
    std::unique_ptr<osui::SkinDesigner> skinDesigner_;
    // Vital's own wavetable editor, over the whole editor and on one
    // oscillator at a time. Opened by double clicking an oscillator's picture
    // on the OSC page (ModuleTrainPage::setWavetableEditHandler), or forced
    // open by ERRA_SYNTH_WT_EDIT for the GL patch's regression test.
    // Forward-declared above, so it can be a unique_ptr here; its destructor is
    // therefore reached from the .cpp, where the type is complete.
    std::unique_ptr<osui::WavetableEditorOverlay> wtEditor_;
    // Same treatment, and the same forward declaration above. Only one of the
    // two can be up at a time: both fill the window, and the page is what the
    // double click opens now.
    std::unique_ptr<osui::WavetableEditorPage> wtPage_;
    // The zone map. No GL and no engine patch - it is our own component, drawn
    // against our own palette - so unlike wtEditor_ it needs no mode and no
    // fault trap. Same forward declaration trick as the two above: the type is
    // complete only in the .cpp, which is where the destructor is reached.
    //
    // It is no longer laid over the editor. It is a child of the SAMPLE page's
    // SampleView, inside the rectangle the waveform fills - so this pointer is
    // its owner and that view is its parent, which is what openZoneView sets up.
    std::unique_ptr<osui::SampleZoneOverlay> zoneOverlay_;

    // The SAMPLE page's picture - the rectangle the zone table is put inside.
    // Borrowed, not owned: the tabs own it (through the panel that hosts it) and
    // it dies with the editor, so the borrow is the same lifetime as this one.
    // Kept as a member so the dot's callback does not have to capture a raw
    // pointer in a lambda, which would be the same borrow with worse visibility.
    osui::SampleView* sampleView_ = nullptr;
    std::unique_ptr<juce::FileChooser> chooser_;
    // The one floating value readout, shared by every control that has one. One
    // and not one per cell: only one control can be under the pointer, so a
    // second bubble could never be asked for, and a cell that owned its own
    // would have to be given a rectangle it cannot be drawn in (see ValueBubble
    // for why it hangs off body_ rather than off the cell).
    //
    // Parented to body_ in the constructor with addChildComponent, so body_
    // does not own it and this is its only deletion path - the same arrangement
    // reportPanel_ and the rest of the overlays use. Being in that tree is also
    // what puts it on refreshSkinTree's walk, which is what makes a skin change
    // reach it.
    std::unique_ptr<osui::ValueBubble> valueBubble_;
    // The typed-value plate. Same arrangement: parented to body_ in the
    // constructor with addChildComponent, owned here, on the skin walk. One
    // instance for the editor because only one field can be open at a time and
    // a second would only ever be asked for by a bug.
    std::unique_ptr<osui::ValueEntry> valueEntry_;
    // A top-level window of its own, so it survives the editor ceasing to be
    // the front window - which is the whole point of it. Held by unique_ptr
    // because that is what makes "one deletion path" true instead of a rule
    // someone has to remember.
    std::unique_ptr<osui::MascotWindow> mascot_;
    bool draggingOver_ = false;

    // ERRA_SYNTH_SKIN_SWITCH, held until a later timer tick rather than applied
    // where it is read. The delay is not politeness: a switch performed during
    // construction is applied before the first paint and before the host has set
    // a size, so anything that caches a colour in resized() or while drawing its
    // first frame would be cached *after* the switch and would look clean. Two
    // ticks means the window has been laid out and drawn, which is the state a
    // user changes a skin from. See switchSkin.
    juce::String pendingSkinSwitch_;
    int switchSkinCountdown_ = 0;
    // ERRA_SYNTH_SKIN_PROBE: how many ticks to wait before naming the components
    // under a point, so the answer is read after the switch's repaint and not
    // before it. See dumpSkinProbe.
    int skinProbeCountdown_ = 0;
    // One of osui::kUiScales. The window is kWidth / kHeight times this, and it
    // is read from the settings file before the first setSize so the editor is
    // never briefly the wrong size on a launch.
    float uiScale_ = 1.0f;
    // ERRA_SYNTH_REPORT=1 shows the report as soon as an import has written one.
    // It exists because the report is opened by clicking a button, and a
    // button cannot be clicked from a test: PostMessage does not reach JUCE
    // components, which is the same reason ERRA_SYNTH_TAB is a launch flag.
    bool autoReport_ = false;
    juce::String lastReportStamp_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ErraSynthEditor)
};
