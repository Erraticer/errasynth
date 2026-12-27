#include "ErraSynthEditor.h"
#if JUCE_MAC
#include "../MacContentPaths.h"
#endif
#if JUCE_WINDOWS || JUCE_MAC
#include "AgentPanel.h"
#endif
#include "../ErraTrace.h"           // which teardown step froze the host
#include "../WavetableFileFormat.h" // errawt::pickerPattern - what the browser counts
#include <cmath>
#include "AiPage.h"
#include "Diagnostics.h"            // the SETTINGS page's log/trace export
#include "FxPedals.h"
#include "ImportReport.h"
#include "ModDrag.h"                // osui::moddrag::trace - the drag trail, and the mascot's
#include "ControlCells.h"           // osui::QuantizeCell - the probe's snap keyboard
#include "ControlWidgets.h"         // osui::ControlChoice - the probe's dropdowns
#include "Menu.h"                   // osui::menu: one way to open a popup
#include "RecordingPage.h"          // the REC tab: the synth's own output, captured and edited
#include "PianoRollPage.h"          // the ROLL tab: the step grid that plays the pattern
#include "Shapes.h"                 // osui::shapes: a corner is a job, not a number
#include "PresetBrowserPage.h"      // the PRESETS tab: the library every other tab loads from
#include "TranscribePage.h"          // the TRANSCRIBE tab: a recording in, notes out
#include "UserModulesPage.h"
#include "WavetableEditorOverlay.h"   // ERRA_SYNTH_WT_EDIT=1, see its banner
#include "WavetableEditorPage.h"      // O-1d: the page a double click opens
#include "SampleZoneOverlay.h"        // M2b: the sampler's zone map, our own component
#include "../PresetAssets.h"          // M3: when a preset becomes two things on disk
#include "../StandaloneChrome.h"      // the standalone window's bar - not the editor's
#include "synth_constants.h"          // vital::kMaxModulationConnections

//  The one place the mascot window needs Win32 directly: it uploads its own
//  pixels (see MascotBody::blitToWindow). The header keeps those members as
//  void* so this stays local to this file - every other translation unit that
//  includes it would otherwise inherit these macros.
//
//  Lean and NOMINMAX so windows.h brings GDI without winsock, OLE or the min/max
//  macros. It goes after the project's own headers for the same reason: nothing
//  that was already parsed can be rewritten by what it defines.
#if JUCE_WINDOWS
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

// ============================================================================
//  PresetBar
// ============================================================================
namespace osui
{
    // ========================================================================
    //  How large the window is allowed to be
    // ========================================================================
    namespace
    {
        //  The largest step whose window still fits on the display a component
        //  is on.
        //
        //  A window taller than the work area is not a window with a small
        //  problem. There is no scroll bar and no warning: the bottom of the
        //  layout is simply off the screen, and the panel that would explain it
        //  is one of the things down there. The standalone has nobody to catch
        //  it - StandaloneFilterWindow constrains its bounds once, at
        //  construction, and an editor that later asks for 2122x1430 gets it -
        //  and a host is free not to catch it either. So the request itself is
        //  clamped here, where both formats pass through.
        //
        //  `want` is returned unchanged when there is no display to measure
        //  against, which is the only honest answer when the question cannot be
        //  asked.
        float uiScaleThatFits (const juce::Component& c, float want)
        {
            const auto& displays = juce::Desktop::getInstance().getDisplays();

            //  The component's own rectangle picks the display, so a second
            //  monitor with a different resolution is measured as itself rather
            //  than as the primary one. Before the window is on screen there is
            //  no rectangle, and the primary display is the only answer there is.
            const auto* display = displays.getDisplayForRect (c.getScreenBounds());

            if (display == nullptr)
                display = displays.getPrimaryDisplay();

            if (display == nullptr)
                return want;

            //  The standalone's title bar is not part of the work area, and not
            //  ours to draw - but it sits above the layout, so asking for the
            //  full height puts it on top of the last row. Zero in a plugin,
            //  where the host owns the frame.
            //
            //  Walked up to rather than asked of the plugin holder, because the
            //  first call happens while the editor is still being constructed
            //  and has no parent to walk to; the fallback answers that one case
            //  with the bar the standalone is about to put above us. The
            //  application-instance test is the runtime one - the compile-time
            //  macro is true in every format here, since the processor is built
            //  once for all three.
            int titleBar = 0;

            if (auto* top = c.findParentComponentOfClass<juce::DocumentWindow>())
                titleBar = top->getTitleBarHeight();
            else if (juce::JUCEApplicationBase::getInstance() != nullptr)
                titleBar = 28;

            const auto area = display->userArea;

            const float fit = juce::jmin ((float) area.getWidth()  / (float) metrics::kWidth,
                                          (float) (area.getHeight() - titleBar) / (float) metrics::kHeight);

            //  Never below the smallest step: a display too small even for that
            //  still gets a window, because a window smaller than the layout has
            //  a defined (if cramped) meaning and a scale of 0.4 does not.
            return juce::jmax (kUiScales.front(), juce::jmin (want, fit));
        }
    }

    // ========================================================================
    //  The mascot
    // ========================================================================
    namespace
    {
        constexpr int kCloseBox   = 16;     // the x, top-right, hover only
        constexpr int kBpmStrip   = 16;     // the readout along the bottom
        // Item ids in the mascot's right-click menu. 1 and 2 are the two commands
        // this menu shipped with; the character list starts well clear of them
        // because its ids are an index plus this base.
        constexpr int kCharacterItemBase = 100;
        // The size list gets its own base rather than a slice of the character
        // one: kCharacterItemBase + i for i up to the number of packs on disk
        // would eventually walk into a second base placed right after it, and
        // the click would land on the wrong submenu.  10000 rather than 200 so
        // that takes ten thousand character folders, not a hundred; the callback
        // bounds both ranges as well, because "nobody has a hundred characters"
        // is the kind of assumption that turns into a resize when somebody does.
        constexpr int kSizeItemBase      = 10000;
        //  The meter tick. Below 100 so it cannot collide with either list, and
        //  clear of 1 ("Put it back") and 2 ("Hide the mascot").
        constexpr int kMeterItem         = 3;
        //  The tempo tick, for the same reason and by the same rule.
        constexpr int kTempoItem         = 4;
        constexpr int kOpenMascotsItem   = 5;

        //  The window's geometry, in the terms the format is defined in
        //  (docs/MASCOT_FORMAT.md 6.1):
        //
        //      120 = 6 x 2 + 108              (width, nothing switched on)
        //      120 = 6 x 2 + 88 + 20          (height, nothing switched on:
        //                                      padding, canvas, reflection -
        //                                      square, the shape it had before
        //                                      anything was hung beside it)
        //      142 = 120 + 4 + 18             (the level meter)
        //      136 = 120 + 16                 (the tempo strip)
        //
        //  Which is why scaling the window is *not* 120 * factor: the padding
        //  and the bands scale with it. Only multiplying 120 leaves the canvas
        //  short of the edges at 2.0 and cropped at 1.25 - the two failure modes
        //  the whole setting is judged by.
        //
        //  The window grew to the right when the level meter arrived, and that
        //  is the whole reason it is a column rather than the pair of graphs it
        //  replaced: those were bands under the character, so showing them added
        //  76px of height at 1.0 and 171 at 1.5, and this adds 22 of width and
        //  nothing else. `width` and `height` are two numbers for that reason and
        //  every place that used to pass one size passes both.
        constexpr int kMascotPad      = 6;
        constexpr int kMascotCanvasW  = 108;
        constexpr int kMascotCanvasH  = 88;
        //  The meter column and the air between it and the character. 18 wide is
        //  one ladder: at 14 the segments are hairlines that alias, and at 22 the
        //  column starts competing with the character for the eye.
        constexpr int kMascotMeterW   = 18;
        constexpr int kMascotMeterGap = 4;
        //  The band under the character that holds its reflection.
        //
        //  It was 30, a third of the canvas, and the window looked a third too
        //  tall: the fade is alpha 0.34*(1-t)^2.2, which is under one part in
        //  twenty - below what the eye resolves - from t = 0.58 on. Measured on
        //  the screen at 1.5x, the mirror stopped 57 px above the bottom of a
        //  45 px band, and that 57 px of nothing was what made the character look
        //  like it was floating in a tall window rather than sitting on a
        //  desktop. So the band is now the part of the fade that is visible: 20,
        //  the same 30 px at 1.5x that the mirror actually occupied.
        //
        //  It is a band of its own rather than part of the canvas because the
        //  stage centres the frame inside itself - a reflection drawn at the
        //  stage's edge would hang below the feet by however much that centring
        //  left spare.
        constexpr int kMascotReflectH = 20;

        struct MascotMetrics
        {
            int pad, strip, canvasW, canvasH;
            int reflect,  // the band under the character that holds its mirror
                meter,    // the level column, to the right of the character
                gap,      // the air between the two
                width, height;
        };

        MascotMetrics mascotMetrics (float scale, bool withMeter, bool withTempo)
        {
            MascotMetrics m { };
            m.pad     = juce::roundToInt ((float) kMascotPad      * scale);
            m.strip   = withTempo ? juce::roundToInt ((float) kBpmStrip   * scale) : 0;
            m.canvasW = juce::roundToInt ((float) kMascotCanvasW  * scale);
            m.canvasH = juce::roundToInt ((float) kMascotCanvasH  * scale);
            m.meter   = withMeter ? juce::roundToInt ((float) kMascotMeterW  * scale) : 0;
            m.gap     = withMeter ? juce::roundToInt ((float) kMascotMeterGap * scale) : 0;
            m.reflect = juce::roundToInt ((float) kMascotReflectH * scale);

            //  Width is the authority for the window size when the meter is on,
            //  and height always: the meter is a column, so it is the one thing
            //  here that moves the horizontal number. At every step in
            //  kMascotScales the canvas still lands exactly on the padding, so
            //  nothing is letterboxed whichever way the window is measured.
            //
            //  Nothing here grows the window downwards on its own any more. The
            //  two bands that used to are gone, and what is left under the
            //  character is the reflection - which is the picture of the character
            //  and not a panel about it. The ordinary window - both switches off,
            //  which is how it ships - is the character and its mirror: 120 wide,
            //  the square shape the window had before anything was hung on it.
            //  The meter adds a column, the tempo strip adds a band, and neither
            //  is there until asked for.
            m.width  = m.pad * 2 + m.canvasW + m.gap + m.meter;
            m.height = m.pad * 2 + m.canvasH + m.reflect + m.strip;
            return m;
        }

        // Where a window with no remembered place goes: inside the bottom-right
        // of the primary display, clear of the taskbar and inset from the corner
        // so it does not look glued to the edge of the screen.
        juce::Rectangle<int> defaultMascotBounds (int width, int height)
        {
            const auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const auto area = primary != nullptr ? primary->userArea
                                                 : juce::Rectangle<int> (0, 0, 1280, 720);
            return { area.getRight() - width - 32, area.getBottom() - height - 48,
                     width, height };
        }

        //  What the Character menu offers: Default first, then every pack on
        //  disk, alphabetically.
        //
        //  The menu is a view of Mascots\, not a curated list.  A folder with a
        //  manifest in it is a character, and one dropped in while the plugin is
        //  running shows up the next time the menu opens - which is the whole
        //  point of the format (docs/MASCOT_FORMAT.md).  Nothing here is
        //  allow-listed, so a pack the user drew is offered beside the ones this
        //  install seeded, and nothing has to be rebuilt to add one.
        //
        //  Default is listed even with no folder of its own, because it always
        //  applies as the built-in vector drawing.
        juce::StringArray mascotCharacterNames()
        {
            auto names = osui::mascot::packNames (ErraSynthAudioProcessor::erraSynthMascotsDir());

            //  A folder with no mascot.json is not a character, it is a
            //  directory someone made in the wrong place.  Unknown to the format,
            //  so it stays out of the menu instead of becoming an entry that
            //  draws the built-in picture under a name that promises something.
            const auto dir = ErraSynthAudioProcessor::erraSynthMascotsDir();

            for (int i = names.size(); --i >= 0;)
                if (! names[i].equalsIgnoreCase (osui::mascot::kDefaultPackName)
                    && ! dir.getChildFile (names[i]).getChildFile ("mascot.json").existsAsFile())
                    names.remove (i);

            return names;
        }
    }

    MascotBody::MascotBody (ErraSynthAudioProcessor& proc)
        : proc_ (proc),
          meter_ (osui::kAccentVoice)
    {
        // Nothing in this window ever wants the keyboard: a plugin window that
        // takes focus while someone is playing a MIDI keyboard swallows the
        // notes they are playing, and this one is up the entire time.
        setWantsKeyboardFocus (false);

        //  The level meter, in the column to the right of the character.
        //
        //  It replaces the scope and the spectrogram that used to sit under it,
        //  and the reason is the shape of the window rather than the quality of
        //  the pictures: those were two 36px bands, so having them cost 76px of
        //  height at 1.0 and 171 at 1.5, and this costs 22px of width. On a
        //  desktop the height is what turns a character into a widget.
        //
        //  Pointers into the engine's own history, not copies of it - see
        //  setMemory. The engine fills it on every block whether or not anything
        //  is looking (SynthBase::updateMemoryOutput), so this only has to ask.
        meter_.setMemory (proc.engine().getAudioMemory());
        addAndMakeVisible (meter_);
        meter_.setVisible (osui::UiSettings::get().mascotMeter());

        const auto saved = UiSettings::get().mascotName();
        savedCharacterError_ = loadCharacter (saved);
        if (savedCharacterError_.isNotEmpty() && saved != osui::mascot::kDefaultPackName)
            loadCharacter (osui::mascot::kDefaultPackName);

        startTimerHz (30);

        // ERRA_SYNTH_MASCOT_SNAP=<file.png> writes this window out as a PNG.
        // Deferred, and through a SafePointer, because this runs inside the
        // window's construction: the body has no parent yet, and a snapshot then
        // is a picture of a zero-sized component. Same shape as the SETTINGS
        // overlay's flag.
        if (const char* snap = std::getenv ("ERRA_SYNTH_MASCOT_SNAP"))
        {
            const juce::String path (snap);

            //  How long to wait, in ms. 1200 is enough for a silent window; a
            //  test that wants the two pictures with sound in them has to press
            //  a note through the control port first, which cannot happen until
            //  the port is listening - so the wait is a knob.
            int delayMs = 1200;

            if (const char* ms = std::getenv ("ERRA_SYNTH_MASCOT_SNAP_MS"))
                delayMs = juce::jlimit (100, 120000, juce::String (ms).getIntValue());

            juce::Timer::callAfterDelay (delayMs, [safe = juce::Component::SafePointer<MascotBody> (this),
                                                  path]
            {
                if (safe == nullptr)
                    return;

                const auto image = safe->createComponentSnapshot (safe->getLocalBounds(), true, 1.0f);
                const juce::File file { path };
                file.getParentDirectory().createDirectory();
                file.deleteFile();

                if (juce::FileOutputStream stream { file }; stream.openedOk())
                {
                    juce::PNGImageFormat png;
                    png.writeImageToStream (image, stream);
                }
            });
        }
    }

    MascotBody::~MascotBody()
    {
        stopTimer();

       #if JUCE_WINDOWS
        //  The DC, the DIB and its pixels outlive the window by nothing: they are
        //  ours, not the peer's, so nothing else is going to free them.
        if (blitBitmap_ != nullptr)
            DeleteObject ((HBITMAP) blitBitmap_);

        if (blitDc_ != nullptr)
            DeleteDC ((HDC) blitDc_);
       #endif
    }

    //  The meter, in the column to the right of the character and above the
    //  readout. Its arithmetic is the same as paint()'s, which is the point: paint
    //  carves the same bands off the stage, so the meter can never be laid out
    //  where the character is being drawn.
    void MascotBody::resized()
    {
        const auto m = mascotMetrics (scale_, UiSettings::get().mascotMeter(),
                                      UiSettings::get().mascotTempo());

        auto stage = getLocalBounds().reduced (m.pad, m.pad);
        stage.removeFromBottom (m.strip);                     // the BPM readout

        //  The meter column first, from the right, so what is left of the stage is
        //  exactly the character's canvas - 108 wide, the width every frame in
        //  every pack was drawn against and the box paintPack centres them in.
        auto meter = stage.removeFromRight (m.meter);

        if (m.meter > 0)
            stage.removeFromRight (m.gap);

        stage.removeFromBottom (m.reflect);                   // the mirror

        //  Switched off rather than merely zero-sized: a component that believes
        //  it is on screen still runs its own paint.
        const bool show = ! meter.isEmpty();
        meter_.setVisible (show);

        //  Inset vertically, not horizontally: the column should stand next to the
        //  character rather than run from the top of the window to the bottom of
        //  it, and the air above and below is what makes it a capsule instead of a
        //  pillar.
        const int air = juce::roundToInt (4.0f * scale_);
        meter_.setBounds (meter.reduced (0, air));
    }

    juce::Rectangle<int> MascotBody::closeButtonArea() const
    {
        //  Scaled with the window, because the pointer has to be able to find it:
        //  at 2.0 a 16 px box in a 240 px window reads as a speck, and the hit
        //  area is derived from this same function so the two cannot drift.
        const int box   = juce::roundToInt ((float) kCloseBox * scale_);
        const int inset = juce::roundToInt (5.0f * scale_);
        return { getWidth() - box - inset, inset, box, box };
    }

    juce::String MascotBody::loadCharacter (const juce::String& name)
    {
        const auto folder = ErraSynthAudioProcessor::erraSynthMascotsDir().getChildFile (name);
        osui::mascot::Pack candidate;

        if ((name != osui::mascot::kDefaultPackName || folder.exists())
            && ! osui::mascot::loadPack (folder, candidate))
            return candidate.error;

        pack_ = std::move (candidate);
        characterName_ = name;
        feetFrame_ = nullptr;
        reflFrame_ = nullptr;
        refl_ = {};
        return {};
    }

    void MascotBody::selectCharacter (const juce::String& name)
    {
        if (const auto error = loadCharacter (name); error.isNotEmpty())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                    "Cannot load " + name,
                                                    error + "\n\nStill showing " + characterName_ + ".",
                                                    "OK", this);
            return;
        }

        savedCharacterError_.clear();
        UiSettings::get().setMascotName (name);
        repaint();
    }

    void MascotBody::openCharactersFolder()
    {
        const auto folder = ErraSynthAudioProcessor::erraSynthMascotsDir();
        const auto result = folder.createDirectory();
        if (result.wasOk() && folder.startAsProcess())
            return;

        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                "Cannot open Mascots folder",
                                                folder.getFullPathName() + "\n" + result.getErrorMessage(),
                                                "OK", this);
    }

    void MascotBody::timerCallback()
    {
        // The host's song position in quarter notes. A stopped host keeps
        // reporting the same number, so "did this number move since the last
        // tick" is the playing test - and the only one that works whether or not
        // the host bothers to expose a flag saying so.
        const double ppq = proc_.uiPpq();

        if (std::abs (ppq - lastPpq_) > 1.0e-9)
        {
            moving_ = true;
            lastPpq_ = ppq;
            // fmod of the host's own position, not a counter incremented here.
            // A counter drifts away from the music within a bar and no amount
            // of tuning brings it back, because the host is the one keeping
            // time and the host is what moves.
            beatPhase_ = ppq - std::floor (ppq);
        }
        else
        {
            moving_ = false;
            // Free-running while stopped, and deliberately not tied to the bpm:
            // with the transport stopped there is no beat to be on, and a breath
            // locked to a stopped clock would read as broken rather than idle.
            // The period comes from the pack (2.6 s when it does not say, or
            // when there is no pack) - it is a property of the animation, not of
            // this window.
            idlePhase_ = std::fmod (idlePhase_ + 1.0 / 30.0 / pack_.idleLoopSeconds(), 1.0);
        }

        // A screenshot can only say where the character is. It cannot say which
        // beat that was or whether the host had anything to do with it - and
        // "it moved" and "it moved to the host's beat" are different claims.
        // So the mascot writes down the beat it believes it is on, and the
        // number that beat was read from. One line every half second, and one
        // immediately whenever the state flips, because "it stopped following
        // the host" is the event worth having and a fixed cadence would date it
        // only to the nearest half second.
        if (moving_ != lastMoving_ || beatTicks_++ % 15 == 0)
            osui::moddrag::trace ("mascot beat ppq " + juce::String (ppq, 4)
                                  + "  phase " + juce::String (beatPhase_, 3)
                                  + "  moving " + juce::String (moving_ ? 1 : 0)
                                  + "  bpm " + juce::String (proc_.uiBpm(), 2)
                                  // A timestamp, because the alternative is
                                  // deriving the rate from the tick cadence -
                                  // and a JUCE timer is not a clock, so that
                                  // derivation was off by ~5% and looked like
                                  // the tempo was wrong when it was not.
                                  + "  ms " + juce::String (juce::Time::getMillisecondCounterHiRes(), 1));

        lastMoving_ = moving_;

        //  The meter. It reads the engine's own history, so all it needs is the
        //  ask - and it advances its own write-head even while hidden, so a window
        //  that comes back does not jump to a level from a minute ago.
        meter_.update();

        //  The tick is what moves the character and the upload is what makes it
        //  visible - not a repaint, which would only ask the peer to draw into a
        //  DIB a frame cannot survive (see paint / blitToWindow). With both
        //  pictures off nothing else is painting this window, so this is the only
        //  thing keeping it on screen.
        blitToWindow();
    }

    //  The window's paint is a hand-off, not a drawing.
    //
    //  This window is per-pixel transparent, and in this JUCE a bitmap drawn
    //  into the DIB that the peer hands to UpdateLayeredWindow never reaches the
    //  screen - shapes, text and gradients arrive, a character frame does not,
    //  which was measured one primitive at a time (fillRect / fillEllipse /
    //  setGradientFill / drawText all land; drawImage and drawImageAt, from any
    //  source and at any quality, do not). So the pixels are uploaded by
    //  blitToWindow instead, out of an image of our own, and what JUCE uploads
    //  here is an empty window.
    //
    //  It still has to be *asked* to finish first: the peer uploads its own DIB
    //  after paint() returns, so blitting from inside paint() would be undone.
    //  requestBlit defers ours to the next message, which is after that upload
    //  and still inside the same frame - see the ordering note there.
    void MascotBody::paint (juce::Graphics& g)
    {
       #if JUCE_WINDOWS
        //  Not empty after all, when there is something to repeat: the last
        //  frame we uploaded is drawn into the peer's own image, so a repaint
        //  that comes from outside this window - the OS invalidating it on an
        //  occlusion or activation change, a popup closing over it - uploads
        //  the character instead of a hole. The window is only ever blank for
        //  as long as the peer's upload and our next blit are apart, and this
        //  takes that gap to zero for every repaint we did not ask for.
        //
        //  Whether the bitmap survives this particular upload is the one thing
        //  this file measured and could not make work (see the note above), so
        //  this is a stand-in, not the mechanism: the pixels still travel by
        //  blitToWindow, and what is drawn here is a frame that is already one
        //  tick old at worst.
        if (blitImage_.isValid() && blitW_ > 0 && blitH_ > 0)
            g.drawImage (blitImage_, getLocalBounds().toFloat());

        requestBlit();
       #else
        //  Everywhere else the peer's own painting is the whole story, so draw.
        paintContent (g);
       #endif
    }

    void MascotBody::requestBlit()
    {
        if (blitQueued_)
            return;

        blitQueued_ = true;

        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MascotBody> (this)]
        {
            if (safe == nullptr)
                return;

            safe->blitQueued_ = false;
            safe->blitToWindow();
        });
    }

    //  Our own UpdateLayeredWindow, from our own image.
    //
    //  The image is a software one on purpose: drawing a bitmap into it is the
    //  one thing that provably works here, and it is also the only image type
    //  that survives being handed to UpdateLayeredWindow as a plain DIB.
    //
    //  The physical size is taken from the window, not from the scale factor:
    //  the two round differently by a pixel, and a DIB one pixel short of the
    //  window leaves a smear down one edge.
    void MascotBody::blitToWindow()
    {
       #if JUCE_WINDOWS
        auto* top = getTopLevelComponent();

        if (top == nullptr || getWidth() <= 0 || getHeight() <= 0)
            return;

        auto* peer = top->getPeer();

        if (peer == nullptr)
            return;

        auto* hwnd = static_cast<HWND> (peer->getNativeHandle());

        if (hwnd == nullptr)
            return;

        RECT windowRect { };

        if (GetWindowRect (hwnd, &windowRect) == FALSE)
            return;

        const int w = (int) (windowRect.right - windowRect.left);
        const int h = (int) (windowRect.bottom - windowRect.top);

        if (w <= 0 || h <= 0)
            return;

        const float scale = (float) w / (float) juce::jmax (1, top->getWidth());

        //  Hover, read from the cursor rather than from mouse events.
        //
        //  This window is transparent wherever the character is not, and a
        //  layered window is hit-tested per pixel, so the pointer crossing the
        //  empty space around the character is not a mouse event at all. The two
        //  things hover draws both live outside the character - the tempo chip
        //  under it, the x in the corner of the window - so asking the window
        //  whether it is hovered can only ever answer "not yet": the controls
        //  appear for a pointer that is already on the character, which is not
        //  where they are, and the x can never be clicked because its own corner
        //  is empty until it is drawn.
        //
        //  The cursor is a fact regardless, and reading it here keeps the whole
        //  question in one coordinate system: the window rect and GetCursorPos
        //  are both in physical pixels, and `scale` is already the conversion
        //  this function needs for the upload itself.
        {
            POINT cursor { };

            if (GetCursorPos (&cursor))
            {
                const auto local = juce::Point<float> ((float) (cursor.x - windowRect.left) / scale,
                                                       (float) (cursor.y - windowRect.top) / scale);

                //  Expanded by one: the body sits inside the window by a border
                //  the window rect does not know about, and one pixel is nothing
                //  next to a 24 px box.
                const bool wasHover = hover_;
                const bool wasHot   = closeHot_;

                hover_    = getLocalBounds().toFloat().expanded (1.0f).contains (local);
                closeHot_ = hover_ && closeButtonArea().toFloat().contains (local);

                if (hover_ != wasHover || closeHot_ != wasHot)
                    osui::moddrag::trace ("mascot hover " + juce::String (hover_ ? 1 : 0)
                                          + " hot " + juce::String (closeHot_ ? 1 : 0)
                                          + " local " + juce::String (local.x, 1) + " "
                                          + juce::String (local.y, 1));
            }
        }

        if (blitW_ != w || blitH_ != h)
        {
            blitW_ = w;
            blitH_ = h;

            blitImage_ = juce::SoftwareImageType().convert (
                             juce::Image (juce::Image::ARGB, w, h, true));

            if (blitBitmap_ != nullptr)
            {
                DeleteObject ((HBITMAP) blitBitmap_);
                blitBitmap_ = nullptr;
                blitBits_   = nullptr;
            }

            if (blitDc_ == nullptr)
            {
                auto* screenDc = GetDC (nullptr);
                blitDc_ = CreateCompatibleDC (screenDc);
                ReleaseDC (nullptr, screenDc);
            }

            if (blitDc_ != nullptr)
            {
                BITMAPINFO info { };
                info.bmiHeader.biSize        = sizeof (BITMAPINFOHEADER);
                info.bmiHeader.biWidth       = w;
                info.bmiHeader.biHeight      = -h;  // top-down: row 0 of the image is the top one
                info.bmiHeader.biPlanes      = 1;
                info.bmiHeader.biBitCount    = 32;
                info.bmiHeader.biCompression = BI_RGB;

                blitBitmap_ = CreateDIBSection ((HDC) blitDc_, &info, DIB_RGB_COLORS,
                                                &blitBits_, nullptr, 0);
            }
        }

        if (blitBitmap_ == nullptr || blitBits_ == nullptr || ! blitImage_.isValid())
            return;

        {
            blitImage_.clear (blitImage_.getBounds());

            juce::Graphics g (blitImage_);
            g.addTransform (juce::AffineTransform::scale (scale));

            paintContent (g);

            //  The two pictures are child components and JUCE would paint them
            //  into its own DIB - which, being the half that does work, would
            //  then be followed by an empty upload of ours and they would
            //  disappear. They are painted here instead, into the same image as
            //  the character, so there is one picture and one upload.
            for (auto* child : getChildren())
            {
                if (child == nullptr || ! child->isVisible())
                    continue;

                g.saveState();
                g.setOrigin (child->getPosition());
                g.reduceClipRegion (child->getLocalBounds());

                //  No backdrop here: the pane they sit on is part of paintContent
                //  (MascotBody::drawGlassPane), so the blit, the peer and the
                //  snapshot all get the same surface instead of three surfaces
                //  that are only nearly alike.
                child->paint (g);
                g.restoreState();
            }
        }

        {
            //  Premultiplied BGRA in, premultiplied BGRA out: a row copy is the
            //  whole conversion, which is why this is cheaper than any API that
            //  would do it properly.
            const juce::Image::BitmapData src (blitImage_, juce::Image::BitmapData::readOnly);
            const size_t rowBytes = (size_t) w * 4;

            for (int y = 0; y < h; ++y)
                std::memcpy ((juce::uint8*) blitBits_ + (size_t) y * rowBytes,
                             src.getLinePointer (y), rowBytes);
        }

        auto* memDc = (HDC) blitDc_;
        const HGDIOBJ oldBitmap = SelectObject (memDc, (HBITMAP) blitBitmap_);

        POINT destination { (LONG) windowRect.left, (LONG) windowRect.top };
        POINT source { 0, 0 };
        SIZE  size { (LONG) w, (LONG) h };
        BLENDFUNCTION blend { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };

        UpdateLayeredWindow (hwnd, nullptr, &destination, &size, memDc, &source, 0, &blend, ULW_ALPHA);

        SelectObject (memDc, oldBitmap);
       #endif
    }

    void MascotBody::paintContent (juce::Graphics& g)
    {
        const auto m = mascotMetrics (scale_, UiSettings::get().mascotMeter(),
                                      UiSettings::get().mascotTempo());

        auto stage = getLocalBounds().reduced (m.pad, m.pad);
        auto readout = stage.removeFromBottom (m.strip);
        //  The meter owns the right of the band and paints itself, so the
        //  character is confined to what is left. Without this the character would
        //  be centred in a stage that still included the meter's column - and a
        //  frame centred in a wider box than the one it is looked at in sits right
        //  of where it should be, into the meter.
        if (m.meter > 0)
            stage.removeFromRight (m.meter + m.gap);

        auto reflect = stage.removeFromBottom (m.reflect);

        // The character: the user's frames when there is a pack, and the
        // built-in drawing when there is not.  Since the shipped character is
        // seeded as a pack on first run, the vector branch is the one that runs
        // when a pack is missing, unreadable, or the whole Mascots folder has
        // been emptied - which is why it is kept rather than deleted: a window
        // with nothing in it reads as a crash, and this reads as the character
        // the plugin shipped with.
        if (pack_.isValid())
            paintPack (g, stage, reflect);
        else
            paintVector (g, stage, reflect);

        //  The glass the meter sits on, drawn here rather than in the child loop
        //  because this is the one path every renderer goes through: the blit, the
        //  non-Windows peer, and the PNG snapshot. Drawn *before* the child paints,
        //  which is automatic on the peer path and is what the blit's own child
        //  loop does by hand.
        if (meter_.isVisible())
            drawGlassPane (g, meter_.getBounds().toFloat());

        // The readout, when it is switched on. It is here because "the synth can
        // read the host's tempo" is otherwise a claim rather than an observation
        // - this makes it a number you can watch move when you drag the tempo in
        // the host.
        //
        //  On hover, like the x. There is no colour that survives both a light
        //  and a dark wallpaper, so a permanent readout would either need a chip
        //  that turns the corner of the character into a UI panel - which is
        //  what this window just stopped being - or be unreadable half the time.
        //  Both are hover-only for the same reason: a bare character with a
        //  caption under it is a card again, and the card is what was removed.
        //
        //  And off by default (UiSettings::mascotTempo). Everything this window
        //  says should be the character; a number that appears when the pointer
        //  happens to be over it, in a band that is reserved for it whether it is
        //  there or not, is a piece of UI that moved onto a desktop and brought
        //  its margins with it. Those who want the number can have it - the
        //  window then grows a strip for it - and everyone else gets a character
        //  with nothing under it.
        if (hover_ && osui::UiSettings::get().mascotTempo())
        {
            const double bpm = proc_.uiBpm();
            const auto   text = bpm > 0.0 ? juce::String (bpm, 1) + " BPM" : juce::String ("no host");
            g.setFont (osui::labelFont (9.5f * scale_));

            //  Measured off the screenshot this replaces: at 1.5x the pill was
            //  84x24 for a 68 px word - 8 px of air on each side of a capsule
            //  nearly three times the height of its text, and the widest thing in
            //  the window after the character. Smaller type, half the air.
            const auto  font  = g.getCurrentFont();
            const float padX  = 4.5f * scale_;
            const float chipH = juce::jmax (12.0f * scale_, font.getHeight() * 1.05f);
            const float chipW = font.getStringWidthFloat (text) + padX * 2.0f;
            const auto  chip  = juce::Rectangle<float> (chipW, chipH)
                                    .withCentre (readout.toFloat().getCentre());

            //  Smoked glass rather than a light pill, and the smoke is the point:
            //  a light pill has to pick one text colour that reads on both a white
            //  and a black wallpaper, and there is none - the grey-on-grey it had
            //  was the compromise. A dark pane makes its own background, so the
            //  text can be white and the number readable on anything, and the
            //  depth comes from what a pane has: an edge, a shadow under it, and
            //  the light caught just inside that edge.
            juce::DropShadow (juce::Colours::black.withAlpha (0.38f),
                              juce::roundToInt (5.0f * scale_),
                              { 0, juce::roundToInt (1.5f * scale_) })
                .drawForRectangle (g, chip.toNearestInt());

            g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.38f),
                                                     chip.getCentreX(), chip.getY(),
                                                     juce::Colours::black.withAlpha (0.20f),
                                                     chip.getCentreX(), chip.getBottom(), false));
            g.fillRoundedRectangle (chip, chip.getHeight() * 0.5f);

            g.setColour (juce::Colours::white.withAlpha (0.24f));
            g.drawRoundedRectangle (chip.reduced (0.5f), chip.getHeight() * 0.5f,
                                    juce::jmax (1.0f, scale_));

            g.setColour (juce::Colours::white.withAlpha (0.94f));
            g.drawText (text, chip, juce::Justification::centred, false);
        }

        // The close affordance, and only while the pointer is in the window: a
        // permanent x on a character would make it a dialog about a character.
        //
        //  It is drawn solid, and that is what makes it clickable. A layered
        //  window is hit-tested per pixel against the alpha it was last uploaded
        //  with, so a button drawn at 85% is a button whose pixels may or may not
        //  belong to the window; at full opacity the click lands on this window
        //  by definition, the moment the button is on screen.
        if (closeHot_)
        {
            const auto box = closeButtonArea().toFloat();
            g.setColour (osui::kPageBg);
            g.fillRoundedRectangle (box, 4.0f * scale_);
            g.setColour (osui::kBody);
            g.drawLine (box.getX() + 5.0f * scale_, box.getY() + 5.0f * scale_,
                        box.getRight() - 5.0f * scale_, box.getBottom() - 5.0f * scale_,
                        juce::jmax (1.0f, 1.0f * scale_));
            g.drawLine (box.getRight() - 5.0f * scale_, box.getY() + 5.0f * scale_,
                        box.getX() + 5.0f * scale_, box.getBottom() - 5.0f * scale_,
                        juce::jmax (1.0f, 1.0f * scale_));
        }
    }

    void MascotBody::drawGlassPane (juce::Graphics& g, juce::Rectangle<float> r) const
    {
        const float corner = 5.0f * scale_;
        const float edge   = juce::jmax (1.0f, scale_);
        r = r.reduced (edge * 0.5f);

        //  The shadow is not decoration: the film is nearly clear, so on a light
        //  desktop the pane would otherwise have no edge at all and the plot
        //  would float over the wallpaper like a sticker half peeled off.
        juce::DropShadow (juce::Colours::black.withAlpha (0.24f),
                          juce::roundToInt (6.0f * scale_),
                          { 0, juce::roundToInt (2.0f * scale_) })
            .drawForRectangle (g, r.toNearestInt());

        //  A film, brighter at the top - a pane tilted into a room catches the
        //  light at the top edge and loses it at the bottom. Two stops rather
        //  than a flat fill is the whole difference between glass and a tint.
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.17f),
                                                 r.getCentreX(), r.getY(),
                                                 juce::Colours::white.withAlpha (0.03f),
                                                 r.getCentreX(), r.getBottom(), false));
        g.fillRoundedRectangle (r, corner);

        //  A dark hairline first, then a lit one just inside it. That pair is how
        //  a glass edge is drawn: one line so the pane has an outline on a light
        //  background, one so it has a highlight on a dark one. Either alone
        //  disappears on half the desktops this window can be dropped on.
        g.setColour (juce::Colours::black.withAlpha (0.14f));
        g.drawRoundedRectangle (r, corner, edge);
        g.setColour (juce::Colours::white.withAlpha (0.26f));
        g.drawRoundedRectangle (r.reduced (edge), corner - edge, edge);
    }

    //  The user's frames.  Nothing here moves, scales or deforms the picture: it
    //  picks one and draws it.  The jump, the squash and the blink are all in
    //  the frames, which is the point of the format - an engine that animated as
    //  well would be animating twice (docs/MASCOT_FORMAT.md 8).
    void MascotBody::paintPack (juce::Graphics& g, juce::Rectangle<int> stage,
                                juce::Rectangle<int> reflect)
    {
        const auto state = moving_ ? osui::mascot::State::active
                                   : osui::mascot::State::idle;
        const auto& clip = pack_.clipFor (state);

        if (clip.isEmpty())
            return;

        const int idx = pack_.frameIndexFor (state, moving_ ? beatPhase_ : idlePhase_);
        const auto& frame = clip.frames.getReference (idx);

        //  Centred rather than stretched: a frame is drawn at the aspect its
        //  author made it at, so a canvas that is not exactly this window's
        //  108x88 is letterboxed instead of squashed.  The canvas still decides
        //  how much of the stage the character fills, because the frames are
        //  sized against it.
        //
        //  The frame's own rectangle is kept because the reflection has to start
        //  at the character's feet, and the stage is taller than the frame: its
        //  bottom edge is up to half the letterbox below them.
        const auto placed = juce::RectanglePlacement (juce::RectanglePlacement::centred)
                                .appliedTo (juce::Rectangle<float> ((float) frame.getWidth(),
                                                                    (float) frame.getHeight()),
                                            stage.toFloat());

        //  Below the character, not behind it. The mirror is drawn first so a
        //  frame with soft edges - which is most of them - composites over its
        //  own reflection rather than under it.
        //
        //  Anchored at the feet and grown downwards until the band runs out, so
        //  the mirror and the character are one picture. It is allowed to run
        //  into the letterbox under the character: nothing else is painted there,
        //  and stopping at the frame's edge is exactly the gap this avoids.
        const float sy     = placed.getHeight() / (float) juce::jmax (1, frame.getHeight());
        const int   feet   = contentBottomFor (frame);
        const float feetY  = placed.getY() + (float) (feet + 1) * sy;
        const int   rows   = juce::jmax (0, juce::roundToInt (((float) reflect.getBottom() - feetY) / sy));

        if (rows > 0)
        {
            const auto& refl = reflectionFor (frame, feet, rows);
            g.drawImage (refl, juce::Rectangle<float> (placed.getX(), feetY, placed.getWidth(),
                                                      (float) rows * sy),
                         juce::RectanglePlacement::stretchToFit);
        }

        g.drawImage (frame, placed);
    }

    //  The mirror under the character.
    //
    //  Only the rows that will be seen are built, and they are counted from the
    //  character's feet rather than from the frame's edge: a frame is 88 canvas
    //  pixels of canvas around a smaller drawing, so anchoring at the edge leaves
    //  the mirror hanging in the letterbox. The fade is measured against what is
    //  visible, too, or it reaches the bottom of the window still at 30% and the
    //  reflection ends in a hard edge.
    //
    //  Cached, because the fade is four multiplies per pixel and the picture only
    //  changes when the animation moves to the next frame. Rebuilding it on every
    //  upload would put that in the middle of a 30 Hz timer for no gain.
    const juce::Image& MascotBody::reflectionFor (const juce::Image& frame, int contentBottom, int rows)
    {
        if (refl_.isValid()
            && reflFrame_  == frame.getPixelData().get()
            && reflBottom_ == contentBottom
            && reflRows_   == rows)
            return refl_;

        const int w = frame.getWidth();
        const int h = frame.getHeight();

        refl_ = juce::Image (juce::Image::ARGB, w, juce::jmax (1, rows), true);
        juce::Image::BitmapData out (refl_, juce::Image::BitmapData::readWrite);
        juce::Image::BitmapData in (frame, juce::Image::BitmapData::readOnly);

        for (int y = 0; y < rows; ++y)
        {
            //  Upside down, starting at the feet: row 0 of the mirror is the
            //  frame's last row with anything in it, and every row after it walks
            //  up the character. Rows that run off the top of the frame stay
            //  transparent - the character is not tall enough to fill the band.
            const int srcRow = contentBottom - y;

            if (! juce::isPositiveAndBelow (srcRow, h))
                continue;

            const auto* src = in.getLinePointer (srcRow);
            auto*       dst = out.getLinePointer (y);

            //  Full strength where it meets the character, gone before the bottom
            //  of the band. The exponent is what makes it fall away like a
            //  reflection rather than a gradient: linear reads as a fade, this
            //  reads as a surface.
            const float t = rows > 1 ? (float) y / (float) (rows - 1) : 0.0f;
            const float a = 0.34f * std::pow (1.0f - t, 2.2f);

            for (int x = 0; x < w; ++x)
            {
                //  All four channels, not just alpha. An Image is premultiplied,
                //  so dropping the alpha alone would leave a pixel claiming more
                //  colour than its alpha can carry, and the reflection would
                //  brighten as it faded instead of disappearing.
                for (int c = 0; c < 4; ++c)
                    dst[x * 4 + c] = (juce::uint8) ((float) src[x * 4 + c] * a);
            }
        }

        //  And then a blur, because an upside-down copy is a mirror image and not
        //  a reflection. Without it the detail in the character - the eyes, the
        //  folds in a dress - comes back just as sharp, upside down, and the eye
        //  reads a second character rather than a surface. Two separable [1 2 1]
        //  passes are enough for a picture that is already only a few dozen
        //  pixels tall, and they are free here: the buffer is built once per
        //  animation frame, not once per repaint.
        {
            std::vector<juce::uint8> a (static_cast<size_t> (w) * 4), b (static_cast<size_t> (w) * 4);

            for (int y = 0; y < rows; ++y)   // horizontally
            {
                auto* line = out.getLinePointer (y);
                std::memcpy (a.data(), line, static_cast<size_t> (w) * 4);

                for (int x = 0; x < w; ++x)
                {
                    const int l = juce::jmax (0, x - 1);
                    const int r = juce::jmin (w - 1, x + 1);

                    for (int c = 0; c < 4; ++c)
                        line[x * 4 + c] = (juce::uint8) ((a[(size_t) l * 4 + c]
                                                          + 2 * a[(size_t) x * 4 + c]
                                                          + a[(size_t) r * 4 + c]) / 4);
                }
            }

            for (int y = 0; y < rows; ++y)   // and vertically
            {
                std::memcpy (a.data(), out.getLinePointer (y), static_cast<size_t> (w) * 4);

                if (y > 0)          std::memcpy (b.data(), out.getLinePointer (y - 1), static_cast<size_t> (w) * 4);
                else                std::memcpy (b.data(), a.data(), static_cast<size_t> (w) * 4);

                const juce::uint8* below = y + 1 < rows ? out.getLinePointer (y + 1) : a.data();
                auto* line = out.getLinePointer (y);

                for (size_t i = 0; i < static_cast<size_t> (w) * 4; ++i)
                    line[i] = (juce::uint8) ((b[i] + 2 * a[i] + below[i]) / 4);
            }
        }

        reflFrame_  = frame.getPixelData().get();
        reflBottom_ = contentBottom;
        reflRows_   = rows;
        return refl_;
    }

    int MascotBody::contentBottomFor (const juce::Image& frame)
    {
        if (feetFrame_ == frame.getPixelData().get())
            return feetRow_;

        juce::Image::BitmapData in (frame, juce::Image::BitmapData::readOnly);

        int  row   = frame.getHeight() - 1;
        bool empty = true;

        for (; row >= 0 && empty; --row)
        {
            const auto* p = in.getLinePointer (row);

            for (int x = 0; x < frame.getWidth(); ++x)
                if (p[x * 4 + 3] > 8)
                {
                    empty = false;
                    break;
                }
        }

        feetRow_   = juce::jmax (0, row + 1);   // the loop has already stepped past it
        feetFrame_ = frame.getPixelData().get();
        return feetRow_;
    }

    //  The built-in character, kept as the fallback.  This is the drawing the
    //  plugin shipped before a character could be a folder, and its motion is
    //  what the Default pack was baked from
    //  (ErraSynthAudioProcessor::ensureFactoryMascot) - the two look the same on
    //  purpose.
    void MascotBody::paintVector (juce::Graphics& g, juce::Rectangle<int> stage,
                                  juce::Rectangle<int> reflect)
    {
        // One beat of sine: zero at the beat itself and one halfway through.
        // That is the shape of a step - down on the beat, up between beats.
        const float hop = moving_
                            ? std::sin ((float) beatPhase_ * juce::MathConstants<float>::pi)
                            : 0.0f;
        // A stopped window still breathes, slowly, so it does not read as frozen
        // - which on a plugin usually means crashed.
        const float breath = moving_
                                ? 1.0f
                                : 1.0f + 0.035f * std::sin ((float) idlePhase_
                                                            * juce::MathConstants<float>::twoPi);

        // Squash and stretch, keeping the volume roughly: shorter means wider.
        const float bodyW  = (float) stage.getWidth()  * 0.42f * (1.0f + 0.16f * (1.0f - hop));
        const float bodyH  = (float) stage.getHeight() * 0.46f * (0.86f + 0.20f * hop) * breath;
        const float cx     = (float) stage.getCentreX();
        const float ground = (float) stage.getBottom() - 5.0f;
        const float lift   = hop * 10.0f;

        //  A shadow on the ground rather than a mirror. The built-in character is
        //  a handful of rounded rectangles, and a mirrored stack of them reads as
        //  a second, paler character instead of a reflection - the pack path gets
        //  the mirror because a drawn character has the detail that makes one
        //  legible, and this one does not.
        if (! reflect.isEmpty())
        {
            const float rx = bodyW * (0.60f - 0.06f * hop);
            const float ry = juce::jmax (1.5f, (float) reflect.getHeight() * 0.16f);
            g.setGradientFill (juce::ColourGradient (
                osui::kAccentVoice.base.withAlpha (0.20f), cx, ground - ry,
                osui::kAccentVoice.base.withAlpha (0.0f), cx, ground + ry, false));
            g.fillEllipse (cx - rx, ground - ry, rx * 2.0f, ry * 2.0f);
        }

        // Feet first, so the body sits on them rather than over them.
        g.setColour (osui::kAccentVoice.base.withAlpha (0.7f));
        {
            const float footW = bodyW * 0.26f;
            const float footY = ground - lift - 2.5f;
            const float footH = 3.5f;      // a foot is a rounded stub, so this is also its diameter

            //  The two numbers were 3.5 and 1.75 - half a pixel off the grid and
            //  a capsule written out by hand. `r_pill` follows footH, so the
            //  shape cannot drift away from being round if the foot is resized.
            const juce::Rectangle<float> leftFoot  (cx - bodyW * 0.30f - footW * 0.5f,
                                                    footY, footW, footH);
            const juce::Rectangle<float> rightFoot (cx + bodyW * 0.30f - footW * 0.5f,
                                                    footY, footW, footH);

            g.fillRoundedRectangle (leftFoot,  osui::shapes::r_pill (leftFoot));
            g.fillRoundedRectangle (rightFoot, osui::shapes::r_pill (rightFoot));
        }

        const juce::Rectangle<float> body (cx - bodyW * 0.5f,
                                           ground - lift - bodyH - 4.0f,
                                           bodyW, bodyH);
        g.setColour (osui::kAccentVoice.base);
        g.fillRoundedRectangle (body, bodyW * 0.34f);

        // The only expression there is: the eyes close as it lands, so a running
        // window and a stopped one are two different pictures.
        const float eyeW = bodyW * 0.17f;
        const float eyeH = bodyH * (moving_ ? (0.09f + 0.17f * (1.0f - hop)) : 0.19f);
        const float eyeY = body.getY() + bodyH * 0.30f;
        g.setColour (osui::kPageBg);
        g.fillRoundedRectangle (cx - bodyW * 0.20f - eyeW * 0.5f, eyeY, eyeW, eyeH, eyeW * 0.5f);
        g.fillRoundedRectangle (cx + bodyW * 0.20f - eyeW * 0.5f, eyeY, eyeW, eyeH, eyeW * 0.5f);
    }

    void MascotBody::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            return;                     // the menu opens on mouse-up

        if (closeButtonArea().contains (e.getPosition()))
        {
            osui::moddrag::trace ("mascot close click pt " + juce::String (e.getPosition().x) + " "
                         + juce::String (e.getPosition().y));
            if (onCloseRequest != nullptr)
                onCloseRequest();
            return;
        }

        // Screen coordinates, not local ones. The window moves under the pointer
        // while it is being dragged, so a local offset would be measured from a
        // different origin every frame and the window would run away from the
        // cursor. Screen coordinates are the one frame of reference that does
        // not move.
        dragFrom_ = e.getScreenPosition();
        if (auto* top = getTopLevelComponent())
            windowAt_ = top->getPosition();
    }

    void MascotBody::mouseDrag (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            return;

        if (auto* top = getTopLevelComponent())
            top->setTopLeftPosition (windowAt_ + (e.getScreenPosition() - dragFrom_));
    }

    void MascotBody::mouseUp (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
        {
            // The way back from a window dragged somewhere out of reach. It
            // belongs on the window itself rather than in a preference, because
            // the moment you need it is the moment you cannot reach the thing it
            // would move.
            juce::PopupMenu menu;
            menu.addItem (1, "Put it back");

            // The list is read off disk every time the menu opens, so a folder
            // dropped in while the plugin is running appears without a restart -
            // the same rule the skin menu follows, and cheaper here, because
            // nothing has to be rebuilt to apply the choice.
            //
            // The names are *captured* rather than re-listed in the callback: the
            // folder can change between opening the menu and clicking an item,
            // and an index into a list that moved is a click on the wrong
            // character.
            const auto names = mascotCharacterNames();
            juce::PopupMenu characters;

            if (savedCharacterError_.isNotEmpty())
            {
                characters.addSectionHeader ("Using " + characterName_ + "   /   "
                                             + UiSettings::get().mascotName() + " unavailable");
            }

            for (int i = 0; i < names.size(); ++i)
                characters.addItem (kCharacterItemBase + i, names[i], true,
                                    names[i] == characterName_);

            characters.addSeparator();
            characters.addItem (kOpenMascotsItem, "Open Mascots Folder");
            menu.addSubMenu ("Character", characters);

            //  How big the character is, on the window itself rather than in
            //  SETTINGS, for the same reason Character is here: it is a property of
            //  this window, not of the synth.  Ticked against the setting rather
            //  than against the current size, so a hand-edited file that snapped
            //  to a step still shows which step is in force.
            juce::PopupMenu sizes;
            const float currentScale = osui::UiSettings::get().mascotScale();

            for (int i = 0; i < (int) osui::kMascotScales.size(); ++i)
            {
                const float s = osui::kMascotScales[(size_t) i];
                const int pct = juce::roundToInt (s * 100.0f);
                sizes.addItem (kSizeItemBase + i, juce::String (pct) + "%", true,
                               std::abs (s - currentScale) < 1.0e-4f);
            }

            menu.addSubMenu ("Size", sizes);

            //  A tick box, not a submenu: this is one thing that is either on or
            //  off, and the menu is where the window's own properties live.
            //  Found here rather than in SETTINGS because it changes the window's
            //  width, which is the kind of thing you adjust while looking at it.
            menu.addItem (kMeterItem, "Level meter", true,
                          osui::UiSettings::get().mascotMeter());
            menu.addItem (kTempoItem, "Tempo readout", true,
                          osui::UiSettings::get().mascotTempo());

            menu.addItem (2, "Hide the mascot");

            juce::Component::SafePointer<MascotBody> safe (this);
            osui::menu::show (menu, *this,
                              [safe, names] (int result)
                                {
                                    if (safe == nullptr)
                                        return;

                                    if (result == 1)
                                    {
                                        if (safe->onResetPosition != nullptr)
                                            safe->onResetPosition();
                                    }
                                    else if (result == 2)
                                    {
                                        if (safe->onCloseRequest != nullptr)
                                            safe->onCloseRequest();
                                    }
                                    else if (result == kOpenMascotsItem)
                                    {
                                        safe->openCharactersFolder();
                                    }
                                    else if (result == kMeterItem)
                                    {
                                        if (safe->onMeterRequest != nullptr)
                                            safe->onMeterRequest (
                                                ! osui::UiSettings::get().mascotMeter());
                                    }
                                    else if (result == kTempoItem)
                                    {
                                        if (safe->onTempoRequest != nullptr)
                                            safe->onTempoRequest (
                                                ! osui::UiSettings::get().mascotTempo());
                                    }
                                    else if (result >= kSizeItemBase
                                             && result < kSizeItemBase + (int) osui::kMascotScales.size())
                                    {
                                        const int idx = result - kSizeItemBase;

                                        if (idx >= 0 && idx < (int) osui::kMascotScales.size()
                                            && safe->onScaleRequest != nullptr)
                                            safe->onScaleRequest (osui::kMascotScales[(size_t) idx]);
                                    }
                                    else if (result >= kCharacterItemBase && result < kCharacterItemBase + names.size())
                                    {
                                        const int idx = result - kCharacterItemBase;

                                        if (idx >= 0 && idx < names.size())
                                            safe->selectCharacter (names[idx]);
                                    }
                                });
            return;
        }

        // Once per drag rather than once per frame: moved() fires on every frame
        // of a drag and each one would rewrite settings.json.
        if (auto* window = dynamic_cast<MascotWindow*> (getTopLevelComponent()))
            window->savePosition();
    }

    void MascotBody::mouseMove (const juce::MouseEvent& e)
    {
        //  Hover is not decided here - it is read off the cursor in
        //  blitToWindow, because most of this window is transparent and the
        //  pointer crossing that empty space never becomes a mouse event. What
        //  arrives here is a move over the character, which is the one place the
        //  two readings agree.
        //
        // "The x never appears" has three causes a screenshot cannot tell apart:
        // the move never arrived, it arrived at another point, or it arrived here
        // and the hit test said no. Only the last is a bug in the hit test, so
        // the trail carries the misses too - logging only the hits omits exactly
        // the two cases worth looking at. With ERRA_SYNTH_TRACE_DRAG unset none
        // of it runs.
        const bool hot = closeButtonArea().contains (e.getPosition());

        if (movesLogged_++ < 24)
            osui::moddrag::trace ("mascot move pt "
                                  + juce::String (e.getPosition().x) + " "
                                  + juce::String (e.getPosition().y)
                                  + "  box " + closeButtonArea().toString()
                                  + "  hot " + juce::String (hot ? 1 : 0));
    }

    void MascotBody::mouseEnter (const juce::MouseEvent& e)
    {
        osui::moddrag::trace ("mascot enter pt " + juce::String (e.getPosition().x) + " "
                     + juce::String (e.getPosition().y) + "  size "
                     + juce::String (getWidth()) + "x" + juce::String (getHeight())
                     + "  box " + closeButtonArea().toString());
    }

    void MascotBody::mouseExit (const juce::MouseEvent&)
    {
        osui::moddrag::trace ("mascot exit");
    }

    juce::Rectangle<int> MascotWindow::restoredBounds (int width, int height)
    {
        const int x = osui::UiSettings::get().mascotX();
        const int y = osui::UiSettings::get().mascotY();

        if (x >= 0 && y >= 0)
        {
            const juce::Rectangle<int> remembered (x, y, width, height);

            // A remembered position is only usable if it still lands on a screen
            // that is plugged in. Undocking a laptop, or unplugging the second
            // display, would otherwise park the window somewhere no user can
            // reach - and a window with no title bar cannot be dragged back, so
            // it would be gone for good rather than merely misplaced.
            const auto* display = juce::Desktop::getInstance().getDisplays()
                                      .getDisplayForRect (remembered);
            if (display != nullptr)
            {
                const auto visible = display->userArea.getIntersection (remembered);
                if (visible.getWidth() >= 48 && visible.getHeight() >= 48)
                    return remembered;
            }
        }

        return defaultMascotBounds (width, height);
    }

    MascotWindow::MascotWindow (ErraSynthAudioProcessor& proc)
        // Four arguments, not five: this JUCE's DocumentWindow has no
        // nativeTitleBar parameter, and it does not need one - the title bar is
        // taken off below, and the window is the same either way.
        : juce::DocumentWindow ("ErraSynth Mascot",
                                juce::Colours::transparentBlack,
                                0,        // no title bar buttons
                                true)     // add it to the desktop
    {
        // A bare window: no title bar to drag, no buttons to close. Both are
        // rebuilt inside the body, because the frame is not what this window is
        // for - it is a character sitting on the desktop, and a title bar would
        // make it a dialog about a character.
        setTitleBarHeight (0);
        setResizable (false, false);
        //  Not opaque, and it is not a style choice: this is the flag JUCE reads
        //  to decide whether a window gets per-pixel transparency at all
        //  (HWNDComponentPeer::computeTransparencyKind - no title bar *and* not
        //  opaque). An opaque window here is a white rectangle with a character
        //  somewhere inside it.
        setOpaque (false);
        setWantsKeyboardFocus (false);

        body_ = new MascotBody (proc);
        //  The body draws in logical pixels and the window is its host, so the
        //  size has to be told to both: the window takes it as bounds, the body
        //  as the numbers it insets by. One setting, read once here.
        const float startScale = osui::UiSettings::get().mascotScale();
        const auto  startMetrics = mascotMetrics (startScale,
                                                   osui::UiSettings::get().mascotMeter(),
                                                   osui::UiSettings::get().mascotTempo());
        body_->setMascotScale (startScale);
        body_->onCloseRequest  = [this] { if (onCloseRequest != nullptr) onCloseRequest(); };
        body_->onResetPosition = [this]
        {
            //  Reset uses the size in force now, not the one the window opened
            //  at: putting a 2.0 window back into a 1.0-sized corner would leave
            //  it hanging off the edge it was meant to be clear of.
            const auto current = mascotMetrics (osui::UiSettings::get().mascotScale(),
                                                osui::UiSettings::get().mascotMeter(),
                                                osui::UiSettings::get().mascotTempo());
            setBounds (defaultMascotBounds (current.width, current.height));
            savePosition();
        };
        body_->onScaleRequest = [this] (float s) { applyMascotScale (s); };
        body_->onMeterRequest = [this] (bool on)
        {
            osui::UiSettings::get().setMascotMeter (on);
            applyLayout();
        };
        body_->onTempoRequest = [this] (bool on)
        {
            osui::UiSettings::get().setMascotTempo (on);
            applyLayout();
        };
        setContentOwned (body_, false);

        setBounds (restoredBounds (startMetrics.width, startMetrics.height));

        //  No drop shadow, and this is not a style preference.
        //
        //  DocumentWindow is a TopLevelWindow, so useDropShadow is true from
        //  construction. Because the window is not opaque it also carries
        //  windowIsSemiTransparent, and HWNDComponentPeer::windowUsesNativeShadow
        //  refuses that flag - so the peer falls through to updateShadower() and
        //  builds a DropShadower instead. On Windows that is four separate
        //  TOOLWINDOW windows laid around this one (measured: 18 px wide each, no
        //  title, no content) which between them draw a soft dark rectangle
        //  around the character.
        //
        //  Two things are wrong with that rectangle here. It draws the empty part
        //  of the window: the character already sits on its own reflection and the
        //  meter on its own pane of glass, so the only thing a shadow adds is the
        //  outline of a box nobody is meant to see. And the four windows are
        //  ordinary windows for hit-testing - measured with WindowFromPoint, every
        //  point 2, 6 and 10 px outside each edge lands on a shadow window, 16 px
        //  below as well, and only 24 px out does the desktop come back. That is a
        //  ring of dead desktop around the mascot: icons and files under it cannot
        //  be clicked. Confirmed the window body itself is not part of it - a click
        //  on a transparent pixel inside the window reaches the desktop normally,
        //  so per-pixel transparency is otherwise fine.
        //
        //  Safe to call here, before the first blit reaches the window:
        //  setDropShadowEnabled rebuilds the peer once with the flag taken out, and
        //  Component::addToDesktop re-applies always-on-top to the new peer, so the
        //  only thing that changes is that the shadow is gone. blitToWindow fetches
        //  the HWND from the peer every frame rather than caching it, so the blit
        //  does not care that the handle changed - and since the window is not
        //  visible yet, the rebuild cannot be seen.
        setDropShadowEnabled (false);

        // Over everything, the host's own window included. That is the whole
        // difference between this and an overlay: an overlay is inside the
        // editor and goes behind the moment the editor does.
        setAlwaysOnTop (true);
       #if JUCE_WINDOWS
        // .NET selects the first visible unowned window as the process main
        // window. Keep the topmost mascot out of that selection. A hidden
        // owner lets it stay visible when the synth minimises or rebuilds
        // its native peer. Never change ownership inside a DAW.
        if (proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
        {
            auto hwnd = static_cast<HWND> (getWindowHandle());
            if (hwnd != nullptr && GetWindow (hwnd, GW_OWNER) == nullptr)
            {
                auto owner = CreateWindowExW (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                              L"STATIC", L"", WS_POPUP, 0, 0, 0, 0,
                                              nullptr, nullptr, nullptr, nullptr);
                if (owner != nullptr)
                {
                    standaloneOwner_ = owner;
                    SetWindowLongPtrW (hwnd, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR> (owner));
                }
            }
        }
       #endif
        setVisible (true);
    }

    MascotWindow::~MascotWindow()
    {
       #if JUCE_WINDOWS
        if (auto owner = static_cast<HWND> (standaloneOwner_))
        {
            // Detach before destroying the owner so JUCE destroys its own peer.
            if (auto hwnd = static_cast<HWND> (getWindowHandle()))
                if (GetWindow (hwnd, GW_OWNER) == owner)
                    SetWindowLongPtrW (hwnd, GWLP_HWNDPARENT, 0);
            DestroyWindow (owner);
        }
       #endif
        // The last chance to remember where it was: the host can tear the editor
        // down without the user having dragged the window again since the last
        // time it was written.
        savePosition();
    }

    void MascotWindow::closeButtonPressed()
    {
        // Ask the owner; do not delete. A window that deleted itself here would
        // be a second deletion path, and the unique_ptr holding it would free
        // the same object a moment later.
        if (onCloseRequest != nullptr)
            onCloseRequest();
    }

    void MascotWindow::savePosition() const
    {
        osui::UiSettings::get().setMascotPos (getX(), getY());
    }

    //  Called from the window's own Size menu. Resizes around the top-left
    //  corner - "make it bigger" on a window the user parked in a corner should
    //  grow away from that corner, not jump - and then keeps the result on a
    //  screen: a window with no title bar that grew past the edge has no way
    //  back, and the 2.0 step is exactly the one large enough to do it on a
    //  small display.
    void MascotWindow::applyMascotScale (float s)
    {
        s = osui::snapMascotScale (s);
        osui::UiSettings::get().setMascotScale (s);     // persisted even if the size is unchanged
        applyLayout();
    }

    //  Sizes the window from the three settings that decide its shape - the scale
    //  step, whether the level meter is on (a width), and whether the tempo strip
    //  is (a height). Split out of applyMascotScale because switching either of
    //  the last two changes the size just as switching the step does, and the
    //  clamping, the off-screen fallback and the position write are the same work
    //  in all three cases. Duplicating them would be duplicating the four ways a
    //  window can end up somewhere unusable.
    void MascotWindow::applyLayout()
    {
        const auto m = mascotMetrics (osui::UiSettings::get().mascotScale(),
                                      osui::UiSettings::get().mascotMeter(),
                                      osui::UiSettings::get().mascotTempo());

        body_->setMascotScale (osui::UiSettings::get().mascotScale());

        if (getWidth() == m.width && getHeight() == m.height)
        {
            //  Same size, different contents: switching the views off at a step
            //  whose arithmetic happens to land on the same height would
            //  otherwise leave the body still laying them out. resized() is the
            //  one place that decides their bounds and their visibility.
            body_->resized();
            body_->repaint();
            return;
        }

        juce::Rectangle<int> next (getX(), getY(), m.width, m.height);

        if (const auto* display = juce::Desktop::getInstance().getDisplays()
                                      .getDisplayForRect (next))
        {
            const auto area = display->userArea;
            //  jmax on the upper bound so a window wider than the work area
            //  stays at the area's left/top edge instead of being pushed off it
            //  by a negative range.
            next.setX (juce::jlimit (area.getX(),
                                     juce::jmax (area.getX(), area.getRight() - m.width),
                                     next.getX()));
            next.setY (juce::jlimit (area.getY(),
                                     juce::jmax (area.getY(), area.getBottom() - m.height),
                                     next.getY()));
        }
        else
        {
            //  Its remembered corner is on no display at all (the monitor was
            //  unplugged). Same rule restoredBounds applies at startup.
            next = defaultMascotBounds (m.width, m.height);
        }

        setBounds (next);
        savePosition();
        body_->repaint();
    }

    // ========================================================================
    //  PresetBar
    // ========================================================================
    // The face of every bar button. Two classes in this file build a toolbar
    // button (PresetBar, SettingsOverlay) and both need the same answer, and it
    // is the one colour here that no slot can describe: the two styles fill a
    // button differently, so which slot is live is a property of the *style*
    // rather than of a widget. Hence a function, not a slot record.
    static juce::Colour barButtonFace()
    {
        return neu::on() ? juce::Colour (osui::kWidgetBg) : juce::Colour (osui::kHeadingBg);
    }

    PresetBar::PresetBar (ErraSynthAudioProcessor& proc) : selection_ (std::make_shared<PresetSelection>()), proc_ (proc)
    {
        //  The bar's own two surfaces. paint() fills the strip with widgetBg and
        //  the preset field with headingBg, and neither was recorded - so the hit
        //  table gave the strip whatever the widest child happened to name
        //  (headingText, a *text* colour, over 41% of it), and changing the bar's
        //  background was not something the designer could ask for at all.
        ostheme::skinSlot (*this, osui::kWidgetBg,  0);
        ostheme::skinSlot (*this, osui::kHeadingBg, 1);

        ostheme::skinColour (import_, juce::TextButton::textColourOffId, osui::kHeadingText);
        import_.setTooltip ("Import a preset");
        import_.onClick = [this] { if (onImport != nullptr) onImport(); };
        addAndMakeVisible (import_);

        // SAVE writes the live state; the popup picks the format. Serum (.fxp)
        // is the hand-assembled writer - see ErraSynthAudioProcessor::savePreset.
        ostheme::skinColour (save_, juce::TextButton::textColourOffId, osui::kHeadingText);
        save_.setTooltip ("Save the current preset or choose an export format");
        save_.onClick = [this] { showSaveMenu(); };
        addAndMakeVisible (save_);

        // SETTINGS opens the overlay that holds what the VOICE and MIX tabs used
        // to. It sits with the other bar buttons rather than on any page,
        // because voice management, routing and output are not about one page
        // - they are the patch as a whole.
        ostheme::skinColour (setup_, juce::TextButton::textColourOffId, osui::kHeadingText);
        setup_.setTooltip ("Open settings");
        setup_.getProperties().set ("barFace", "quiet");
        setup_.onClick = [this] { if (onSetup != nullptr) onSetup(); };
        addAndMakeVisible (setup_);

        // The mascot switch. It sits with the other bar buttons because the
        // window it controls is not on any page - it is not even in this editor
        // - so there is nowhere inside the pages for a control over it to live.
        ostheme::skinColour (mascot_, juce::TextButton::textColourOffId, osui::kHeadingText);
        mascot_.setTooltip ("Show or hide the mascot window");
        mascot_.onClick = [this] { if (onMascot != nullptr) onMascot(); };
        addAndMakeVisible (mascot_);

        // The editor's own size. On the bar rather than in SETTINGS because a user
        // who cannot read this window is not going to find it inside a window
        // they cannot read, and its text carries the current step so the answer
        // is visible without opening the menu. The steps themselves - and why
        // they are steps - are in UiSettings.h.
        //
        //  Its face is withheld (barFace = "quiet") and its text dropped one step
        //  off the heading weight, because SKIN and SIZE are the third tier of
        //  this bar: they are about the window, not about the patch, and they are
        //  used once a session against IMPORT's once a minute. Before this every
        //  button on the bar was drawn at one weight, so the only hierarchy left
        //  was "filled or not" - which is why two of them had to be filled purple
        //  to say something the type could have said. Nothing moves and nothing
        //  shrinks: the words are where they were, at the size they were, and
        //  they light a face the moment the pointer arrives.
        ostheme::skinColour (size_, juce::TextButton::textColourOffId, osui::kHeadingText, 0.90f);
        size_.getProperties().set ("barFace", "quiet");
        size_.setTooltip ("Change the interface scale");
        size_.onClick = [this] { showSizeMenu(); };
        addAndMakeVisible (size_);
        updateSizeButton();

        // The skin picker, beside SIZE for the same reason SIZE is on the bar at
        // all: it is about the window rather than about the patch.
        //
        // It is deliberately 60px and labelled with the word alone. The bar has
        // no room to spare at this end - the preset name and the status text both
        // keep widths they were given on purpose - so a button that also printed
        // the skin's name would be a button that narrowed the preset name. See
        // the note on its setBounds: measured, not assumed.
        //
        // Changing it does not repaint the window. A skin is read while the
        // editor is built - the bar's buttons and the LookAndFeel each resolve
        // their colours once, at construction - so the honest answer is to say
        // "reopen", rather than to repaint half the window in the new skin and
        // call that live. That sentence is in the tooltip and in the dialog.
        ostheme::skinColour (skin_, juce::TextButton::textColourOffId, osui::kHeadingText, 0.90f);
        skin_.getProperties().set ("barFace", "quiet");     // see the note on size_
        skin_.onClick = [this] { showSkinMenu(); };
        addAndMakeVisible (skin_);
        updateSkinButton();

        // The MPE gate, immediately left of SKIN. It moved here from SETTINGS'
        // second tab on 2026-10-24 - see the note on the member.
        //
        // It reads as a lit button rather than as a switch in a box because
        // that is the one state vocabulary this bar already has: MASCOT beside
        // it is lit while its window is up, and two controls that both answer
        // "this thing is on" should not answer it in two different drawings.
        //
        // The click writes the engine and nothing else. Every path that can
        // change `mpe_enabled` - this button, the host restoring a project, the
        // control port, a preset load - ends up in the same control, and
        // refresh() re-reads that control, so the button cannot drift away from
        // the value it reports. setControlValue() is also what pushes the flag
        // across to MidiManager (PluginProcessor::syncMpeFromControls).
        ostheme::skinColour (mpe_, juce::TextButton::textColourOffId, osui::kHeadingText);
        mpe_.setTooltip ("Enable per-note pitch bend, slide and pressure for MPE controllers.");
        mpe_.onClick = [this] { toggleMpe(); };
        addAndMakeVisible (mpe_);

        // prev/next walk the same list the browser shows, the way a hardware
        // unit's patch buttons behave: next from the last patch wraps to the
        // first, and an unknown current patch starts the walk at an end.
        //
        // They sit tight against the preset field rather than out at the right
        // end of the bar where they used to. Two arrows a quarter of a bar away
        // from any name do not read as "step through these"; against the field
        // they do, and the field is what they act on.
        for (auto* b : { &prev_, &next_ })
        {
            //  skinColour, not setColour: these two draw a chevron in their text
            //  colour and nothing else, so a frozen one is a frozen arrow. It was
            //  a raw setColour until the live path was measured - everything else
            //  on this bar already went through skinColour or through
            //  applyButtonFaces, which is why the two arrows were the only pixels
            //  left over on OSC, SAMPLE and FX: 100 px, both ends of the preset
            //  field, at #394251 (the old skin's heading text) where the new one
            //  wants #c7c8c8.
            ostheme::skinColour (*b, juce::TextButton::textColourOffId,
                                 osui::kHeadingText, 0.85f);
            //  A segment of the preset body, not a button beside it: paint()
            //  draws the one body the group sits in (see presetGroup_), and this
            //  is what tells the LookAndFeel to stop drawing a second object
            //  inside it. The arrow still lights under the pointer - it just
            //  lights a patch of the body instead of a face of its own.
            b->getProperties().set ("barFace", "segment");
            addAndMakeVisible (*b);
        }
        prev_.setTooltip ("Previous preset");
        prev_.onClick = [this] { stepPreset (-1); };
        next_.setTooltip ("Next preset");
        next_.onClick = [this] { stepPreset (1); };
       #if JUCE_WINDOWS
        // Start only on a deliberate press. A release still owns the load.
        prev_.onStateChange = next_.onStateChange = [this] {
            if (! prev_.isDown() && ! next_.isDown()) return;
            if (! libraryIndex_) libraryIndex_ = erraindex::Client::acquire();
            libraryIndex_->poll (true);
        };
       #endif

        //  The stack's two controls. Same call the shortcuts make, so there is
        //  one undo path and not two - and the tooltip is where a user who has
        //  never pressed Ctrl+Z finds out it exists.
        //
        //  Nothing is refreshed here: the click may rebuild this bar (a snapshot
        //  that swaps the module rack does), and touching a member afterwards
        //  would be touching a deleted object. refresh() re-reads the stack at
        //  20 Hz, so the buttons settle within a frame either way.
        undo_.onClick = [this] { proc_.undoFromEditor(); };
        redo_.onClick = [this] { proc_.redoFromEditor(); };
#if JUCE_MAC
        undo_.setTooltip ("Undo (Cmd+Z)");
#else
        undo_.setTooltip ("Undo (Ctrl+Z)");
#endif
#if JUCE_MAC
        redo_.setTooltip ("Redo (Cmd+Shift+Z)");
#else
        redo_.setTooltip ("Redo (Ctrl+Shift+Z or Ctrl+Y)");
#endif
        addAndMakeVisible (undo_);
        addAndMakeVisible (redo_);

        //  Between them, because all three are whole-patch jumps and the two
        //  arrows are what a user already reads as "the history controls". It
        //  goes through importPreset(), like every other load, so it lands on
        //  the stack as one step and Ctrl+Z takes it back.
        default_.onClick = [this] { loadDefaultPreset(); };
        default_.setTooltip ("Default: load Default.errasynth from your preset library; "
                             "when there is none, write and load the factory patch (undoable)");
        addAndMakeVisible (default_);

        ostheme::skinColour (report_, juce::TextButton::textColourOffId, osui::kBodyText, 0.8f);
        report_.setTooltip ("Review the last import for missing or changed sounds");
        report_.onClick = [this] { if (onReport != nullptr) onReport(); };
        addAndMakeVisible (report_);
        addChildComponent (demoStop_);
        demoStop_.onClick = [this] { demo_->stop (true); refresh(); };

        // The faces last, once, for every button on the bar: they are the one
        // colour here that no slot can record (see barButtonFace), so they are
        // produced in one place rather than restated per button - and the same
        // call is what refreshSkinColours() makes when the table changes.
        applyButtonFaces();
        // After the faces, because the faces are what it overwrites: MPE is a
        // lit button, and the lit colour is only correct once the plain one has
        // been put down under it.
        updateMpeButton (true);
        //  And the stack: a bar built on a project that was loaded before the
        //  window opened has something to undo, and the pair has to say so from
        //  its first frame rather than after the first refresh tick.
        updateUndoButtons();

        // The name is the browser's handle, so it takes the click - and the
        // field around it is drawn by paint() rather than by the label, the way
        // the reference synths draw theirs. It was a bare label before, which is
        // the same pixels as a caption: nothing on screen said it could be
        // clicked (reported 2026-10-08).
        //
        // The label covers the whole field, not just the text, so the chevron at
        // the right end is clickable too - that is where a user reaches for a
        // dropdown. The padding the field needs is therefore a border on the
        // label rather than a smaller set of bounds. BorderSize is
        // (top, left, bottom, right): 16 on the right is the chevron's room.
        //
        // The field is one hit target with two meanings: mouseDown splits it at
        // the chevron (2026-10-15).
        preset_.setFont (osui::uifont::font (14.75f, true));
        ostheme::skinColour (preset_, juce::Label::textColourId, osui::kHeadingText);
        // Elide long titles without squeezing mixed CJK and Latin glyphs.
        preset_.setMinimumHorizontalScale (1.0f);
        preset_.setJustificationType (juce::Justification::centred);
        preset_.setBorderSize (juce::BorderSize<int> (0, 16, 0, 16));
        preset_.setTooltip ("Preset: click the name to browse the library in a page; the chevron opens the quick menu; the arrows step through it");
        preset_.setInterceptsMouseClicks (true, false);
        preset_.addMouseListener (this, false);
        addAndMakeVisible (preset_);

        //  The trailing strip. A label rather than something paint() draws,
        //  because the two things this needs are the two a label already has:
        //  text that squeezes instead of overflowing when the bar is clamped,
        //  and a tooltip carrying the sentence the one word cannot.
        //
        //  Its colour is never recorded as a skin slot - it is computed from the
        //  last import's outcome, the same argument the report button's is - so
        //  it is set on show and re-set by refreshSkinColours.
        notice_.setFont (osui::labelFont (11.5f));
        notice_.setJustificationType (juce::Justification::centredRight);
        //  Not 0.8 like the name: this one is a single word in the narrowest
        //  strip on the row, and it may only be up for four seconds - reading a
        //  word at 70% beats watching it disappear off the right edge.
        notice_.setMinimumHorizontalScale (0.7f);
        notice_.setBorderSize (juce::BorderSize<int> (0, 0, 0, 8));
        notice_.setTooltip ({});
        notice_.setInterceptsMouseClicks (true, false);
        //  Clicking it is the same as clicking REPORT: the word says "something
        //  went wrong", and the report is where the what-and-why already lives.
        notice_.addMouseListener (this, false);
        addAndMakeVisible (notice_);
        notice_.setVisible (false);
        //  A project that restored a load message before this bar existed is not
        //  news: the strip starts silent and only speaks for events it saw.
        noticeSeq_ = proc_.lastImportSeq.load();

        refresh();
    }

    void PresetBar::showSaveMenu()
    {
        juce::PopupMenu menu;
        menu.addItem (1, "Vital preset  (.vital)");
        menu.addItem (2, "ErraSynth preset  (.errasynth, plain JSON)");
        menu.addItem (3, "Serum preset  (.fxp, Serum 1)");
        //  Notes share the SAVE menu because they are part of filing a patch and
        //  because both writers read the same string: .errasynth/.vital keep it
        //  whole under "comments", a .fxp keeps the first line in its 62-byte
        //  slot. Nothing here needs a button of its own.
        menu.addSeparator();
        menu.addItem (4, "Preset notes...");
        osui::menu::show (menu, save_,
                          [safe = juce::Component::SafePointer (this)] (int choice)
        {
            if (safe == nullptr)
                return;
            if (choice == 4)
            {
                if (safe->onNotes != nullptr)
                    safe->onNotes();
                return;
            }
            safe->startSave (choice);
        });
    }

    void PresetBar::startSave (int choice)
    {
        if (choice == 0)
            return;

        const juce::String name = proc_.engine().getPresetName();
        const juce::File start = proc_.lastPresetDir.getChildFile (
            name.isEmpty() || name == "Init" ? juce::String ("patch") : name);
        const juce::String filter = choice == 1 ? "*.vital"
                                 : choice == 2 ? "*.errasynth"
                                               : "*.fxp";
        saveChooser_ = std::make_unique<juce::FileChooser> (
            "Save preset", start, filter);

        const auto flags = juce::FileBrowserComponent::saveMode
                         | juce::FileBrowserComponent::canSelectFiles
                         | juce::FileBrowserComponent::warnAboutOverwriting;
        saveChooser_->launchAsync (flags, [safe = juce::Component::SafePointer (this)]
                                        (const juce::FileChooser& fc)
        {
            if (safe == nullptr)
                return;
            const auto file = fc.getResult();
            if (file == juce::File())
                return;

            // M3. One preset, two things on disk - asked about once, here, and
            // only when it is actually about to happen: the reader is
            // .errasynth, and the table has at least kFoldAtZones rows. The
            // count is the rule (see Source/PresetAssets.h), so the question is
            // about the count and nothing else; a one-row preset is still a
            // single file and asks nothing. No confirmation is offered for
            // .vital, because there the audio always stays inside: real Vital
            // knows nothing about a sidecar folder.
            auto* sample = safe->proc_.engine().getSample();
            const int zones = sample != nullptr ? sample->zoneCount() : 0;
            const bool folds = file.hasFileExtension ("errasynth")
                               && zones >= preset_assets::kFoldAtZones;

            if (! folds)
            {
                safe->selection_->save (safe->proc_, file);
                safe->refresh();
                return;
            }

            const juce::File sidecar = preset_assets::sidecarFor (file);
            juce::AlertWindow::showAsync (
                juce::MessageBoxOptions()
                    .withIconType (juce::MessageBoxIconType::QuestionIcon)
                    .withTitle ("Two files")
                    .withMessage (juce::String (zones) + " zones.\n\n"
                                  "The audio goes to " + sidecar.getFileName()
                                  + "/ beside the preset, and the preset keeps a "
                                    "reference to it rather than carrying the samples.\n\n"
                                  "Keep the two together when you move or copy it.")
                    .withButton ("Save as folder")
                    .withButton ("Cancel")
                    .withAssociatedComponent (safe.getComponent()),
                [safe, file] (int chosen)
                {
                    if (safe == nullptr || chosen != 1)
                        return;
                    safe->selection_->save (safe->proc_, file);
                    safe->refresh();
                });
        });
    }

    void PresetBar::mouseDown (const juce::MouseEvent& e)
    {
        //  The strip's word opens the report REPORT opens. It is a verdict; the
        //  reason is written down in one place, and this is the shortest way to
        //  it from the verdict itself.
        if (e.eventComponent == &notice_)
        {
            if (onReport != nullptr)
                onReport();
            return;
        }

        if (e.eventComponent != &preset_)
            return;

        // Two zones in one field. The chevron at the right end is the mark every
        // dropdown uses, so it keeps opening the menu; the name itself opens the
        // PRESETS page, which is the one surface that can show a 7916 entry
        // library whole. The chevron is drawn at presetField_.getRight() - 11
        // with a half-width of 4 (see paint), so 18 from the right edge covers
        // it with a little room for the pointer.
        if (e.getPosition().x >= preset_.getWidth() - 18)
            showBrowser();
        else if (onBrowseLibrary != nullptr)
            onBrowseLibrary();
    }

    // The field's own hover. A juce::Button would do this for itself, but the
    // name has to keep the label's text style, so the box behind it is ours to
    // draw and its two states are ours to track.
    //
    // These arrive here because preset_ is registered as a mouse listener (see
    // the constructor), which forwards enter/exit as well as clicks - so each
    // one has to ask which component it came from. Only the field lights up:
    // hovering the arrows is the arrows' own business.
    void PresetBar::mouseEnter (const juce::MouseEvent& e)
    {
        if (e.eventComponent == &preset_ && ! presetHover_)
        {
            presetHover_ = true;
            repaint (presetField_);
        }
    }

    void PresetBar::mouseExit (const juce::MouseEvent& e)
    {
        if (e.eventComponent == &preset_ && presetHover_)
        {
            presetHover_ = false;
            repaint (presetField_);
        }
    }

    std::vector<ErraSynthAudioProcessor::PresetEntry> PresetBar::scanPresets()
    {
        // The library, not "wherever the last save or load happened to be".
        // This list has to be the one the AI's `preset list` sees, and it has to
        // survive the user opening a preset from outside the library - which
        // used to move lastPresetDir and silently empty the browser.
        //
        // Navigation needs paths and ordering only.
       #if JUCE_WINDOWS
        if (! libraryIndex_) libraryIndex_ = erraindex::Client::acquire();
        libraryIndex_->poll (true);
        return libraryIndex_->rows;
       #else
        return ErraSynthAudioProcessor::scanPresetLibrary (true);
       #endif
    }

   #if JUCE_WINDOWS
    bool PresetBar::stepStillCurrent() const
    {
        return stepTargetCurrent() && ! retryStep_ && deferredEdit_ == proc_.previewEditEpoch();
    }

    bool PresetBar::stepTargetCurrent() const
    {
        return isShowing() && deferredImport_ == proc_.lastImportSeq.load()
            && deferredRestore_ == proc_.restoredStateSerial()
            && deferredGeneration_ == proc_.presetLibraryGeneration();
    }

    bool PresetBar::controlsUnchanged() const
    {
        const auto& controls = proc_.getParameters();
        if (deferredValues_.size() != (size_t) controls.size()) return false;
        for (int i = 0; i < controls.size(); ++i)
            if (controls[i]->getValue() != deferredValues_[(size_t) i]) return false;
        return true;
    }

    bool PresetBar::cancelPendingStep()
    {
        if (! deferredStep_) return false;
        deferredStep_ = 0;
        return true;
    }
   #endif

    void PresetBar::stepPreset (int delta)
    {
       #if JUCE_WINDOWS
        if (proc_.rejectPresetDuringWrite())
        {
            cancelPendingStep();
            stepNoticeAt_ = 0;
            return;
        }
       #endif
        const auto list = scanPresets();
       #if JUCE_WINDOWS
        stepNoticeAt_ = 0;
        const auto clickTime = juce::Time::getMillisecondCounter();
        if (deferredStep_ && stepStillCurrent() && controlsUnchanged()
            && clickTime - deferredAt_ < 2000
            // poll(true) may finish before the next refresh. Revalidate only the old steps.
            && proc_.deferredStepSafety() == ErraSynthAudioProcessor::StepSafety::ready
            && stepStillCurrent())
            delta = juce::jlimit (-64, 64, delta + deferredStep_);
        deferredAt_ = clickTime;
        deferredImport_ = proc_.lastImportSeq.load();
        deferredEdit_ = proc_.previewEditEpoch();
        deferredRestore_ = proc_.restoredStateSerial();
        retryStep_ = false;
        deferredGeneration_ = proc_.presetLibraryGeneration();
        deferredMenu_ = false;
        deferredStep_ = ! libraryIndex_->ready && libraryIndex_->pending ? delta : 0;
        // Host automation bypasses the editor's edit epoch. Read the base
        // parameters on a cold click and on completion, never on audio blocks.
        if (deferredStep_)
        {
            using Safety = ErraSynthAudioProcessor::StepSafety;
            const auto safety = proc_.deferredStepSafety();
            if (safety == Safety::inactive) { cancelPendingStep(); return; }
            retryStep_ = safety != Safety::ready;
            deferredValues_.clear();
            deferredValues_.reserve ((size_t) proc_.getParameters().size());
            for (auto* control : proc_.getParameters())
                deferredValues_.push_back (control->getValue());
        }
       #endif
        if (list.empty())
        {
           #if JUCE_WINDOWS
            if (libraryIndex_->failed && onBrowseLibrary) onBrowseLibrary();
           #endif
            return;
        }

        selection_->sync (proc_);
        const int idx = selection_->indexIn (list);
        const int count = (int) list.size();
        if (delta == 0) return;
        const int base = idx < 0 ? (delta > 0 ? -1 : 0) : idx;
        const int next = (base + delta % count + count) % count;
        selection_->load (proc_, list[(size_t) next].file);
        refresh();
    }

    void PresetBar::loadDefaultPreset()
    {
        //  The file logic lives on the processor because it needs the compiled-in
        //  factory patch: prefer the library's Default.errasynth (a user who
        //  edited one gets their version back), otherwise write the factory one
        //  and load it. The old version returned silently when the file was
        //  absent - and a library with any preset of its own never gets seeded,
        //  so on a real library that was every click.
        if (proc_.loadFactoryDefaultPreset())
            proc_.notifyEditorPresetLoaded();
        refresh();
    }

    // What a menu item says.  A display name is the root, the path within it and
    // the name joined by '/', so the item itself wants only the last piece - the
    // folder is either the submenu above it or the root heading.
    static juce::String presetLeafName (const juce::String& displayName)
    {
        const int slash = displayName.lastIndexOfChar ('/');
        return slash < 0 ? displayName : displayName.substring (slash + 1);
    }

    // The folder a preset sits in, within its root, as components.
    static juce::StringArray presetFolderParts (const juce::String& relPath)
    {
        const int slash = relPath.lastIndexOfChar ('/');
        return juce::StringArray::fromTokens (
            slash < 0 ? juce::String() : relPath.substring (0, slash), "/", "");
    }

    // The browser's one non-preset item.  Negative so it can never collide with
    // the "index into the list + 1" that preset items use.
    static const int kLibrarySettingsItem = -1;

    void PresetBar::showBrowser()
    {
        // A copy per invocation: the popup outlives this click.  The scan is no
        // longer "one directory, no recursion" - it is four roots and several
        // thousand files.
        const auto list = scanPresets();
       #if JUCE_WINDOWS
        stepNoticeAt_ = 0;
        deferredAt_ = juce::Time::getMillisecondCounter();
        deferredImport_ = proc_.lastImportSeq.load();
        deferredStep_ = 0;
        deferredMenu_ = ! libraryIndex_->ready && libraryIndex_->pending;
       #endif
        if (list.empty())
        {
           #if JUCE_WINDOWS
            if (libraryIndex_->failed && onBrowseLibrary) onBrowseLibrary();
           #endif
            return;
        }

        selection_->sync (proc_);
        const int current = selection_->indexIn (list);

        // Two levels - the root, then the folder inside it - because one level
        // does not fit.  Listing a root's presets 20 to a column needs 209
        // columns for the Serum 2 library, and a PopupMenu clamps its columns to
        // what fits the monitor (~85 here): the rest of the library is not off
        // screen, it is unreachable.  The folder level bounds every menu at nine
        // columns, since the widest folder in any of these libraries holds 165
        // presets.
        juce::PopupMenu menu;
        for (const auto& root : ErraSynthAudioProcessor::presetRoots())
        {
            std::vector<int> indices;
            for (int i = 0; i < (int) list.size(); ++i)
                if (list[(size_t) i].library == root.name)
                    indices.push_back (i);

            if (indices.empty())
                continue;   // installed but empty - or not installed at all

            // Grouped by folder.  `list` is in name order and a name begins with
            // its path, so a folder's presets arrive together; the map just
            // remembers where each folder's row of the vector went.
            std::vector<std::pair<juce::StringArray, std::vector<int>>> folders;
            std::vector<int> atRoot;
            juce::HashMap<juce::String, int> seen;

            for (int i : indices)
            {
                const juce::StringArray parts = presetFolderParts (list[(size_t) i].relPath);
                if (parts.isEmpty() || parts[0].isEmpty())
                {
                    atRoot.push_back (i);
                    continue;
                }

                const juce::String key = parts.joinIntoString ("/");
                if (! seen.contains (key))
                {
                    seen.set (key, (int) folders.size());
                    folders.push_back ({ parts, {} });
                }
                folders[(size_t) seen[key]].second.push_back (i);
            }

            // The directory prefix every folder here shares is the same word
            // repeated once per folder, so it is dropped - but never the last
            // component, or a root whose presets all live in one folder would
            // have a submenu with no name.
            juce::StringArray shared;
            if (! folders.empty() && ! folders.front().first.isEmpty())
            {
                shared = folders.front().first;
                for (const auto& f : folders)
                    for (int i = 0; i < shared.size(); ++i)
                        if (i >= f.first.size() || f.first[i] != shared[i])
                        {
                            shared.removeRange (i, shared.size() - i);
                            break;
                        }
            }

            juce::PopupMenu sub;

            for (int i : atRoot)
                sub.addItem (i + 1, presetLeafName (list[(size_t) i].name), true,
                             i == current);

            int rows = atRoot.empty() ? 0 : 1;
            for (const auto& f : folders)
            {
                const auto& ids = f.second;
                const int drop = juce::jmin (shared.size(), f.first.size() - 1);
                const juce::String label =
                    f.first.joinIntoString ("/", drop, f.first.size() - drop);

                juce::PopupMenu pack;
                for (size_t k = 0; k < ids.size(); ++k)
                {
                    pack.addItem (ids[k] + 1, presetLeafName (list[(size_t) ids[k]].name), true,
                                  ids[k] == current);
                    if ((int) k % 20 == 19)
                        pack.addColumnBreak();
                }

                sub.addSubMenu (label + "  (" + juce::String ((int) ids.size()) + ")", pack);

                // A root can hold a hundred folders (Serum 2 has 138), so this
                // level wraps too rather than running off the bottom.
                if (++rows % 30 == 0)
                    sub.addColumnBreak();
            }

            menu.addSubMenu (root.name + "  (" + juce::String ((int) indices.size()) + ")", sub);
        }

        menu.addSeparator();
        menu.addItem (kLibrarySettingsItem, "Library settings...");

        osui::menu::show (menu, preset_,
                          [safe = juce::Component::SafePointer (this), list] (int id)
        {
            if (safe == nullptr)
                return;

            if (id == kLibrarySettingsItem)
            {
                // Same overlay the SETTINGS button opens; the menu item is here
                // because a missing library is noticed while looking at the
                // browser, not while looking at the bar.
                if (safe->onSetup != nullptr)
                    safe->onSetup();
                return;
            }

            if (id <= 0 || id > (int) list.size())
                return;
            safe->selection_->load (safe->proc_, list[(size_t) (id - 1)].file);
            safe->refresh();
        });
    }

    void PresetBar::refresh()
    {
        const bool playing = proc_.demoPreviewActive();
        if (playing != demoStop_.isVisible())
        {
            demoStop_.setVisible (playing);
            resized();
            repaint (presetGroup_);
        }
        if (playing)
        {
            const auto data = proc_.presetDemo();
            const auto ppq = proc_.demoPreviewPpq();
            demoStop_.showProgress (data && ppq >= 0 ? DemoTransport::fraction (*data, ppq) : -1.f);
        }
       #if JUCE_WINDOWS
        if (libraryIndex_ && (libraryIndex_->pending || deferredMenu_ || deferredStep_))
        {
            libraryIndex_->poll (false);
            using Safety = ErraSynthAudioProcessor::StepSafety;
            if (deferredStep_)
            {
                const auto safety = proc_.deferredStepSafety();
                if (proc_.presetWriteRefusedAt() || ! stepTargetCurrent() || safety == Safety::inactive)
                    cancelPendingStep();
                else if (safety != Safety::ready || deferredEdit_ != proc_.previewEditEpoch())
                    retryStep_ = true; // sticky until a new explicit click
            }
            if (! libraryIndex_->pending || libraryIndex_->ready)
            {
                auto delta = deferredStep_;
                auto menu = deferredMenu_;
                deferredStep_ = 0;
                deferredMenu_ = false;
                // A late disk reply must not undo a more recent preset choice.
                if (libraryIndex_->failed && (delta || menu) && onBrowseLibrary)
                    onBrowseLibrary();
                if (libraryIndex_->ready && isShowing()
                    && deferredImport_ == proc_.lastImportSeq.load())
                {
                    // A deliberate step follows the index lifetime. A popup
                    // must still expire before it can steal focus much later.
                    if (delta)
                    {
                        const bool unchanged = ! retryStep_ && controlsUnchanged();
                        const auto safety = proc_.deferredStepSafety();
                        if (stepTargetCurrent() && safety != Safety::inactive)
                        {
                            if (unchanged && safety == Safety::ready && stepStillCurrent())
                                stepPreset (delta);
                            else
                            {
                                proc_.rejectPresetDuringWrite();
                                stepNoticeAt_ = juce::Time::getMillisecondCounter();
                            }
                        }
                    }
                    else if (menu && juce::Time::getMillisecondCounter() - deferredAt_ < 2000) showBrowser();
                }
            }
        }
       #endif
        auto name = proc_.engine().getPresetName();
       #if JUCE_WINDOWS
        if (const auto rejected = proc_.presetWriteRefusedAt();
            rejected != 0 && juce::Time::getMillisecondCounter() - rejected < 3500)
            name = proc_.presetWriteReason();
        else if (deferredStep_) name = "Loading presets... (Esc)";
        else if (stepNoticeAt_ != 0)
        {
            if (! stepTargetCurrent() || juce::Time::getMillisecondCounter() - stepNoticeAt_ >= 3000
                || proc_.deferredStepSafety() == ErraSynthAudioProcessor::StepSafety::inactive)
                stepNoticeAt_ = 0;
            else
            {
                static const bool zh = juce::SystemStats::getUserLanguage().startsWithIgnoreCase ("zh");
                name = zh ? juce::String::fromUTF8 ("未切换，请重按") : "Not switched. Press again";
            }
        }
       #endif
        if (preset_.getText() != name)
            preset_.setText (name.isEmpty() ? juce::String ("Init") : name, juce::dontSendNotification);

        //  There is no status line any more. The strip at the end of this row
        //  used to say in a sentence what the last load did, and it was read
        //  once and then sat there forever. It now says one word, only when
        //  something went wrong, and only for four seconds (see updateNotice).
        updateReportButton();

        // After the report, because the word to show is chosen from what the
        // report just measured: a load that landed with something missing is
        // PARTIAL, and "missing" is the report's `major`, not its total.
        updateNotice();

        // The MPE gate can be moved by things that never touch this bar: the
        // host restoring a project, the control port, a preset load. Poles
        // itself on a cheap read and repaints only when the value moved.
        updateMpeButton();

        // Same argument: the stack is moved by Ctrl+Z, by the control port and
        // by a project load, none of which go through this bar.
        updateUndoButtons();
    }

    void PresetBar::updateUndoButtons()
    {
        //  Two comparisons on a deque cursor, not a query of anything. Both
        //  calls no-op inside Component::setEnabled when the answer has not
        //  changed, so the 20 Hz refresh repaints nothing until the stack
        //  actually moves - which is the whole reason this does not need a
        //  listener on osundo::History.
        undo_.setEnabled (proc_.canUndo());
        redo_.setEnabled (proc_.canRedo());
    }

    //  How long the word stays and how long it takes to go. Four seconds is
    //  long enough that a user who looked away for one still catches it, and the
    //  fade is short enough to read as "that was temporary" and long enough not
    //  to pop. Both are in milliseconds because that is what Time returns.
    static const juce::uint32 kNoticeHoldMs = 4000, kNoticeFadeMs = 400;

    //  The strip's whole behaviour, in one place: silence, or one word for four
    //  seconds, then a fade of four tenths.
    //
    //  What it may say is deliberately narrow. A refusal says FAILED in red; a
    //  load that landed but lost something says PARTIAL in amber; everything
    //  else - a save, a sliced sample, a generated clip, a load that arrived
    //  whole - says nothing. That is the line the old status line crossed: it
    //  printed a sentence for every event, including the ones the REPORT button
    //  ten pixels to its right already counted, and a row that speaks constantly
    //  is a row nobody reads.
    //
    //  Nothing polls: refresh() runs at 20 Hz anyway, and the only two things
    //  this asks for are a sequence number and a clock.
    void PresetBar::updateNotice()
    {
        const auto seq = proc_.lastImportSeq.load();
        const juce::uint32 now = juce::Time::getMillisecondCounter();

        //  A word that is up is left up until its time is out.
        if (seq == noticeSeq_)
        {
            if (noticeStart_ == 0)
                return;                     // at rest: nothing drawn, nothing read

            const juce::uint32 elapsed = now - noticeStart_;
            if (elapsed >= kNoticeHoldMs + kNoticeFadeMs)
            {
                noticeStart_ = 0;           // the at-rest value this field doubles as
                notice_.setVisible (false);
                return;
            }

            //  Full strength through the hold, then linearly to nothing across
            //  the fade. Alpha comes off the base colour rather than off the last
            //  tick's, so eight steps do not compound into a curve.
            const float alpha = elapsed <= kNoticeHoldMs
                                    ? 1.0f
                                    : 1.0f - (float) (elapsed - kNoticeHoldMs) / (float) kNoticeFadeMs;
            notice_.setColour (juce::Label::textColourId,
                               noticeBaseColour().withMultipliedAlpha (alpha));
            return;
        }

        //  A message arrived. Whatever was showing is replaced, not queued: two
        //  words at once in an 88px strip is one word too many.
        noticeSeq_ = seq;

        juce::String word;
        if (proc_.lastImportKind == ErraSynthAudioProcessor::ImportKind::failed)
            word = "FAILED";
        else if (proc_.lastImportKind == ErraSynthAudioProcessor::ImportKind::loaded
                 && reportMajor_ > 0)
            word = "PARTIAL";

        if (word.isEmpty())
        {
            noticeStart_ = 0;
            notice_.setVisible (false);
            return;
        }

        noticePartial_ = (word == "PARTIAL");
        notice_.setText (word, juce::dontSendNotification);
        //  The sentence the word stands for. Without it the strip is a verdict
        //  with no reason, which is the complaint that retired the old line.
        notice_.setTooltip (proc_.lastImportMessage);
        notice_.setColour (juce::Label::textColourId, noticeBaseColour());
        //  Never 0: that value is "at rest", and this field carries both.
        noticeStart_ = juce::jmax ((juce::uint32) 1, now);
        notice_.setVisible (true);
    }

    juce::Colour PresetBar::noticeBaseColour() const
    {
        return noticePartial_ ? juce::Colour (osui::kMinor) : juce::Colour (osui::kDanger);
    }

    // The bar's button faces. One list, called from the constructor and from
    // refreshSkinColours(), so a button added later cannot be in one and not the
    // other - which is the whole reason these are not restated per button.
    void PresetBar::applyButtonFaces()
    {
        const juce::Colour face = barButtonFace();

        for (auto* b : { &import_, &save_, &setup_, &mascot_, &size_, &skin_, &mpe_, &report_,
                         &prev_, &next_ })
            b->setColour (juce::TextButton::buttonColourId, face);

        //  The two arrows light *inside* the preset body, so their lit patch has
        //  to come from that body's colour rather than from the bar's - under neu
        //  the bar's own face is the same value as the bar itself, which inside a
        //  kHeadingBg groove would be a lit patch with no contrast at all.
        for (auto* b : { &prev_, &next_ })
            b->setColour (juce::TextButton::buttonColourId,
                          osui::kHeadingBg.brighter (0.20f));
    }

    // SkinAware. The bar's colours here are computed - the faces, and the
    // report and mascot buttons, which paint from runtime state - so none of
    // them can be recorded as a slot and re-read from the table.
    void PresetBar::refreshSkinColours()
    {
        applyButtonFaces();

        // Forced: a skin moves no badge fingerprint, so the early-out in
        // updateReportButton would leave the report button in the old palette.
        updateReportButton (true);
        updateMascotButton();
        // Forced for the same reason the report button is: applyButtonFaces()
        // has just put the plain face back under a button that may be lit.
        updateMpeButton (true);

        //  The three history controls paint from the table on every paint, so a
        //  repaint is the whole of what they need - but nothing else on the bar
        //  repaints them, and a skin change is the one moment their colour moves
        //  without their enabled state doing so too.
        undo_.repaint();
        default_.repaint();
        redo_.repaint();

        //  And the strip, while a word is up: its colour is computed from the
        //  last load's outcome rather than recorded, so nothing else puts it
        //  back - updateNotice touches it on arrival and while it fades, and a
        //  skin change is neither.
        if (noticeStart_ != 0)
            notice_.setColour (juce::Label::textColourId, noticeBaseColour());
    }

    // What the report button says. Three states, not two:
    //
    //   nothing to report   a plain REPORT, in the same colour as IMPORT
    //   mapped differently  "! n" in amber
    //   lost something      "! n" in red
    //
    // The user's preference only silences the last two. It never hides the
    // button and never empties it, because "stop telling me" and "take away my
    // way to look" are different requests and only the first was asked for.
    void PresetBar::updateReportButton (bool force)
    {
        // refresh() runs at 20 Hz. Rebuilding the report that often would be
        // wasted work - it can only change when an import rewrites the three
        // lists - so the rebuild is gated on a cheap fingerprint of them. A skin
        // change is the one caller that has to get past the gate without moving
        // it (see refreshSkinColours).
        const juce::String key = juce::String ((int) proc_.lastImportNotes.size()) + "/"
                               + juce::String ((int) proc_.lastImportDropped.size()) + "/"
                               + juce::String ((int) proc_.lastImportMissing.size()) + "/"
                               + proc_.lastImportMessage + "/"
                               + (osui::UiSettings::get().flagImportGaps() ? "1" : "0");
        if (! force && key == badgeKey_)
            return;
        badgeKey_ = key;

        const auto report = importreport::build (proc_.lastImportNotes,
                                                 proc_.lastImportDropped,
                                                 proc_.lastImportMissing);
        reportTotal_ = report.total;
        //  Kept for updateNotice, which asks a different question of the same
        //  report: not "how much is there to read" but "did the load lose
        //  anything". `major` is exactly that - minor means mapped differently,
        //  major means gone.
        reportMajor_ = report.majorCount;
        const bool speak = osui::UiSettings::get().flagImportGaps() && ! report.empty();
        const bool lost = report.worst == importreport::Severity::major;

        report_.getProperties().set ("barFace", speak ? "alert" : "quiet");
        report_.setButtonText (speak ? ("! " + juce::String (report.total))
                                     : juce::String ("REPORT"));
        report_.setColour (juce::TextButton::buttonColourId,
                           speak ? (lost ? osui::kDanger : reportui::kMinor) : osui::kHeadingBg);
        report_.setColour (juce::TextButton::textColourOffId,
                           speak ? osui::kFieldBgDeep
                                 : osui::kBodyText.withAlpha (0.8f));
    }

    void PresetBar::resized()
    {
        auto r = getLocalBounds().reduced (osui::metrics::kPageEdgeX,
                                           osui::metrics::kPageEdgeY);
        using namespace osui::metrics;
        setup_.setBounds (r.removeFromLeft (80));
        r.removeFromLeft (kGapSection);
        import_.setBounds (r.removeFromLeft (68));
        r.removeFromLeft (kGapRow);
        save_.setBounds (r.removeFromLeft (56));

        mascot_.setBounds (r.removeFromRight (68));
        r.removeFromRight (kGapRow);
        size_.setBounds (r.removeFromRight (76));
        r.removeFromRight (kGapRow);
        skin_.setBounds (r.removeFromRight (50));
        r.removeFromRight (kGapSection);
        mpe_.setBounds (r.removeFromRight (46));
        r.removeFromRight (kGapSection);

        // Centre on the window, including the arrow pair. Transient notices
        // use the space beside REPORT without shifting the preset.
        constexpr int arrow = 22, def = 26, report = 66;
        constexpr int history = 2 * kGapGroup + def + 2 * arrow + kGap;
        const int centre = getWidth() / 2;
        const int half = juce::jmax (0, juce::jmin (156, centre - r.getX() - 64 - report - kGapGroup,
                                                    r.getRight() - centre - history));
        auto left = r.removeFromLeft (centre - half - r.getX());
        left.removeFromRight (kGapGroup);
        report_.setBounds (left.removeFromRight (report));
        notice_.setBounds (left);

        presetGroup_ = r.removeFromLeft (2 * half);
        presetField_ = presetGroup_;
        prev_.setBounds (presetField_.removeFromLeft (arrow));
        next_.setBounds (presetField_.removeFromRight (arrow));
        presetField_.reduce (kGap, 0);
        if (demoStop_.isVisible())
            demoStop_.setBounds (presetField_.removeFromLeft (58));
        preset_.setBounds (presetField_);

        r.removeFromLeft (kGapGroup);
        default_.setBounds (r.removeFromLeft (def));
        r.removeFromLeft (kGapGroup);
        undo_.setBounds (r.removeFromLeft (arrow));
        r.removeFromLeft (kGap);
        redo_.setBounds (r.removeFromLeft (arrow));
    }

    void PresetBar::showSizeMenu()
    {
        // The step the user picked, not the one on screen: a tick means "this is
        // what I asked for". When the display cannot hold it, the pair - a tick
        // on the large step and a smaller number on the button - is how a user
        // tells "the screen clamped it" apart from "the setting was lost".
        const float current = osui::UiSettings::get().uiScale();

        //  A step too tall for this display is greyed rather than hidden. Hiding
        //  it would make the list four entries on a laptop and five on a
        //  desktop, with nothing to say why; a greyed number next to the tick
        //  explains the smaller number on the button in one glance.
        const float fits = osui::uiScaleThatFits (*this, osui::kUiScales.back());

        juce::PopupMenu menu;
        for (int i = 0; i < (int) osui::kUiScales.size(); ++i)
        {
            const float s = osui::kUiScales[(size_t) i];
            const bool room = s <= fits + 0.001f;
            menu.addItem (i + 1, juce::String (juce::roundToInt (s * 100.0f)) + "%",
                          room, juce::approximatelyEqual (s, current));
        }

        if (fits < osui::kUiScales.back() - 0.001f)
            menu.addSectionHeader ("greyed = taller than this screen");

        osui::menu::show (menu, size_,
                          [safe = juce::Component::SafePointer (this)] (int choice)
        {
            if (safe == nullptr || choice <= 0)
                return;

            if (safe->onScale != nullptr)
                safe->onScale (osui::kUiScales[(size_t) (choice - 1)]);

            // The editor's setUiScale snaps and may refuse the value, so the
            // button reads the step back from the preference that actually took
            // it rather than from the menu item that asked.
            safe->updateSizeButton();
        });
    }

    void PresetBar::updateSizeButton (float inForce)
    {
        // Two answers, and they are not always the same number: the step the
        // user chose (the setting) and the scale actually on screen, which a
        // host can have changed by resizing the view. The button reports what is
        // in force, because that is what it is next to - a readout that said
        // 100% over a window drawn at 155% would be the one wrong number here.
        const float s = inForce >= 0.0f ? inForce : osui::UiSettings::get().uiScale();
        size_.setButtonText ("SIZE " + juce::String (juce::roundToInt (s * 100.0f)) + "%");
    }

    void PresetBar::updateSkinButton()
    {
        // A missing file may have left us wearing the fallback.
        const auto name = ostheme::loadedName();

        // The label is the word alone. A skin's name is the author's to choose
        // and there is 60px to print it in, so any name long enough to be worth
        // reading is a name that would run out of its own button - and a clipped
        // word is worse than no word. What the button is *for* is the part that
        // has to fit; which skin is in force is answered by the window itself.
        skin_.setButtonText ("SKIN");
        skin_.setTooltip ("Skin: " + name + "   (click to change it)");
    }

    // ---- the SKIN menu's two non-skin entries -------------------------------
    //  Above the list's own 1..n, so a skin can never take one of these ids,
    //  and named so the lambda below reads as what it does rather than as two
    //  magic numbers.
    enum SkinMenuIds
    {
        kSkinMenuOpenDesigner = 9001,
        kSkinMenuOpenFolder   = 9002
    };

    void PresetBar::showSkinMenu()
    {
        // Same shape as the size menu, and the list is read the same way: from
        // disk, every time it is opened, so a skin dropped into the folder shows
        // up without restarting the plugin.
        auto names = ostheme::listSkins (ErraSynthAudioProcessor::erraSynthSkinsDir());
        const auto current = ostheme::loadedName();
        if (names.size() > 1 && current != ostheme::kStockSkinName)
            names.removeString (ostheme::kStockSkinName);

        juce::PopupMenu menu;
        for (int i = 0; i < names.size(); ++i)
            menu.addItem (i + 1, names[(size_t) i], true, names[(size_t) i] == current);

        // Two entries that are not skins, under a separator rather than mixed
        // into the list: one is a skin and the other is where skins come from,
        // and a menu that ran them together would make them look alike.
        menu.addSeparator();
        menu.addItem (kSkinMenuOpenDesigner, "Open skin designer");
        menu.addItem (kSkinMenuOpenFolder,   "Open skin folder");

        osui::menu::show (menu, skin_,
                          [safe = juce::Component::SafePointer (this), names] (int choice)
        {
            if (safe == nullptr || choice <= 0)
                return;

            if (choice == kSkinMenuOpenDesigner)
            {
                if (safe->onOpenDesigner != nullptr)
                    safe->onOpenDesigner();
                return;
            }

            if (choice == kSkinMenuOpenFolder)
            {
                // The folder the list was read from, created if this is the
                // first skin anybody has gone looking for: an author handed an
                // explorer window pointing at a directory that does not exist
                // has been told nothing at all.
                auto dir = ErraSynthAudioProcessor::erraSynthSkinsDir();
                dir.createDirectory();
                dir.revealToUser();
                return;
            }

            if (choice > names.size())
                return;

            const auto chosen = names[(std::size_t) (choice - 1)];

            // Loaded and applied to the window that is up, not written down for
            // the next launch. The bar cannot do this itself - what has to be
            // put right is the editor's body and the LookAndFeel - so it asks,
            // and gets back either "" or the reason it did not happen.
            //
            // A failure is the only thing that speaks here. The window itself is
            // the confirmation that a switch worked: every pixel of it moved.
            // Popping "skin applied" over a window that has just repainted would
            // be a dialog about something the user is already looking at.
            const auto problem = safe->onSkinChosen != nullptr
                                    ? safe->onSkinChosen (chosen)
                                    : juce::String ("no handler for skin changes");

            if (problem.isEmpty())
                return;

            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                    "Skin: " + chosen,
                                                    problem, "OK",
                                                    safe.getComponent());
        });
    }

    // The button is a lamp rather than a latch: it shows whether the window is
    // up, and the editor calls this immediately after it has changed that.
    // Reading a preference here instead would let the two disagree the first
    // time a close came from somewhere other than this button.
    void PresetBar::updateMascotButton()
    {
        const bool up = osui::UiSettings::get().mascotOn();

        //  Lit is a *pressed* body here, not a lit one - no colour at all. MASCOT
        //  controls a window on the desktop, and the accent on this bar means
        //  "this belongs to the patch you are editing", which is a sentence only
        //  MPE can say. Until now both were filled with the same accent, so the
        //  bar had two lights with two different meanings and no way to tell them
        //  apart (see barPressed in the LookAndFeel for the drawing).
        //
        //  The face itself is left alone: applyButtonFaces() owns it, and this
        //  used to overwrite it - which is why a skin change had to force a
        //  second pass over this one button.
        //
        //  The unlit word went to kHeadingText at 0.72 rather than the kBody it
        //  was on. kBody is the "unfilled slider" slot, which under the shipped
        //  skin is a near-white - composited over this bar it came out at
        //  #C4CDDC, so "the mascot is off" was spelled in a grey you can barely
        //  see, and a control you cannot see is not a control you can switch on.
        //  0.72 of the heading text lands on the grey REPORT already uses.
        mascot_.getProperties().set ("barFace", up ? "active" : "quiet");
        mascot_.getProperties().set ("barPressed", up);
        mascot_.setColour (juce::TextButton::textColourOffId,
                           up ? osui::kHeadingText
                              : osui::kHeadingText.withAlpha (0.72f));
        mascot_.repaint();
    }

    // The one button on this bar whose value belongs to the patch rather than to
    // the editor. `mpe_enabled` is an engine control: the host saves it, the
    // control port writes it, and a preset can carry it in. None of those go
    // through this class, so reading it here - once per refresh - is the only
    // way the button can be right for all of them.
    bool PresetBar::mpeOn()
    {
        return osui::engineRawValue (proc_, "mpe_enabled") > 0.5f;
    }

    void PresetBar::toggleMpe()
    {
        const bool want = ! mpeOn();

        //  Through setControlValue rather than the control itself: that is what
        //  pushes the flag into MidiManager (PluginProcessor::syncMpeFromControls)
        //  and what tells the host the parameter moved. Writing the value
        //  directly would leave the MIDI layer on its old copy until the next
        //  project load.
        proc_.setControlValue ("mpe_enabled", want ? 1.0f : 0.0f);

        //  Painted from the engine, not from `want`: if the write was refused
        //  (no such control, no engine yet) the button must not claim otherwise.
        updateMpeButton();
    }

    void PresetBar::updateMpeButton (bool force)
    {
        const bool on = mpeOn();

        if (! force && on == mpeLit_)
            return;

        mpeLit_ = on;

        // The accent, and on this bar now the accent alone: MASCOT stopped using
        // it when it became a pressed body (updateMascotButton), which leaves one
        // colour saying one thing - "this belongs to the patch you are editing".
        // Keep the unlit caption legible against the heading background.
        mpe_.setColour (juce::TextButton::buttonColourId,
                        on ? osui::kAccentVoice.base.withAlpha (0.45f) : osui::kHeadingBg);
        mpe_.setColour (juce::TextButton::textColourOffId,
                        on ? osui::kHeadingText : osui::kBodyText);
        mpe_.repaint();
    }

    void PresetBar::paint (juce::Graphics& g)
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
        g.fillAll (osui::kWidgetBg);

        // With neu there is no rule under the bar: a line is exactly the border
        // this style does not have, and the page below already reads as a
        // separate surface because it is shaded as one.
        if (! neu::on())
        {
            g.setColour (osui::kBody.withAlpha (0.5f));
            g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
        }

        // ---- the preset group: one body, three hit targets --------------------
        //  What this replaces was three buttons each drawing its own face - a
        //  field around the name, a body under each arrow - so nothing on screen
        //  said the arrows act on the name. They are 4px apart and always have
        //  been; what was missing was something for the 4px to be *inside*.
        auto divider = [&] (const juce::Component& left, const juce::Component& right)
        {
            if (left.getBounds().isEmpty() || right.getBounds().isEmpty()) return;
            g.setColour (osui::kBorder.withAlpha (0.55f));
            g.fillRect ((left.getRight() + right.getX()) / 2, left.getY() + 4,
                        1, juce::jmax (0, left.getHeight() - 8));
        };
        divider (setup_, import_);
        divider (mpe_, skin_);

        if (! presetGroup_.isEmpty())
        {
            const auto body = presetGroup_.toFloat();

            if (neu::on())
                neu::inset (g, body, 6.0f, osui::kHeadingBg, 0.45f);
            else
            {
                g.setColour (osui::kHeadingBg);
                g.fillRoundedRectangle (body, 6.0f);
            }

            //  Under the flat skin there is no groove for a hover to deepen, so
            //  the segment under the pointer is filled instead - the same
            //  treatment the field had on its own, now confined to its segment
            //  so it cannot swallow the arrows' halves of the body.
            if (! neu::on() && presetHover_)
            {
                g.setColour (osui::kHeadingBg.brighter (0.22f));
                g.fillRoundedRectangle (presetField_.toFloat(), 3.0f);
            }

            //  Two hairlines, sitting in the two 4px gaps resized() leaves, and
            //  inset from the body's top and bottom so they read as divisions
            //  rather than as three separate boxes. Without them the body would
            //  be one long empty field with three words in it.
            g.setColour (osui::kBorder.withAlpha (neu::on() ? 0.50f : 0.75f));
            g.fillRect (prev_.getRight() + 1, presetGroup_.getY() + 4,
                        1, presetGroup_.getHeight() - 8);
            g.fillRect (next_.getX() - 3, presetGroup_.getY() + 4,
                        1, presetGroup_.getHeight() - 8);
        }

        if (! presetField_.isEmpty())
        {
            // A chevron rather than the word "menu": it is the mark every
            // dropdown uses, and at 24px tall a word would not fit beside the
            // name anyway. It lights with the field, because the click that
            // opens the browser is the same click anywhere in the box.
            const float cx = (float) presetField_.getRight() - 11.0f;
            const float cy = (float) presetField_.getCentreY();

            juce::Path chevron;
            chevron.addTriangle (cx - 4.0f, cy - 2.0f,
                                 cx + 4.0f, cy - 2.0f,
                                 cx,        cy + 3.0f);

            g.setColour (osui::kHeadingText.withAlpha (presetHover_ ? 0.95f : 0.7f));
            g.fillPath (chevron);
        }
    }

    // ========================================================================
    //  SettingsOverlay
    // ========================================================================
    // ---- this page's two control kinds -------------------------------------
    //  A capsule switch and a two-tier button. Both read the same theme slots
    //  every other control on the card does, so a skin change moves them with
    //  it, and both are drawn on the neu and the flat path: neu recesses the
    //  track of an off switch, flat outlines it. A control that only looked
    //  right in one of them would be half a control.
    void SettingsOverlay::Controls::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b,
                                                      bool over, bool down)
    {
        ostheme::SectionScope sectionScope (b);   // this paint's region (Theme.h)

        const bool on = b.getToggleState();
        const auto accent = osui::kAccentVoice.base;

        constexpr float trackH = 16.0f;
        constexpr float trackW = 28.0f;
        juce::Rectangle<float> track (0.0f, ((float) b.getHeight() - trackH) * 0.5f, trackW, trackH);

        if (on)
        {
            g.setColour (accent.withAlpha (down ? 0.95f : (over ? 0.92f : 0.82f)));
            g.fillRoundedRectangle (track, trackH * 0.5f);
        }
        else
        {
            //  Off is a groove with an edge, drawn the same way in both styles.
            //  It was neu::inset of kWidgetBg, which on this card's fill was a
            //  switch that could not be seen until you pointed at it - and an
            //  invisible "off" reads as "missing", not as "off".
            g.setColour (osui::kFieldBgDeep);
            g.fillRoundedRectangle (track, trackH * 0.5f);
            g.setColour (osui::kBorder.withAlpha (over ? 0.80f : 0.55f));
            g.drawRoundedRectangle (track.reduced (0.5f), trackH * 0.5f, 1.0f);
        }

        //  The knob is the card's own colour while the switch is on, so it reads
        //  as a hole punched through the lit track - the same "state is a light,
        //  the socket is the control" reading the module lamps already use.
        constexpr float knob = 12.0f;
        const float knobX = on ? track.getRight() - knob - 2.0f : track.getX() + 2.0f;
        g.setColour (on ? osui::kCardBg : osui::kWidgetBg);
        g.fillEllipse (knobX, track.getCentreY() - knob * 0.5f, knob, knob);

        g.setFont (osui::labelFont (10.5f));
        g.setColour (osui::kBodyText.withAlpha (on ? 0.85f : (over ? 0.70f : 0.58f)));
        g.drawText (b.getButtonText(),
                    juce::Rectangle<int> ((int) trackW + 10, 0, b.getWidth() - (int) trackW - 10, b.getHeight()),
                    juce::Justification::centredLeft, true);
    }

    void SettingsOverlay::Controls::drawButtonBackground (juce::Graphics& g, juce::Button& b,
                                                          const juce::Colour& backgroundColour,
                                                          bool over, bool down)
    {
        ostheme::SectionScope sectionScope (b);

        const bool primary = (bool) b.getProperties().getWithDefault ("primary", false);
        const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        constexpr float corner = 4.0f;

        //  The face is still the editor's: barButtonFace() is what decides
        //  whether this skin raises its buttons or draws them flat, and it is
        //  passed in as `backgroundColour` by the caller. These four branches are
        //  the same four the editor's own drawButtonBackground has, because a
        //  second button drawing is unavoidable once one of them needs a rim -
        //  what is avoided here is a second *style*.
        if (osui::neu::on())
            osui::neu::raised (g, r, corner, backgroundColour, down ? 0.35f : 0.60f);
        else
        {
            g.setColour (down ? backgroundColour.brighter (0.22f)
                              : (over ? backgroundColour.brighter (0.11f) : backgroundColour));
            g.fillRoundedRectangle (r, corner);
        }

        //  Two weights, said with one line. A row of three buttons where one of
        //  them is the reason the row exists has to show which one that is; the
        //  primary gets the accent wash (from refreshSkinColours) and a rim in
        //  the accent, the others get a hairline where the card used to end.
        if (primary)
        {
            g.setColour (osui::kAccentVoice.base.withAlpha (over ? 0.55f : 0.38f));
            g.drawRoundedRectangle (r, corner, 1.0f);
        }
        else
        {
            g.setColour (osui::kBorder.withAlpha (over ? 0.50f : 0.30f));
            g.drawRoundedRectangle (r, corner, 1.0f);
        }
    }

    SettingsOverlay::~SettingsOverlay()
    {
        //  Hand every switch back before the look-and-feel goes. Member order
        //  already puts them apart - `controls_` is first, so it dies last - but
        //  a raw pointer that outlives its target is not something to leave to
        //  declaration order alone.
        juce::Component* const owned[] = { &aiAudition_, &aiDeepThink_, &redact_, &importTrace_,
                                           &instanceCards_, &close_, &agentButton_, &openLogs_, &saveDiag_,
                                           &bundleGo_, &bundleBack_,
                                           &startupCard_, &factsChinese_, &checkUpdates_ };
        for (auto* c : owned)
            c->setLookAndFeel (nullptr);
    }

    SettingsOverlay::SettingsOverlay (ErraSynthAudioProcessor& proc)
        : proc_ (proc),
          page_ (proc)
    {
        addAndMakeVisible (page_);
        //  The sheet behind the grid is drawn by the overlay, sized to the grid
        //  (SettingsOverlay::relayout) instead of stretched over the whole
        //  body - so the page must not paint one of its own on top of it.
        page_.setPageFillVisible (false);

        // The six panels the VOICE and MIX tabs used to carry. Grouped here in
        // one place, three across, in the order a session touches them: how
        // notes become voices, how voices glide, the two wheels, what comes
        // out of the synth, what the editor draws, and where each source goes.
        page_.addPanel ("VOICE",      osui::voiceLayout(),      osui::kAccentVoice);
        page_.addPanel ("PORTAMENTO", osui::portamentoLayout(), osui::kAccentVoice);
        page_.addPanel ("WHEELS",     osui::wheelsLayout(),     osui::kAccentVoice);
        page_.addPanel ("GLOBAL",     osui::globalLayout(),     osui::kAccentVoice);
        // the wavetable view switches, moved off the oscillator panels
        page_.addPanel ("DISPLAY",    osui::displayLayout(),    osui::kAccentVoice);
        page_.addPanel ("ROUTING",    osui::mixLayout(),        osui::kAccentVoice);
        page_.setGridColumns (3);

        //  Dials on this overlay are kOverlayCellH tall rather than kGoodCellH:
        //  the plate under the tabs is a fixed 322px and the OSC ADV page asked
        //  346, so its last row's captions were cut and the page grew a
        //  scrollbar for the sake of 24px. Eight off each dial row pays for it
        //  on every page here, and the dial is the only thing on a page that has
        //  pixels to spare - see metrics::kOverlayCellH.
        page_.setKnobCellHeight (osui::metrics::kOverlayCellH);

        //  Ten panels three across is four rows, and the numbers measured at the
        //  width this card actually gives the page (cw 210) are: voice 263,
        //  portamento 105, wheels 105, global 184, display 158, routing 114,
        //  osc adv 330 each, and the MORE catch-all 1040. Three across that is
        //  1841px of panels in a 494px page, so five sixths of SETTINGS sat below
        //  the fold and the whole thing read as one long strip of knobs.
        //
        //  Split by what the panels are for, not by height: the grouping then
        //  survives a panel growing, where a height-driven split would have to
        //  be re-derived every time one did. The first three pages now fit
        //  without scrolling. MORE is the leftovers bin and still scrolls,
        //  which is the right place for the scrolling to be - it is the one
        //  page nobody reads top to bottom.
        setupTabs_.addTab ("VOICE & GLIDE",    osui::kAccentVoice.base);
        setupTabs_.addTab ("OUTPUT & ROUTING", osui::kAccentVoice.base);
        setupTabs_.addTab ("OSC ADV",          osui::kAccentOsc.base);
        setupTabs_.addTab ("MORE",             osui::kAccentVoice.base);
        //  Each label as wide as its own text. Four equal 150px columns in a
        //  980px strip left a third of the strip empty and spread the four
        //  words out until they read as four separate things.
        setupTabs_.setFitToText (true);
        //  A build with no leftover parameters has no MORE panel, so there is
        //  no fourth page. The strip keeps its four labels - it cannot drop
        //  one - so the switch is put back rather than leaving a highlighted
        //  tab over an empty page.
        setupTabs_.onChange = [this] (int index)
        {
            const int pages = juce::jmax (1, page_.groupCount());
            if (index >= pages)
            {
                setupTabs_.setCurrentIndex (pages - 1, false);
                index = pages - 1;
            }

            page_.setActiveGroup (index);
            //  The table's height changed, so everything under it has to move,
            //  not just the surface behind it.
            relayout();
        };
        addAndMakeVisible (setupTabs_);

        //  The ANALYSIS pair used to sit in this card's right column, which is
        //  what made the page three different widths at once: tabs and knobs in
        //  654, the views in 330, and the library rows in 992 across the bottom.
        //  It is not a setting - it is a monitor, and it is on screen the whole
        //  time anyway, because the mascot window is. See MascotBody, which now
        //  draws both views under the character.

        // The library folders the AI's library_* tools browse. Empty means
        // "find it the usual way"; each edit saves straight into UiSettings
        // and the next library command resolves from it - no restart.
        //
        //  A section heading is a heading: same weight as a panel's title, and
        //  brighter than the thing it heads. It used to be 10.5 at 0.6 - the
        //  same size and the same alpha as the explanatory notes under the
        //  switches, which put "LIBRARY" at the bottom of the page's hierarchy
        //  while the note telling you what turning a switch off costs was at the
        //  top of it.
        libTitle_.setFont (osui::valueFont (osui::metrics::kFontTitle));
        ostheme::skinColour (libTitle_, juce::Label::textColourId, osui::kHeadingText);
        libTitle_.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (libTitle_);
        for (auto* tag : { &vitalTag_, &serumTag_, &serum2Tag_, &contentTag_, &generatedTag_ })
        {
            tag->setFont (osui::labelFont (10.5f));
            //  These five words name the row they sit on, so they are read, not
            //  decorative - and 0.62 of kBodyText was 3.0:1. Recorded through
            //  skinColour rather than setColour for the reason
            //  ControlWidgets.h's MenuCell says: a frozen colour survives a skin
            //  change and leaves old ink under the new skin's glyphs.
            ostheme::skinColour (*tag, juce::Label::textColourId, osui::kOffText);
            tag->setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (tag);
        }
        for (auto* ed : { &vitalDir_, &serumDir_, &serum2Dir_, &contentDir_, &generatedDir_ })
        {
            addAndMakeVisible (ed);
            ed->setMultiLine (false, false);
            ed->setFont (osui::labelFont (12.0f));
            //  kFieldBgDeep, not kFieldBg: the shallow one is a shade off the
            //  card, and a field that does not read as a groove reads as a
            //  disabled label. The editor's own LAF already cuts the groove
            //  (fillTextEditorBackground) - what was missing is the depth.
            ed->setColour (juce::TextEditor::backgroundColourId, osui::kFieldBgDeep);
            ed->setColour (juce::TextEditor::textColourId, osui::kBodyText);
            ed->setColour (juce::TextEditor::outlineColourId, osui::kBorder);
            //  A caret and a selection are the only two things that say "you can
            //  type here" before you have typed. Both were the stock V4 blue.
            ed->setColour (juce::CaretComponent::caretColourId, osui::kAccentVoice.base);
            ed->setColour (juce::TextEditor::highlightColourId, osui::kAccentVoice.base.withAlpha (0.22f));
            ed->setColour (juce::TextEditor::highlightedTextColourId, osui::kHeadingText);
        }
        //  The hint inside an empty path box is the only thing naming where the
        //  default lives, and it used to sit at 0.30, then at 0.42 - both under
        //  the readable floor, on the argument that a placeholder is allowed to
        //  be secondary. It is secondary by *disappearing* once something is
        //  typed, not by being unreadable while it is the only text in the box.
        //  The floor tier is the lightest ink that can be read, so that is what a
        //  placeholder takes: 4.5:1 against the field, against the entered
        //  value's 5.5 - a difference the eye reads as greyed, not as broken.
        vitalDir_.setTextToShowWhenEmpty ("(default: Documents/Vital)", osui::kOffText);
        serumDir_.setTextToShowWhenEmpty ("(default: Documents/Xfer/Serum Presets)", osui::kOffText);
        serum2Dir_.setTextToShowWhenEmpty ("(default: Documents/Xfer/Serum 2 Presets)", osui::kOffText);
        // No "Documents/ErraSynth" in the placeholder text: on the one platform
        // where this row matters the resolved folder is not that, and a hint
        // that names the wrong folder is worse than no hint.
        contentDir_.setTextToShowWhenEmpty ("(default: your Documents folder)", osui::kOffText);
        // No path in this hint: the default is inside a tree whose location is
        // itself settable, so naming one would be wrong on the machine where the
        // row above was filled in.
        generatedDir_.setTextToShowWhenEmpty ("(default: Generated inside the content folder)", osui::kOffText);
        vitalDir_.setText (osui::UiSettings::get().vitalDir(), juce::dontSendNotification);
        serumDir_.setText (osui::UiSettings::get().serumDir(), juce::dontSendNotification);
        serum2Dir_.setText (osui::UiSettings::get().serum2Dir(), juce::dontSendNotification);
        contentDir_.setText (osui::UiSettings::get().contentDir(), juce::dontSendNotification);
        generatedDir_.setText (osui::UiSettings::get().generatedDir(), juce::dontSendNotification);
#if ! JUCE_MAC
        vitalDir_.onTextChange = [this] { osui::UiSettings::get().setVitalDir (vitalDir_.getText().trim()); };
        serumDir_.onTextChange = [this] { osui::UiSettings::get().setSerumDir (serumDir_.getText().trim()); };
        serum2Dir_.onTextChange = [this] { osui::UiSettings::get().setSerum2Dir (serum2Dir_.getText().trim()); };
        contentDir_.onTextChange = [this] { osui::UiSettings::get().setContentDir (contentDir_.getText().trim()); };
        generatedDir_.onTextChange = [this] { osui::UiSettings::get().setGeneratedDir (generatedDir_.getText().trim()); };
#endif

        //  The audition switch. On by default, and the default is the point: a
        //  page that can play what it built is the whole difference between this
        //  and a chat window, so the switch removes something rather than adding
        //  it. Written straight into UiSettings, which AiPage reads per request -
        //  so a flip here takes effect on the next message, not on the next
        //  window.
        aiAudition_.setLookAndFeel (&controls_);
        aiAudition_.setToggleState (osui::UiSettings::get().aiAudition(),
                                    juce::dontSendNotification);
        aiAudition_.setTooltip ("off = the AI's note tools are not offered to it at all; "
                                "measure still works, because it plays nothing");
        ostheme::skinColour (aiAudition_, juce::ToggleButton::textColourId, osui::kBodyText, 0.85f);
        ostheme::skinColour (aiAudition_, juce::ToggleButton::tickColourId, osui::kAccentVoice.base);
        ostheme::skinColour (aiAudition_, juce::ToggleButton::tickDisabledColourId, osui::kBodyText, 0.35f);
        aiAudition_.onClick = [this]
        {
            osui::UiSettings::get().setAiAudition (aiAudition_.getToggleState());
        };
        addAndMakeVisible (aiAudition_);

        aiAuditionNote_.setFont (osui::labelFont (10.5f));
        ostheme::skinColour (aiAuditionNote_, juce::Label::textColourId, osui::kOffText);
        aiAuditionNote_.setJustificationType (juce::Justification::centredLeft);
        aiAuditionNote_.setInterceptsMouseClicks (false, false);
        aiAuditionNote_.setText ("Off keeps offline measurement available",
                                 juce::dontSendNotification);
        addAndMakeVisible (aiAuditionNote_);

        //  The same wiring, one row lower. Written into UiSettings rather than
        //  into the page, so a flip here takes effect on the next message - the
        //  provider is rebuilt per request (AiPage::send reads it there), which
        //  is also why this cannot be a switch that needs a restart.
        aiDeepThink_.setLookAndFeel (&controls_);
        aiDeepThink_.setToggleState (osui::UiSettings::get().aiDeepThink(),
                                     juce::dontSendNotification);
        aiDeepThink_.setTooltip ("on = it thinks before answering, through /v1/responses; "
                                 "about five seconds slower per turn, and the only way it can "
                                 "reason while calling a tool. Only OpenAI's own API has that path.");
        ostheme::skinColour (aiDeepThink_, juce::ToggleButton::textColourId, osui::kBodyText, 0.85f);
        ostheme::skinColour (aiDeepThink_, juce::ToggleButton::tickColourId, osui::kAccentVoice.base);
        ostheme::skinColour (aiDeepThink_, juce::ToggleButton::tickDisabledColourId, osui::kBodyText, 0.35f);
        aiDeepThink_.onClick = [this]
        {
            osui::UiSettings::get().setAiDeepThink (aiDeepThink_.getToggleState());
        };
        addAndMakeVisible (aiDeepThink_);

        aiDeepThinkNote_.setFont (osui::labelFont (10.5f));
        ostheme::skinColour (aiDeepThinkNote_, juce::Label::textColourId, osui::kOffText);
        aiDeepThinkNote_.setJustificationType (juce::Justification::centredLeft);
        aiDeepThinkNote_.setInterceptsMouseClicks (false, false);
        aiDeepThinkNote_.setText ("Slower tool calls with reasoning",
                                  juce::dontSendNotification);
        addAndMakeVisible (aiDeepThinkNote_);

       #if JUCE_MAC
        addAndMakeVisible (pickContent_);
        addAndMakeVisible (pickGenerated_);
        pickContent_.onClick = [this] { chooseMacFolder (false); };
        pickGenerated_.onClick = [this] { chooseMacFolder (true); };
        contentDir_.setTooltip ("Choose a writable folder outside the application or plug-in. Clear to restore the default.");
        generatedDir_.setTooltip ("Choose a writable folder for rendered audio. Clear to use the content folder.");
       #endif
        for (auto* st : { &vitalState_, &serumState_, &serum2State_, &contentState_
                        #if JUCE_MAC
                          , &generatedState_
                        #endif
                        })
        {
            st->setFont (osui::labelFont (10.5f));
            st->setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (st);
        }

        // Committed edits re-answer the verdict; keystrokes do not. Each edit
        // changes the roots, which invalidates the scan cache, so refreshing on
        // onTextChange would run a ~750 ms walk per character typed.
        auto wireVerdict = [this] (juce::TextEditor& ed)
        {
            if (&ed != &generatedDir_) ed.setComponentID ("presetLibraryPath");
           #if JUCE_MAC
            auto commit = [this, field = &ed] {
                auto& settings = osui::UiSettings::get();
                const auto text = field->getText().trim();
                if (field == &contentDir_ || field == &generatedDir_)
                {
                    if (text.isNotEmpty() && (! erraMac::absolute (text)
                        || ! erraMac::selectable (juce::File (text), true)))
                    {
                        updateLibraryState();
                        return;
                    }
                    if (field == &contentDir_) settings.setContentDir (text);
                    else settings.setGeneratedDir (text);
                }
                else if (text.isEmpty() || erraMac::absolute (text))
                {
                    if (field == &vitalDir_) settings.setVitalDir (text);
                    if (field == &serumDir_) settings.setSerumDir (text);
                    if (field == &serum2Dir_) settings.setSerum2Dir (text);
                }
                updateLibraryState();
            };
            ed.onReturnKey = commit;
            ed.onFocusLost = commit;
           #else
            ed.onReturnKey = [this] { updateLibraryState(); };
            ed.onFocusLost = [this] { updateLibraryState(); };
           #endif
        };
        wireVerdict (vitalDir_);
        wireVerdict (serumDir_);
        wireVerdict (serum2Dir_);
        wireVerdict (contentDir_);
        wireVerdict (generatedDir_);

        // Deliberately *not* filled in here.  This overlay is built by
        // buildPages(), which the editor constructor calls, so answering the
        // question now would make every plugin instantiation walk the whole
        // library before the window is even up - for a row that starts hidden.
        // openSettings() is the only thing that makes the overlay visible, and
        // that is where the answer belongs.

        // ---- DIAGNOSTICS -------------------------------------------------
        // Everything the plugin writes for a bug report lands in one folder
        // (ErraTrace decides which, per platform); this row names it, opens it,
        // and hands the pile over as a zip.  "Send me your logs" is an
        // instruction that only works on the machines where nothing is wrong,
        // so it becomes a button - and the commit stamp under it is the other
        // half of the same problem, because a report that cannot say which build
        // it came from cannot be acted on.
        diagTitle_.setFont (osui::valueFont (osui::metrics::kFontTitle));
        ostheme::skinColour (diagTitle_, juce::Label::textColourId, osui::kHeadingText);
        diagTitle_.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (diagTitle_);

        const auto logDir = osui::diagnostics::logDirectory();
        logDir_.setMultiLine (false, false);
        logDir_.setReadOnly (true);
        logDir_.setFont (osui::labelFont (12.0f));
        logDir_.setColour (juce::TextEditor::backgroundColourId, osui::kFieldBg);
        logDir_.setColour (juce::TextEditor::textColourId, osui::kBodyText);
        logDir_.setColour (juce::TextEditor::outlineColourId, osui::kBorder);
        logDir_.setText (logDir == juce::File() ? juce::String ("(no log folder on this machine)")
                                                : logDir.getFullPathName(),
                         juce::dontSendNotification);
        // Read-only rather than a Label so the path can be selected and copied;
        // it is what a user needs when the button below somehow does not do it
        // for them.
#if JUCE_MAC
        logDir_.setTooltip ("Shutdown logs. Settings are stored separately in Library/ErraSynth.");
#else
        logDir_.setTooltip ("where the traces and the settings live - selectable, so it can be copied");
#endif
        addAndMakeVisible (logDir_);

        diagState_.setFont (osui::labelFont (10.0f));
        diagState_.setJustificationType (juce::Justification::centredLeft);
        ostheme::skinColour (diagState_, juce::Label::textColourId, osui::kOffText);
        diagState_.setText (osui::diagnostics::buildLine() + "   ·   "
                                + osui::diagnostics::scalingLine(),
                            juce::dontSendNotification);
        addAndMakeVisible (diagState_);

        //  ---- the control address ------------------------------------------
        //  Moved here from the toolbar on 2026-11-15. It answers the question
        //  this block already answers ("where do I look when something is
        //  wrong") but for a different reader: not the user reporting a bug, the
        //  script or the agent driving this instance. Loopback and a bare port,
        //  so it is written the way a client would dial it rather than the way it
        //  was labelled on the bar.
        controlPort_.setMultiLine (false, false);
        controlPort_.setReadOnly (true);
        controlPort_.setFont (osui::labelFont (12.0f));
        controlPort_.setColour (juce::TextEditor::backgroundColourId, osui::kFieldBg);
        controlPort_.setColour (juce::TextEditor::textColourId, osui::kBodyText);
        controlPort_.setColour (juce::TextEditor::outlineColourId, osui::kBorder);
        //  Read-only and selected/copyable, like the folder above: the whole
        //  point of printing it is that someone is about to paste it.
        controlPort_.setTooltip ("the address the control port answers on: one JSON object per line - select it to copy");
        addAndMakeVisible (controlPort_);

        //  The one thing a reader of that number needs to know and cannot see:
        //  it is not fixed. A second instance takes the next free port, so a
        //  script that hard-codes 9765 talks to whichever instance got there
        //  first - which is the bug this sentence exists to prevent.
        controlPortNote_.setFont (osui::labelFont (10.5f));
        ostheme::skinColour (controlPortNote_, juce::Label::textColourId, osui::kOffText);
        controlPortNote_.setJustificationType (juce::Justification::centredLeft);
        controlPortNote_.setInterceptsMouseClicks (false, false);
        //  Built as a concatenation rather than one literal, and that is not
        //  style: a bare "...  ·  ..." handed to setText prints as "Â·" on
        //  screen - the UTF-8 bytes decoded as Latin-1 - while the same bytes
        //  passed through `String + const char*` come out as the middle dot.
        //  Both forms were photographed on 2026-11-15. It also explains why the
        //  footer line (`buildLine() + "   ·   "`) was always right: it is
        //  written this way.
        controlPortNote_.setText (juce::String ("loopback only") + "  ·  "
                                      + "next port per instance",
                                  juce::dontSendNotification);
        addAndMakeVisible (controlPortNote_);

        refreshControlPort();

        for (auto* b : { &agentButton_, &openLogs_, &saveDiag_ })
        {
            ostheme::skinColour (*b, juce::TextButton::textColourOffId, osui::kHeadingText);
            b->setLookAndFeel (&controls_);
            addAndMakeVisible (*b);
        }
        //  Two weights, because there are two intentions: OPEN FOLDER is a way
        //  out of the row, SAVE BUNDLE is what the row is for. Three identical
        //  grey slabs said neither. The weight is resolved in refreshSkinColours().
        saveDiag_.getProperties().set ("primary", true);
#if JUCE_MAC
        openLogs_.setTooltip ("Show the log folder in Finder");
#else
        openLogs_.setTooltip ("open the log folder in Explorer / Finder");
#endif
        saveDiag_.setTooltip ("write a zip with this build's version and the most recent logs");

        openLogs_.onClick = [this]
        {
            const auto dir = osui::diagnostics::logDirectory();

            // The folder is created by the first trace line, so on a machine
            // that has never written one it may not exist yet - and neither may
            // nothing above it, which is why both are tried before giving up.
            if (dir.isDirectory())
                dir.revealToUser();
            else if (dir.getParentDirectory().isDirectory())
                dir.getParentDirectory().revealToUser();
            else
                diagState_.setText ("no log folder yet - it is created by the first trace",
                                    juce::dontSendNotification);
        };
        // SAVE BUNDLE opens the preview rather than a file chooser: what would go
        // into the archive is the thing that has to be agreed to before the file
        // naming, not after it.
       #if JUCE_WINDOWS || JUCE_MAC
        agentButton_.onClick = [this] {
            agentPanel_ = std::make_unique<AgentPanel> (proc_.getControlServer());
            agentPanel_->setBounds (card_.reduced (2));
            addAndMakeVisible (*agentPanel_);
            agentPanel_->toFront (true);
        };
       #endif
        saveDiag_.onClick = [this] { setBundleMode (true); };

        // ---- the bundle preview ----
        bundleTitle_.setFont (osui::valueFont (12.5f));
        ostheme::skinColour (bundleTitle_, juce::Label::textColourId, osui::kHeadingText);
        bundleTitle_.setJustificationType (juce::Justification::centredLeft);
        addChildComponent (bundleTitle_);

        // Read-only and multi-line: this is a list to read before agreeing to it
        // and to copy out of, not a field to type in.
        planView_.setMultiLine (true, false);
        planView_.setReadOnly (true);
        planView_.setFont (osui::labelFont (11.0f));
        planView_.setColour (juce::TextEditor::backgroundColourId, osui::kFieldBg);
        planView_.setColour (juce::TextEditor::textColourId, osui::kBodyText);
        planView_.setColour (juce::TextEditor::outlineColourId, osui::kBorder);
        planView_.setTooltip ("every file the zip will carry, with its size - selectable, so it can be pasted into a report");
        addChildComponent (planView_);

        bundleSummary_.setFont (osui::labelFont (10.0f));
        bundleSummary_.setJustificationType (juce::Justification::centredLeft);
        ostheme::skinColour (bundleSummary_, juce::Label::textColourId, osui::kOffText);
        addChildComponent (bundleSummary_);

        logCountTag_.setFont (osui::labelFont (10.5f));
        ostheme::skinColour (logCountTag_, juce::Label::textColourId, osui::kOffText);
        logCountTag_.setJustificationType (juce::Justification::centredLeft);
        addChildComponent (logCountTag_);

        // The ids are positions in this list and nothing else - "all" is not a
        // count, it is a very large number bounded by the collector. The switch
        // in bundleOptions() is the one place that turns them back into a number.
        logCount_.addItem ("5", 1);
        logCount_.addItem ("10", 2);
        logCount_.addItem ("25", 3);
        logCount_.addItem ("all", 4);
        logCount_.setSelectedId (2, juce::dontSendNotification);
        logCount_.setColour (juce::ComboBox::backgroundColourId, osui::kFieldBg);
        logCount_.setColour (juce::ComboBox::outlineColourId, osui::kBorder);
        logCount_.setColour (juce::ComboBox::textColourId, osui::kBodyText);
        logCount_.setColour (juce::ComboBox::arrowColourId, osui::kAccentVoice.base);
        logCount_.setRepaintsOnMouseActivity (true);   // hover face, see drawComboBox
        logCount_.onChange = [this] { refreshBundlePlan(); };
        addChildComponent (logCount_);

        // Redaction is on by default and the other two are off for the same
        // reason: the bundle should not be the thing that decides to send
        // credentials, and it should not quietly grow a copy of the machine's
        // configuration either. Both are one click away, and both say so in the
        // archive when they are taken.
        redact_.setToggleState (true, juce::dontSendNotification);
        redact_.setTooltip ("off = ship settings.json with its API keys in the clear");
        importTrace_.setToggleState (true, juce::dontSendNotification);
        importTrace_.setTooltip ("the preset/wavetable import breadcrumb, last 512 KB");
        instanceCards_.setToggleState (false, juce::dontSendNotification);
#if JUCE_MAC
        instanceCards_.setEnabled (false);
        instanceCards_.setTooltip ("Instance files contain local credentials and are excluded on macOS.");
#else
        instanceCards_.setTooltip ("one small json per running instance: port, preset, control count");
#endif

        for (auto* t : { &redact_, &importTrace_, &instanceCards_ })
        {
            // No setFont: ToggleButton takes its face from the LookAndFeel, and
            // the rest of this editor's checkboxes are set the same way.
            ostheme::skinColour (*t, juce::ToggleButton::textColourId, osui::kBodyText, 0.85f);
            ostheme::skinColour (*t, juce::ToggleButton::tickColourId, osui::kAccentVoice.base);
            ostheme::skinColour (*t, juce::ToggleButton::tickDisabledColourId, osui::kBodyText, 0.35f);
            t->setLookAndFeel (&controls_);
            t->onClick = [this] { refreshBundlePlan(); };
            addChildComponent (*t);
        }

        for (auto* b : { &bundleGo_, &bundleBack_ })
        {
            ostheme::skinColour (*b, juce::TextButton::textColourOffId, osui::kHeadingText);
            b->setLookAndFeel (&controls_);
            addChildComponent (*b);
        }
        // SAVE is the one thing this view is for; BACK is the way out of it.
        bundleGo_.getProperties().set ("primary", true);
        bundleGo_.setTooltip ("write the zip, with exactly the contents listed above");
        bundleGo_.onClick = [this] { saveDiagnostics(); };
        bundleBack_.onClick = [this] { setBundleMode (false); };

        ostheme::skinColour (close_, juce::TextButton::textColourOffId, osui::kHeadingText);
        // CLOSE wears the same computed face as the bar's buttons; the method is
        // the single place that says so, and this is its other caller.
        close_.setLookAndFeel (&controls_);
        refreshSkinColours();
        close_.onClick = [this] { if (onClose != nullptr) onClose(); };
        addAndMakeVisible (close_);

        //  ---- the rest of the header strip -----------------------------------
        //  See the declaration in the header for why these are here and not in a
        //  row under the table: the grid's plate is exactly as tall as its tallest
        //  page, so anything added below the table is taken off OSC ADV.
        //
        //  The switch writes straight into UiSettings, which the editor reads
        //  once per launch - so flipping it decides the next session, and the
        //  sentence beside it says so instead of leaving the user to test it.
        startupCard_.setLookAndFeel (&controls_);
        startupCard_.setToggleState (osui::UiSettings::get().startupCard(),
                                     juce::dontSendNotification);
        startupCard_.setTooltip ("the page with the logo and the update check, once per session; "
                                 "the facts it shows are one per line in facts.txt, beside settings.json");
        ostheme::skinColour (startupCard_, juce::ToggleButton::textColourId, osui::kBodyText, 0.85f);
        ostheme::skinColour (startupCard_, juce::ToggleButton::tickColourId, osui::kAccentVoice.base);
        ostheme::skinColour (startupCard_, juce::ToggleButton::tickDisabledColourId, osui::kBodyText, 0.35f);
        startupCard_.onClick = [this]
        {
            osui::UiSettings::get().setStartupCard (startupCard_.getToggleState());
        };
        addAndMakeVisible (startupCard_);

        //  The language switch beside the card's own: on is the Chinese pool
        //  (facts.zh.txt), off the English one (facts.txt). Like the switch to
        //  its left it is read once per launch, so the sentence to say is
        //  "next launch" - the tooltip carries it rather than leaving the user
        //  to flip it and test.
        factsChinese_.setLookAndFeel (&controls_);
        factsChinese_.setToggleState (osui::UiSettings::get().factLanguage() == "zh",
                                      juce::dontSendNotification);
        factsChinese_.setTooltip ("the startup card reads facts.zh.txt instead of facts.txt "
                                  "when this is on; the change lands on the next launch");
        ostheme::skinColour (factsChinese_, juce::ToggleButton::textColourId, osui::kBodyText, 0.85f);
        ostheme::skinColour (factsChinese_, juce::ToggleButton::tickColourId, osui::kAccentVoice.base);
        ostheme::skinColour (factsChinese_, juce::ToggleButton::tickDisabledColourId, osui::kBodyText, 0.35f);
        factsChinese_.onClick = [this]
        {
            osui::UiSettings::get().setFactLanguage (factsChinese_.getToggleState() ? "zh" : "en");
        };
        addAndMakeVisible (factsChinese_);

        //  The version is painted rather than a Label: one line that never changes
        //  while the window is open, and a Label would be a component carrying a
        //  colour that has to be re-recorded on every skin change for no behaviour
        //  at all.
        //
       #if ! JUCE_MAC
        //  The button is the opposite - it is the one control on this card that
        //  leaves the machine - so it is a real button, and it reports its own
        //  state by changing its own label, the same trick the import badge uses.
        checkUpdates_.setLookAndFeel (&controls_);
        ostheme::skinColour (checkUpdates_, juce::TextButton::textColourOffId, osui::kBodyText, 0.75f);
        checkUpdates_.onClick = [this]
        {
            //  A newer build is the only state in which the button's meaning is
            //  "go somewhere" rather than "ask again".
            if (lastUpdate_.state == osui::update::Result::State::newer
                && lastUpdate_.url.isNotEmpty())
            {
                juce::URL (lastUpdate_.url).launchInDefaultBrowser();
                lastUpdate_ = {};
                setUpdateFace ("CHECK FOR UPDATES", osui::kBodyText);
                return;
            }

            checkForUpdates();
        };
        addAndMakeVisible (checkUpdates_);

        //  ERRA_SYNTH_UPDATE_PROBE=1 presses this button once, deferred, so a
        //  screenshot probe can photograph the four faces without a mouse. A
        //  synthetic cursor cannot drive a JUCE Button reliably (it must believe
        //  the pointer is still over it at *release*), and the button's click
        //  lambda above is the thing under test - so the probe invokes the same
        //  entry point the click does, one beat later when the tree is laid out.
        //  Only the check is automated; rendering, the state machine and the
        //  6-second revert all run for real.
        if (std::getenv ("ERRA_SYNTH_UPDATE_PROBE") != nullptr)
            juce::Timer::callAfterDelay (150, [safe = juce::Component::SafePointer<SettingsOverlay> (this)]
            {
                if (safe != nullptr)
                    safe->checkForUpdates();
            });
       #endif
    }

    //  Which page each panel belongs to, in the order they were added: the
    //  overlay states the first six itself (VOICE, PORTAMENTO, WHEELS, GLOBAL,
    //  DISPLAY, ROUTING) and the editor appends OSC 1/2/3 ADV and MORE, so this
    //  cannot run until the editor is done adding. Anything past the table -
    //  a panel a future change appends - lands on the last page rather than
    //  nowhere.
    void SettingsOverlay::applyPaging()
    {
        static constexpr int kPageOfPanel[] = { 0, 0, 0,    // voice, portamento, wheels
                                                1, 1, 1,    // global, display, routing
                                                2, 2, 2,    // osc 1/2/3 advanced
                                                3 };         // the MORE catch-all

        constexpr int kTableSize = 10;
        constexpr int kLastPage = 3;

        static_assert (sizeof (kPageOfPanel) / sizeof (kPageOfPanel[0]) == kTableSize,
                       "the page table and its length have to stay in step");

        const int n = page_.panelCount();
        std::vector<int> group ((size_t) n, kLastPage);

        for (int i = 0; i < juce::jmin (n, kTableSize); ++i)
            group[(size_t) i] = kPageOfPanel[i];

        page_.setPanelGroups (std::move (group));
        page_.setActiveGroup (juce::jlimit (0, kLastPage, setupTabs_.currentIndex()));

        //  The plate is measured against a grid that just changed size, so the
        //  guess made when the overlay was first laid out is stale by one page.
        relayout();
    }

    // SkinAware. Only the buttons are computed here; everything else in the
    // overlay is a named slot and comes back from the table on its own.
    // ---- the preset notes overlay -------------------------------------------
    NotesOverlay::NotesOverlay()
    {
        field_.setMultiLine (true, true);
        field_.setReturnKeyStartsNewLine (true);
        field_.setScrollbarsShown (true);
        field_.setFont (osui::valueFont (12.5f));
        // The editor draws its own box; a TextEditor's default border is a
        // hairline in the LookAndFeel's colour, which reads as a second,
        // misaligned frame inside the card.
        field_.setBorder (juce::BorderSize<int> (7, 9, 7, 9));
        field_.addListener (this);
        addAndMakeVisible (field_);

        loaded_.setFont (osui::labelFont (10.5f));
        loaded_.setJustificationType (juce::Justification::centredRight);
        loaded_.setMinimumHorizontalScale (0.75f);
        addAndMakeVisible (loaded_);

        // No text is committed until SAVE, so CANCEL is a true no-op: the field
        // is not bound to anything and the engine's comments are untouched
        // until onSave runs.
        save_.onClick = [this]
        {
            if (onSave != nullptr)
                onSave (field_.getText().trim());
        };
        cancel_.onClick = [this] { if (onClose != nullptr) onClose(); };
        addAndMakeVisible (save_);
        addAndMakeVisible (cancel_);

        refreshSkinColours();
    }

    void NotesOverlay::refreshSkinColours()
    {
        ostheme::skinColour (field_, juce::TextEditor::backgroundColourId, osui::kFieldBg);
        ostheme::skinColour (field_, juce::TextEditor::textColourId, osui::kBodyText);
        ostheme::skinColour (field_, juce::TextEditor::outlineColourId, osui::kBorder);
        ostheme::skinColour (field_, juce::TextEditor::highlightColourId,
                             osui::kAccentVoice.base, 0.35f);
        field_.setTextToShowWhenEmpty (
            "What this patch is for, and how to dial it in.", osui::kOffText);

        ostheme::skinColour (loaded_, juce::Label::textColourId, osui::kOffText);

        for (auto* b : { &save_, &cancel_ })
            b->setColour (juce::TextButton::buttonColourId, barButtonFace());
    }

    void NotesOverlay::open (const juce::String& notes, const juce::String& loaded)
    {
        field_.setText (notes, false);
        loaded_.setText (loaded, juce::dontSendNotification);
        resized();          // the byte counter is laid out from the card
        repaint();
    }

    void NotesOverlay::grabFocus()
    {
        field_.grabKeyboardFocus();
    }

    void NotesOverlay::paint (juce::Graphics& g)
    {
        g.fillAll (juce::Colours::black.withAlpha (0.58f));

        g.setColour (osui::kWidgetBg);
        g.fillRoundedRectangle (card_.toFloat(), 5.0f);
        g.setColour (osui::kBorder.withAlpha (0.9f));
        g.drawRoundedRectangle (card_.toFloat(), 5.0f, 1.0f);

        g.setFont (osui::valueFont (12.5f));
        g.setColour (osui::kHeadingText);
        g.drawText ("PRESET NOTES", header_.withWidth (140),
                    juce::Justification::centredLeft, false);

        g.setFont (osui::labelFont (11.0f));
        g.setColour (osui::kOffText);
        g.drawFittedText ("Save with preset. Serum .fxp keeps line 1 only.",
                          hint_, juce::Justification::centredLeft, 2, 1.0f);

        //  Live byte count for that first line. Counting what will actually be
        //  written is the point: 62 is a byte budget, so twenty Chinese
        //  characters fill it and sixty Latin ones do - a character count would
        //  say the wrong number for the language this UI is read in.
        {
            juce::String firstLine = field_.getText().trim();
            const int brk = firstLine.indexOfAnyOf ("\r\n");
            if (brk >= 0)
                firstLine = firstLine.substring (0, brk).trim();

            const int used = firstLine.getNumBytesAsUTF8();
            constexpr int kBudget = 62;

            const bool over = used > kBudget;
            g.setFont (osui::labelFont (10.0f));
            //  A byte count: a number the user is meant to act on before SAVE.
            //  Under budget it is secondary ink, over budget the accent - and
            //  "secondary" is kOffText, not 0.62 of it.
            g.setColour (over ? osui::kAccentVoice.base : osui::kOffText);
            g.drawText (juce::String (used) + " / " + juce::String (kBudget)
                          + " bytes in line 1" + (over ? "  (clipped)" : ""),
                        counter_, juce::Justification::centredRight, false);
        }
    }

    void NotesOverlay::resized()
    {
        auto area = getLocalBounds();
        card_ = juce::Rectangle<int> (juce::jmin (560, area.getWidth() - 40),
                                      juce::jmin (310, area.getHeight() - 40))
                    .withCentre (area.getCentre());

        auto body = card_.reduced (14, 10);
        header_ = body.removeFromTop (22);

        //  A copy, not the member: removeFromRight writes back into whatever it
        //  is called on, and header_ is read by paint - the same trap that made
        //  the SETTINGS title walk rightwards on every repaint.
        auto hdr = header_;
        loaded_.setBounds (hdr.removeFromRight (juce::jmin (hdr.getWidth(), 260)));

        body.removeFromTop (osui::metrics::kGapRow);

        auto buttons = body.removeFromBottom (24);
        save_.setBounds (buttons.removeFromRight (72));
        buttons.removeFromRight (8);
        cancel_.setBounds (buttons.removeFromRight (86));
        body.removeFromBottom (6);

        //  26 for the hint, which is two lines: the sentence does not fit one at
        //  this face, and the row used to cut it off. The counter keeps the right
        //  end and is wide enough for its widest reading ("62 / 62 bytes in line
        //  1  (clipped)").
        auto hintRow = body.removeFromBottom (26);
        counter_ = hintRow.removeFromRight (juce::jmin (hintRow.getWidth(), 168));
        hintRow.removeFromRight (osui::metrics::kGapField);
        hint_ = hintRow;
        body.removeFromBottom (4);

        field_.setBounds (body);
    }

    void SettingsOverlay::refreshSkinColours()
    {
        //  Three buttons used to be one button drawn three times. The face still
        //  comes from the editor, because that face is the one that knows whether
        //  this skin is `neu` or `flat` - what changes here is only which of the
        //  three is the one the row exists for. An accent-washed face and an
        //  accent label say "this is the action"; a plain face and a body-coloured
        //  label say "this is the way out".
        for (auto* b : { &close_, &agentButton_, &openLogs_, &saveDiag_, &bundleGo_, &bundleBack_,
                         &checkUpdates_ })
        {
            const bool primary = (bool) b->getProperties().getWithDefault ("primary", false);
            const auto face = barButtonFace();

            b->setColour (juce::TextButton::buttonColourId,
                          primary ? face.interpolatedWith (osui::kAccentVoice.base, 0.14f) : face);
            ostheme::skinColour (*b, juce::TextButton::textColourOffId,
                                 primary ? osui::kAccentVoice.base : osui::kBodyText,
                                 primary ? 1.0f : 0.75f);
        }
    }

    // A path can be wrong in a way nothing else reports.  An empty box is fine -
    // the resolver falls back to the usual Documents location, and the
    // placeholder says so - but a box with a typo in it looks exactly like a
    // working one, and the only symptom is a browser with fewer presets in it
    // than the user expects.  So each box says which of the two it is.
    //
    // The verdict is about the folder the box *gets*, which is not the same
    // question as "does the library resolve".  Every resolver falls back to a
    // default when the configured path does not, so a typo still leaves a
    // working library in place - and reporting that library's count next to the
    // typo would say "fine" about a path that is being ignored, which is the
    // exact failure this row exists to expose.  Hence: the typed value is
    // compared against what was actually resolved, and a mismatch is the one
    // thing that reads as wrong even though a count is available.
    void SettingsOverlay::refreshDiagnosticsLine()
    {
        diagState_.setText (osui::diagnostics::buildLine() + "   ·   "
                                + osui::diagnostics::scalingLine(),
                            juce::dontSendNotification);
    }

    void SettingsOverlay::refreshControlPort()
    {
        //  Written the way a client dials it rather than the way the bar used to
        //  label it ("control :9765"): this row is read by someone about to type
        //  the address into a script, and 127.0.0.1 is the half that keeps the
        //  socket off the network.
        const int port = proc_.getControlPort();
        const bool live = port > 0;

        controlPort_.setText (live ? ("127.0.0.1:" + juce::String (port))
                                   : juce::String ("not listening"),
                              juce::dontSendNotification);

        //  Red for "no socket", because a script's first symptom is a refused
        //  connection and this row is where the reason sits. Not a skin slot:
        //  the colour is state-dependent, so it is recomputed here instead of
        //  being written down as one (see skinColour's own comment).
        controlPort_.setColour (juce::TextEditor::textColourId,
                                live ? osui::kBodyText : osui::kDanger);
    }

    //  ---- checking for a newer build -----------------------------------------
    //  One button, four faces. It is not a modal and it does not install
    //  anything: it answers "is there a newer one" and, when there is, becomes the
    //  way to the page that has it.
    //
    //  The two "answers" (up to date, failed) go back to asking after six seconds,
    //  because a button stuck on an answer cannot be asked the question again
    //  without closing the card - and this is the one row a user may well press
    //  twice.
    void SettingsOverlay::setUpdateFace (const juce::String& text,
                                         ostheme::ThemeColour colour,
                                         bool primary)
    {
        ++updateEpoch_;

        checkUpdates_.getProperties().set ("primary", primary);
        checkUpdates_.setButtonText (text);

        //  The face follows `primary` here for the same reason refreshSkinColours
        //  reads that property: one rule, two moments.
        const auto face = barButtonFace();
        checkUpdates_.setColour (juce::TextButton::buttonColourId,
                                 primary ? face.interpolatedWith (osui::kAccentVoice.base, 0.14f)
                                         : face);
        ostheme::skinColour (checkUpdates_, juce::TextButton::textColourOffId, colour,
                             primary ? 1.0f : 0.75f);
        checkUpdates_.repaint();
    }

    void SettingsOverlay::checkForUpdates()
    {
        if (updates_.busy())
            return;

        checkUpdates_.setEnabled (false);
        setUpdateFace ("CHECKING...", osui::kOffText);

        updates_.start ([safe = juce::Component::SafePointer<SettingsOverlay> (this)]
                        (const osui::update::Result& r)
                        {
                            if (safe != nullptr)
                                safe->showUpdateResult (r);
                        });
    }

    void SettingsOverlay::showUpdateResult (const osui::update::Result& r)
    {
        lastUpdate_ = r;
        checkUpdates_.setEnabled (true);
        checkUpdates_.setTooltip (r.detail);

       #if JUCE_WINDOWS
        const bool zh = osui::UiSettings::get().factLanguage() == "zh";
       #else
        constexpr bool zh = false;
       #endif
        switch (r.state)
        {
            case osui::update::Result::State::newer:
                setUpdateFace ((zh ? juce::String::fromUTF8 ("获取 ") : juce::String ("GET ")) + r.version,
                               osui::kAccentVoice.base, true);
                return;   // stays until it is clicked, then goes back to asking

            case osui::update::Result::State::upToDate:
                setUpdateFace (zh ? juce::String::fromUTF8 ("已是最新版本") : "UP TO DATE", osui::kBodyText);
                break;

           #if JUCE_WINDOWS
            case osui::update::Result::State::localAhead:
                setUpdateFace (zh ? juce::String::fromUTF8 ("本机版本高于正式版") : "LOCAL IS NEWER", osui::kBodyText);
                break;
           #endif

            default:
                //  Said plainly here, unlike on the card: this row was asked for,
                //  so a failure is an answer and not an ambush.
                setUpdateFace (zh ? juce::String::fromUTF8 ("检查失败") : "CHECK FAILED", osui::kDanger);
                break;
        }

        const int epoch = updateEpoch_;
        juce::Timer::callAfterDelay (6000, [safe = juce::Component::SafePointer<SettingsOverlay> (this),
                                            epoch]
        {
            if (safe != nullptr && safe->updateEpoch_ == epoch && ! safe->updates_.busy())
                safe->setUpdateFace ("CHECK FOR UPDATES", osui::kBodyText);
        });
    }

   #if JUCE_MAC
    void SettingsOverlay::chooseMacFolder (bool generated)
    {
        const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
        folderChooser_ = std::make_unique<juce::FileChooser> (
            generated ? "Choose a folder for rendered audio" : "Choose an ErraSynth content folder",
            home, juce::String(), true);
        folderChooser_->launchAsync (juce::FileBrowserComponent::openMode
                                    | juce::FileBrowserComponent::canSelectDirectories,
            [safe = juce::Component::SafePointer<SettingsOverlay> (this), generated] (const juce::FileChooser& fc)
            {
                if (safe == nullptr) return;
                const auto folder = fc.getResult();
                if (folder == juce::File()) return;
                auto& field = generated ? safe->generatedDir_ : safe->contentDir_;
                if (! erraMac::selectable (folder, false))
                {
                    auto& state = generated ? safe->generatedState_ : safe->contentState_;
                    state.setText ("no access", juce::dontSendNotification);
                    state.setTooltip ("Choose a writable folder outside an app or plug-in. The previous location is unchanged.");
                    ostheme::skinColour (state, juce::Label::textColourId, osui::kDanger);
                    return;
                }
                field.setText (folder.getFullPathName(), juce::dontSendNotification);
                field.onReturnKey();
            });
    }
   #endif

    void SettingsOverlay::updateLibraryState()
    {
        const auto roots = ErraSynthAudioProcessor::presetRoots();
        const auto entries = ErraSynthAudioProcessor::scanPresetLibrary();

        auto verdict = [&roots, &entries] (const juce::String& typed,
                                           const juce::File& resolved,
                                           juce::Label& label)
        {
#if JUCE_MAC
            if (typed.isNotEmpty() && ! erraMac::matches (typed, resolved))
#else
            if (typed.isNotEmpty() && juce::File (typed) != resolved)
#endif
            {
                label.setText ("not found", juce::dontSendNotification);
                ostheme::skinColour (label, juce::Label::textColourId, osui::kDanger);
#if JUCE_MAC
                label.setTooltip ("Enter an absolute path to an accessible library folder.");
#else
                label.setTooltip ("this path did not resolve, so the default folder is in use");
#endif
                return;
            }

            for (const auto& r : roots)
            {
                if (r.dir != resolved)
                    continue;

                int n = 0;
                for (const auto& e : entries)
                    if (e.library == r.name)
                        ++n;

                // Words rather than a tick: this row is set in whichever UI face
                // the theme picked, and a symbol that is not in it renders as a
                // box - which is worse than no symbol, because it looks like a
                // broken count.  "0 presets" and "not found" are also honestly
                // different states: the first folder resolves and is empty.
                label.setText (juce::String (n) + (n == 1 ? " preset" : " presets"),
                               juce::dontSendNotification);
                ostheme::skinColour (label, juce::Label::textColourId, osui::kOffText);
                label.setTooltip ({});
                return;
            }

            label.setText ("not found", juce::dontSendNotification);
            ostheme::skinColour (label, juce::Label::textColourId, osui::kDanger);
            label.setTooltip ("no folder resolved, and there is no default to fall back to");
        };

        // Through the resolvers, so the verdict is about where the box actually
        // ends up pointing rather than about what was typed into it.
        verdict (vitalDir_.getText().trim(),
                 ErraSynthAudioProcessor::vitalPresetsDir(), vitalState_);
        verdict (serumDir_.getText().trim(),
                 ErraSynthAudioProcessor::serumPresetsDir(), serumState_);
        verdict (serum2Dir_.getText().trim(),
                 ErraSynthAudioProcessor::serum2PresetsDir(), serum2State_);

        //  The content row is not a preset library, so its verdict is not one
        //  either: it counts the tables the browser would see under that root,
        //  because that is what the row is for - "is the folder I dropped
        //  wavetables into the folder the plugin reads?".  A root that resolves
        //  but refuses to be created is the macOS sandbox case, and it is worth
        //  its own words: "0 tables" would read as an empty folder rather than
        //  as a folder that is not the one on screen in Finder.
        {
            const juce::String typed = contentDir_.getText().trim();
            const juce::File root = ErraSynthAudioProcessor::erraSynthContentDir();

#if JUCE_MAC
            if (typed.isNotEmpty() && ! erraMac::matches (typed, root))
#else
            if (typed.isNotEmpty() && juce::File (typed) != root)
#endif
            {
                // Typed, and not the one in force: the resolver fell back to the
                // default rather than build a chain that does not exist.  A count
                // here would be a count of a different folder, which is the exact
                // mistake the three rows above exist to catch.
                contentState_.setText ("not resolved", juce::dontSendNotification);
                ostheme::skinColour (contentState_, juce::Label::textColourId, osui::kDanger);
#if JUCE_MAC
                contentState_.setTooltip ("Use Choose for a writable folder outside the app or plug-in. Current folder: " + root.getFullPathName());
#else
                contentState_.setTooltip ("this path could not be created; in use: "
                                              + root.getFullPathName());
#endif
            }
           #if JUCE_MAC
            else if (root.isDirectory() && ! root.hasWriteAccess())
            {
                contentState_.setText ("read only", juce::dontSendNotification);
                contentState_.setTooltip ("Choose a writable folder. A host may limit access to this location.");
                ostheme::skinColour (contentState_, juce::Label::textColourId, osui::kDanger);
            }
           #endif
            else if (! root.isDirectory())
            {
                contentState_.setText ("no access", juce::dontSendNotification);
                ostheme::skinColour (contentState_, juce::Label::textColourId, osui::kDanger);
#if JUCE_MAC
                contentState_.setTooltip ("The host could not open this folder. Use Choose to select an accessible location.");
#else
                contentState_.setTooltip ("this folder could not be created - a sandboxed host can refuse it; type the real path");
#endif
            }
            else
            {
                juce::Array<juce::File> found;
                root.getChildFile ("Wavetables")
                    .findChildFiles (found, juce::File::findFiles, true, errawt::pickerPattern());
                const int n = found.size();
                contentState_.setText (juce::String (n) + (n == 1 ? " table" : " tables"),
                                       juce::dontSendNotification);
                ostheme::skinColour (contentState_, juce::Label::textColourId, osui::kOffText);
                contentState_.setTooltip (root.getFullPathName());
            }
        }

        //  The GENERATED row is not a library either, and its verdict is not a
        //  count of what is in it: the question the row asks is "will my next
        //  take land where I typed". So a path that resolves says how much is
        //  already there (the usual reason to move it, and the usual way to see
        //  at a glance that the move took), an empty box says "default" rather
        //  than repeating a path the row above already owns, and a path that
        //  could not be created says so and names the folder actually in force -
        //  the same two words and the same tooltip shape as CONTENT, because it
        //  is the same failure.
        {
            const juce::String typed = generatedDir_.getText().trim();
            const juce::File inUse = ErraSynthAudioProcessor::generatedAudioDir();

#if JUCE_MAC
            if (typed.isNotEmpty() && ! erraMac::matches (typed, inUse))
#else
            if (typed.isNotEmpty() && juce::File (typed) != inUse)
#endif
            {
                generatedState_.setText ("not resolved", juce::dontSendNotification);
                ostheme::skinColour (generatedState_, juce::Label::textColourId, osui::kDanger);
#if JUCE_MAC
                generatedState_.setTooltip ("Use Choose for a writable folder outside the app or plug-in. Current folder: " + inUse.getFullPathName());
#else
                generatedState_.setTooltip ("this path could not be created; takes are going to: "
                                                + inUse.getFullPathName());
#endif
            }
           #if JUCE_MAC
            else if (inUse.isDirectory() && ! inUse.hasWriteAccess())
            {
                generatedState_.setText ("read only", juce::dontSendNotification);
                generatedState_.setTooltip ("Choose a writable folder. A host may limit access to this location.");
                ostheme::skinColour (generatedState_, juce::Label::textColourId, osui::kDanger);
            }
           #endif
            else if (! inUse.isDirectory())
            {
                generatedState_.setText ("no access", juce::dontSendNotification);
                ostheme::skinColour (generatedState_, juce::Label::textColourId, osui::kDanger);
#if JUCE_MAC
                generatedState_.setTooltip ("The host could not open this folder. Use Choose to select an accessible location.");
#else
                generatedState_.setTooltip ("this folder could not be created - a sandboxed host can refuse it; type a path that exists");
#endif
            }
            else if (typed.isEmpty())
            {
                generatedState_.setText ("default", juce::dontSendNotification);
                ostheme::skinColour (generatedState_, juce::Label::textColourId, osui::kOffText);
                generatedState_.setTooltip ("inside the content folder: " + inUse.getFullPathName());
            }
            else
            {
                juce::Array<juce::File> found;
                inUse.findChildFiles (found, juce::File::findFiles, false, "*.wav");
                const int n = found.size();
                generatedState_.setText (juce::String (n) + (n == 1 ? " file" : " files"),
                                         juce::dontSendNotification);
                ostheme::skinColour (generatedState_, juce::Label::textColourId, osui::kOffText);
                generatedState_.setTooltip (inUse.getFullPathName());
            }
        }
    }

    void SettingsOverlay::paint (juce::Graphics& g)
    {
        g.fillAll (juce::Colours::black.withAlpha (0.58f));

        //  A shadow, because without one this card is a sheet of paper lying on
        //  the mask rather than a panel above it - and the page underneath it
        //  already has depth, so the overlay was the one surface in the app
        //  without any. Warm and wide rather than tight: at this size a short
        //  blur reads as a thick outline.
        {
            const juce::DropShadow shadow (juce::Colours::black.withAlpha (0.30f), 40, { 0, 16 });
            shadow.drawForRectangle (g, card_);
        }

        //  kCardBg, one step above kWidgetBg: the card is a sheet laid on top of
        //  what is behind it, and a fill one step up is what says so. Radius 6,
        //  the card role - _notes/docs/UI_DE_AI_PLAN.md §2.3 puts every panel, popup
        //  and overlay on one value, and this page had its own 8.
        g.setColour (osui::kCardBg);
        g.fillRoundedRectangle (card_.toFloat(), 6.0f);
        g.setColour (osui::kBorder.withAlpha (0.5f));
        g.drawRoundedRectangle (card_.toFloat().reduced (0.5f), 6.0f, 1.0f);

        //  The table's surface, and the reason it is drawn here rather than left
        //  to the page inside it: kPageBg is the colour panels are raised from
        //  everywhere else in this app, so it is the right one - but it is only
        //  right over the area the grid occupies. Painted by ParamPage it filled
        //  the whole body, which is what made a page with one row of controls
        //  read as a table that was 50% empty instead of as a card with a
        //  margin under a short table. Sized to the grid, rounded, and outlined
        //  so the end of it is an edge rather than a fade.
        if (! bundleMode_ && ! pagePlate_.isEmpty())
        {
            g.setColour (osui::kPageBg);
            g.fillRoundedRectangle (pagePlate_.toFloat(), 6.0f);
            g.setColour (osui::kBorder.withAlpha (0.28f));
            g.drawRoundedRectangle (pagePlate_.toFloat().reduced (0.5f), 6.0f, 1.0f);
        }

        g.setFont (osui::valueFont (12.5f));
        g.setColour (osui::kHeadingText);
        //  withWidth, not removeFromLeft: this is paint, and the rectangle is a
        //  member. Carving 80 off it here shortened header_ on every repaint, so
        //  the title walked rightwards across the card the longer the overlay
        //  stayed open - measured at x=318 in a 1060-wide window, where a single
        //  paint puts it at 34.
        g.drawText (bundleMode_ ? "EXPORT" : "SETTINGS", header_.withWidth (96),
                    juce::Justification::centredLeft, false);

        //  The sentence that used to sit here - "voice, glide, wheels, output,
        //  routing, analysis, libraries, diagnostics" - was the tab strip's own
        //  labels read out again, in the one place on the card where the eye
        //  lands first. The strip says it, in the order it happens, and it says
        //  it by being clickable. EXPRESSION keeps a line because it is a view
        //  that has a consequence and no switch of its own.
        //  Which build this is, right aligned against the header's controls - the
        //  place an app's about line lives, and the place the eye already goes
        //  before filing a report. The same string the startup card prints, from
        //  the same function: two surfaces saying which build they are in two
        //  spellings is how a bug report names a build that does not exist.
        if (! bundleMode_)
        {
            g.setFont (osui::labelFont (osui::metrics::kFontCaption));
            g.setColour (osui::kOffText);
            g.drawText (osui::StartupCard::versionLine(), versionArea_,
                        juce::Justification::centredRight, false);
           #if JUCE_MAC
            // Reuse the update slot without mounting a clickable control.
            g.setColour (osui::kBodyText);
            g.drawFittedText ("Check for Mac betas manually", checkUpdates_.getBounds(),
                              juce::Justification::centred, 1);
           #endif
        }

        if (bundleMode_)
        {
            g.setFont (osui::labelFont (10.5f));
            //  The one line on the card that says nothing is saved yet. It is an
            //  instruction, so it takes the floor tier whole.
            g.setColour (osui::kOffText);
            g.drawText ("nothing is written until SAVE - read the list first",
                        header_, juce::Justification::centredRight, false);
        }
    }

    void SettingsOverlay::resized()
    {
        auto area = getLocalBounds();
        card_ = juce::Rectangle<int> (juce::jmin (1020, area.getWidth() - 40),
                                      juce::jmin (area.getHeight() - 40, 652))
                    .withCentre (area.getCentre());

        auto body = card_.reduced (Layout::pad);
        if (agentPanel_) agentPanel_->setBounds (card_.reduced (2));
        header_ = body.removeFromTop (Layout::header);
        body.removeFromTop (Layout::blockGap);
        //  A copy, not header_ itself: CLOSE is 72 wide and the title has to
        //  keep the rest of the strip, so the two must not share a rectangle.
        close_.setBounds (header_.withWidth (72).withX (header_.getRight() - 72)
                              .withSizeKeepingCentre (72, 20));

        //  Read right to left - the way out, the one action that leaves the
        //  machine, the habit - and the build identity painted in what is left
        //  between the title and the switch.
        checkUpdates_.setBounds (header_.withWidth (150)
                                     .withX (header_.getRight() - 72 - 8 - 150)
                                     .withSizeKeepingCentre (150, 20));
        startupCard_.setBounds (header_.withWidth (138)
                                    .withX (header_.getRight() - 72 - 8 - 150 - 20 - 138)
                                    .withSizeKeepingCentre (138, 22));
        factsChinese_.setBounds (header_.withWidth (136)
                                     .withX (header_.getRight() - 72 - 8 - 150 - 20 - 138 - 12 - 136)
                                     .withSizeKeepingCentre (136, 22));

        versionArea_ = header_.withTrimmedLeft (Layout::gutter + 14)
                              .withTrimmedRight (72 + 8 + 150 + 20 + 138 + 12 + 136 + 18);

        // The preview owns what is left of the card while it is up. One layout
        // with an early return, rather than two sets of bounds that would have
        // to be kept in step with each other: what is on screen is decided by
        // setBundleMode(), and this is only its arithmetic.
        if (bundleMode_)
        {
            auto pane = body;

            bundleTitle_.setBounds (pane.removeFromTop (20));
            pane.removeFromTop (osui::metrics::kGapRow);

            auto buttons = pane.removeFromBottom (26);
            pane.removeFromBottom (osui::metrics::kGapRow);

            auto switches = pane.removeFromBottom (24);
            pane.removeFromBottom (osui::metrics::kGapRow);

            bundleSummary_.setBounds (pane.removeFromBottom (16));
            pane.removeFromBottom (osui::metrics::kGap);

            planView_.setBounds (pane);

            bundleGo_.setBounds (buttons.removeFromRight (110));
            buttons.removeFromRight (osui::metrics::kGapRow);
            bundleBack_.setBounds (buttons.removeFromRight (96));

            logCountTag_.setBounds (switches.removeFromLeft (104));
            logCount_.setBounds (switches.removeFromLeft (78));
            switches.removeFromLeft (osui::metrics::kGapBand);
            redact_.setBounds (switches.removeFromLeft (132));
            importTrace_.setBounds (switches.removeFromLeft (116));
            instanceCards_.setBounds (switches.removeFromLeft (132));
            return;
        }

        // ---- the card, top-down ---------------------------------------------
        //  Two things were true here at once and no longer are. The fixed block
        //  under the table - library, diagnostics, footer - was measured off the
        //  bottom first so a tall table could never push it off the card, and the
        //  table then took whatever was left. Together those made the table
        //  ~355px tall whether its grid held one row of controls or six, which is
        //  where "page 1 is half empty" came from: a work surface shaped like a
        //  full page with nothing in its lower half, and no edge to say so.
        //
        //  Now the table is as tall as its grid, the library block sits directly
        //  under it, and only the action band stays pinned to the bottom edge.
        //  The slack therefore lands between the last section and that band,
        //  at the end of the card, instead of opening a hole in the middle of it
        //  - which the eye reads as something that failed to load. The band is
        //  the one thing here that must not move between pages: SAVE BUNDLE...
        //  is at the same corner on all four, and the two lines under it say
        //  which build they came from.
        //
        //  The reservation is still made up front, so a grid too tall for its
        //  page clips and scrolls rather than pushing anything out of the card.

        //  The rest of this function's work - the table, the library block, the
        //  diagnostics row - lives in relayout(), because the page's own height
        //  changes when the tab changes and that is not a resize of the overlay.
        relayout();
    }

    void SettingsOverlay::relayout()
    {
        if (bundleMode_ || card_.isEmpty())
            return;

        auto body = card_.reduced (Layout::pad);
        body.removeFromTop (Layout::header);
        body.removeFromTop (Layout::blockGap);

        //  The bottom band: the one action this card has that changes something
        //  on disk, and the two lines that say what it was built from. Pinned to
        //  the bottom edge rather than following the content, because it is a
        //  band and not a paragraph - and because SAVE BUNDLE... belongs in the
        //  corner the eye finishes in, at the same place on all four pages,
        //  whether the page above it ended at y=300 or at y=600.
        diagState_.setBounds (body.removeFromBottom (Layout::footer));
        body.removeFromBottom (Layout::blockGap);
        //  The control address, one row under the folder - two rows now, taken
        //  from the bottom in the order they read on screen (the lower one
        //  first), so the pair stays inside the band and the table above keeps
        //  its own flow.
        //
        //  What it costs: the card is a fixed 652, so these 22 + 7 come off the
        //  table's ceiling (pageMax) on all four pages - 351 -> 322 by this
        //  file's own numbers, about one parameter row on the page that was
        //  already at the ceiling. Paid on purpose: the number is copyable here
        //  and unreadable where it was.
        auto portRow = body.removeFromBottom (Layout::diagRow);
        body.removeFromBottom (Layout::blockGap);
        auto diag = body.removeFromBottom (Layout::diagRow);
        body.removeFromBottom (Layout::sectionGap);

        //  And the table takes everything left, under a strip that now spans the
        //  card rather than stopping in mid-air at a column edge that is no
        //  longer there.
        auto tabRow = body.removeFromTop (Layout::tabStrip);
        body.removeFromTop (Layout::blockGap);
        setupTabs_.setBounds (tabRow);

        //  Library roots, their five paths, and the two switches that say what
        //  the page may do with them: one block, one gutter. It follows the
        //  table down instead of being pinned, so the two read as one column of
        //  content and the slack ends up between the last section and the band.
        const int libH = Layout::title + Layout::blockGap
                       + 3 * Layout::row + 2 * Layout::libRowGap + Layout::blockGap
                       + 2 * Layout::switchRow + Layout::libRowGap;
        const int pageMax = juce::jmax (48, body.getHeight()
                                              - Layout::sectionGap - libH);

        //  Two passes, because a grid's height is only knowable once it has a
        //  width: give the page all the room the reservation allows, ask the
        //  grid how tall it actually is, then take the rest of it back.
        page_.setBounds (body.withHeight (pageMax));
        const int plateH = juce::jlimit (48, pageMax, page_.contentHeight() + 4);
        page_.setBounds (body.withHeight (plateH));

        pagePlate_ = page_.getBounds();

        auto lib = body.withTop (body.getY() + plateH + Layout::sectionGap)
                       .withHeight (libH);

        // ---- the diagnostics row ----
        // The path takes whatever the two buttons do not, and the buttons are
        // measured from the right so their labels can never push the row wider
        // than the card. The section's own name sits in the gutter, right
        // aligned, exactly where every row tag on this card sits.
        {
            diagTitle_.setBounds (diag.removeFromLeft (Layout::gutter));
            diag.removeFromLeft (Layout::blockGap);

            saveDiag_.setBounds (diag.removeFromRight (124));
            diag.removeFromRight (Layout::blockGap);
            openLogs_.setBounds (diag.removeFromRight (110));
            diag.removeFromRight (Layout::blockGap);
            logDir_.setBounds (diag);

            //  The port row starts where the path box above it starts, not at
            //  the card edge: the gutter above carries "DIAGNOSTICS" and this row
            //  has no tag of its own, so leaving the gutter out is what makes the
            //  two boxes share a left edge - which is the only thing that says
            //  they are the same kind of fact.
            //
            //  120, measured rather than guessed: "127.0.0.1:9765" is 88px at
            //  this face, the editor's own padding is another 8, and the rest
            //  holds a five-digit port (65535) without scrolling. It is much
            //  narrower than the folder above it on purpose - this one is a
            //  fixed-length string, and a box sized for a path holding it would
            //  read as an empty field that happens to have text in it.
            portRow.removeFromLeft (Layout::gutter + Layout::blockGap);
            controlPort_.setBounds (portRow.removeFromLeft (120));
            portRow.removeFromLeft (Layout::blockGap);
           #if JUCE_WINDOWS || JUCE_MAC
            agentButton_.setBounds (portRow.removeFromRight (110));
           #endif
            controlPortNote_.setBounds (portRow);
        }

        libTitle_.setBounds (lib.removeFromTop (Layout::title).removeFromLeft (Layout::gutter));
        lib.removeFromTop (Layout::blockGap);

        auto libRow1 = lib.removeFromTop (Layout::row);
        lib.removeFromTop (Layout::libRowGap);
        auto libRow2 = lib.removeFromTop (Layout::row);
        lib.removeFromTop (Layout::libRowGap);
        auto libRow3 = lib.removeFromTop (Layout::row);
        lib.removeFromTop (Layout::blockGap);
        auto switchRow1 = lib.removeFromTop (Layout::switchRow);
        lib.removeFromTop (Layout::libRowGap);
        auto switchRow2 = lib;

        //  VITAL/SERUM, then SERUM2/CONTENT: the three imported libraries stay
        //  together on the top row and the synth's own tree gets the row below,
        //  which is also where the eye ends.
        //
        //  Two across now that the analysis column is gone: a cell is
        //  (980 - 12) / 2 = 484, which leaves a path ~298px. That is the length
        //  the old layout chose on purpose ("a path you can check by eye without
        //  opening it" was ~330), so the restructure costs the path boxes
        //  nothing after all.
        const int cellW = (lib.getWidth() - Layout::libGap) / 2;
        const int fieldW = cellW - Layout::gutter - 2 * Layout::blockGap - Layout::verdict;

        auto place = [&] (juce::Rectangle<int>& row, juce::Label& tag,
                          juce::TextEditor& ed, juce::Label& state, int w)
        {
            tag.setBounds (row.removeFromLeft (Layout::gutter));
            row.removeFromLeft (Layout::blockGap);
           #if JUCE_MAC
            if (&ed == &contentDir_ || &ed == &generatedDir_)
            {
                auto box = row.removeFromLeft (w);
                (&ed == &contentDir_ ? pickContent_ : pickGenerated_).setBounds (box.removeFromRight (62));
                ed.setBounds (box.withTrimmedRight (4));
            }
            else
           #endif
            ed.setBounds (row.removeFromLeft (w));
            row.removeFromLeft (Layout::blockGap);
            state.setBounds (row.removeFromLeft (Layout::verdict));
            row.removeFromLeft (Layout::libGap);
        };
        place (libRow1, vitalTag_, vitalDir_, vitalState_, fieldW);
        place (libRow1, serumTag_, serumDir_, serumState_, fieldW);
        place (libRow2, serum2Tag_, serum2Dir_, serum2State_, fieldW);
        place (libRow2, contentTag_, contentDir_, contentState_, fieldW);

        //  Full width rather than a half-cell: this is the one path here that
        //  may legitimately be on another disk, and another disk is an absolute
        //  path - which is longer than anything else in this block.
        place (libRow3, generatedTag_, generatedDir_, generatedState_,
               libRow3.getWidth() - Layout::gutter - 2 * Layout::blockGap - Layout::verdict);

        //  The switch rows. Indented past the label column so a switch lines up
        //  with the editors above it rather than with their tags - it is content,
        //  not a label for content - and the sentence beside it is the price of
        //  turning it off, which is the one thing a user deciding needs to know:
        //  it keeps the offline measurement, it loses only the sound.
        auto placeSwitch = [&] (juce::Rectangle<int>& row, juce::ToggleButton& sw,
                                juce::Label& note)
        {
            row.removeFromLeft (Layout::gutter + Layout::blockGap);
            sw.setBounds (row.removeFromLeft (juce::jmin (210, row.getWidth())));
            row.removeFromLeft (Layout::blockGap);
            note.setBounds (row);
        };
        placeSwitch (switchRow1, aiAudition_, aiAuditionNote_);
        placeSwitch (switchRow2, aiDeepThink_, aiDeepThinkNote_);

        repaint();
    }

    // The export, in two steps because the file chooser is asynchronous: this
    // one picks a name, writeDiagnostics() does the work once there is one.
    //
    // The default lands on the Desktop with the commit already in the file name,
    // so two bundles taken from two builds cannot be confused in a Downloads
    // folder - which is exactly where a report that says "still broken" and
    // attaches the previous build's logs comes from.
    void SettingsOverlay::saveDiagnostics()
    {
        const auto start = juce::File::getSpecialLocation (juce::File::userDesktopDirectory)
                               .getChildFile (osui::diagnostics::bundleFileName());

        diagChooser_ = std::make_unique<juce::FileChooser> (
            "Save diagnostics bundle", start, "*.zip");

        const auto flags = juce::FileBrowserComponent::saveMode
                         | juce::FileBrowserComponent::canSelectFiles
                         | juce::FileBrowserComponent::warnAboutOverwriting;

        diagChooser_->launchAsync (flags, [safe = juce::Component::SafePointer (this)]
                                         (const juce::FileChooser& fc)
        {
            if (safe == nullptr)
                return;

            const auto file = fc.getResult();
            if (file == juce::File())
                return;     // cancelled - leave the row saying what it said

            safe->writeDiagnostics (file);
        });
    }

    //  The switches, turned into the collector's options. One place, so the list
    //  in the preview and the archive that gets written can never be built from
    //  two different readings of the same panel.
    osui::diagnostics::Options SettingsOverlay::bundleOptions() const
    {
        osui::diagnostics::Options o;

        o.redactSecrets        = redact_.getToggleState();
        o.includeImportTrace   = importTrace_.getToggleState();
        o.includeInstanceCards = instanceCards_.getToggleState();

        switch (logCount_.getSelectedId())
        {
            case 1:  o.logsPerFamily = 5;    break;
            case 3:  o.logsPerFamily = 25;   break;
            // "all" is not unbounded: the collector caps it at a thousand, and
            // what it means in practice is "every trace the rotation rule has
            // kept", which is what actually bounds the folder.
            case 4:  o.logsPerFamily = 1000; break;
            case 2:
            default: o.logsPerFamily = 10;   break;
        }

        return o;
    }

    //  Swaps the card between the settings rows and the list of what a bundle
    //  would carry. Components are hidden rather than destroyed: the settings
    //  side owns the parameter table's page, and rebuilding that on the way back
    //  would be a great deal of work to avoid a setVisible.
    void SettingsOverlay::setBundleMode (bool on)
    {
        bundleMode_ = on;
       #if JUCE_MAC
        pickContent_.setVisible (! on);
        pickGenerated_.setVisible (! on);
       #endif

        for (auto* c : { (juce::Component*) &page_,        (juce::Component*) &libTitle_,
                         (juce::Component*) &vitalTag_,    (juce::Component*) &serumTag_,
                         (juce::Component*) &serum2Tag_,   (juce::Component*) &contentTag_,
                         (juce::Component*) &generatedTag_,
                         (juce::Component*) &vitalDir_,    (juce::Component*) &serumDir_,
                         (juce::Component*) &serum2Dir_,   (juce::Component*) &contentDir_,
                         (juce::Component*) &generatedDir_,
                         (juce::Component*) &vitalState_,  (juce::Component*) &serumState_,
                         (juce::Component*) &serum2State_, (juce::Component*) &contentState_,
                         (juce::Component*) &generatedState_,
                         (juce::Component*) &aiAudition_,  (juce::Component*) &aiAuditionNote_,
                         (juce::Component*) &aiDeepThink_, (juce::Component*) &aiDeepThinkNote_,
                         (juce::Component*) &diagTitle_,
                         (juce::Component*) &logDir_,      (juce::Component*) &diagState_,
                         (juce::Component*) &controlPort_, (juce::Component*) &controlPortNote_,
                         (juce::Component*) &agentButton_, (juce::Component*) &openLogs_, (juce::Component*) &saveDiag_,
                         (juce::Component*) &startupCard_, (juce::Component*) &checkUpdates_,
                         (juce::Component*) &setupTabs_ })
            c->setVisible (! on);

        for (auto* c : { (juce::Component*) &bundleTitle_, (juce::Component*) &planView_,
                         (juce::Component*) &bundleSummary_, (juce::Component*) &logCountTag_,
                         (juce::Component*) &logCount_,    (juce::Component*) &redact_,
                         (juce::Component*) &importTrace_, (juce::Component*) &instanceCards_,
                         (juce::Component*) &bundleGo_,    (juce::Component*) &bundleBack_ })
            c->setVisible (on);

        if (on)
            refreshBundlePlan();

        resized();
        repaint();
    }

    //  The list the user is agreeing to. Asked of the same buildPlan() the
    //  control port answers `diagnostics action=plan` with, so the two cannot
    //  describe different archives - and nothing here writes anything, which is
    //  what makes it safe to call on every checkbox click.
    void SettingsOverlay::refreshBundlePlan()
    {
        const auto opt = bundleOptions();
        const auto plan = osui::diagnostics::buildPlan (proc_, opt);

        //  The view is capped well below what the collector will pack: at "all"
        //  this machine has several hundred traces, and a list that long stops
        //  being read. The count underneath is of everything, not of the part
        //  that fit, so the difference is named rather than hidden.
        constexpr int kMaxRows = 80;

        juce::String text;
        int shown = 0;

        for (const auto& e : plan.entries)
        {
            if (shown >= kMaxRows)
            {
                text << "  ... and " << juce::String ((int) plan.entries.size() - kMaxRows)
                     << " more entries" << juce::newLine;
                break;
            }

            text << "  " << e.storedName.paddedRight (' ', 32) << e.note << juce::newLine;
            ++shown;
        }

        if (plan.entries.empty())
            text << "  (nothing to collect)" << juce::newLine;

        planView_.setText (text, juce::dontSendNotification);
        planView_.setCaretPosition (0);     // long lists start at the top

        juce::String summary;
        summary << juce::String ((int) plan.entries.size()) << " entries, "
                << osui::diagnostics::humanBytes (plan.totalBytes);

        if (plan.rotateWouldRemove > 0)
            summary << "   -   also tidies " << juce::String (plan.rotateWouldRemove)
                    << " old log file(s)";

        // The one state on this panel worth interrupting the eye for: with
        // redaction off the zip carries working credentials, and the warning has
        // to be next to the SAVE button rather than inside a file nobody has
        // opened yet.
        if (! opt.redactSecrets)
        {
            summary << "   -   NOT REDACTED: settings.json will carry your API keys";
            ostheme::skinColour (bundleSummary_, juce::Label::textColourId, osui::kWarning);
        }
        else
        {
            ostheme::skinColour (bundleSummary_, juce::Label::textColourId, osui::kOffText);
        }

        bundleSummary_.setText (summary, juce::dontSendNotification);
    }

    //  Where the export actually happens. The plan and the archive come from the
    //  same call inside writeBundle(), so the list on screen a moment ago is the
    //  list in the zip - not "the list as of when the panel was laid out".
    void SettingsOverlay::writeDiagnostics (const juce::File& target)
    {
        juce::String error;

        if (! osui::diagnostics::writeBundle (proc_, target, bundleOptions(), error))
        {
            // Said out loud rather than swallowed, and without leaving the
            // preview: a tester who thinks they sent a bundle and did not is
            // worse off than one who never tried, and the list they were reading
            // is the right place to try again from.
            bundleSummary_.setText ("could not write: " + error, juce::dontSendNotification);
            ostheme::skinColour (bundleSummary_, juce::Label::textColourId, osui::kDanger);
            return;
        }

        setBundleMode (false);

        // Back on the settings rows, where the status line is. The folder is
        // shown rather than described, because a bundle the user cannot find is
        // the failure this whole row exists to prevent.
        diagState_.setText ("saved " + osui::diagnostics::humanBytes (target.getSize())
                                + " - " + target.getFileName(),
                            juce::dontSendNotification);
        ostheme::skinColour (diagState_, juce::Label::textColourId, osui::kOffText);
        target.revealToUser();
    }

    // ========================================================================
    //  ParamPage
    // ========================================================================
    ParamPanel& ParamPage::addPanel (const juce::String& title,
                                     const Layout& layout,
                                     Accent accent,
                                     const std::string& onParam)
    {
        auto* panel = new ParamPanel (proc_, title, layout, accent, onParam);
        panel->setKnobCellHeight (knobCellH_);
        panels_.add (panel);
        content_.addAndMakeVisible (*panel);
        entries_.push_back (panel);
        return *panel;
    }

    void ParamPage::syncFromEngine()
    {
        for (auto* p : panels_)
            p->syncFromEngine();
    }

    void ParamPage::setDropHintVisible (bool on)
    {
        for (auto* p : panels_)
            p->setDropHintVisible (on);
    }

    void ParamPage::setShowInMatrixHandler (std::function<void()> fn)
    {
        for (auto* p : panels_)
            p->setShowInMatrixHandler (fn);
    }

    void ParamPage::setPanelGroups (std::vector<int> groupOfPanel)
    {
        group_ = std::move (groupOfPanel);

        if (group_.size() != entries_.size())
        {
            // Grouped before the last panel was added - the editor appends the
            // oscillator's ADVANCED panels and the MORE catch-all after the
            // overlay has built itself. Showing everything is the safe answer:
            // a stale partition that hid a panel would be a parameter with no
            // home and nothing on screen saying so.
            group_.clear();
            groupCount_ = 1;
            activeGroup_ = 0;
        }
        else
        {
            groupCount_ = 1;
            for (const int g : group_)
                groupCount_ = juce::jmax (groupCount_, g + 1);

            activeGroup_ = juce::jlimit (0, groupCount_ - 1, activeGroup_);
        }

        resized();
    }

    void ParamPage::setActiveGroup (int group)
    {
        const int clamped = juce::jlimit (0, juce::jmax (0, groupCount_ - 1), group);
        if (clamped == activeGroup_)
            return;

        activeGroup_ = clamped;
        resized();

        // The scroll offset was measured against the page that just left the
        // screen. Keeping it would open every tab part-scrolled for no reason
        // the user can see.
        viewport_.setViewPosition (0, 0);
    }

    void ParamPage::resized()
    {
        viewport_.setBounds (getLocalBounds());

        //  Paging is a filter in front of the grid rather than a second layout.
        //  Only the active group's panels are visible and only they count
        //  towards the row heights, so a page of three is one row of three
        //  whether or not the same component also holds the seven panels behind
        //  the other tabs.
        std::vector<ParamPanel*> shown;
        shown.reserve (entries_.size());

        for (size_t i = 0; i < entries_.size(); ++i)
        {
            const bool on = group_.empty() || group_[i] == activeGroup_;
            entries_[i]->setVisible (on);

            if (on)
                shown.push_back (entries_[i]);
        }

        const int n = (int) shown.size();
        if (n == 0)
        {
            content_.setSize (juce::jmax (200, viewport_.getMaximumVisibleWidth()), 1);
            return;
        }

        const int gap = osui::metrics::kPanelGap;
        // The visible width rather than the content width: content_ is sized from
        // this, so asking content_ how wide it is would be circular - and once a
        // vertical scrollbar appears it takes 10px, which is how a horizontal one
        // appears at the same time if the maths ignores it.
        const int visibleW = juce::jmax (200, viewport_.getMaximumVisibleWidth());
        const int cols = juce::jmin (gridCols_, n);
        const int rows = (n + cols - 1) / cols;
        const int cw = juce::jmax (60, (visibleW - (cols + 1) * gap) / cols);

        // A row is as tall as the tallest panel on it, and every panel on that row
        // is given that height. Panels of the same kind land on the same number,
        // so the row stays even without anything being stretched to fill a page.
        std::vector<int> rowH ((size_t) rows, 1);
        for (int i = 0; i < n; ++i)
        {
            const size_t row = (size_t) (i / cols);
            rowH[row] = juce::jmax (rowH[row], shown[(size_t) i]->naturalHeight (cw));
        }

        int totalH = gap;
        for (int h : rowH)
            totalH += h + gap;

        // A page that does not fill its own height leaves a dead strip at the
        // bottom. The sample page is that case: once its picture moved beside
        // the controls instead of above them, its single panel asked for 228 of
        // the 311 it was given. The slack goes to the last row - for a
        // single-panel page that is the panel itself, and the picture inside it
        // then takes whatever the controls beside it do not.
        const int visibleH = juce::jmax (100, viewport_.getMaximumVisibleHeight());
        if (fillHeight_ && totalH < visibleH)
        {
            rowH.back() += visibleH - totalH;
            totalH = visibleH;
        }

        content_.setSize (visibleW, totalH);

        int y = gap;
        for (int row = 0; row < rows; ++row)
        {
            for (int col = 0; col < cols; ++col)
            {
                const int i = row * cols + col;
                if (i >= n)
                    break;
                shown[(size_t) i]->setBounds (gap + col * (cw + gap), y, cw, rowH[(size_t) row]);
            }
            y += rowH[(size_t) row] + gap;
        }
    }

    void ParamPage::paint (juce::Graphics& g)
    {
        if (pageFill_)
            g.fillAll (osui::kPageBg);
    }

    // ========================================================================
    //  MatrixPage
    // ========================================================================
    // The host parameter is bypass. The visible state describes the route.
    class MatrixRouteSwitch final : public ControlSwitch
    {
    public:
        using ControlSwitch::ControlSwitch;

        juce::String getTooltip() override
        {
            return getToggleState() ? "Enable this route" : "Bypass this route";
        }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            ostheme::SectionScope scope (*this);
            const bool active = ! getToggleState();
            const auto ink = active ? kAccentMatrix.base : kOffText;
            const auto face = getLocalBounds().toFloat().reduced (1.0f, 3.0f);
            g.setColour (ink.withAlpha (down ? 0.32f : over ? 0.23f : active ? 0.14f : 0.07f));
            g.fillRoundedRectangle (face, 3.0f);
            g.setColour (active ? kHeadingText : kOffText);
            g.setFont (valueFont (11.5f));
            g.drawText (active ? "ON" : "OFF", face, juce::Justification::centred, false);
        }
    };

    MatrixPage::MatrixPage (ErraSynthAudioProcessor& proc) : proc_ (proc), curvePanel_ (proc)
    {
        const char* columns[] = { "#", "SOURCE", "BIP", "STEREO", "ROUTE",
                                  "PWR", "AMOUNT", "DESTINATION" };
        constexpr int kNumColumns = 8;
        for (int i = 0; i < kNumColumns; ++i)
        {
            auto* l = columnHeaders_.add (new juce::Label (juce::String(), columns[i]));
            l->setFont (osui::valueFont (11.5f));
            l->setTooltip (i == 2 ? "Bipolar modulation" : i == 5 ? "Modulation power"
                           : i == 4 ? "Enable or bypass a route" : "");
            ostheme::skinColour (*l, juce::Label::textColourId, osui::kBodyText);
            l->setJustificationType (juce::Justification::centredLeft);
            l->setMinimumHorizontalScale (0.6f);
            addAndMakeVisible (l);
        }
        // Everything between the pair heads a centred cell; the pair's own names
        // are left-aligned over the names they head. Set once here rather than
        // per resize, because it is a property of the column and not of the
        // width.
        for (int i = 2; i <= 6; ++i)
            columnHeaders_[i]->setJustificationType (juce::Justification::centred);

        viewport_.setViewedComponent (&content_, false);
        viewport_.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport_);

        // The remap editor, under the table. Added hidden: it is a disclosure,
        // so a matrix nobody has picked a row in must lay out exactly as it did
        // before it existed. Its height comes off the table when it opens -
        // MatrixPage::resized() is the only place that decides that, because
        // only the page knows how much the table has left.
        curvePanel_.onClose = [this] { closeCurvePanel(); };
        addChildComponent (curvePanel_);

        const int numSlots = vital::kMaxModulationConnections;
        for (int i = 0; i < numSlots; ++i)
        {
            auto row = std::make_unique<Row>();
            const std::string base = "modulation_" + std::to_string (i + 1) + "_";

            // The row number. Same font, squeeze scale and justification the
            // plain label had - a clickable row number must not read as a
            // different row number - plus the accent and the click that make it
            // this row's way into its remap curve.
            {
                auto* cell = new osui::MenuCell();
                cell->setFont (osui::valueFont (12.0f));
                cell->setMinimumHorizontalScale (0.6f);
                cell->setJustificationType (juce::Justification::centredLeft);
                cell->setTextColour (osui::kOffText);
                cell->setAccent (osui::kAccentMatrix.tip);
                cell->onClick ([this, i] { toggleCurvePanel (i); });
                controls_.add (cell);
                content_.addAndMakeVisible (*cell);
                row->num = cell;
            }

            // The source and the destination are the row's two editable cells.
            // Each gets the same font, squeeze scale and justification the plain
            // labels had, so the table reads exactly as it did until the pointer
            // is over one of them - which is the whole requirement: an editable
            // table must not look like a different table.
            auto choiceInit = [this, i] (osui::MenuCell*& cell, bool isSource)
            {
                cell = new osui::MenuCell();
                cell->setFont (isSource ? osui::valueFont (13.0f) : osui::labelFont (13.5f));
                cell->setMinimumHorizontalScale (0.6f);
                cell->setJustificationType (juce::Justification::centredLeft);
                cell->setAccent (osui::kAccentMatrix.base);
                cell->setChoosable (true);
                // An empty source means "the source the row already has", which
                // is only resolvable after the click - so it is resolved there.
                if (isSource)
                    cell->onClick ([this, i] { chooseSource (i); });
                else
                    cell->onClick ([this, i] { chooseDestination (i, juce::String()); });
                content_.addAndMakeVisible (*cell);
            };
            choiceInit (row->src, true);
            choiceInit (row->dst, false);

            // The amount is the one control here with a range that straddles its
            // default - -1..1, default 0 (synth_parameters.cpp:725) - so it gets
            // the bar that can say so.
            {
                const std::string name = base + "amount";
                if (hasEngineControl (proc_, name))
                {
                    auto* bar = new AmountBar (proc_, name, osui::kAccentMatrix.base);
                    bar->setTooltip ("Modulation amount\nDrag left or right. Double-click to reset.");
                    controls_.add (bar);
                    content_.addAndMakeVisible (*bar);
                    row->amount = bar;
                }
            }

            auto knobFor = [&] (const char* field) -> ControlKnob*
            {
                const std::string name = base + field;
                if (! hasEngineControl (proc_, name))
                    return nullptr;
                auto* k = new ControlKnob (proc_, name, osui::kAccentMatrix.base, osui::kAccentMatrix.tip);
                controls_.add (k);
                content_.addAndMakeVisible (*k);
                return k;
            };

            auto switchFor = [&] (const char* field, osui::SwitchMark mark) -> ControlSwitch*
            {
                const std::string name = base + field;
                if (! hasEngineControl (proc_, name))
                    return nullptr;
                ControlSwitch* s = mark == SwitchMark::bypass
                    ? new MatrixRouteSwitch (proc_, name, kAccentMatrix.base, mark)
                    : new ControlSwitch (proc_, name, kAccentMatrix.base, mark);
                controls_.add (s);
                content_.addAndMakeVisible (*s);
                return s;
            };

            row->power = knobFor ("power");
            // 67px of caption, readout and dial do not fit a 34px row, and the
            // dial is the part worth keeping: the number is in the tooltip and
            // appears the moment the control is touched. ControlKnob::setCompact
            // exists for exactly this case.
            if (row->power != nullptr)
                row->power->setCompact (true);

            row->bipolar = switchFor ("bipolar", osui::SwitchMark::bipolar);
            row->stereo  = switchFor ("stereo",  osui::SwitchMark::stereo);
            row->bypass  = switchFor ("bypass",  osui::SwitchMark::bypass);

            rows_.push_back (std::move (row));
        }

        refreshCaptions();
        syncFromEngine();
        startTimerHz (8);              // match live rack changes without polling every frame
    }

    MatrixPage::~MatrixPage()
    {
        stopTimer();
    }

    void MatrixPage::timerCallback()
    {
        if (! isVisible()) return;
        refreshCaptions();

        // After the captions, not before: a connection that went away closes the
        // panel, and the caption pass is what would have noticed the row change.
        if (curveRow_ >= 0)
        {
            curvePanel_.syncFromEngine();
            if (! curvePanel_.alive())
                closeCurvePanel();
        }
    }

    // ---- the remap panel ----------------------------------------------------
    //
    //  Open, close, and nothing else: what the panel edits is the engine's, and
    //  the panel does its own polling and its own writes. What lives here is the
    //  one thing the panel cannot decide for itself - how much height it costs
    //  the table - and that is a property of this page.
    void MatrixPage::toggleCurvePanel (int row)
    {
        if (row < 0 || row >= (int) rows_.size())
            return;

        if (curveRow_ == row)
        {
            closeCurvePanel();
            return;
        }

        // Only a row with a connection has a curve. Without one the panel would
        // be editing a slot nothing occupies, and every write would be refused
        // for a reason the panel could not show.
        std::string source, destination;
        rowPair (row, source, destination);
        if (source.empty() || destination.empty())
        {
            closeCurvePanel();
            return;
        }

        curveRow_ = row;
        curvePanel_.setVisible (true);
        // The layout first, the slot second: setSlot() re-reads the engine and
        // traces where the plot ended up, and until resized() has run that
        // rectangle is the previous one - or nothing at all on the first open.
        refreshCaptions();
        curvePanel_.setSlot (row + 1);
    }

    void MatrixPage::closeCurvePanel()
    {
        if (curveRow_ < 0)
            return;

        curveRow_ = -1;
        curvePanel_.setSlot (0);
        curvePanel_.setVisible (false);
        // The selection is part of refreshCaptions()'s change key, so this pass
        // runs for real: the row number goes back to plain and the table takes
        // its height back.
        refreshCaptions();
    }

    struct MatrixModuleTarget
    {
        std::string name;
        juce::String caption;
        int instance;
    };

    // Rows and the chooser use rack order for display only. Routes and host
    // automation always address the persistent slot, even after a move.
    static std::vector<MatrixModuleTarget> matrixModuleTargets (ErraSynthAudioProcessor& proc)
    {
        std::vector<MatrixModuleTarget> result;
        auto* chain = proc.getUserModuleChain();
        if (chain == nullptr) return result;
        int position = 0;
        for (const auto& entry : chain->modules())
        {
            const auto& host = *entry.second;
            if (host.isRemoveRequested()) continue;
            auto title = juce::String (host.info().name).trim();
            if (title.isEmpty())
                title = juce::File (juce::String (host.sourcePath())).getFileNameWithoutExtension();
            if (title.isEmpty()) title = "Module";
            const auto prefix = juce::String (++position) + " " + juce::String::charToString (0xb7)
                              + " " + title + " / ";
            for (int i = 0; i < kUserModSlotsPerModule && i < host.numParameters(); ++i)
            {
                const auto& info = host.parameterInfo (i);
                auto label = juce::String (info.label).trim();
                if (label.isEmpty()) label = juce::String (info.address).fromLastOccurrenceOf ("/", false, false);
                if (label.isEmpty()) label = "Param " + juce::String (i + 1);
                if (label == "eqFreq") label = "EQ Freq";
                else if (label == "eqGain") label = "EQ Gain";
                else if (label == "eqQ") label = "EQ Q";
                else if (label == label.toLowerCase()) label = label.toUpperCase();
                result.push_back ({ userModSlotName (host.slot(), i), prefix + label, entry.first });
            }
        }
        return result;
    }

    void MatrixPage::refreshCaptions()
    {
        const int numSlots = vital::kMaxModulationConnections;
        std::vector<std::pair<std::string, std::string>> pairs ((size_t) numSlots);

        // Keyed by slot, not by position in the active queue.
        //
        //  This used to walk getModulationConnections() and treat the i-th entry
        //  as slot i. That queue is in *insertion* order, which agrees with the
        //  slot numbers only while connections happen to be made in ascending
        //  order - and disconnecting one from the middle breaks the agreement for
        //  every row after it, because the remaining entries close up. Row #02
        //  would then draw slot 3's names while its amount bar and its three
        //  switches still wrote modulation_2_*. The slot is what every one of
        //  those parameters is named from, so the slot is what has to key the
        //  table; modulationLinks() reports it (it is the bank index) and lives
        //  where vital's headers are allowed to be included.
        for (const auto& link : proc_.modulationLinks())
            if (link.slot >= 1 && link.slot <= numSlots)
                pairs[(size_t) (link.slot - 1)] = { link.source, link.destination };

        juce::String joined;
        for (const auto& p : pairs)
            joined += juce::String (p.first) + '\n' + juce::String (p.second) + '|';
        // A move or instance replacement can leave every slot name unchanged.
        const bool hasModule = std::any_of (pairs.begin(), pairs.end(), [] (const auto& pair)
        {
            return pair.second.rfind ("user_mod_", 0) == 0;
        });
        if (hasModule)
            if (auto* chain = proc_.getUserModuleChain())
                for (const auto& entry : chain->modules())
                    if (! entry.second->isRemoveRequested())
                        joined += "/" + juce::String (entry.first);

        // The row the remap panel is on is part of the key, not a detail of the
        // pass: it decides which row number is lit, so a change of selection has
        // to invalidate the layout even though no name moved. Without it, picking
        // a row would leave the panel open and the table unshortened, because
        // nothing else in this pass would have changed.
        joined += "#" + juce::String (curveRow_);

        if (joined == lastCaptionText_)
            return;
        lastCaptionText_ = joined;
        const auto modules = hasModule ? matrixModuleTargets (proc_) : std::vector<MatrixModuleTarget> {};


        connected_.assign (rows_.size(), false);
        for (int i = 0; i < (int) rows_.size(); ++i)
        {
            Row& row = *rows_[(size_t) i];
            const bool has = ! pairs[(size_t) i].first.empty();
            connected_[(size_t) i] = has;

            row.num->setText ("#" + juce::String (i + 1).paddedLeft ('0', 2));
            // Three states in one colour, without a second mark: an empty row's
            // number is plain, a connected one is the module's accent, and the
            // one whose curve is open is the lighter of the two - so the table
            // says which row the panel below belongs to.
            row.num->setTextColour (i == curveRow_ ? osui::kAccentMatrix.tip
                                                   : (has ? osui::kAccentMatrix.base
                                                          : osui::kOffText));
            // The hand cursor and the hover fill are the whole promise that a row
            // can be opened, so they follow the connection rather than the
            // pointer. An empty row's number is not clickable and does not
            // pretend to be.
            row.num->setChoosable (has);
            row.num->setTooltip (has ? "Click to edit this connection's remap curve"
                                     : juce::String());

            // The engine's own names are not captions: "lfo_1" is not what the
            // dock calls the chip it was dragged from. Both cells are named the
            // way the dock names them, which is the reason sourceLabel() lives in
            // one place instead of one per caller.
            const juce::String source = has
                ? moddrag::sourceLabel (pairs[(size_t) i].first)
                //  "pick a source", not "--  empty". The empty row is the only
                //  way into the table, and it was labelled as a system message
                //  about a row rather than as the verb that fills it - in a grey
                //  light enough (kOffText at 0.55) that the one clickable thing
                //  on the page was also the least legible thing on it.
                : juce::String ("Choose source");
            const auto& key = pairs[(size_t) i].second;
            const auto slotLabel = has ? juce::String (proc_.modulationDestinationLabel (key)) : juce::String();
            auto destination = slotLabel;
            auto detail = slotLabel;
            if (key.rfind ("user_mod_", 0) == 0)
            {
                destination = "Unavailable / " + slotLabel;
                for (const auto& target : modules)
                    if (target.name == key)
                    {
                        destination = target.caption;
                        break;
                    }
                detail = destination + "  (" + slotLabel + ")";
            }

            if (curveRow_ == i)
            {
                curvePanel_.setName ("REMAP #" + juce::String (i + 1).paddedLeft ('0', 2)
                                     + "     " + source + "  " + juce::String::charToString (0x2192)
                                     + "  " + destination);
                curvePanel_.repaint();
            }
            row.src->setText (source);
            // Slot only, no alpha: setTextColour's second argument multiplies the
            // token, so `kOffText` at 0.55 came out at 2.5:1 - below the floor
            // the token itself was chosen to clear. The skin's alpha argument is
            // for fills and strokes; text takes the rank as it is.
            row.src->setTextColour (has ? osui::kHeadingText : osui::kOffText);
            // An empty row's source cell is the table's only way in, so on hover
            // it says so rather than reading as a placeholder nobody can use.
            row.src->setTooltip (has ? "Source:  " + source
                                     : juce::String ("Click to choose a source"));
            row.dst->setText (destination);
            row.dst->setTextColour (osui::kBodyText);
            // A 209px cell can only show part of "Filter 1 Resonance"; the
            // tooltip is where the whole name always is.
            row.dst->setTooltip (has ? "Destination:  " + detail : juce::String());
        }

        // Two passes, because how many rows there are to show decides which of
        // them are visible, and that is not known until every slot has been
        // read. Doing it in one pass would leave the tail of the table holding
        // whatever the last connection happened to make it.
        const int numShow = visibleRowCount();

        //  Whether the page has anything routed at all, which decides whether
        //  the blank tail carries the empty-state sentence (see paint()). Counted
        //  over every slot rather than over the shown ones: a table that shows
        //  one empty row because slot 40 is seated is not empty.
        {
            bool any = false;
            for (int i = 0; i < (int) connected_.size() && ! any; ++i)
                any = connected_[(size_t) i];

            if ((! any) != tableEmpty_)
            {
                tableEmpty_ = ! any;
                repaint();
            }
        }

        for (int i = 0; i < (int) rows_.size(); ++i)
        {
            Row& row = *rows_[(size_t) i];
            const bool shown = i < numShow;
            const bool has   = shown && connected_[(size_t) i];

            // A row past the last one in use is hidden, not drawn short: the
            // table is only as long as the connections plus the one row about to
            // be filled.
            row.num->setVisible (shown);
            row.src->setVisible (shown);
            row.dst->setVisible (has);

            juce::Component* controls[] = { row.amount, row.power,
                                            row.bipolar, row.stereo, row.bypass };
            for (auto* c : controls)
                if (c != nullptr)
                    c->setVisible (has);
        }

        // The layout follows the visible count, so the rows a connection
        // actually uses are the whole table rather than the first eighth of it.
        resized();
    }

    // How many rows the table shows.
    //
    //  Vital's rule, from checkNumModulationsShown
    //  (modulation_matrix.cpp:976-994): one row when nothing is seated, and
    //  otherwise two past the last seated slot - so the empty row a user is
    //  about to fill is always there, and the rest are setVisible(false) rather
    //  than drawn. Ours used to lay out all sixty-four, of which thirteen fitted
    //  a page: a matrix with six connections in it showed six rows of content
    //  and thirteen rows of "--  empty" underneath, which is most of what made
    //  it look unfinished.
    int MatrixPage::visibleRowCount() const
    {
        int last = -1;
        for (int i = 0; i < (int) connected_.size(); ++i)
            if (connected_[(size_t) i])
                last = i;
        return juce::jlimit (1, (int) rows_.size(), last + 2);
    }

    void MatrixPage::rowPair (int row, std::string& source, std::string& destination) const
    {
        source.clear();
        destination.clear();

        for (const auto& link : proc_.modulationLinks())
            if (link.slot == row + 1)
            {
                source = link.source;
                destination = link.destination;
                return;
            }
    }

    // The accumulator every menu here uses.
    //
    //  Item ids are indices into a list of actions, and the list has to outlive
    //  the menu - which it does, because the callback the menu is handed is its
    //  only owner. Ids are handed out in the order items are added, so they are
    //  unique across the submenus as well as inside one: a popup reports an id,
    //  not a submenu and an id. Same shape as ModulationDrag::showMenu, which
    //  had to learn it once already.
    namespace
    {
        using MenuActions = std::vector<std::function<void()>>;

        void addMenuItem (juce::PopupMenu& parent, std::shared_ptr<MenuActions> actions,
                          const juce::String& text, bool enabled, bool ticked,
                          std::function<void()> fn)
        {
            parent.addItem (juce::PopupMenu::Item (text).setEnabled (enabled)
                                .setTicked (ticked)
                                .setID ((int) actions->size() + 1));
            actions->push_back (std::move (fn));
        }

        void runMenu (juce::PopupMenu& menu, juce::Component* anchor,
                      std::shared_ptr<MenuActions> actions)
        {
            juce::Component::SafePointer<juce::Component> safeAnchor (anchor);
            auto onResult = [actions] (int result)
            {
                if (result >= 1 && result <= (int) actions->size())
                    (*actions)[(size_t) result - 1]();
            };

            //  From the anchor, not from a member: this is a free function and
            //  the anchor is the only component in reach - see ui/Menu.h for why
            //  the anchoring call also carries the LookAndFeel.
            if (safeAnchor != nullptr)
                osui::menu::show (menu, *safeAnchor, onResult);
            else
                menu.showMenuAsync (juce::PopupMenu::Options(), onResult);
        }
    }

    void MatrixPage::chooseSource (int row)
    {
        if (row < 0 || row >= (int) rows_.size())
            return;

        std::string oldSource, oldDestination;
        rowPair (row, oldSource, oldDestination);

        // The menu outlives this call and the actions it holds capture whoever
        // is going to apply them. A popup can still be open when the window is
        // closed, and the click then arrives after this page is gone - so the
        // lambdas hold a SafePointer rather than `this`. ModulationDrag's menu
        // guards only its anchor; this guards the owner too, because unlike a
        // cell this page owns sixty-four components.
        juce::Component::SafePointer<MatrixPage> safe (this);

        auto actions = std::make_shared<MenuActions>();
        juce::PopupMenu menu;

        // One submenu per family, in the dock's order and with the dock's names,
        // so the same source is in the same place in both lists. A flat menu
        // would be twenty-odd items with the LFOs and the voice controls
        // interleaved alphabetically, which is the thing the families exist to
        // avoid.
        static const char* const kFamilies[] = { "LFO", "ENV", "RND", "MACRO", "PERF" };
        for (const char* family : kFamilies)
        {
            juce::PopupMenu group;
            for (const auto& name : proc_.modulationSources())
                if (juce::String (moddrag::familyOf (name)) == family)
                {
                    const std::string chosen = name;   // by value: must outlive this
                    addMenuItem (group, actions, moddrag::sourceLabel (name), true,
                                 name == oldSource,
                                 [safe, row, chosen, oldSource, oldDestination]
                                 {
                                     if (safe == nullptr)
                                         return;
                                     if (oldSource.empty())
                                         // Nothing to keep, so the pair is not
                                         // complete yet: ask for the other half
                                         // and connect only once both are chosen.
                                         safe->chooseDestination (row, juce::String (chosen));
                                     else
                                         // Renamed in place, so the row keeps its
                                         // slot - and with it the amount, the
                                         // power and the three switches, which are
                                         // all named from the slot.
                                         safe->assignDestination (row, chosen, oldDestination);
                                 });
                }

            if (group.getNumItems() > 0)
                menu.addSubMenu (family, group);
        }

        if (! oldSource.empty())
        {
            menu.addSeparator();
            addMenuItem (menu, actions, "Disconnect", true, false,
                         [safe, oldSource, oldDestination]
                         {
                             if (safe == nullptr)
                                 return;
                             safe->proc_.disconnectModulation (oldSource, oldDestination);
                             safe->refreshCaptions();
                         });
        }

        runMenu (menu, rows_[(size_t) row]->src, actions);
    }

    void MatrixPage::chooseDestination (int row, const juce::String& chosenSource)
    {
        if (row < 0 || row >= (int) rows_.size())
            return;

        std::string oldSource, oldDestination;
        rowPair (row, oldSource, oldDestination);

        // An empty argument means "the source this row already has". It stays
        // empty only for a row that has nothing at all, which is exactly the case
        // where there is nothing to hang a destination on.
        const std::string source = chosenSource.isNotEmpty() ? chosenSource.toStdString()
                                                             : oldSource;
        if (source.empty())
            return;

        // As in chooseSource: the menu can outlive this page, so the actions hold
        // a SafePointer to it rather than a raw `this`.
        juce::Component::SafePointer<MatrixPage> safe (this);

        // Fixed groups follow engine prefixes. The module group is dynamic.
        struct Group { const char* prefix; const char* name; };
        static const Group kGroups[] = {
            { "osc_1_",             "Oscillator 1" },
            { "osc_2_",             "Oscillator 2" },
            { "osc_3_",             "Oscillator 3" },
            { "sample_",            "Sample"       },
            { "filter_1_",          "Filter 1"     },
            { "filter_2_",          "Filter 2"     },
            { "filter_fx_",         "Filter FX"    },
            { "lfo_",               "LFOs"         },
            { "random_",            "Randoms"      },
            { "env_",               "Envelopes"    },
            { "modulation_",        "Mod Matrix"   },
            { "chorus_",            "Chorus"       },
            { "compressor_",        "Compressor"   },
            { "delay_",             "Delay"        },
            { "distortion_",        "Distortion"   },
            { "phaser_",            "Phaser"       },
            { "flanger_",           "Flanger"      },
            { "reverb_",            "Reverb"       },
            { "eq_",                "Equalizer"    },
            { "frequency_shifter_", "Freq Shifter" },
        };
        constexpr int kNumGroups = (int) (sizeof (kGroups) / sizeof (kGroups[0]));
        constexpr int kGlobal = -1, kModules = -2;

        // The names and their captions, looked up once: there are several hundred
        // of them and each caption is a walk of the parameter table, so doing it
        // per group would walk that table twice over.
        struct Entry { std::string name; juce::String label; int group; int instance = -1; };
        std::vector<Entry> entries;
        entries.reserve (256);

        for (const auto& name : proc_.modulationDestinations())
        {
            if (name.rfind ("user_mod_", 0) == 0) continue;
            int group = kGlobal;
            for (int g = 0; g < kNumGroups; ++g)
                if (juce::String (name).startsWith (kGroups[g].prefix))
                {
                    group = g;
                    break;
                }
            entries.push_back ({ name, juce::String (proc_.modulationDestinationLabel (name)),
                                 group });
        }

        // Do not offer unused slot parameters as working destinations.
        for (const auto& target : matrixModuleTargets (proc_))
            if (proc_.isModulationDestination (target.name))
                entries.push_back ({ target.name, target.caption, kModules, target.instance });

        auto actions = std::make_shared<MenuActions>();
        auto fill = [&] (juce::PopupMenu& parent, int wanted)
        {
            for (const auto& entry : entries)
                if (entry.group == wanted)
                {
                    const std::string chosen = entry.name;   // by value: must outlive this
                    addMenuItem (parent, actions, entry.label, true,
                                 chosen == oldDestination,
                                 [safe, row, source, chosen, instance = entry.instance]
                                 {
                                     if (safe == nullptr) return;
                                     if (instance >= 0)
                                     {
                                         const auto current = matrixModuleTargets (safe->proc_);
                                         if (std::none_of (current.begin(), current.end(), [&] (const auto& t)
                                             { return t.instance == instance && t.name == chosen; }))
                                             return;
                                     }
                                     safe->assignDestination (row, source, chosen);
                                 });
                }
        };

        juce::PopupMenu menu;

        // "Global" first, the way vital puts its misc submenu first: it is the
        // only group whose membership nobody can guess, so it is the worst one to
        // bury at the bottom of a list of twenty.
        juce::PopupMenu globals;
        fill (globals, kGlobal);
        if (globals.getNumItems() > 0)
            menu.addSubMenu ("Global", globals);

        for (int g = 0; g < kNumGroups; ++g)
        {
            juce::PopupMenu sub;
            fill (sub, g);
            if (sub.getNumItems() > 0)
                menu.addSubMenu (kGroups[g].name, sub);
        }

        juce::PopupMenu modules;
        fill (modules, kModules);
        if (modules.getNumItems() > 0)
            menu.addSubMenu ("Modules", modules);

        if (! oldDestination.empty())
        {
            menu.addSeparator();
            addMenuItem (menu, actions, "Disconnect", true, false,
                         [safe, oldSource, oldDestination]
                         {
                             if (safe == nullptr)
                                 return;
                             safe->proc_.disconnectModulation (oldSource, oldDestination);
                             safe->refreshCaptions();
                         });
        }

        runMenu (menu, rows_[(size_t) row]->dst, actions);
    }

    void MatrixPage::assignDestination (int row, const std::string& source,
                                        const std::string& destination)
    {
        std::string oldSource, oldDestination;
        rowPair (row, oldSource, oldDestination);

        if (oldSource.empty())
        {
            // A new connection. The engine starts one at zero, which is a
            // connection that does nothing, and a menu has no drag travel to take
            // a depth from the way a drop does - so the same floor the control
            // port applies. Bipolar is deliberately left alone: the engine sets
            // it from the source's own default (an LFO is bipolar, an envelope is
            // not) and the row's switch then shows whichever it chose.
            const int slot = proc_.connectModulation (source, destination);
            if (slot > 0)
                proc_.setControlValue ("modulation_" + std::to_string (slot) + "_amount",
                                       ErraSynthAudioProcessor::kDefaultModulationAmount);
        }
        else
        {
            // Same slot, so nothing has to be re-applied: amount, power, bipolar,
            // stereo and bypass are parameters *of the slot*, not fields of the
            // pair, and reassignModulation() never moves the connection.
            proc_.reassignModulation (oldSource, oldDestination, source, destination);
        }

        // Both, and in this order: the captions and the row's visibility come
        // from refreshCaptions(), the controls' own values from syncFromEngine().
        // Without the second, a row created from a menu would draw its amount at
        // zero until the editor's next tick, which reads as "the click did
        // nothing".
        refreshCaptions();
        syncFromEngine();
    }

    void MatrixPage::syncFromEngine()
    {
        for (auto& row : rows_)
        {
            if (row->amount != nullptr)  row->amount->syncFromEngine();
            if (row->power != nullptr)   row->power->syncFromEngine();
            if (row->bipolar != nullptr) row->bipolar->syncFromEngine();
            if (row->stereo != nullptr)  row->stereo->syncFromEngine();
            if (row->bypass != nullptr)
            {
                row->bypass->syncFromEngine();
                // A muted route can still be edited. Follow the parameter even
                // when the host changes it without changing either endpoint.
                const bool off = row->bypass->isVisible() && row->bypass->getToggleState();
                const float alpha = off ? 0.70f : 1.0f;
                if (std::abs (row->num->getAlpha() - alpha) > 0.005f)
                {
                    row->num->setAlpha (alpha);
                    row->src->setAlpha (alpha);
                    row->dst->setAlpha (alpha);
                    juce::Component* parts[] = { row->power, row->bipolar, row->stereo, row->amount };
                    for (auto* part : parts)
                        if (part) part->setAlpha (off ? 0.54f : 1.0f);
                }
            }
        }
    }

    void MatrixPage::resized()
    {
        // One layout for the fixed header and the scrolling rows. Give
        // destinations more space for module names and parameter units.
        constexpr int kPad = 6, kHeaderH = kHeaderHeight;
        constexpr int kNumW = 44, kRowH = 36, kFlagSide = 28;
        constexpr int kBipW = 44, kLRW = 58, kBypassW = 58, kPowerW = 46;
        constexpr float kEndFraction = 0.20f;

        auto area = getLocalBounds();
        auto header = area.removeFromTop (kHeaderH);

        // The remap panel, when it is open, comes off the bottom and the table
        // takes what is left - the same thing vital's own matrix does with its
        // remap section. Its height is the panel's own preferred height rather
        // than a number repeated here, so the two cannot drift apart (see
        // RemapCurvePanel::preferredHeight for what happens when they do). The
        // clamp is only for a page squeezed far below the height it is built
        // for: the table keeps 120px, so the panel degrades before the table
        // disappears.
        if (curveRow_ >= 0)
        {
            constexpr int kCurvePanelH = osui::RemapCurvePanel::preferredHeight;
            const int h = juce::jmin (kCurvePanelH, juce::jmax (0, area.getHeight() - 120));
            curvePanel_.setBounds (area.removeFromBottom (h));
        }

        viewport_.setBounds (area);

        if (connected_.size() != rows_.size())
            connected_.assign (rows_.size(), false);

        const int width   = juce::jmax (560, viewport_.getMaximumVisibleWidth() - 2);
        const int inner   = width - kPad * 2;
        const int endW    = juce::jmax (110, (int) ((float) inner * kEndFraction));
        const int numShow = visibleRowCount();

        int contentH = 4;                 // the gap above the first row
        for (int i = 0; i < numShow; ++i)
            contentH += kRowH;
        content_.setSize (width, contentH + 8);
        content_.rows   = numShow;
        content_.rowH   = kRowH;
        content_.firstY = 4;

        // The part of the viewport the rows do not reach. Kept for paint(): the
        // empty-state sentence sits in it. Measured from the content and not
        // from the page, because the viewport fills everything the header left -
        // there is no "below the table" rectangle to take, the rows simply stop
        // 240px short of the bottom and the page shows through.
        spareArea_ = viewport_.getBounds().withTop (viewport_.getY() + content_.getHeight());

        struct Columns
        {
            juce::Rectangle<int> num, source, bipolar, stereo, bypass, power, amount, destination;
        };

        auto columnsFor = [&] (juce::Rectangle<int> r)
        {
            Columns c;
            c.num     = r.removeFromLeft (kNumW);
            c.source  = r.removeFromLeft (endW - 16);
            c.bipolar = r.removeFromLeft (kBipW);
            c.stereo  = r.removeFromLeft (kLRW);
            c.bypass  = r.removeFromLeft (kBypassW);
            c.power   = r.removeFromLeft (kPowerW);
            // The destination is taken from the right of what is left, so the
            // amount is exactly the space between the power dial and it, and
            // both ends stay put whatever the width.
            c.destination = r.removeFromRight (endW + 16);
            c.amount = r;
            return c;
        };

        // A header cell is the column it heads, exactly - the justification of
        // each label is set once in the constructor and never moves.
        {
            const auto c = columnsFor (juce::Rectangle<int> (kPad, header.getY(), inner,
                                                             kHeaderH));
            juce::Component* heads[] = { columnHeaders_[0], columnHeaders_[1], columnHeaders_[2],
                                         columnHeaders_[3], columnHeaders_[4], columnHeaders_[5],
                                         columnHeaders_[6], columnHeaders_[7] };
            const juce::Rectangle<int> cells[] = { c.num, c.source, c.bipolar, c.stereo,
                                                   c.bypass, c.power, c.amount, c.destination };
            for (int i = 0; i < 8; ++i)
                if (heads[i] != nullptr)
                    heads[i]->setBounds (cells[i].reduced (1));

            //  AMOUNT heads the rail, not the rail plus its readout. The number
            //  at the right-hand end is a readout of the rail and needs no
            //  header of its own, and a title centred over both sat 24px right
            //  of the thing it names - visible on every row, since the rail's
            //  centre is where the fill starts.
            if (heads[6] != nullptr)
                heads[6]->setBounds (cells[6].withTrimmedRight (AmountBar::kReadoutWidth)
                                             .reduced (1));

            //  The four switch cells are one cluster and read as four unrelated
            //  columns without a rule on either side of them. Published in page
            //  coordinates for paint(): a column boundary does not move when the
            //  rows scroll, so these are the one part of the table's furniture
            //  the viewport does not have to draw.
            flagLeftX_  = c.source.getRight();
            flagRightX_ = c.power.getRight();
        }

        int y = 4;
        for (int i = 0; i < (int) rows_.size(); ++i)
        {
            Row& row = *rows_[(size_t) i];
            const auto c = columnsFor (juce::Rectangle<int> (kPad, y, inner, kRowH));

            row.num->setBounds (c.num);
            row.src->setBounds (c.source.reduced (1));
            row.dst->setBounds (c.destination.reduced (1));
            if (row.amount != nullptr)
                row.amount->setBounds (c.amount.reduced (4, 2));
            // Each of the four right-hand controls is a glyph or a dial whose
            // shape decides its size, so each is given a square of the row's own
            // height - the size vital gives its bipolar and its power knob.
            if (row.power != nullptr)
                row.power->setBounds (c.power.withSizeKeepingCentre (kFlagSide, kFlagSide));
            if (row.bipolar != nullptr)
                row.bipolar->setBounds (c.bipolar.withSizeKeepingCentre (kFlagSide, kFlagSide));
            if (row.stereo != nullptr)
                row.stereo->setBounds (c.stereo.withSizeKeepingCentre (kFlagSide, kFlagSide));
            if (row.bypass != nullptr)
                row.bypass->setBounds (c.bypass.withSizeKeepingCentre (44, kFlagSide));

            y += kRowH;
        }

        // Where the two editable cells ended up.
        //
        //  A popup is its own window and lands wherever it likes, so a screenshot
        //  of a menu cannot say which row it belongs to. These rectangles can -
        //  and they are also the only way a probe can aim a click at a cell that
        //  is drawn as nothing but text. getScreenBounds() rather than
        //  localAreaToGlobal(): these cells are children of content_, which is not
        //  the component being laid out here.
        //
        //  Published once per geometry and not once per resize, because a trace
        //  line is appended and one per resize would bury the line being looked
        //  for. Same reason the dock's layout dump is one-shot.
        if (moddrag::traceEnabled() && isShowing()
            && (numShow != dumpedRows_ || width != dumpedWidth_))
        {
            dumpedRows_ = numShow;
            dumpedWidth_ = width;

            // The scroll offset goes in every line: a cell's screen bounds move
            // with it, and resized() is not called when the viewport scrolls, so
            // without this there would be no way to tell a current dump from one
            // taken before a scroll.
            const int scroll = viewport_.getViewPositionY();

            // The window's own rectangle at the moment the cells were measured.
            // The cells are published in *screen* coordinates, so a window that
            // has not finished settling - or that moved - silently invalidates
            // every one of them. This is what makes that visible.
            if (auto* top = getTopLevelComponent())
                moddrag::trace ("matrixwin   screen " + top->getScreenBounds().toString());

            for (int i = 0; i < numShow; ++i)
            {
                const Row& row = *rows_[(size_t) i];
                // The row number as well, because it is a third clickable thing
                // in the row now - the way into the remap curve - and it is drawn
                // in the same 34px as the number itself. A different word from
                // "src"/"dst" rather than a third case of one, so a probe reading
                // the older two is unaffected.
                if (row.num != nullptr)
                    moddrag::trace ("matrixnum " + juce::String (i + 1) + "  shown "
                                    + juce::String (row.num->isVisible() ? 1 : 0)
                                    + "  choosable "
                                    + juce::String (row.num->isChoosable() ? 1 : 0)
                                    + "  scroll " + juce::String (scroll) + "  screen "
                                    + row.num->getScreenBounds().toString());
                if (row.src != nullptr)
                    moddrag::trace ("matrixcell " + juce::String (i + 1) + "  src  shown "
                                    + juce::String (row.src->isVisible() ? 1 : 0) + "  scroll "
                                    + juce::String (scroll) + "  screen "
                                    + row.src->getScreenBounds().toString());
                // The amount rail had no published rectangle, so a probe could
                // only find it by guessing where between the power dial and the
                // destination it sits. Same one-shot dump as the two cells:
                // it is the rectangle the hover cursor and the drag both use.
                if (row.amount != nullptr)
                    moddrag::trace ("matrixbar " + juce::String (i + 1) + "  shown "
                                    + juce::String (row.amount->isVisible() ? 1 : 0) + "  scroll "
                                    + juce::String (scroll) + "  screen "
                                    + row.amount->getScreenBounds().toString());
                if (row.dst != nullptr)
                    moddrag::trace ("matrixcell " + juce::String (i + 1) + "  dst  shown "
                                    + juce::String (row.dst->isVisible() ? 1 : 0) + "  scroll "
                                    + juce::String (scroll) + "  screen "
                                    + row.dst->getScreenBounds().toString());
            }
        }
    }

    // The rule between two routed rows.
    //
    //  Drawn by the component that scrolls rather than by the page, because a
    //  line painted by the page stays where it was while the rows move under it.
    //  No line above the first row and none under the last: the header already
    //  draws the one above, and a rule under a single row would be a box.
    void MatrixPage::TableContent::paint (juce::Graphics& g)
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)

        if (rows <= 1 || rowH <= 0)
            return;

        //  Faint enough to be a rule and not a border: this skin draws no
        //  borders, and a row is told from its neighbour by one hairline, not by
        //  a striped band. 0.16 of kBodyText lands near #c6ccd8 on this page -
        //  about 1.5:1, which is a line you see when you look for it and never
        //  one you notice in passing. It was 0.10 for one build, which measured
        //  15/255 above the page: present in the pixel dump and invisible in the
        //  screenshot, i.e. the worst of both.
        g.setColour (osui::kBodyText.withAlpha (0.16f));
        for (int i = 1; i < rows; ++i)
            g.fillRect (6, firstY + i * rowH, getWidth() - 12, 1);
    }

    void MatrixPage::paint (juce::Graphics& g)
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
        g.fillAll (osui::kPageBg);

        const int w = getWidth();
        const int headerBottom = kHeaderHeight;

        // the rule under the column strip: the one line the table needs
        //
        //  kBodyText at 0.22 rather than 0.14: at 0.14 the line was there and
        //  nobody could see it, so the header read as eight words floating over
        //  the first row rather than as a caption over a table.
        g.setColour (osui::kBodyText.withAlpha (0.22f));
        g.fillRect (6, headerBottom - 1, w - 12, 1);

        //  The four switch columns are one cluster, and four evenly spaced
        //  glyphs with no rule between them read as four unrelated things. Two
        //  hairlines say "these belong together" without boxing them: the top
        //  four pixels of each line run up into the header so the grouping
        //  covers the words as well as the controls.
        //
        //  They stop where the rows stop, not at the bottom of the viewport. The
        //  viewport fills the page, so a line drawn to its bottom crossed the
        //  whole empty state - two rules running through the sentence that says
        //  there is nothing here yet.
        //
        //  And they are not drawn at all while the table is empty. With one row
        //  to their name they came out as two 48px stubs hanging off the column
        //  strip, which read as lines that had been cut off rather than as a
        //  column boundary. There is nothing on those four columns to group yet.
        const int rowsBottom = viewport_.getY() + content_.getHeight();
        if (! tableEmpty_ && flagLeftX_ > 6 && flagRightX_ > flagLeftX_
            && rowsBottom > headerBottom)
        {
            g.setColour (osui::kBodyText.withAlpha (0.11f));
            const int top = headerBottom - 6;
            g.fillRect (flagLeftX_,  top, 1, rowsBottom - top);
            g.fillRect (flagRightX_, top, 1, rowsBottom - top);
        }

        // ---- the empty state -----------------------------------------------
        //
        if (tableEmpty_ && spareArea_.getHeight() >= 96)
        {
            const int cx = w / 2;
            const int cy = spareArea_.getCentreY() + 8;

            g.setColour (osui::kAccentMatrix.base.withAlpha (0.70f));
            g.fillRoundedRectangle (juce::Rectangle<float> ((float) cx - 16.0f,
                                                            (float) (cy - 36), 32.0f, 3.0f),
                                    1.5f);

            g.setColour (osui::kHeadingText);
            g.setFont (osui::valueFont (15.0f));
            g.drawText ("No modulation routes",
                        juce::Rectangle<int> (0, cy - 22, w, 20),
                        juce::Justification::centred, false);

        }
    }

    // ========================================================================
    //  ModSourceDock
    // ========================================================================
    namespace
    {
        // The families that get a block of their own, in the order they are read
        // left to right. Everything else the engine reports - the macros and the
        // performance controls, and any family a later engine adds - goes in the
        // chip strip underneath, because a family with no curve to draw does not
        // need a block's worth of height to say its name.
        const char* const kBlockOrder[] = { "ENV", "LFO", "RND" };
        const char* const kChipOrder[]  = { "MACRO", "PERF" };

        // "ENV" is not a caption either - but the caption it used to spell out
        // ("ENVELOPES", 66px) is now on the same row as the member tabs, in a
        // 44px column, so the block says the family's own key and lets the tabs
        // and the coloured dot say the rest. See Block::paint.

        // Which member of a family a tab is. A number, because eight tabs across
        // 340px have no room for the family's name eight times over and the block
        // already says it once; but "TRIG" for the bare global random source,
        // which is one of the five random sources without being one of the four.
        //
        //  It used to say "ALL", and that was a lie a reader had no way to see
        //  through: "ALL" next to "1 2 3 4" reads as "show every random", when
        //  the source behind it is one value drawn per note and held for that
        //  note's whole length (TriggerRandom - no rate, no style). Renamed
        //  2026-10-17; the tab also moved to the END of the row (see
        //  rebuildChips), because it is the one that is not an LFO.
        //
        //  The number comes from the source's own name and not from its position
        //  in the list. Counting positions instead is how the random family came
        //  to be labelled "ALL 2 3 4 5": the global source took slot one, so
        //  random_1 was the second member and got called 2.
        juce::String tabLabel (const std::string& source, int position)
        {
            if (source == "random")
                return "TRIG";

            const int index = sourceIndex (source);
            return index > 0 ? juce::String (index) : juce::String (position + 1);
        }

        // How many grid rows a tier of n controls needs at the column count the
        // dock hands it. The panel re-derives this from the height it is actually
        // given, so being wrong here is a band a few pixels tall or short and
        // never an overflowing one.
        int tierRows (int count, int columns)
        {
            return count <= 0 ? 0 : (count + columns - 1) / columns;
        }
    }

    // ---- Block ------------------------------------------------------------

    ModSourceDock::Block::Block (ErraSynthAudioProcessor& proc, const Family& family)
        : proc_ (proc), family_ (family)
    {
        buildTabs();

        //  A block is a card, and like the module columns it is a card the skin
        //  designer could not see: paint() fills it with widgetBg and puts the
        //  family's colour on the disc beside the title, and neither was
        //  recorded, so the dock's three big blocks answered `pageBg` and a
        //  click on ENV/LFO/RND recoloured the dock behind them.
        ostheme::skinSlot (*this, osui::kWidgetBg,    0);
        ostheme::skinSlot (*this, family_.colour,     1);
    }

    std::string ModSourceDock::Block::selectedSource() const
    {
        if (selected_ < 0 || selected_ >= (int) family_.members.size())
            return std::string();

        return family_.members[(size_t) selected_];
    }

    juce::Rectangle<int> ModSourceDock::Block::titleScreenBounds() const
    {
        return titleArea_.translated (getScreenPosition().x, getScreenPosition().y);
    }

    juce::Rectangle<int> ModSourceDock::Block::panelScreenBounds (int index) const
    {
        if (index < 0 || index >= panels_.size())
            return juce::Rectangle<int>();

        return panels_[index]->getScreenBounds();
    }

    juce::Rectangle<int> ModSourceDock::Block::smoothScreenBounds() const
    {
        return smoothBtn_ != nullptr ? smoothBtn_->getScreenBounds() : juce::Rectangle<int>();
    }

    bool ModSourceDock::Block::smoothIsOn() const
    {
        return smoothBtn_ != nullptr && smoothBtn_->isOn != nullptr && smoothBtn_->isOn();
    }

    // The curve editor the dock publishes handles for. Found by asking rather
    // than remembered, because the block behind it is rebuilt on every tab click
    // and a pointer kept across that rebuild is a pointer into freed memory.
    LfoCurveEditor* ModSourceDock::lfoCurve()
    {
        for (auto* block : blocks_)
            if (auto* curve = dynamic_cast<LfoCurveEditor*> (block->curve()))
                return curve;

        return nullptr;
    }

    juce::String ModSourceDock::selectedMembers() const
    {
        juce::String out;
        for (auto* block : blocks_)
            out << block->familyTitle() << ':' << block->selectedSource().c_str() << ';';
        return out;
    }

    void ModSourceDock::Block::buildTabs()
    {
        tabs_.clear();

        for (int i = 0; i < (int) family_.members.size(); ++i)
        {
            const std::string& source = family_.members[(size_t) i];
            auto* tab = new MemberTab (source, tabLabel (source, i), family_.colour);

            //  The one tab in this row that is not an LFO says so, because its
            //  label cannot: three letters beside four numbers can only hint.
            if (source == "random")
                tab->setTooltip ("Trigger random - one value drawn per note, "
                                 "held for that note's whole length (no rate, no style)");

            tab->onPick = [this] (const std::string& picked)
            {
                for (int j = 0; j < (int) family_.members.size(); ++j)
                    if (family_.members[(size_t) j] == picked)
                    {
                        setSelected (j);
                        return;
                    }
            };

            tab->onDragChanged = [this] (const std::string& source)
            {
                if (onDragChanged != nullptr)
                    onDragChanged (source);
            };

            addAndMakeVisible (*tab);
            tabs_.add (tab);
        }

        if (! family_.members.empty())
            selected_ = juce::jlimit (0, (int) family_.members.size() - 1, selected_);

        // Open on a member the block can actually show something for. One of the
        // random sources is the bare "random" - everything at once, which has no
        // parameters of its own - and a block that opened on it would look broken
        // rather than look like it was showing the global source. It is still
        // there, one tab to the left, for the reader who wants it.
        if (! family_.members.empty()
            && dockLayoutFor (family_.members[(size_t) selected_]).empty())
            for (int i = 0; i < (int) family_.members.size(); ++i)
                if (! dockLayoutFor (family_.members[(size_t) i]).empty())
                {
                    selected_ = i;
                    break;
                }

        for (int i = 0; i < tabs_.size(); ++i)
            tabs_[i]->setSelected (i == selected_);

        buildDetail();
    }

    void ModSourceDock::Block::setSelected (int index)
    {
        if (family_.members.empty())
            return;

        const int wanted = juce::jlimit (0, (int) family_.members.size() - 1, index);
        if (wanted == selected_)
            return;

        selected_ = wanted;
        for (int i = 0; i < tabs_.size(); ++i)
            tabs_[i]->setSelected (i == selected_);

        buildDetail();
        resized();
        repaint();

        if (onSelectionChanged != nullptr)
            onSelectionChanged();
    }

    void ModSourceDock::Block::buildDetail()
    {
        curve_.reset();
        panels_.clear();
        mainTier_ = false;
        mainRows_ = 0;
        dimRows_ = 0;

        const std::string source = selectedSource();
        if (source.empty())
        {
            resized();
            repaint();
            return;
        }

        const juce::String kind (moddrag::familyOf (source));
        const int index = sourceIndex (source);

        // Make the engine run this modulator for as long as the block is showing
        // it. Without this the curves of everything but the amp envelope are
        // stills: the engine switches off every modulator nothing is routed to,
        // and their status readouts then report the last value they wrote before
        // they stopped - which reads as a playhead parked at the top of the
        // shape, or as a random that never moves. vital makes the same request
        // from its own modulation buttons (modulation_button.cpp:325).
        //
        // Only the three families with a curve, and only by name the engine
        // knows: SoundEngine::enableModSource looks the source up and
        // dereferences it without a guard, and the chip families below
        // (MACRO / PERF) do not go through this path.
        if (kind == "ENV" || kind == "LFO" || kind == "RND")
            proc_.showModulator (source);

        // The curve, and both of them are editable - by two different routes.
        // An LFO's shape *is* a LineGenerator the engine owns and renders, so
        // its editor writes that object through the pointer getLfoSource() hands
        // out and no parameter is involved. An envelope's shape is its six times
        // and three powers, all parameters, all reachable through
        // setControlValue - so its handles are the same read-modify-write the
        // knobs underneath perform, and the dial and the corner stay in step
        // without being wired to each other.
        //
        // This comment used to say the opposite: that an envelope was not a
        // special case that had been skipped, because "vital draws no envelope
        // curve in its own envelope panel either". That half was simply wrong.
        // EnvelopeSection's constructor builds an EnvelopeEditor and hands it
        // all nine sliders (envelope_section.cpp:116-127), so vital's own
        // envelope panel is a draggable curve - and a shape reachable only
        // through nine dials was the one thing this panel did worse than the
        // reference.
        //
        //  The bare "random" is the one source in these three families whose
        //  index is 0, and it used to fall through to PerfGlyphView: a tile drawn
        //  for a source with no control behind it. It has no control - no rate, no
        //  style - but it does have a value the engine publishes, and a value is
        //  what this space is for, so it reads its own trace like its four
        //  numbered siblings.
        if (! osui::viewsDisabled())
        {
            if (kind == "LFO" && index > 0)
                curve_ = std::make_unique<LfoCurveEditor> (proc_, index);
            else if (kind == "ENV" && index > 0)
                curve_ = std::make_unique<EnvCurveView> (proc_, index);
            else if (kind == "RND" && (index > 0 || source == "random"))
                curve_ = std::make_unique<RandomShapeView> (proc_, index);
            else
                // Nothing in today's engine lands here: these three families are
                // the only ones a Block is built for, and every member of all
                // three now has either an index or a curve. Kept as the honest
                // answer for a source the engine might grow - a tile that says it
                // has no picture, rather than an empty rectangle that says
                // nothing. PerfGlyphView's live branch has never run for the same
                // reason: it needs a source with a parameter and no index.
                curve_ = std::make_unique<PerfGlyphView> (proc_, source,
                                                          moddrag::sourceLabel (source));
        }

        if (curve_ != nullptr)
        {
#if ERRA_FX_ONLY
            //  The ENV view turns its own caption on in its constructor, because
            //  EngineView::setCaption is protected and that is the only place
            //  allowed to say it ("needs MIDI notes from the host", 12-8), so this
            //  call must not clear it again.  Every other view here still shows no
            //  caption: the LFO spends that row on its interpolation switch.
            if (kind != "ENV")
#endif
            curve_->setCaptionVisible (false);
            // The capability is granted from outside, the way the Fx pedals grant
            // it to their pictures: interception is the whole switch, so a view
            // nobody turned on cannot be dragged and there is no second flag that
            // could come to disagree with that. Only the envelope needs asking -
            // the LFO editor turns its own on, because there is no state in which
            // its curve should be read-only.
            curve_->setEditable (kind == "ENV");
            addAndMakeVisible (*curve_);
        }

        //  Which bands this source gets is buildTiers' business - it is the one
        //  that has to know, because it rebuilds them on its own when the rate
        //  cell changes meaning.
        const Accent accent = osui::accentForName (source);

        //  The LFO's interpolation switch lives in the header row now, beside the
        //  tab strip, instead of in an 11px caption row inside the curve. The
        //  curve had been reserving that row for it, which is 11px of plot the
        //  block could not spare - the LFO's drawing area was 61px against the
        //  envelope's 72, and the three curves therefore did not start level.
        //  Vital puts the same switch on a button in its panel's title bar.
        smoothBtn_.reset();
        if (kind == "LFO" && index > 0 && ! osui::viewsDisabled())
        {
            auto* line = proc_.engine().getLfoSource (index - 1);
            smoothBtn_ = std::make_unique<SmoothButton> (accent.base);
            smoothBtn_->isOn = [line] { return line != nullptr && line->smooth(); };
            smoothBtn_->setOn = [line] (bool on)
            {
                if (line != nullptr)
                    line->setSmooth (on);
            };
            smoothBtn_->onChanged = [this] { if (curve_ != nullptr) curve_->repaint(); };
            addAndMakeVisible (*smoothBtn_);
        }

        buildTiers (source, kind, accent);
    }

    //  The two bands, built from one source's layout. Split out of buildDetail
    //  because it is also rebuilt on its own: the LFO's and random's rate cell is
    //  bound to whichever of the three rate parameters `sync` selects, so a
    //  change of `sync` re-lays these two rows without touching the curve above
    //  them - a new LfoCurveEditor would reset its sweep trail for what is a
    //  parameter change.
    void ModSourceDock::Block::buildTiers (const std::string& source,
                                           const juce::String& kind,
                                           const Accent& accent)
    {
        panels_.clear();
        mainTier_ = false;
        mainRows_ = 0;
        dimRows_ = 0;
        rateSeen_ = -1;

        Layout layout = dockLayoutFor (source);
        if (layout.empty())
        {
            resized();
            repaint();
            return;
        }

        //  Which of the three rate parameters is the live one. Read here rather
        //  than inside the layout file because it is engine state: `sync` decides
        //  whether the cell beside it is Hz, a division, or a keytrack offset
        //  (TempoChooser::process). The two it does not select are dropped
        //  outright - see withLiveRate.
        if (kind == "LFO" || kind == "RND")
        {
            const std::string syncName = source + "_sync";
            if (proc_.engine().getControls().count (syncName) > 0)
                rateSeen_ = juce::roundToInt (engineRawValue (proc_, syncName));

            if (rateSeen_ >= 0)
            {
                layout = withLiveRate (layout, rateSeen_);

                //  The rate cell keeps the first slot whichever of the three is
                //  in it. The whole point of the merge is that the control does
                //  not move when the source does - and keytrack_transpose lives
                //  in the last group, so without this the cell would jump to the
                //  end of the row on Keytrack and back again.
                Layout reordered;
                reordered.push_back ({ juce::String(),
                                       { source + "_" + osui::liveRateTail (rateSeen_) }, 1 });

                for (auto& group : layout)
                {
                    auto& params = group.params;
                    params.erase (std::remove (params.begin(), params.end(),
                                               reordered.front().params.front()),
                                  params.end());
                    if (! params.empty())
                        reordered.push_back (group);
                }

                layout = std::move (reordered);
            }
        }

        // Rate stays in the first slot across sync modes. RND has room beside
        // it for the full style name, including Sample & Hold.
        const std::string rateParam = rateSeen_ >= 0
                                        ? source + "_" + osui::liveRateTail (rateSeen_)
                                        : std::string();

        auto mainControl = [&] (const std::string& name)
        {
            if ((! rateParam.empty() && name == rateParam) || (kind == "RND" && name == source + "_style"))
                return true;

            const auto* d = detailsFor (name);
            return d != nullptr && ! isChoice (*d) && ! isSwitch (*d);
        };

        const int mainCols = osui::dockMainColumns (kind);

        const Layout main = splitSourceTier (source, kind, layout, true, mainControl, mainCols);
        // The same veto on the dim pass, so a name the main row refused lands
        // here instead of falling off both tiers - see splitSourceTier.
        const Layout rest = splitSourceTier (source, kind, layout, false, mainControl, mainCols);

        // fitColumns is off and an explicit column count is supplied instead. The
        // block's width follows the module grid, so there is nothing for
        // the panel's "pick the count that keeps a cell readable" search to
        // decide - and it would decide against this layout, spending a row of a
        // two-row band to reach six columns of 56px.
        auto addTier = [&] (const Layout& tier, bool dim)
        {
            if (tier.empty() || tier.front().params.empty())
                return;

            auto* panel = new ParamPanel (proc_, juce::String(), tier, accent,
                                          std::string(), dim ? osui::kDockDimColumns : mainCols,
                                          false, false, dim);
            panel->setShowInMatrixHandler (matrixHandler_);
            panel->setDimmed (dim);
            // Match the caption baseline of the neighbouring dials.
            if (! dim)
                for (auto* child : panel->getChildren())
                {
                    if (auto* choice = dynamic_cast<ChoiceCell*> (child))
                        choice->setDockMain();
                    if (kind == "ENV")
                        if (auto* dial = dynamic_cast<KnobCell*> (child))
                            if (dial->destination() == source + "_sustain")
                                dial->setCaptionText ("SUSTAIN");
                }
            addAndMakeVisible (*panel);
            panels_.add (panel);
        };

        const int mainCount = main.empty() ? 0 : (int) main.front().params.size();
        const int dimCount  = rest.empty() ? 0 : (int) rest.front().params.size();

        addTier (main, false);
        mainTier_ = mainCount > 0;
        mainRows_ = mainTier_ ? juce::jmax (1, tierRows (mainCount, mainCols)) : 0;

        // Keep both timing controls separate from the three curve powers.
        // Reuse the normal panels so both groups receive every modulation hint.
        if (kind == "ENV" && dimCount == 5)
        {
            const auto& aux = rest.front().params;
            addTier ({ { {}, { aux[0], aux[1] }, 2 } }, true);
            addTier ({ { {}, { aux[2], aux[3], aux[4] }, 3 } }, true);
        }
        else
            addTier (rest, true);
        dimRows_ = tierRows (dimCount, osui::kDockDimColumns);
        dimRows_ = juce::jmin (dimRows_, 2);   // a third row is a band, not a tier

        resized();
        repaint();
    }

    void ModSourceDock::Block::syncFromEngine()
    {
        if (curve_ != nullptr)
            curve_->syncFromEngine();

        //  The rate cell is bound to whichever of the three rate parameters
        //  `sync` selects, so a change of `sync` re-lays the two bands. The bands
        //  and not the curve: the shape above did not change, and a fresh
        //  LfoCurveEditor would drop its sweep trail for what is a parameter
        //  move. rateSeen_ is -1 on the envelope, which has no rate cell.
        if (rateSeen_ >= 0)
        {
            const std::string source = selectedSource();
            const std::string syncName = source + "_sync";

            if (proc_.engine().getControls().count (syncName) > 0
                && juce::roundToInt (engineRawValue (proc_, syncName)) != rateSeen_)
            {
                buildTiers (source, juce::String (moddrag::familyOf (source)),
                            osui::accentForName (source));
                return;
            }
        }

        for (auto* panel : panels_)
            panel->syncFromEngine();
    }

    void ModSourceDock::Block::setDropHintVisible (bool on)
    {
        for (auto* panel : panels_)
            panel->setDropHintVisible (on);
    }

    void ModSourceDock::Block::setShowInMatrixHandler (std::function<void()> fn)
    {
        matrixHandler_ = fn;
        for (auto* panel : panels_)
            panel->setShowInMatrixHandler (fn);
    }

    void ModSourceDock::Block::resized()
    {
        //  The interpolation switch's slot in the header row: wide enough for the
        //  glyph to read as a line, narrow enough that eight LFO tabs still fit.
        static constexpr int kSmoothW = 26;

        auto r = getLocalBounds().reduced (5, osui::metrics::kDockBlockPad);

        //  One row for the family's name and its member tabs - see
        //  kDockBlockHeaderH. The name column is a fixed width in all three
        //  blocks, so the three tab strips start on the same x and read as one
        //  row across the dock rather than as three separate strips.
        auto header = r.removeFromTop (osui::metrics::kDockBlockHeaderH);
        titleArea_ = header.withWidth (osui::metrics::kDockNameW);

        auto tabStrip = header.withTrimmedLeft (osui::metrics::kDockNameW);
        if (smoothBtn_ != nullptr)
        {
            smoothBtn_->setBounds (tabStrip.removeFromRight (kSmoothW));
            //  A gap, because the last tab and the switch are two different
            //  controls on one line: touching, they read as one pill split in
            //  two. Eight LFO tabs leave about 2px of slack on their own.
            tabStrip.removeFromRight (4);
        }
        tabArea_ = tabStrip;

        r.removeFromTop (osui::metrics::kDockBlockTabGap);

        const int tabCount = tabs_.size();
        if (tabCount > 0)
        {
            const int gaps = osui::metrics::kDockBlockTabGap * (tabCount - 1);
            const int available = juce::jmax (0, tabArea_.getWidth() - gaps);
            for (int i = 0; i < tabCount; ++i)
            {
                const int left = available * i / tabCount;
                const int right = available * (i + 1) / tabCount;
                tabs_[i]->setBounds (tabArea_.getX() + left + i * osui::metrics::kDockBlockTabGap,
                                     tabArea_.getY(), right - left, tabArea_.getHeight());
            }
        }

        mainArea_ = dimArea_ = juce::Rectangle<int>();

        if (dimRows_ > 0)
        {
            dimArea_ = r.removeFromBottom (dimRows_ * osui::metrics::kDockBlockDimH);
            r.removeFromBottom (osui::metrics::kDockDimGap);
        }

        if (mainRows_ > 0)
        {
            mainArea_ = r.removeFromBottom (mainRows_ * osui::metrics::kDockBlockMainH);
            r.removeFromBottom (osui::metrics::kDockBlockGap);
        }

        curveArea_ = r;

        if (curve_ != nullptr)
        {
            // Below about 24px a curve is a band with a line through it, and the
            // knobs are the better use of the space.
            curve_->setVisible (curveArea_.getHeight() > 24);
            curve_->setBounds (curveArea_);
        }

        for (int i = 0; i < panels_.size(); ++i)
        {
            const bool dim = mainTier_ ? i > 0 : true;
            auto area = dim ? dimArea_ : mainArea_;
            if (dim && family_.title == "ENV" && panels_.size() == 3)
            {
                // Leave the longer power captions two thirds of the row.
                constexpr int gap = 4;
                const auto timing = area.removeFromLeft ((area.getWidth() - gap) / 3);
                area.removeFromLeft (gap);
                if (i == 1) area = timing;
            }
            panels_[i]->setVisible (! area.isEmpty());
            panels_[i]->setBounds (area);
        }
    }

    void ModSourceDock::Block::paint (juce::Graphics& g)
    {
        auto full = getLocalBounds().toFloat().reduced (0.5f);
        const bool neuOn = neu::on();

        if (neuOn)
        {
            // A block is a card: a raised surface with no outline. The family's
            // colour moves off the 1px border this skin has nowhere to put and
            // onto the disc beside the title - which is where the reference puts
            // a section's identity, and which survives being scaled down.
            neu::raised (g, full, 5.0f, osui::kWidgetBg, 0.85f);

            g.setColour (family_.colour.withAlpha (0.92f));
            g.fillEllipse ((float) titleArea_.getX() + 3.0f,
                           (float) titleArea_.getCentreY() - 3.5f, 7.0f, 7.0f);
        }
        else
        {
            const juce::Colour surface = osui::kWidgetBg;
            g.setColour (surface.getPerceivedBrightness() > 0.5f ? surface : surface.darker (0.22f));
            g.fillRoundedRectangle (full, 5.0f);
            g.setColour (family_.colour.withAlpha (0.28f));
            g.drawRoundedRectangle (full, 5.0f, 1.0f);
        }

        // Left: which family this is, on the same row as its member tabs. The
        // selected member used to be repeated at the right in full - "the tab
        // strip is numbers, and a number is only unambiguous once something says
        // what it is a number of" - but the name is now right beside the tabs,
        // so one word does both jobs and the row is 15px shorter.
        //
        // The caption is the family's own key ("ENV", "LFO", "RND") rather than
        // the plural it used to spell out. "ENVELOPES" is 66px at this weight,
        // and the column is 50: the plural would run into the tab strip. The
        // coloured dot and the member count carry the rest.
        // Keep the family dot coloured even when the light accent is too pale for text.
        g.setColour (neuOn ? juce::Colour (osui::kHeadingText) : juce::Colour (family_.colour));
        g.setFont (osui::valueFont (10.0f));
        g.drawText (family_.title,
                    titleArea_.withWidth (osui::metrics::kDockNameW)
                             .withTrimmedLeft (neuOn ? 14 : 3),
                    juce::Justification::centredLeft, false);
    }

    // ---- ModSourceDock ----------------------------------------------------

    ModSourceDock::ModSourceDock (ErraSynthAudioProcessor& proc) : proc_ (proc)
    {
        buildFamilies();
        openMemberFromEnvironment();
        refreshBadges();
        startTimerHz (4);              // slow poll: only the connection badges move
    }

    // Start on a member, for anything that cannot click a tab.
    //
    // Opening the member beforehand is what keeps a test aimed at the curve from
    // first having to press a juce::Button, which a posted message is a poor way
    // to do: the button only fires if it believes the pointer is over it at the
    // moment of release, and the first press after a window appears can be
    // dropped outright - measured, not assumed. The same escape hatch as
    // ERRA_SYNTH_TAB, and for the same reason: a state you cannot reliably get
    // into by clicking is a state that should be reachable by asking.
    //
    // "LFO" takes the family's first member and "LFO 3" its third, because the
    // three blocks are all up at once now: what a test still needs to ask for is
    // which member of a family is on screen, not which family.
    void ModSourceDock::openMemberFromEnvironment()
    {
        const auto want = juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_DOCK", "").trim();
        if (want.isEmpty())
            return;

        const juce::String family = want.upToFirstOccurrenceOf (" ", false, false).trim().toUpperCase();
        const int member = want.fromFirstOccurrenceOf (" ", false, false).trim().getIntValue();

        for (int i = 0; i < (int) families_.size(); ++i)
            if (families_[(size_t) i].title == family)
            {
                showing_ = i;
                if (member > 0)
                    for (auto* block : blocks_)
                        if (block->familyTitle() == family)
                            block->setSelected (member - 1);

                dumpedLayout_ = false;
                return;
            }

        moddrag::trace ("dock        ERRA_SYNTH_DOCK=" + want + " matches no family");
    }

    ModSourceDock::~ModSourceDock()
    {
        stopTimer();
    }

    void ModSourceDock::timerCallback()
    {
        refreshBadges();

        // Once, on the first tick after the window is on screen: the blocks are
        // laid out before they have a screen position, and this is the earliest
        // point at which their real rectangles are known. A test that has to click
        // a tab can then read them instead of re-deriving the layout - which is
        // how the first attempt at this managed to miss every time.
        //
        // Re-dump when the curve moves, not only when the member changes. A power
        // handle sits on the rendered curve, so the rectangle published for it
        // goes stale the moment the shape changes - and a reader aiming at the
        // old one presses empty space, which reads as a broken control rather
        // than as a stale reading.
        //
        // And re-dump when the dock itself moves, for the same reason and at the
        // same moment: the dump names the frame it was measured in, and a reader
        // converts through that frame. A window that moved afterwards leaves
        // every published rectangle describing where a control used to be, which
        // is worse than publishing nothing - the click lands on a real control,
        // just not the one that was aimed at.
        //
        // And when the selected member of any block changes. The dump describes
        // a layout, and switching a member is a layout change: a different tab
        // carries SELECTED and the panels underneath have been rebuilt for a
        // different source. None of that has to move the LFO curve - switching
        // ENV 1 to ENV 2 leaves it exactly where it was - so the selection is
        // checked in its own right rather than hoped to come along with it.
        const auto selection = selectedMembers();
        if (dumpedLayout_ && moddrag::traceEnabled() && isShowing())
        {
            if (getScreenBounds().getPosition() != dumpedPos_ || selection != dumpedMembers_)
                dumpedLayout_ = false;

            if (LfoCurveEditor* curve = lfoCurve())
                if (curve->engineRenderCount() != dumpedRenderCount_)
                    dumpedLayout_ = false;
        }

        if (! dumpedLayout_ && moddrag::traceEnabled() && isShowing() && ! blocks_.isEmpty())
        {
            dumpedLayout_ = true;
            dumpedPos_ = getScreenBounds().getPosition();
            dumpedMembers_ = selection;
            moddrag::trace ("dock        screen " + getScreenBounds().toString()
                            + "  families " + juce::String ((int) families_.size())
                            + "  showing " + juce::String (showing_));
            // The frame every rectangle below is expressed in. A window can move
            // between the dump and whatever reads it - Windows re-places a
            // freshly shown window, and the standalone restores a remembered
            // position - so the dump says where its own origin was and a reader
            // converts with the difference instead of assuming it is still there.
            // Without this a test aims at where the dock used to be, and the miss
            // looks like a broken control rather than a stale reading.
            if (auto* top = getTopLevelComponent())
                moddrag::trace ("window      screen " + top->getScreenBounds().toString());

            for (int i = 0; i < blocks_.size(); ++i)
            {
                auto* block = blocks_[i];

                // The whole block, so a reader can check that a tab or a knob row
                // is inside it rather than only that it was published. `rail`
                // below is the title strip, which is a different rectangle: it is
                // where the family is named, and where a reader aims to say
                // "the envelopes".
                moddrag::trace ("block       " + block->familyTitle() + "  screen "
                                + block->getScreenBounds().toString());

                // The block's title strip stands in for the rail button a family
                // used to have: it is where the family is named, and a reader who
                // wants to say "the envelopes" aims at it.
                moddrag::trace ("rail " + block->familyTitle() + "  screen "
                                + block->titleScreenBounds().toString()
                                + (i == showing_ ? "  SELECTED" : ""));

                // The LFO's interpolation switch, on the LFO block only. Published
                // with its state for the same reason the handles are: a rectangle
                // alone says where to aim, not what the engine will do when it is
                // hit.
                if (auto sw = block->smoothScreenBounds(); sw.getWidth() > 0)
                    moddrag::trace ("curveswitch " + block->familyTitle() + "  screen "
                                    + sw.toString()
                                    + "  smooth " + juce::String (block->smoothIsOn() ? 1 : 0));

                // `tab` carries its family as well as its label, and that is not
                // decoration: the labels are member numbers, every family has a
                // 1, and a reader that wants to click "the third envelope" would
                // otherwise have to guess the family back out of the source name.
                for (auto* tab : block->tabs())
                    moddrag::trace ("tab         " + block->familyTitle() + " "
                                    + tab->labelText() + "  screen "
                                    + tab->getScreenBounds().toString()
                                    + "  src " + juce::String (tab->source())
                                    + (tab->isSelected() ? "  SELECTED" : ""));

                // Named by family as well as by row: three blocks publish a
                // "group 0", so the row number alone does not say whose it is.
                for (int p = 0; p < block->panelCount(); ++p)
                    moddrag::trace ("detail      " + block->familyTitle() + " group "
                                    + juce::String (p) + "  screen "
                                    + block->panelScreenBounds (p).toString());
            }

            // The chips are what a modulation drag starts from, and they keep the
            // name they had when they were the dock's grid: `chip`, so the drag
            // test finds the same thing it always did. They are not tabs and do
            // not select anything, which is why they are not published as tabs.
            for (auto* chip : chips_)
                moddrag::trace ("chip        " + chip->labelText() + "  screen "
                                + chip->getScreenBounds().toString()
                                + "  src " + juce::String (chip->source())
                                + (chip->count() > 0 ? "  USED" : ""));

            // The curve editor owns the handles inside the plot, so it publishes
            // them rather than leaving a test to derive the mapping from the plot
            // rectangle - the handles sit on the current shape, and the shape is
            // the engine's. Same reason the tabs are dumped at all.
            if (LfoCurveEditor* curve = lfoCurve())
            {
                curve->dumpHandles();
                // Remember which render these rectangles describe, so the tick
                // above can tell when they stop describing anything.
                dumpedRenderCount_ = curve->engineRenderCount();
            }
            else
            {
                dumpedRenderCount_ = -1;
            }
        }
    }

    void ModSourceDock::syncFromEngine()
    {
        for (auto* block : blocks_)
            block->syncFromEngine();

        for (auto* chip : chips_)
            chip->syncKnob();
    }

    void ModSourceDock::setDropHintVisible (bool on)
    {
        for (auto* block : blocks_)
            block->setDropHintVisible (on);
    }

    void ModSourceDock::setShowInMatrixHandler (std::function<void()> fn)
    {
        matrixHandler_ = fn;
        for (auto* block : blocks_)
            block->setShowInMatrixHandler (fn);
    }

    void ModSourceDock::buildFamilies()
    {
        auto names = proc_.modulationSources();
        if (names == builtFrom_)
            return;

        builtFrom_ = names;

        // The engine hands these back alphabetically, which would interleave the
        // LFOs with "lift" and put every performance control above the envelopes.
        // Group first, then emit in the order a player reaches for.
        std::vector<Family> found;
        for (const auto& name : names)
        {
            const juce::String title (moddrag::familyOf (name));
            Family* family = nullptr;
            for (auto& candidate : found)
                if (candidate.title == title)
                {
                    family = &candidate;
                    break;
                }

            if (family == nullptr)
            {
                found.push_back ({ title, moddrag::accentHandleForSource (name), {} });
                family = &found.back();
            }

            family->members.push_back (name);
        }

        //  The bare "random" is the fifth source and it is not an LFO: one value
        //  drawn per note, held for that note's whole length, with no rate and no
        //  style to name. Alphabetical order puts it in front of random_1, which
        //  is how the row came to read "ALL 1 2 3 4" - one odd one out leading
        //  four of a kind. It goes last instead: 1 2 3 4 TRIG.
        for (auto& family : found)
            if (family.title == "RND")
                std::stable_partition (family.members.begin(), family.members.end(),
                                       [] (const juce::String& n) { return n != "random"; });

        auto ordered = [&found] (const char* const* order, int count)
        {
            std::vector<Family> out;
            for (int i = 0; i < count; ++i)
                for (const auto& family : found)
                    if (family.title == juce::String (order[i]))
                        out.push_back (family);
            return out;
        };

        families_.clear();
        for (const auto& family : ordered (kBlockOrder, 3))
            families_.push_back (family);
        for (const auto& family : ordered (kChipOrder, 2))
            families_.push_back (family);

        // Anything the engine grew that this file has never heard of still gets a
        // chip rather than being dropped on the floor.
        for (const auto& family : found)
        {
            bool known = false;
            for (const char* wanted : kBlockOrder)
                if (family.title == juce::String (wanted))
                    known = true;
            for (const char* wanted : kChipOrder)
                if (family.title == juce::String (wanted))
                    known = true;

            if (! known)
                families_.push_back (family);
        }

        auto isBlockFamily = [] (const juce::String& title)
        {
            for (const char* wanted : kBlockOrder)
                if (title == juce::String (wanted))
                    return true;
            return false;
        };

        blocks_.clear();
        chips_.clear();

        for (const auto& family : families_)
        {
            if (isBlockFamily (family.title))
            {
                auto* block = new Block (proc_, family);
                block->setShowInMatrixHandler (matrixHandler_);
                block->onDragChanged = [this] (const std::string& source)
                {
                    if (onDragSource != nullptr)
                        onDragSource (source);
                };
                // A tab click changes which curve is published, so the dump's
                // rectangles stop describing anything and it has to be reissued.
                block->onSelectionChanged = [this] { dumpedLayout_ = false; };
                addAndMakeVisible (*block);
                blocks_.add (block);
                continue;
            }

            for (const auto& name : family.members)
            {
                const bool macro = moddrag::familyOf (name) == "MACRO";
                auto* chip = new FamilyChip (proc_, name, moddrag::chipLabel (name),
                                             family.colour, macro);
                chip->onDragChanged = [this] (const std::string& source)
                {
                    if (onDragSource != nullptr)
                        onDragSource (source);
                };
                addAndMakeVisible (*chip);
                chips_.add (chip);
            }
        }

        if (showing_ >= (int) families_.size())
            showing_ = 0;

        dumpedLayout_ = false;
        resized();
        repaint();
    }

    void ModSourceDock::refreshBadges()
    {
        std::map<std::string, int> counts;
        for (const auto& link : proc_.modulationLinks())
            if (! link.bypassed)
                ++counts[link.source];

        auto countFor = [&counts] (const std::string& source)
        {
            const auto it = counts.find (source);
            return it == counts.end() ? 0 : it->second;
        };

        for (auto* block : blocks_)
            for (auto* tab : block->tabs())
                tab->setCount (countFor (tab->source()));

        for (auto* chip : chips_)
            chip->setCount (countFor (chip->source()));
    }

    void ModSourceDock::layoutBlocks (juce::Rectangle<int> area)
    {
        const int n = blocks_.size();
        if (n <= 0)
            return;

        // RND shares FILTER's exact edges. Split the three oscillator columns
        // equally between ENV and LFO, retaining the same gutter.
        if (n == 3)
        {
            const auto filter = metrics::moduleColumn (area, 3, 4);
            blocks_[2]->setBounds (filter);
            area.setRight (filter.getX() - metrics::kGapGroup);
        }
        const int count = n == 3 ? 2 : n;
        for (int i = 0; i < count; ++i)
            blocks_[i]->setBounds (metrics::moduleColumn (area, i, count));
    }

    void ModSourceDock::layoutChips (juce::Rectangle<int> area)
    {
        const int n = chips_.size();
        if (n <= 0)
            return;

        // A macro carries its own knob, so it needs about twice the width of a
        // chip that is only a name - and the name is needed either way, because a
        // knob with no caption is a knob you cannot identify.
        int macros = 0;
        for (auto* chip : chips_)
            if (moddrag::familyOf (chip->source()) == "MACRO")
                ++macros;

        const int gaps = osui::metrics::kDockChipGap * (n - 1);
        const int usable = juce::jmax (0, area.getWidth() - gaps);
        const int units = macros * 2 + (n - macros);
        const int unit = units > 0 ? usable / units : 0;
        const int wide = juce::jlimit (72, 132, unit * 2);
        const int narrow = juce::jmin (wide, juce::jmax (44, unit));

        // Measured first so the strip can be centred. Thirteen chips pinned to
        // the left of a 1048px band reads as a mistake; a row that fills it is
        // what "explicitly listed" is supposed to look like.
        int total = gaps;
        for (auto* chip : chips_)
            total += moddrag::familyOf (chip->source()) == "MACRO" ? wide : narrow;

        int x = area.getX() + juce::jmax (0, (area.getWidth() - total) / 2);
        for (auto* chip : chips_)
        {
            const int width = moddrag::familyOf (chip->source()) == "MACRO" ? wide : narrow;
            chip->setBounds (x, area.getY(), width, area.getHeight());
            x += width + osui::metrics::kDockChipGap;
        }
    }

    void ModSourceDock::resized()
    {
        auto r = getLocalBounds().reduced (osui::metrics::kDockPad, osui::metrics::kDockBlockPad);

        // No header row. It carried the dock's own name and a line of instruction
        // - "click a tab to edit that member - drag any chip onto a control" -
        // and both were read once and then never again, while the 14px they cost
        // came off the blocks on every frame. The chips below say what the dock
        // is without being told, and the drag behaviour is what a chip on a
        // modulation target *means*; a label explaining it is furniture, not
        // information. The blocks take the room instead.

        // The chip strip comes off the bottom first, because it is one fixed row
        // and the blocks are the part that has to fit in what is left.
        auto chipArea = r.removeFromBottom (osui::metrics::kDockChipH);
        if (! chips_.isEmpty())
            r.removeFromBottom (osui::metrics::kDockBlockGap);

        layoutBlocks (r.withX (metrics::kPageEdgeX).withWidth (getWidth() - 2 * metrics::kPageEdgeX));
        layoutChips (chipArea);
    }

    void ModSourceDock::paint (juce::Graphics& g)
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
        if (neu::on())
        {
            // The dock stops being a darker band under a hairline. Both of those
            // are ways of drawing a boundary, and this skin draws no boundaries -
            // a section is told apart by what is raised *in* it. So the dock is
            // the page's own colour and the blocks are the only structure on it,
            // which is also how the reference treats a row of cards over a page.
            g.fillAll (osui::kBackground);
            return;
        }

        const juce::Colour surface = osui::kWidgetBg;
        g.fillAll (surface.getPerceivedBrightness() > 0.5f ? juce::Colour (osui::kPageBg) : surface.darker (0.35f));

        // A hairline along the top, so the dock reads as a rail the pages sit on
        // rather than as the last band of the page above it.
        g.setColour (osui::kBody.withAlpha (0.4f));
        g.fillRect (0, 0, getWidth(), 1);
    }
}

// ============================================================================
//  ErraSynthSkinBootstrap
// ============================================================================
ErraSynthSkinBootstrap::ErraSynthSkinBootstrap()
{
    if (++openWindows > 1)
    {
        drawnFamily = osui::uifont::currentId();
        return;
    }
    ostheme::resetToDefaults();
    const auto& skinsDir = ErraSynthAudioProcessor::erraSynthSkinsDir();

    // A skin that is missing or unreadable leaves the stock table in place and
    // says so once, in the log. It is deliberately not a dialog: the window has
    // to open either way, and the default look is a complete answer.
    auto loaded = ostheme::applyByName (osui::UiSettings::get().themeName(), skinsDir);

    if (! loaded.ok)
        juce::Logger::writeToLog ("skin \"" + osui::UiSettings::get().themeName()
                                  + "\": " + loaded.detail);

    // --- which skin this *launch* wears ------------------------------------
    //  ERRA_SYNTH_SKIN=<name> overrides what settings.json asked for, and it is
    //  read *here* - in the base class, before a single widget exists - rather
    //  than in the editor's body where the other launch flags live. Applied
    //  *after* the preference, so the flag wins.
    //
    //  The placement is the whole design, and it is measured rather than
    //  argued. A skin applied after the window is built is a *change*, and a
    //  change can only reach the colours the tree walk knows how to put back:
    //  a `Default` applied after a NeuLight startup reproduces 90.14% of a
    //  launch that started on `Default`, and the other 9.86% - every
    //  accent-driven pixel, 28876 of them still literally the old skin's colour
    //  - stays behind. Applied here there is nothing to put back, and the two
    //  pictures are the same picture.
    //
    //  It is deliberately *not* a model of the SKIN menu. The menu writes the
    //  preference and says to reopen the window (see showSkinMenu), exactly
    //  because a live switch is the incomplete direction - so this flag is
    //  "start as if this skin had been chosen", which is a thing the product
    //  already does, and not "load a skin into a window that is on screen",
    //  which it does not.
    if (const char* want = std::getenv ("ERRA_SYNTH_SKIN"))
        loaded = ostheme::applyByName (juce::String (want), skinsDir);

    // Initialise the font before creating widgets. Live changes sync it again.
    osui::uifont::syncActiveFromSkin();
    drawnFamily = osui::uifont::currentId();

    // Which skin *this* process resolved, and what shape it asked for.
    //
    // Three files can answer a question close to this one and none of them is a
    // record of what ran: settings.json says what the last session asked for,
    // the .erratheme says what would happen if it were read, and the installed
    // build's own copy says what the packager thought was current. A skin
    // problem has already been mis-read once because the answer was taken from
    // the wrong one of the three, so the runtime writes its own.
    //
    // The shape and the two numbers are in the same line on purpose: "neu is on
    // but the shadow is flat" is one question, and splitting it across three
    // lines is how it becomes three.
    //
    // The name is the one that *won* - ostheme::loadedName(), i.e. the flag's
    // skin when the flag is set, not what settings.json asked for. A line that
    // echoed the preference would contradict the shape and the counts on either
    // side of it in exactly the case this line exists to diagnose.
    osui::moddrag::trace ("skin        \"" + ostheme::loadedName()
                          + "\"  ok=" + juce::String (loaded.ok ? 1 : 0)
                          + " shape=" + juce::String (ostheme::style().neu ? "neu" : "flat")
                          + "  radius=" + juce::String (ostheme::style().radius, 1)
                          + " depth=" + juce::String (ostheme::style().depth, 1)
                          + " shadow=" + juce::String (ostheme::style().shadow, 1)
                          + " sections=" + juce::String (ostheme::sectionsInUse())
                          + "  " + loaded.detail);
}

// ============================================================================
//  The two panels that open as their own window
// ============================================================================
//
//  A dropdown menu and a snap keyboard are both top-level windows, drawn over
//  the editor rather than in it, and neither can be opened by a posted click -
//  measured: the click reaches the control (the trace grows) but ComboBox's
//  showPopup never runs, so the menu is never built.  That leaves two surfaces
//  of this UI with no way to photograph them, which is why ERRA_SYNTH_PROBE_MENU
//  and ERRA_SYNTH_PROBE_SNAP exist: an index, counted in reading order over
//  whatever is on screen, and the panel opens on a timer once the window has a
//  size.  Same family as ERRA_SYNTH_TAB and ERRA_SYNTH_SKIN_DESIGNER - a state
//  a test cannot reach with a mouse.
namespace
{
    template <typename T>
    void collectOnScreen (juce::Component& c, std::vector<T*>& out)
    {
        for (auto* child : c.getChildren())
        {
            if (auto* hit = dynamic_cast<T*> (child))
                if (hit->isShowing() && hit->getScreenBounds().getWidth() > 0)
                    out.push_back (hit);

            collectOnScreen (*child, out);
        }
    }

    template <typename T>
    T* nthOnScreen (juce::Component& root, int index)
    {
        std::vector<T*> found;
        collectOnScreen (root, found);

        std::sort (found.begin(), found.end(), [] (T* a, T* b)
        {
            const auto ra = a->getScreenBounds();
            const auto rb = b->getScreenBounds();
            // Reading order: the row first, so a probe index walks the page the
            // way the eye does and stays stable when a control moves sideways.
            return ra.getY() != rb.getY() ? ra.getY() < rb.getY() : ra.getX() < rb.getX();
        });

        return (index >= 0 && index < (int) found.size()) ? found[(size_t) index] : nullptr;
    }
}

// ============================================================================
//  ErraSynthEditor
// ============================================================================
ErraSynthEditor::ErraSynthEditor (ErraSynthAudioProcessor& proc)
    : juce::AudioProcessorEditor (&proc),
      proc_ (proc),
      bar_ (proc),
      dock_ (proc),
      keyboard_ (proc)
{
    jassert (proc.engine().getKeyboardState() != nullptr);

    // The skin is already loaded by the time this body runs: ErraSynthSkinBootstrap
    // is a base of this class, and base initialisation happens before every
    // member - including the bar, the dock and the LookAndFeel, each of which
    // checks the table as it is constructed. Nothing here needs to apply it.

    // The factory preset goes into the user's library as the window opens, not
    // when the preset browser is first pulled down. "Installed" should mean the
    // file is on disk: a user who goes looking in Documents - which the README
    // tells them to do before anything else - ought to find it there, and not
    // only after they happen to open the menu that would have seeded it. Costs
    // one file check per session; see ensureFactoryPreset().
    ErraSynthAudioProcessor::ensureFactoryPreset();

    // Enumerate presets on demand. Opening an editor alone must not
    // start file reads that can outlive the host's last JUCE instance.
    ostheme::tagSection (keyboard_, ostheme::SectionId::keyboard);
    ostheme::tagSection (dock_,     ostheme::SectionId::dock);
    ostheme::tagSection (tabs_,     ostheme::SectionId::tabs);
    ostheme::tagSection (bar_,      ostheme::SectionId::bar);
    //  paint before its children paint.
    //  the containers opening one for them, because JUCE closes a container's
    //  actually drawing - the leaves open a scope from themselves rather than
    //  Tagged once, here, and sectionOf() (Theme.h) walks up from whatever is
    //  region it is in, and the only place that knows the structure is here.
    //  A skin's `sections` block can only reach a component that can say which
    // ---- which region each band is -----------------------------------------

    setLookAndFeel (&laf_);

    // The body has to be in the window before anything in it can be. This one
    // line is the difference between a window full of controls and a window
    // showing nothing but the background the editor paints under them: every
    // addAndMakeVisible below puts its component in the body, and a body with
    // no parent draws none of them anywhere - and does it quietly, with the
    // paint of the background still coming out right, which is what makes it
    // look like a layout problem rather than a missing line.
    addAndMakeVisible (body_);

    // Everything below is added to body_ rather than to the editor itself; see
    // the note on body_ in the header. Nothing else about them changes - not
    // one setBounds, not one metrics constant - because body_ is exactly the
    // size the layout was written for.
    body_.addAndMakeVisible (bar_);
    bar_.onImport = [this] { chooseAndImport(); };
    bar_.onBrowseLibrary = [this] { showPage ("PRESETS"); };
    bar_.onReport = [this] { openReport(); };
    bar_.onSetup = [this] { openSettings(); };
    bar_.onNotes = [this] { openNotes(); };
    bar_.onOpenDesigner = [this] { openSkinDesigner(); };
    bar_.onSkinChosen   = [this] (const juce::String& n) { return switchSkin (n); };
    bar_.onScale = [this] (float s) { setUiScale (s); };

    // The report is a child of this editor and is added invisible, so it costs
    // nothing until it is asked for and can never outlive the window it is
    // drawn in.
    reportPanel_ = std::make_unique<osui::ImportReportPanel>();
    reportPanel_->onClose = [this] { closeReport(); };
    // Flipping the preference in the panel has to move the badge straight away,
    // rather than at the next import.
    reportPanel_->onSettingsChanged = [this] { bar_.refresh(); };
    body_.addChildComponent (*reportPanel_);

    // The floating value readout, one for the whole editor.
    //
    // Added to body_ and not to the cell it reports on: a train cell is 34px and
    // the bubble is 30, so a child of a cell could only draw it by covering the
    // dial it describes. body_ is also where the UI-scale transform lives, so a
    // bubble hung here scales with the dials, and it is the tree
    // refreshSkinTree() walks, so a .erratheme reaches it. See ValueBubble.
    //
    // Created here rather than lazily by the first cell that wants it, for the
    // reason every other member of this editor is: one construction path is one
    // place to look, and no cell has to know whether it got there first.
    valueBubble_ = std::make_unique<osui::ValueBubble>();
    body_.addChildComponent (*valueBubble_);

    // The typed-value plate, on the same terms as the bubble above: one for the
    // whole editor (only one field can be open), a child of body_ so it scales
    // with the dials and is reached by the skin walk. Unlike the bubble it takes
    // the mouse and the keyboard - it *is* the editor for the number.
    valueEntry_ = std::make_unique<osui::ValueEntry>();
    body_.addChildComponent (*valueEntry_);

    // The dock sits along the bottom of the window, outside the tabs, not above
    // the pages. Dragging a source onto a control is the gesture the whole
    // editor is arranged around, so the things you drag have to stay reachable
    // while the thing you drag onto goes past on one of the four pages.
    //
    // It is a dock and not a strip down the side because a modulator has two
    // useful facts - the curve it produces and the numbers that shape it - and
    // 88px of width could hold neither. Across the bottom there is room for
    // both, and the pages lose height instead of width; a page can scroll,
    // and a wavetable that is 200px narrower cannot be read at all.
    //
    // There is still no standing strip for the effects. There used to be - nine
    // cells of on/off and dry/wet under the toolbar - and it was the wrong shape
    // for the job: every one of those controls already sits on the FX page in
    // its own panel header and MIX group.
    body_.addAndMakeVisible (dock_);
    dock_.onDragSource = [this] (const std::string& source)
    {
        if (source.empty())
            setDropHintVisible (false);
        else
            setDropHintVisible (true);
    };

    tabs_.setTabBarDepth (osui::metrics::kTabHeight);    tabs_.setOutline (0);
    ostheme::skinColour (tabs_, juce::TabbedComponent::backgroundColourId, osui::kPageBg);
    tabs_.setColour (juce::TabbedComponent::outlineColourId, juce::Colours::transparentBlack);

    //  The labels are recorded per button, further down: they do not exist yet.
    body_.addAndMakeVisible (tabs_);

    // Registered before the pages exist, because selecting one of them is what
    // this listens for: buildPages() puts the first tab up, and ERRA_SYNTH_TAB
    // may select another before the window is ever shown.
    tabs_.getTabbedButtonBar().addChangeListener (this);

    // The engine owns the keyboard state and processKeyboardEvents() turns it
    // into notes, so this component makes sound without going through the host.
    body_.addAndMakeVisible (keyboard_);

    buildPages();

    // Installed once the pages exist, because it is applied to the cells that
    // are already there. The matrix is a tab like any other, so the callback
    // names it rather than indexing it.
    setShowInMatrixHandler ([this] { showPage ("MATRIX"); });

    // ERRA_SYNTH_TAB=ENV opens straight to that page. Useful when checking a
    // layout, and for anyone who always wants to land on the same tab.
    if (const char* wanted = std::getenv ("ERRA_SYNTH_TAB"))
    {
        const auto names = tabs_.getTabbedButtonBar().getTabNames();
        for (int i = 0; i < names.size(); ++i)
            if (names[i].equalsIgnoreCase (wanted))
                tabs_.setCurrentTabIndex (i);
    }

    // ERRA_SYNTH_SETUP=1 lands with the setup overlay open - the overlay has
    // no tab to select, and a screenshot test cannot click the bar button.
    if (std::getenv ("ERRA_SYNTH_SETUP") != nullptr)
        openSettings();

    // ERRA_SYNTH_WT_EDIT=1 forces Vital's own wavetable editor open on
    // oscillator 1.  It is the host for the open_gl_component.cpp fork patch
    // and the only thing in the tree that walks that path, so it stays as that
    // patch's regression test even though the editor now also opens from a
    // double click on the OSC page (see openWavetableEditor below).
    if (const char* wtEdit = std::getenv ("ERRA_SYNTH_WT_EDIT"))
    {
        // The value picks how much of it to switch on, so one build can answer
        // "the context came up" and "a frame was drawn" separately - see
        // WavetableEditorOverlay::Mode.
        openWavetableEditor (0, juce::jlimit (1, 3, std::atoi (wtEdit)));
    }

    // ERRA_SYNTH_WT_PAGE=<osc, 1-based> lands with our own wavetable editor
    // open. Same reason as ERRA_SYNTH_SETUP: the page is opened by a double
    // click, and a launch flag makes the page testable without one - which is
    // what a screenshot probe wants, and what the GL overlay's own
    // ERRA_SYNTH_WT_EDIT has always done.
    //
    // Not on the FX build. That page is the oscillator's editor and this product
    // has no oscillators: there is no tab here that can reach it, and its layout
    // is a remainder of a 701-tall editor against a 625-tall one. Opening it
    // would leave a 61px timeline - see the floor at WavetableEditorPage.h.
#if ! ERRA_FX_ONLY
    if (const char* wtPage = std::getenv ("ERRA_SYNTH_WT_PAGE"))
        openWavetablePage (juce::jlimit (0, 3, std::atoi (wtPage) - 1));
#endif

    // ERRA_SYNTH_ZONE_EDIT=1 lands with the zone map open. Same reason as the
    // two above: the overlay has no tab to select and a screenshot test cannot
    // click the name pill's dot that opens it (SampleView::onZones). A value
    // above 1 additionally seeds that many rows, so a multi-zone table is
    // reachable without a click either - a non-numeric value reads as 1 and
    // just opens.
    if (const char* zoneEdit = std::getenv ("ERRA_SYNTH_ZONE_EDIT"))
    {
        //  The table is part of the SAMPLE page now, so a launch flag that
        //  wants it has to land on that page first: there is no rectangle to
        //  put it in until the page it lives on is the one on screen.
        showPage ("SAMPLE");
        openZoneView();

        if (zoneOverlay_ != nullptr)
        {
            //  The old ceiling here was 8, chosen when a table longer than the
            //  band could show was something the tests did not need. It is 32
            //  now, because a table that long is the case M2c's side of the work
            //  is about: the rows scroll, and "does it still read at 20 zones" is
            //  a question only a 20-row table can answer. seedZones() clamps to
            //  kMaxZones itself, so this is the flag's readable limit, not a
            //  second opinion about the engine's.
            zoneOverlay_->seedZones (juce::jlimit (1, 32, std::atoi (zoneEdit)));
        }
    }

    // The editor is its layout's size times the scale the user last chose. The
    // layout itself is arithmetic over the parts above it (see ErraSynthTheme.h)
    // and is not chosen here; what is pinned - and pinned to min == max, so
    // neither the host nor a drag can move it - is the window. A window that
    // opens at a size the layout was not computed for is the drift this block
    // exists to stop, and that is as true at 150% as it is at 100%: 150% is a
    // different size and the same rule. The lock lives in the editor rather than
    // in the standalone wrapper because a plugin editor has to say what it wants
    // before the host asks.
    uiScale_ = osui::UiSettings::get().uiScale();
    applyUiScale();
    autoReport_ = std::getenv ("ERRA_SYNTH_REPORT") != nullptr;

    // The mascot, unless it has been hidden. Built here rather than lazily on
    // first use: "installed" should mean the character is already sitting on the
    // desktop, and the editor owns it either way.
    //
    // ERRA_SYNTH_MASCOT=1 puts it up regardless of the setting, and
    // ERRA_SYNTH_MASCOT_SNAP=<file.png> writes the body out as a PNG after it has
    // been laid out. Same pair as the SETTINGS overlay's flags, for the same
    // reason: this window is a top-level one the screenshot probe cannot open,
    // so without them the two pictures under the character have no photograph.
    bar_.onMascot = [this] { toggleMascot(); };
    bar_.updateMascotButton();
    if (osui::UiSettings::get().mascotOn() || std::getenv ("ERRA_SYNTH_MASCOT") != nullptr)
        toggleMascot();

    // ERRA_SYNTH_SKIN_EDIT, applied here - after the whole tree exists and after
    // the window has its size, which is the only moment at which "change the
    // table and re-apply it" means anything. It is the acceptance path for live
    // update, and it is a launch flag rather than a click for the same reason
    // ERRA_SYNTH_TAB is: the designer is a control, and a control cannot be
    // clicked from a test.
    //
    // ERRA_SYNTH_SKIN is *not* applied here - see ErraSynthSkinBootstrap. Which
    // skin a launch wears is fixed before the first widget is built, because a
    // later change cannot reach every cached colour (measured: 90.14%).
    applySkinOverridesFromEnvironment();

    // ERRA_SYNTH_SKIN_SWITCH=<name>: a skin change with no menu and no mouse -
    // the same `switchSkin` the SKIN menu calls, performed on a later timer tick
    // rather than here. Both halves of that matter:
    //
    //  - Same entry point, for the reason ERRA_SYNTH_SKIN_EDIT is the
    //    designer's onChanged verbatim: a test that takes a different path tests
    //    a different thing.
    //  - Later, because at this point in the launch the window has no size and
    //    has never been painted. A colour cached by resized() or by the first
    //    paint would be read *after* a switch made here, so the flag would
    //    report a clean window whatever the truth was. A user changes a skin
    //    from a window that is laid out and on screen; so does this.
    //
    // Its purpose is the comparison it makes possible: launch A starts on that
    // skin (ERRA_SYNTH_SKIN), launch B starts on a different one and switches to
    // it here. The difference between the two pictures is exactly the list of
    // everything a live switch does not reach.
    if (const char* want = std::getenv ("ERRA_SYNTH_SKIN_SWITCH"))
    {
        pendingSkinSwitch_ = juce::String (want);
        switchSkinCountdown_ = 6;   // 200 ms at the 30 Hz below
    }

    // ERRA_SYNTH_SKIN_DESIGNER=1 lands with the designer open, the same way
    // ERRA_SYNTH_SETUP opens the setup overlay - both are overlays, and an
    // overlay cannot be clicked open from a test. Deliberately not folded into
    // applySkinOverridesFromEnvironment: that one changes the *table* and this
    // one opens a *surface*, which are different kinds of flag with different
    // lifetimes (one is a value for the run, the other a window the user can
    // close).
    if (std::getenv ("ERRA_SYNTH_SKIN_DESIGNER") != nullptr)
        openSkinDesigner();

    // ---- the startup card, once per process ------------------------------
    //  Once per *process*, which is once per host session: closing and reopening
    //  the plugin's window inside the same host must not show it again, and a
    //  host that restores six instances must not stack six of them. An
    //  instantiation without an editor - what every scan does - never gets here at
    //  all, so scanning a folder full of these does not talk to the network.
    //
    //  ERRA_SYNTH_SPLASH=1 forces it, 0 suppresses it. Both exist for the
    //  screenshot probe: a card that only appears once per process is a card the
    //  probe can photograph exactly once, and the second run would have to wonder
    //  whether it had been switched off or never shown.
    {
        static bool shownThisProcess = false;

        bool wantsCard = osui::UiSettings::get().startupCard();
        if (const char* flag = std::getenv ("ERRA_SYNTH_SPLASH"))
            wantsCard = juce::String (flag) != "0";

        //  A launch flag that already opened an overlay is what the caller asked
        //  to look at; a card on top of it would hide the answer.
        const bool overlayOpen = (settingsPanel_ != nullptr && settingsPanel_->isVisible())
                              || (skinDesigner_ != nullptr && skinDesigner_->isVisible())
                              || (notesPanel_ != nullptr && notesPanel_->isVisible())
                              || (wtEditor_ != nullptr && wtEditor_->isVisible());

        if (wantsCard && ! shownThisProcess && ! overlayOpen)
        {
            shownThisProcess = true;
            openStartupCard();
        }
    }

    // 30 Hz, not 20: the sync pass is diff-guarded, so the cost of the extra
    // polls is a few comparisons - and the playheads on the curves (LFO phase,
    // envelope stage, the wave display's sweep) need better than 20 to read as
    // movement rather than as a stutter.
    startTimerHz (30);

    // ERRA_SYNTH_PROBE_MENU=<n> / ERRA_SYNTH_PROBE_SNAP=<n>: open the n-th
    // dropdown, or the n-th snap cell's keyboard, once the window is laid out.
    // See the banner above nthOnScreen for why a mouse cannot do this.
    //
    // The delay is not a fudge: neither panel can be positioned against an
    // anchor that has not been placed yet, and this is the first moment after
    // the constructor that has one.
    {
        juce::Component::SafePointer<juce::Component> root (&body_);

        if (const char* want = std::getenv ("ERRA_SYNTH_PROBE_MENU"))
        {
            const int which = juce::String (want).getIntValue();
            juce::Timer::callAfterDelay (1200, [root, which]
            {
                if (root != nullptr)
                    if (auto* box = nthOnScreen<osui::ControlChoice> (*root, which))
                        box->showPopup();
            });
        }

        if (const char* want = std::getenv ("ERRA_SYNTH_PROBE_SNAP"))
        {
            const int which = juce::String (want).getIntValue();
            juce::Timer::callAfterDelay (1200, [root, which]
            {
                if (root != nullptr)
                    if (auto* cell = nthOnScreen<osui::QuantizeCell> (*root, which))
                        cell->openKeyboard();
            });
        }

        // ERRA_SYNTH_PROBE_SHOT=<dir>: write every top-level window that is not
        // this editor out as a PNG.
        //
        // A menu and a callout are layered windows with a transparent
        // background, and a desktop grab of one comes back either empty or
        // showing whatever is behind it - measured twice, as an editor slice and
        // as a flat block of wallpaper. Their own paint is the only faithful
        // copy, and this is the only place that can ask for it.
        if (const char* dir = std::getenv ("ERRA_SYNTH_PROBE_SHOT"))
        {
            const juce::File out { juce::String (dir) };
            out.createDirectory();
            juce::Timer::callAfterDelay (2400, [out]
            {
                auto& desk = juce::Desktop::getInstance();

                for (int i = 0; i < desk.getNumComponents(); ++i)
                {
                    auto* c = desk.getComponent (i);
                    if (c == nullptr || c->getWidth() < 20 || c->getHeight() < 20)
                        continue;

                    const auto img = c->createComponentSnapshot (c->getLocalBounds(),
                                                                 false, 2.0f);
                    const auto name = "win_" + juce::String (i) + "_"
                                    + juce::String (c->getWidth()) + "x"
                                    + juce::String (c->getHeight()) + ".png";
                    auto f = out.getChildFile (name);
                    f.deleteFile();
                    if (auto s = f.createOutputStream())
                    {
                        juce::PNGImageFormat png;
                        png.writeImageToStream (img, *s);
                    }
                }
            });
        }
    }
}

ErraSynthEditor::~ErraSynthEditor()
{
    ERRA_TRACE ("~ErraSynthEditor enter");
    const auto* owner = proc_.getActiveEditor();
    if (owner == this || (! owner && bar_.demoTransport()->requestedHere()))
        bar_.demoTransport()->stop();
    stopTimer();
    tabs_.getTabbedButtonBar().removeChangeListener (this);
    setLookAndFeel (nullptr);
    // mascot_ is a member, so the window is released just after this body runs.
    // That is what makes "the window dies with the editor" true even when the
    // host tears the editor down without the user ever closing the window.
    ERRA_TRACE ("~ErraSynthEditor exit");
}

// ----------------------------------------------------------------------------
//  The mascot window's lifetime
// ----------------------------------------------------------------------------
//  Both directions live here and nowhere else. The window's own close controls
//  - the x, Alt+F4, the menu item - call back in rather than deleting anything,
//  and the unique_ptr on the other side means there is no second free.
void ErraSynthEditor::toggleMascot()
{
    if (mascot_ != nullptr)
    {
        closeMascot();
        return;
    }

    mascot_ = std::make_unique<osui::MascotWindow> (proc_);
    mascot_->onCloseRequest = [this] { closeMascot(); };
    osui::UiSettings::get().setMascotOn (true);
    bar_.updateMascotButton();
}

void ErraSynthEditor::closeMascot()
{
    mascot_.reset();
    // Remembered, so the next launch does not put the window back in front of
    // someone who has just said they do not want it.
    osui::UiSettings::get().setMascotOn (false);
    bar_.updateMascotButton();
}

void ErraSynthEditor::buildPages()
{
    std::set<std::string> claimed;

    // Two of the pages are built inside a scope of their own, so their pointers
    // are held here for the single place that puts pages on the strip: the
    // ordered list at the end of this function. The comment there carries the
    // reason the order is written out rather than left to construction.
    juce::Component* oscPage = nullptr;
    juce::Component* fxPage  = nullptr;

    auto claim = [&claimed] (const osui::Layout& layout)
    {
        for (const auto& group : layout)
            for (const auto& name : group.params)
                claimed.insert (name);
    };

    // The dock owns every modulator's parameters, and one of them is on screen
    // at a time. They are reachable - the dock has a tile for each, and clicking
    // it brings its knobs up - so the catch-all group on the last page must not
    // offer a second, always-visible copy of all seventy of them.
    for (const auto& source : proc_.modulationSources())
        claim (osui::dockLayoutFor (source));

    // ---- AI -----------------------------------------------------------------
    //  First on the strip, because the page this instrument is now built around
    //  belongs at the front of it - it is also the page the editor opens on.
    //  The order itself is written out once, at the end of this function.
    //
    //  A chat that can drive the synth. The model's tool calls go through the
    //  same dispatcher the TCP clients use, so every guard that applies to a
    //  script applies to it too; the page talks to the server object the
    //  processor already owns, so without it there is nothing to offer and the
    //  tab is simply absent. Being first is what makes this harmless rather
    //  than awkward: with no control server the first tab is OSC again, not a
    //  blank space where AI would have been.
#if !ERRA_FX_ONLY
    if (auto* server = proc_.getControlServer())
    {
        aiPage_ = new osui::AiPage (proc_, *server);
        ostheme::tagSection (*aiPage_,    ostheme::SectionId::ai);
    }
#endif

#if !ERRA_FX_ONLY
    // ---- OSC ---------------------------------------------------------------
    //  The train: four columns - OSC 1..3 and the merged FILTER pair - all on
    //  screen at once, each with its own picture, a fixed row of primary knobs
    //  and a chip-selected row of secondary ones. SAMPLE and FILTER FX each
    //  used to take a column here and have both moved out to pages of their
    //  own; what is left is the set of modules you actually layer into a voice.
    //  The fixed-n row arithmetic in ModuleColumn is what makes 27px cells
    //  legible. The routing controls (`*_destination`) live behind the SETTINGS
    //  overlay, next to the other patch-wide controls.
    {
        auto* page = new osui::ModuleTrainPage (proc_);
        ostheme::tagSection (*page,      ostheme::SectionId::osc);
        oscPage = page;
        trainPages_.push_back (page);

        // Double clicking an oscillator's picture opens the wavetable editor on
        // that oscillator. The view knows its own index and this does not, which
        // is why the index travels with the callback - see
        // WaveView::onEditRequest.
        //
        // It opens *our* page (O-1d). It used to open the GL host for Vital's
        // own section, which could not be made to read correctly inside this
        // app - see the banner in WavetableEditorPage.h. The overlay is still
        // built by ERRA_SYNTH_WT_EDIT above, for the fork patch's regression
        // test.
        page->setWavetableEditHandler ([this] (int osc) { openWavetablePage (osc); });

        // Same bookkeeping the panel pages do: the catch-all on the SETTINGS
        // overlay must not offer a second copy of anything the train placed.
        // A column names its rows index-free - ModuleColumn::buildRows stamps
        // the prefix on when it builds them - so the claim has to derive the
        // same prefix here. For a merged column that is the active tab's
        // ("filter_1_"); for an unpaired one it is its enable parameter's stem
        // ("osc_1_on" -> "osc_1_"), which is what ModuleColumn::activePrefix
        // does (ModuleTrain.h). Claiming the bare name instead - "transpose"
        // rather than "osc_1_transpose" - matches nothing in the engine, so
        // every row the train drew also grew a second, always-visible copy in
        // the MORE catch-all.
        for (const auto& spec : osui::sourceColumns())
        {
            std::vector<std::string> prefixes;
            if (! spec.tabs.empty())
            {
                for (const auto& tab : spec.tabs)
                    prefixes.push_back (tab.second);
                claimed.insert (spec.tabs.front().second + "on");
                claimed.insert (spec.tabs.back().second + "on");
            }
            else if (! spec.onParam.empty())
            {
                const std::string& stem = spec.onParam;
                if (stem.size() > 2 && stem.compare (stem.size() - 2, 2, "on") == 0)
                    prefixes.push_back (stem.substr (0, stem.size() - 2));
                claimed.insert (spec.onParam);
            }

            for (const auto& prefix : prefixes)
            {
                for (const auto& name : spec.primary)
                    claimed.insert (prefix + name);
                for (const auto& group : spec.secondary)
                    for (const auto& name : group.params)
                        claimed.insert (prefix + name);
            }
        }

        // The view badge on each oscillator's WaveView owns osc_N_view_2d, and
        // the frame bar under it owns osc_N_wave_frame. Neither is a layout
        // entry - one is a button drawn on the picture, the other is a component
        // ModuleColumn builds beside its spec - so both claims have to be made
        // by hand here or the parameters fall through to the MORE catch-all and
        // grow a second, always-visible copy there. The frame one is newer: the
        // column stopped carrying a FRAME dial when the bar took the parameter
        // over, and an unclaimed name would have put that dial straight back on
        // the SETTINGS overlay.
        for (int i = 1; i <= 3; ++i)
        {
            claimed.insert ("osc_" + std::to_string (i) + "_view_2d");
            claimed.insert ("osc_" + std::to_string (i) + "_wave_frame");
        }

        // The filter pair's `< model : style >` strip owns filter_N_model and
        // filter_N_style for the same reason and by the same route: the strip is
        // drawn by the picture, so neither name is a row in filterPairColumn()
        // and the loop above cannot see them. Unclaimed they fell through to
        // MORE as two dropdowns per filter - which is precisely the duplicate
        // the pair was taken out of the TYPE group to avoid (PanelLayouts.h,
        // filterPairColumn). Measured before the claim, --live reported
        // "filter 4 filter_1_model, filter_1_style, filter_2_model,
        // filter_2_style" and 7 names in MORE; the four are what this removes.
        for (int i = 1; i <= 2; ++i)
        {
            claimed.insert ("filter_" + std::to_string (i) + "_model");
            claimed.insert ("filter_" + std::to_string (i) + "_style");
        }
    }

    // ---- SAMPLE ------------------------------------------------------------
    //  The sample engine used to be the fourth column of the OSC train, where
    //  it had 104px, a picture and two dials - the rest of its ten parameters
    //  were only reachable through the chips under it. It is a page of its own
    //  now: a ParamPage, the same shape the SETTINGS overlay uses, so nothing new
    //  had to be built to give it room. `sample_on` is the panel's switch;
    //  everything else is the layout's rows. The editor claims the same
    //  parameters here that the train used to claim for its column, so the MORE
    //  catch-all on SETTINGS still does not grow a second copy of them.
    //
    //  The waveform comes back as the panel's header view. The train got it for
    //  free - a column hosts an EngineView above its knobs - and a plain
    //  ParamPage does not, which is how the first cut of this page shipped with
    //  a blank half where the sample should have been. ParamPanel has carried
    //  setHeaderView() all along for exactly this (an envelope curve, an LFO's
    //  shape); the sample's peaks are the same kind of thing.
    {
        samplePage_ = new osui::ParamPage (proc_);
        // The page fills its own height and the picture sits beside the controls
        // rather than above them. A top-mounted picture is a budget taken out of
        // the one dimension this page cannot spare: three groups of dials
        // already claim the full height, so every pixel the picture got came
        // straight off the waveform's amplitude resolution - 41px of plot on a
        // 311px page is a strip, not a picture. Beside them it takes the column
        // the controls were leaving empty, and the full height along with it.
        samplePage_->setFillHeight (true);
        auto& samplePanel = samplePage_->addPanel ("SAMPLE", osui::samplePageLayout(),
                                                   osui::kAccentOsc, "sample_on");
        // The bar's zone dot - inlaid in the name pill's left end - opens the
        // zone map. Wired before the ownership moves into the panel - ParamPanel
        // keeps its header view private and publishes no accessor, and the view
        // does not open the overlay itself because the overlay fills the window
        // and only the editor owns that.
        auto sampleView = std::make_unique<osui::SampleView> (proc_);

        //  The dot flips this picture over rather than opening a sheet over the
        //  window, so what it needs from the editor is a toggle and not a
        //  window. The view is kept because the table lives inside it - see
        //  sampleView_.
        sampleView_ = sampleView.get();
        sampleView->onZones = [this] { toggleZoneView(); };
        // Opted in here rather than inside SampleView: the same view is also the
        // REC page's take editor, which has no zone table behind it and must not
        // grow a dot with no callback. See SampleView::setZonesDotVisible.
        sampleView->setZonesDotVisible (true);
        //  Same opt-in, same reason, for the strip's reset glyph and export
        //  crosshair: the REC page's take has no file behind it to pull out, and
        //  the OSC train's 58px picture has no strip at all.
        sampleView->setEditActionsVisible (true);
        samplePanel.setHeaderView (std::move (sampleView),
                                   osui::metrics::kSamplePictureW,
                                   osui::ParamPanel::HeaderSide::Left);

        ostheme::tagSection ((*samplePage_), ostheme::SectionId::sample);

        // Mirrors the train's old bookkeeping: the panel's switch, then every
        // row. The layout names are already fully qualified, so they go in
        // as-is - the train could derive a prefix because its rows were
        // prefix-free, but a ParamPanel layout carries no such convention.
        claimed.insert ("sample_on");
        for (const auto& group : osui::samplePageLayout())
            for (const auto& name : group.params)
                claimed.insert (name);
    }

#endif  // !ERRA_FX_ONLY -- no oscillators, no sampler: the engine has neither

    // ---- FX ----------------------------------------------------------------
    //  The pedalboard. The chain across the top is the real signal order -
    //  it reads the engine's effect_chain_order and a drag rewrites it - and
    //  the card under it carries the selected effect's controls, cut from the
    //  panel layouts in PanelLayouts.h so no parameter list is maintained
    //  twice. Every one of the ten effects is edited here, FILTER FX included.
    {
        auto* page = new osui::FxPedalsPage (proc_, nullptr);
        ostheme::tagSection (*page,      ostheme::SectionId::fx);
        fxPage = page;
        fxPedalPages_.push_back (page);

        for (const auto& name : osui::fxpedals::claimedParams())
            claimed.insert (name);
    }

    // ---- MODULATION MATRIX -------------------------------------------------
    {
        matrixPage_ = new osui::MatrixPage (proc_);
        ostheme::tagSection (*matrixPage_, ostheme::SectionId::matrix);
        for (const auto& kv : proc_.engine().getControls())
            if (kv.first.compare (0, 11, "modulation_") == 0)
                claimed.insert (kv.first);
    }

    // ---- the user-module rack's modulation slots ---------------------------
    //  The engine registers a modulation slot for every module, eight to a
    //  module, whether or not one is loaded - kUserModSlotsPerModule carries that
    //  contract and the reason it is unconditional. The MODULES page is where
    //  these belong, and its cards do draw a dial per slot, but only for a
    //  module that is actually loaded (UserModulesPage::rebuild walks
    //  chain()->modules()). With the rack empty there are no cards at all,
    //  nothing names the 64 slots, and every one of them falls through to the
    //  SETTINGS overlay's MORE catch-all as a wall of dials that read 0 and
    //  control nothing - the panel a user opens SETTINGS to find.
    //
    //  Claimed here rather than at the MODULES page below on purpose: the
    //  catch-all's ledger is settled at the end of the SETTINGS block and this is
    //  the last point before it. The claim deliberately does not depend on what
    //  is loaded - a parameter the engine has belongs to the page that draws it,
    //  whether or not that page has anything to draw today.
    //
    //  The walk is over every name the table can hold, not over the modules that
    //  exist: these 64 parameters are registered unconditionally, and an empty
    //  slot has to be claimed by this page just as much as a used one.
    for (int slot = 0; slot < errasynth::WasmModuleChain::kMaxModules; ++slot)
        for (int param = 0; param < osui::kUserModSlotsPerModule; ++param)
            claimed.insert (osui::userModSlotName (slot, param));

    // ---- SETTINGS overlay: the former VOICE and MIX tabs -----------------------
    //  The macros are the dock's now, so they are not repeated here. Everything
    //  else that is not a source or an effect lives behind the SETTINGS button:
    //  none of it is something a patch edit reaches for every minute, and two
    //  half-empty tabs were two places to look before finding none of it.
    //  The catch-all group comes along too, so the editor still cannot
    //  silently lose a parameter when the engine gains one.
    {
        settingsPanel_ = std::make_unique<osui::SettingsOverlay> (proc_);
        settingsPanel_->onClose = [this] { closeSettings(); };
        body_.addChildComponent (*settingsPanel_);

        // claim the six panels the overlay built in its constructor
        claim (osui::voiceLayout());
        claim (osui::portamentoLayout());
        claim (osui::wheelsLayout());
        claim (osui::globalLayout());
        //  MPE left SYSTEM for the top bar (see PresetBar::mpe_), so the bar is
        //  what has to name it here. Without this line the one parameter that
        //  moved would land in the MORE catch-all instead - a second, always
        //  visible copy of a switch the bar already owns, on the page a user
        //  opens because they could not find the first one.
        claimed.insert ("mpe_enabled");
        claim (osui::displayLayout());
        claim (osui::mixLayout());

        // ---- the oscillator's advanced parameters ---------------------------
        //  Ten per oscillator, moved off the train's columns (see oscColumn):
        //  exactly the set Vital's own UI keeps behind its ADVANCED oscillator
        //  view. Three panels rather than one, because the overlay's grid is
        //  three across and an oscillator is a column on every other page - and
        //  because each one can carry its oscillator's own on/off switch in its
        //  header (`osc_N_on`, which ParamPanel lifts out of the grid, so the
        //  switch is stated once and not twice).
        //
        //  Claimed, so the MORE catch-all below does not grow a second copy of
        //  all thirty: the panels are where these names live now.
        for (int i = 1; i <= 3; ++i)
        {
            settingsPanel_->page().addPanel ("OSC " + juce::String (i) + " ADV",
                                             osui::oscAdvancedLayout (i),
                                             osui::kAccentOsc,
                                             "osc_" + std::to_string (i) + "_on");
            claim (osui::oscAdvancedLayout (i));
        }

        // The catch-all: anything no page, the dock, the train, the pedalboard
        // or the overlay named gets a home in the overlay rather than nowhere.
        std::vector<std::string> leftover;
        for (const auto& kv : proc_.engine().getControls())
            if (claimed.count (kv.first) == 0)
                leftover.push_back (kv.first);

        if (! leftover.empty())
        {
            osui::Layout more;
            //  Explicit columns, unlike every other group here. The auto rule
            //  (ParamPanel::columnsFor) caps the knob at 36px however wide the
            //  cell is, so every candidate scores the same and one column wins
            //  on the tie-break - right for a group sharing a 210px panel with
            //  two others, wrong for this one, which has a page to itself: one
            //  column of full-width captions measured 1040px in a 494px page.
            //
            //  Four because the set is sixteen controls - twelve of the
            //  multiband compressor and four filter controls no layout named -
            //  and 16/4 is the only even split. At the page's full width that
            //  is a 158px cell, wide enough for "BAND LOWER THRESHOLD".
            more.push_back ({ "MORE", leftover, 4 });
            settingsPanel_->page().addPanel ("MORE", more, osui::kAccentVoice);
        }

        // The editor's sync/drag loops walk pages_; the overlay's page rides
        // along so its knobs keep tracking the engine while it is open.
        pages_.push_back (&settingsPanel_->page());

        // Now that every panel is on the page, the overlay can say which tab
        // each one sits behind. Before this point the partition would be short
        // by the panels added above (see ParamPage::setPanelGroups).
        settingsPanel_->applyPaging();
    }

    // ---- the preset notes editor ---------------------------------------------
    //  One field, no state of its own beyond what the engine holds. What is
    //  typed lives in the engine's save_info under "comments" - the same key
    //  Vital's own loader reads and writes - so it travels with the document
    //  and the .fxp writer can take its first line without asking this
    //  component anything.
    {
        notesPanel_ = std::make_unique<osui::NotesOverlay>();
        notesPanel_->onClose = [this] { closeNotes(); };
        notesPanel_->onSave = [this] (const juce::String& text)
        {
            //  The engine is where a note lives between "typed" and "in a file":
            //  save_info's "comments", the same key Vital's own loader reads and
            //  writes, so both save paths pick it up without being told. What
            //  this does NOT do is write a file - the overlay says so, because a
            //  note that is only in memory disappears on the next preset load
            //  and nothing on screen would have said that.
            proc_.engine().setComments (text);
            closeNotes();
        };
        body_.addChildComponent (*notesPanel_);
    }

    // ---- the SKIN designer --------------------------------------------------
    //  Built here and hidden, the shape the SETTINGS overlay has. It is handed the
    //  skins folder rather than looking it up: the directory belongs to the
    //  processor, and one answer to that question is enough (Theme.h
    //  applyByName).
    //
    //  Its onChanged is this editor's applySkinChange, and not the tree walk
    //  alone. That is the point of putting it here instead of inside the
    //  designer: the tree an edit has to be re-applied to is this editor's body,
    //  the designer owns no part of it, and a designer that walked its own
    //  parent would be a component reaching upwards to fix something it does not
    //  own - while the other half of the job (the LookAndFeel's cached block)
    //  is not reachable from the designer at all.
    {
        skinDesigner_ = std::make_unique<osui::SkinDesigner> (
            ErraSynthAudioProcessor::erraSynthSkinsDir());
        skinDesigner_->onClose = [this] { closeSkinDesigner(); };
        skinDesigner_->onChanged = [this] { ++skinRevision; };
        skinDesigner_->onSaved = [this] { ++skinRevision; bar_.updateSkinButton(); };
        //  The regions the designer can show, in the order the window stacks
        //  them. Built here because this is the only place that knows what the
        //  tab strip is holding this launch - the AI page is absent when there
        //  is no control server, and a list assembled anywhere else would have
        //  to guess.
        //
        //  Only the components are named here. Which SectionId each one belongs
        //  to is already recorded on the component itself (`tagSection`, and
        //  every EngineView carries `plots`), so the designer reads it back
        //  instead of being told a second time - and a plot on the OSC page
        //  correctly reports `plots` rather than `osc`.
        skinDesigner_->pageRoots = [this]
        {
            std::vector<osui::SkinPageEntry> v;
            v.push_back ({ "BAR",  &bar_,  false });
            //  The *bar*, not the TabbedComponent: that one is as tall as the tab
            //  strip plus the page in front of it, so photographing it returned
            //  the current page a second time under the name TABS (243 hit
            //  rectangles, the same number as OSC).
            //
            //  And cropped, because the bar itself is laid out 334 px tall while
            //  its labels occupy the top 24 - photographed whole, TABS was a
            //  502 px picture that was 96% empty page and had no hit boxes at
            //  all, which read as "this region cannot be clicked".
            v.push_back ({ "TABS", &tabs_.getTabbedButtonBar(), false,
                           osui::metrics::kTabHeight });

            const auto names = tabs_.getTabNames();
            const int now = tabs_.getCurrentTabIndex();
            for (int i = 0; i < tabs_.getNumTabs(); ++i)
                if (auto* page = tabs_.getTabContentComponent (i))
                    v.push_back ({ names[i].toUpperCase(), page, i == now });

            v.push_back ({ "DOCK", &dock_, false });
            v.push_back ({ "KEYS", &keyboard_, false });
            return v;
        };

        skinDesigner_->pageHeight = [this] (juce::Component* c) -> int
        {
            //  Only the tab strip's pages move with the band at the bottom. The
            //  bar, the tab strip itself, the dock and the keys are laid out by
            //  the editor and already have the size they should have - telling
            //  them a different one made the tab strip 311 tall instead of 335,
            //  and its snapshot came back as the top of a squashed window.
            bool isPage = false;
            for (int i = 0; i < tabs_.getNumTabs() && ! isPage; ++i)
                isPage = (tabs_.getTabContentComponent (i) == c);

            if (! isPage)
                return c != nullptr ? c->getHeight() : 0;

            const bool dockHere = c != aiPage_ && c != rollPage_ && c != presetsPage_;
            const bool keysHere = c != rollPage_;

            return osui::metrics::kHeight
                 - osui::metrics::kBarHeight
                 - osui::metrics::kTabHeight
                 - (dockHere ? osui::metrics::kDockHeight        : 0)
                 - (keysHere ? osui::metrics::kKeyboardBandHeight : 0);
        };
        body_.addChildComponent (*skinDesigner_);
    }

    // ---- USER MODULES -------------------------------------------------------
    //  The bench for the wasm module path: load a .wasm, turn its knobs, hear
    //  it. Unlike AI this tab is unconditional - it needs nothing but the
    //  engine, because the modules are just files the user picks. The rack it
    //  drives is already in the audio path (sound_engine.cpp, position B2);
    //  until something is loaded it is a wire, so the tab costs nothing when
    //  unused.
    modulesPage_ = new osui::UserModulesPage (proc_);
    ostheme::tagSection ((*modulesPage_), ostheme::SectionId::modules);

#if !ERRA_FX_ONLY
    // ---- REC ----------------------------------------------------------------
    //  About what came out of the instrument rather than about the instrument:
    //  record the synth playing, trim the result, then either drag it into the
    //  DAW or put it back in as the sample oscillator's source. It sits behind
    //  ROLL on the strip because those two are the pair about the notes rather
    //  than about the sound.
    recPage_ = new osui::RecordingPage (proc_);
    ostheme::tagSection ((*recPage_),  ostheme::SectionId::rec);

    // ---- ROLL ---------------------------------------------------------------
    //  The step grid and its sequencer. Ahead of REC, because a take is
    //  something you record *of* the part you wrote.
    rollPage_ = new osui::PianoRollPage (proc_, bar_.demoTransport());
    ostheme::tagSection ((*rollPage_), ostheme::SectionId::roll);

#endif  // !ERRA_FX_ONLY -- nothing to record or sequence in an effect

    // ---- PRESETS ------------------------------------------------------------
    //  About finding what to load rather than about the loaded sound - the same
    //  "not the instrument" footing REC and ROLL stand on - so it closes the
    //  strip.
    //
    //  The way in is the preset name in the top bar (PresetBar), which is already
    //  where a user looks to see what is loaded. The two-level PopupMenu behind
    //  it stays: the page pays a 750 ms scan to open and a menu does not, so the
    //  menu is still the quick path for "one preset away from here".
    presetsPage_ = new osui::PresetBrowserPage (proc_, bar_.selection(), bar_.demoTransport());
    presetsPage_->onImport = [this] { chooseAndImport(); };
    ostheme::tagSection ((*presetsPage_), ostheme::SectionId::presets);

#if !ERRA_FX_ONLY
    // ---- TRANSCRIBE ---------------------------------------------------------
    //  Audio in, notes out. This slot used to hold MATCH, which made a patch out
    //  of a recording by cutting one period of it into a wavetable; the engine
    //  was aligned to the reference presets to the float32 floor and still
    //  sounded wrong, because the thing being aligned was weak. It is gone -
    //  tag `match-final-20261024`, archive in D:/errasynth-archive - and the
    //  page now produces what a recording actually contains. See the banner in
    //  TranscribePage.h and _notes/docs/TRANSCRIBE_PLAN.md.
    transcribePage_ = new osui::TranscribePage (proc_);
    ostheme::tagSection ((*transcribePage_), ostheme::SectionId::transcribe);

    //  The page's second exit hands off to SAMPLE. Deciding *what* the material
    //  is belongs on the page with the waveform - SAMPLE has neither the room
    //  nor the picture for it - but a kit is played there, so the hand-over
    //  moves the user and opens the zone table, which is the only thing that
    //  says the cut happened. Deferred through SafePointer because the page can
    //  outlive this window in a host that keeps the editor and the processor on
    //  different lifetimes.
    {
        juce::Component::SafePointer<ErraSynthEditor> safe (this);

        transcribePage_->onKitReady = [safe]
        {
            if (safe == nullptr)
                return;

            safe->showPage ("SAMPLE");

            if (safe->sampleView_ != nullptr && ! safe->sampleView_->zoneViewOn())
                safe->openZoneView();
        };
    }

#endif  // !ERRA_FX_ONLY -- transcription is a sound-source feature

    // ---- the strip -----------------------------------------------------------
    //  The order the pages appear in, written out in one place. It used to be
    //  whatever order the pages happened to be built in, which was fine while
    //  the strip only ever grew at the end and stopped being fine once there
    //  were nine of them: construction had MODULES after MATRIX and REC before
    //  ROLL, which is not the order a hand reads a strip in.
    //
    //  So a page is built where it belongs in the code and placed where it
    //  belongs on screen, and the two are no longer the same statement. The
    //  groups: the instrument (OSC, SAMPLE - what makes the sound and what it
    //  plays), then the two that reach into the chain (FX, and MODULES, which
    //  hangs user DSP into that same path), then the matrix that modulates all
    //  of it, then the two about the notes (ROLL writes them, REC captures the
    //  result), then the library. AI leads because the instrument is built
    //  around it - and because it can be absent, so nothing may be ordered
    //  relative to a page that might not be there.
    //
    //  addTab() is what hands a page to the bar, so this is also where the bar
    //  takes ownership of it (the `true`); nothing else may touch these
    //  pointers after this point.
    //
    //  `osui::kPageBg` here is read *once*. juce::TabbedComponent keeps the
    //  colour per tab and paints it over the whole content area
    //  (juce_TabbedComponent.cpp:256), so this argument is the page background
    //  and it is a snapshot - `applySkinChange` has to write it again on every
    //  skin, which it does. Anything added here that is not a page should still
    //  pass a colour that the live update loop covers, or it will carry the
    //  launch skin forever.
    {
        auto place = [this] (const char* name, juce::Component* page)
        {
            if (page != nullptr)
            {
                juce::Colour bg;
                {
                    ostheme::SectionScope scope (*page);
                    bg = osui::kPageBg;
                }
                tabs_.addTab (name, bg, page, true);
            }
        };

#if ERRA_FX_ONLY
        //  Four tabs, and the order is the reading order for an effect: what it
        //  does (FX), what it does it with (MODULES), what drives it (MATRIX),
        //  and what it was saved as (PRESETS).  FX first, because it is the page
        //  a new instance should open on - the synth opens on AI for the same
        //  reason, and that page is not built here.
        place ("FX",      fxPage);
        place ("MODULES", modulesPage_);
        place ("MATRIX",  matrixPage_);
        place ("PRESETS", presetsPage_);
#else
        place ("AI",      aiPage_);        // absent without a control server
        place ("OSC",     oscPage);
        place ("SAMPLE",  samplePage_);
        place ("FX",      fxPage);
        place ("MODULES", modulesPage_);
        place ("MATRIX",  matrixPage_);
        place ("ROLL",    rollPage_);
        place ("REC",     recPage_);
        place ("TRANSCRIBE", transcribePage_);
        place ("PRESETS", presetsPage_);
#endif
    }

    //  The tab labels, one colour record per button.
    //
    //  On the buttons and not on the bar, because LookAndFeel_V2 asks
    //  `button.isColourSpecified(...)` - a component-local question that does
    //  not walk up to its parent - and falls back to a contrast colour when the
    //  answer is no. A record on the bar was measured to change nothing.
    //
    //  This is also what makes TABS clickable: the strip has no child controls
    //  of its own beyond these buttons, so before this every click on it came
    //  back pageBg and the page read as broken.
    {
        auto& bar = tabs_.getTabbedButtonBar();
        for (int i = 0; i < bar.getNumTabs(); ++i)
            if (auto* b = bar.getTabButton (i))
            {
                ostheme::skinColour (*b, juce::TabbedButtonBar::tabTextColourId,
                                     osui::kBodyText);
                ostheme::skinColour (*b, juce::TabbedButtonBar::frontTextColourId,
                                     osui::kHeadingText);
            }
    }

    // ---- one LookAndFeel pass over the finished tree ------------------------
    //  Not a skin change. A construction step, and it belongs to every launch.
    //
    //  A Slider builds its readout's Label once, while it is being constructed,
    //  out of whatever LookAndFeel is in scope at that moment
    //  (Slider::lookAndFeelChanged(), juce_Slider.cpp:1385). Reparenting does
    //  not rebuild it - Slider has no parentHierarchyChanged() - and the one
    //  thing that does rebuild it is a colour write that really moves a value:
    //  colourChanged() calls lookAndFeelChanged() (juce_Slider.cpp:1498), which
    //  does valueBox.reset (lf.createSliderTextBox()) (juce_Slider.cpp:566).
    //
    //  So a readout's font is decided by *when its Slider was built*. bar_,
    //  dock_ and keyboard_ are members, so they are built before this body runs
    //  - i.e. before setLookAndFeel (&laf_) above - and resolved the default
    //  LookAndFeel instead of ours. Measured on the shipped look, no flags: the
    //  same ControlKnob's readout is 14 physical rows tall in the dock's panels
    //  and 9 on a page. Neither number was chosen by anything; the 10.5f bold in
    //  ErraSynthLookAndFeel::createSliderTextBox is the only readout font this
    //  project states.
    //
    //  Left alone it is invisible until something re-creates one of those boxes
    //  - and the one thing that does is a skin change, because the walk in
    //  applySkinChange() rewrites every recorded slot and a slot whose value
    //  really moved fires colourChanged(). That is how a live accent edit came
    //  to change a font: 4896 physical px of readout, not one of them wearing
    //  any accent, while a restart into the same skin kept the 14. The two paths
    //  disagreed for a reason that had nothing to do with colour, which is the
    //  one thing the completeness judgement cannot see by looking at colours.
    //
    //  One pass, at the end, once, for every launch - and only here. A pass that
    //  depended on whether a skin had moved would put the difference straight
    //  back; this one cannot, because every launch takes it and none of them can
    //  take it twice. It walks body_ because body_ is the tree the skin walk
    //  owns (see applySkinChange): the two have to cover the same components, or
    //  one of them could move something the other cannot put back.
    body_.sendLookAndFeelChange();
    // Widgets were constructed before their parents received section tags.
    for (const auto& section : ostheme::sections())
        if (section.colours != decltype (section.colours) {})
        {
            ostheme::refreshSkinTree (*this);
            break;
        }
}

// ERRA_SYNTH_SKIN_PROBE="x,y" - which components are at that point, after a
// live switch. A pixel that kept the old skin's colour is a component that
// either was not repainted or painted a colour it captured earlier, and those
// two are told apart by knowing *what is there*: the point is editor-local, so
// it is the same pair of numbers a crop of the screenshot gives.
//
// Each line is depth, class-or-name, bounds in screen space, and opaque. Opaque
// matters: an opaque child is the one thing that can keep a region from ever
// being painted by its parent.
static void dumpSkinProbe (juce::Component& root, juce::Point<int> local)
{
    const auto screen = root.localPointToGlobal (local);
    juce::String out;
    out << "skinprobe " << local.x << "," << local.y
        << "  screen " << screen.x << "," << screen.y
        << "  root " << root.getScreenBounds().toString() << "\n";

    // Every visible child down to a fixed depth, with a * on the ones whose
    // screen rectangle contains the point. The whole level rather than only the
    // chain, because the useful fact is often which component is *not* there:
    // a region that keeps the old skin is a region somebody else paints.
    std::function<void (juce::Component&, int)> walk = [&] (juce::Component& c, int depth)
    {
        if (depth > 3)
            return;

        for (auto* child : c.getChildren())
        {
            if (! child->isVisible())
                continue;

            const auto b = child->getScreenBounds();
            // The C++ type, mangled. Names are mostly unset on this tree, and
            // the mangled form still carries the class name in plain letters -
            // which is the one thing needed to go and read the paint that owns
            // a region.
            out << juce::String::repeatedString ("  ", depth)
                << juce::String (typeid (*child).name())
                << (child->getName().isNotEmpty() ? " '" + child->getName() + "'" : juce::String())
                << "  local " << child->getBounds().toString()
                << "  screen " << b.toString()
                << (child->isOpaque() ? "  opaque" : "")
                << (b.contains (screen) ? "  *" : "")
                << "\n";

            walk (*child, depth + 1);
        }
    };

    walk (root, 0);
    osui::moddrag::trace (out.trimEnd());
}

void ErraSynthEditor::timerCallback()
{
    // Coalesce picker events and refresh each sibling once, without rebroadcast.
    if (seenSkinRevision != skinRevision)
        refreshWindowSkin();

    // ERRA_SYNTH_SKIN_SWITCH. Counted down rather than fired on the first tick:
    // one tick can still land before the host has set a size, and the point of
    // the flag is a window that is laid out and already drawn (see the ctor).
    if (pendingSkinSwitch_.isNotEmpty() && --switchSkinCountdown_ <= 0)
    {
        const auto name = pendingSkinSwitch_;
        pendingSkinSwitch_.clear();
        switchSkin (name);

        // The probe reads the tree *after* the repaint the switch asked for, so
        // it is scheduled rather than run here (see dumpSkinProbe).
        if (juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_SKIN_PROBE", {}).isNotEmpty())
            skinProbeCountdown_ = 15;
    }

    if (skinProbeCountdown_ > 0 && --skinProbeCountdown_ == 0)
    {
        auto spec = juce::StringArray::fromTokens (
            juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_SKIN_PROBE", {}), ",", "");
        if (spec.size() >= 2)
            dumpSkinProbe (body_, { spec[0].getIntValue(), spec[1].getIntValue() });
    }

    for (auto* p : pages_)
        p->syncFromEngine();

    for (auto* p : modulePages_)
        p->syncFromEngine();

    for (auto* p : trainPages_)
        p->syncFromEngine();

    for (auto* p : fxPedalPages_)
        p->syncFromEngine();

    if (samplePage_ != nullptr)
        samplePage_->syncFromEngine();

    dock_.syncFromEngine();

    // The two analysis views left this overlay for the mascot window, which has
    // a timer of its own and pumps them there - so there is nothing to gate on
    // `settingsPanel_->isVisible()` any more. See MascotBody::timerCallback.

    // The wavetable editor reads the table, the frame and the creator's
    // component list, all of which other things move - a modulator on the frame
    // parameter, an import, the control port. It has to be on this list or none
    // of those would ever reach the picture. Only while it is up, for the same
    // reason the settings overlay's analyses are gated: a closed page should
    // cost nothing, and reading a frame is 8KB.
    if (wtPage_ != nullptr)
        wtPage_->syncFromEngine();

    if (matrixPage_ != nullptr)
        matrixPage_->syncFromEngine();

    // The REC page has to be polled rather than notified for the same reason the
    // wavetable editor does: the event it waits for - a take ending - can be
    // raised by the audio thread, when the limit runs out with nobody touching
    // anything. A page that only updated on a click would sit on a finished take
    // showing "recording".
    if (recPage_ != nullptr)
        recPage_->syncFromEngine();

    // The ROLL page is polled for the same reason and one more: its playhead is
    // moved by the host's transport, which the audio thread advances, so there
    // is no click anywhere in the editor that could be the trigger for it.
    if (rollPage_ != nullptr)
        rollPage_->syncFromEngine();

    // Check the selection and library invalidation flags without polling the disk.
    if (presetsPage_ != nullptr)
        presetsPage_->syncFromEngine();

    // The TRANSCRIBE page has nothing to poll yet. It will: the transcription
    // runs on a pool and the page draws its progress, which is exactly the kind
    // of fact no click can trigger. Left wired so that arrives as a body here
    // rather than as a new call site nobody thinks to add.
    if (transcribePage_ != nullptr)
        transcribePage_->syncFromEngine();

    bar_.refresh();

    // The import that wrote the report may have come from anywhere - the
    // button, a dropped file, or the control port - so the trigger is the
    // report changing, not any one of those paths.
    if (autoReport_ && bar_.reportTotal() > 0 && bar_.reportStamp() != lastReportStamp_)
    {
        lastReportStamp_ = bar_.reportStamp();
        openReport();
    }
}

bool ErraSynthEditor::dockAppliesToCurrentPage() const
{
    // Everything in the dock is used by dragging it: a curve or a chip onto a
    // control, which is the one gesture the whole editor is arranged around.
    // The AI page is a conversation - it has no control to drop onto, and the
    // model's changes arrive as parameter moves rather than as cells - so on
    // that page the dock is the source half of a gesture with nowhere to land,
    // sitting on the one page whose entire content is a list that wants the
    // height. 256px of instrument nobody can act on is not worth a scrollbar.
    //
    // (256 is the dock's real height: kDockBlockH is 218 and kDockHeight is
    // 4 + 218 + 4 + 26 + 4 = 256. The arithmetic is in ErraSynthTheme.h, which
    // is also where the page's 311 came from - the dock's rows are paid for by
    // the page, so a pixel taken out of one has to arrive in the other. What is
    // inside the dock does not have to: its 15px of curve and the page's 15px of
    // margin were traded back and forth, and the dock's height is the same
    // either way.)
    //
    // The ROLL page asks for the same treatment for a different reason: its
    // content is a grid of rows, the page already scrolls, and the height the
    // dock gives back is 256px of pitches. It is not a control to drop a curve
    // onto either - a step is toggled, not modulated.
    //
    // PRESETS is the third, and it is the plainest case of the three: a browser
    // is a list, and 256px of instrument inside a list is 256px of instrument
    // nobody can drag anything onto. The page has 24 rows at 567 high against 13
    // at 311, which is the difference between scrolling and not.
    //
    // TRANSCRIBE is the fourth, and for the two reasons at once: it is a page of
    // a waveform and a note grid carved out of the page's own height, and where
    // it does carry a control the control is a button rather than a knob to drop
    // a curve onto. The 256px go to the grid, which is the panel that shows
    // whether the transcription was right.
    //
    // The keyboard is a separate decision - see keyboardAppliesToCurrentPage().
    const auto* current = tabs_.getCurrentContentComponent();
    return current != aiPage_ && current != rollPage_ && current != presetsPage_
        && current != transcribePage_;
}

bool ErraSynthEditor::keyboardAppliesToCurrentPage() const
{
    // The ROLL page carries a keyboard of its own: the vertical gutter down the
    // left of the grid plays when a key is held, so the strip along the bottom
    // is a second copy of the same instrument. It is also the one page whose
    // content is counted in rows, and rows are what the height buys - the page
    // scrolls, so the 76px goes to pitches instead of to nothing.
    //
    // Everywhere else the strip stays. It is the input rather than the
    // instrument, and the AI page in particular is one you read while you play:
    // the model's changes arrive as parameter moves, and the way to hear one is
    // a key under your finger.
    //  The keyboard is not shown in the FX build at all: the processor keeps
    //  MIDI in for CC and the pitch wheel, but nothing it receives makes a note
    //  (there are no voices), so a strip of keys would be the one control on
    //  screen that provably does nothing.  erra's call, 2026-11-22.
#if ERRA_FX_ONLY
    return false;
#else
    return tabs_.getCurrentContentComponent() != rollPage_;
#endif
}

void ErraSynthEditor::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    // Only one thing is listened to, and it fires on every tab click: the band
    // at the bottom changes with the page, so the layout has to be re-run.
    if (source == &tabs_.getTabbedButtonBar())
    {
        // JUCE detaches inactive pages. Restore their colours on reattachment.
        if (auto* page = tabs_.getCurrentContentComponent())
            ostheme::refreshSkinTree (*page);
        resized();
    }
}

//  Undo / redo, claimed for the plugin. See the declaration for why it is
//  claimed even when there is nothing to undo.
bool ErraSynthEditor::keyPressed (const juce::KeyPress& key)
{
    // Escape bubbles here only after the page has declined it. Leave modal
    // surfaces, editors and host shortcuts alone, including unmodified Space.
    if (key == juce::KeyPress::escapeKey)
    {
        const auto shown = [] (const auto& p) { return p && p->isVisible(); };
        if (juce::Component::getCurrentlyModalComponent() || shown (settingsPanel_)
            || shown (reportPanel_) || shown (startupCard_) || shown (skinDesigner_)
            || shown (wtEditor_) || shown (zoneOverlay_) || shown (notesPanel_) || shown (valueEntry_))
            return false;
        for (auto* c = juce::Component::getCurrentlyFocusedComponent(); c; c = c->getParentComponent())
            if (dynamic_cast<juce::TextEditor*> (c)) return false;
       #if JUCE_WINDOWS
        const auto cancelled = bar_.cancelPendingStep();
        if (! proc_.demoPreviewActive()) return cancelled;
       #else
        if (! proc_.demoPreviewActive()) return false;
       #endif
        bar_.demoTransport()->stop (true);
        bar_.refresh();
        return true;
    }

    const auto mods = key.getModifiers();

    //  Read once: this is the diagnostic that found the Ctrl+Z key code, and it
    //  must not cost an environment lookup on every key the instrument plays.
    static const bool keyTrace = juce::SystemStats::getEnvironmentVariable (
                                     "ERRA_SYNTH_KEYTRACE", {}).isNotEmpty();

    if (keyTrace)
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("erra_keytrace.txt")
            .appendText ("key code=" + juce::String (key.getKeyCode())
                         + " text=" + juce::String ((int) key.getTextCharacter())
                         + " mods=" + juce::String ((int) mods.getRawFlags())
                         + " cmd=" + juce::String (mods.isCommandDown() ? 1 : 0)
                         + "\n");

    //  A letter reaches this function in one of two forms, and which one depends
    //  on whether Command/Ctrl is held.
    //
    //  On its own it is the upper-case ASCII code, whatever the shift state did
    //  to it ('Z' = 90), so the two cases collapse into one test. With Ctrl down
    //  Windows instead hands over the control character the combination stands
    //  for: Ctrl+Z is 0x1A = 26 and Ctrl+Y is 0x19 = 25, which is nowhere near
    //  'z'. The first version of this only knew the ASCII form, so every Ctrl+Z
    //  ran into `code != 'z'` and returned false - the key arrived, the trace
    //  showed it arriving, and nothing moved.
    //
    //  So recover the letter from either form. 26 is the alphabet's own length,
    //  which is what makes 1..26 a letter index rather than a coincidence:
    //  + 96 puts it at 'a'..'z'. That branch is only ever reached with Ctrl
    //  still down (the test below), so a stray control code from some other
    //  combination cannot be mistaken for a letter.
    int code = key.getKeyCode();
    if (code >= 'A' && code <= 'Z')
        code += 32;
    else if (code >= 1 && code <= 26)
        code += 96;

    if (! mods.isCommandDown() || (code != 'z' && code != 'y'))
        return false;

    // ROLL deliberately leaves Ctrl+Alt/AltGr shortcuts to the host.
    if (mods.isAltDown() && tabs_.getCurrentContentComponent() == rollPage_)
        return false;

    //  A text field owns Ctrl+Z for its own typing - the AI page's composer,
    //  the value-entry plate, a preset name field. The walk goes up from the
    //  focused component because the field itself is usually a child of the
    //  thing that took the focus.
    for (auto* c = juce::Component::getCurrentlyFocusedComponent();
         c != nullptr; c = c->getParentComponent())
    {
        if (dynamic_cast<juce::TextEditor*> (c) != nullptr)
            return false;
    }

    if (skinDesigner_ != nullptr && skinDesigner_->isVisible())
        return skinDesigner_->keyPressed (key);

    //  Ctrl+Y is what Windows applications have used for redo for thirty years,
    //  and Ctrl+Shift+Z is what the piano roll already uses; both arrive here.
    if (code == 'y' || mods.isShiftDown())
        proc_.redoFromEditor();
    else
        proc_.undoFromEditor();

    return true;
}

void ErraSynthEditor::setUiScale (float s)
{
    s = osui::snapUiScale (s);

    // The choice is written even when it changes nothing on screen: a host may
    // have resized the window to some size of its own, and picking the step that
    // size happens to equal must still be remembered as "this is the step I
    // want". It is also written when the display cannot hold it - the preference
    // is the intent, and the window is what this screen allows; see
    // applyUiScale.
    osui::UiSettings::get().setUiScale (s);

    // The step in force is the state, so a request that lands on it is not a
    // change - re-running applyUiScale for it would only resize a window that is
    // already the right size and make it flicker. Compared after the clamp:
    // asking for 200% on a screen that holds 148% is asking for the window that
    // is already there.
    if (juce::approximatelyEqual (osui::uiScaleThatFits (*this, s), uiScale_))
    {
        bar_.updateSizeButton (uiScale_);
        return;
    }

    uiScale_ = s;
    applyUiScale();

    // The button's text is the readout, so it is refreshed from the value that
    // was actually taken rather than from the one that was asked for.
    bar_.updateSizeButton (uiScale_);
}

void ErraSynthEditor::applyUiScale()
{
    //  The step asked for, then the step this display can actually hold. The
    //  preference stays what the user picked - a 200% on a laptop is still a
    //  200% on the workstation it gets docked to tomorrow - but the window this
    //  session asks for is the largest one the screen in front of it can show.
    //  See uiScaleThatFits: both formats pass through here, and the standalone
    //  has no second line of defence.
    uiScale_ = osui::uiScaleThatFits (*this, uiScale_);

    // The body is the layout's size and the transform is the scale, in that
    // order - setBounds first, because setSize below runs resized(), and
    // resized() lays the whole tree out against body_'s bounds. Setting them the
    // other way round lays everything out against an empty rectangle once, on
    // the way in.
    body_.setBounds (0, 0, osui::metrics::kWidth, osui::metrics::kHeight);
    body_.setTransform (juce::AffineTransform::scale (uiScale_));

    const int w = juce::roundToInt ((float) osui::metrics::kWidth  * uiScale_);
    const int h = juce::roundToInt ((float) osui::metrics::kHeight * uiScale_);

    // A range, not a lock, and that is the difference a host scaling us by
    // resizing the view needs: with min == max we tell every host "you cannot
    // change my size", and the ones that zoom by resizing fall back to
    // stretching a bitmap - which is the softness this whole exercise is about.
    // Inside the range the window is ours to redraw at whatever size it is
    // given (see resized()), which is vector work and stays sharp.
    const auto scaled = [] (int v, float f) { return juce::roundToInt ((float) v * f); };
    setResizeLimits (scaled (osui::metrics::kWidth,  osui::kUiScales.front()),
                     scaled (osui::metrics::kHeight, osui::kUiScales.front()),
                     scaled (osui::metrics::kWidth,  osui::kUiScales.back()),
                     scaled (osui::metrics::kHeight, osui::kUiScales.back()));

    // The layout is one fixed picture, so a host is only ever allowed to change
    // its size by a factor - not its shape. The constrainer is the object that
    // carries that, and it exists already because setResizeLimits made it.
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio ((double) osui::metrics::kWidth / (double) osui::metrics::kHeight);

    //  Said to the host through IPlugView::canResize. The corner resizer is
    //  deliberately off: the window is resized by the SIZE step or by the host,
    //  never by dragging a grip in the corner of a plugin.
    setResizable (true, false);

    setSize (w, h);

    //  The readout describes the window, so it is written after the clamp and
    //  before anything can repaint: with the preference at 200% and the screen
    //  only good for 148%, a button reading "SIZE 200%" would be the one number
    //  here that is not true.
    bar_.updateSizeButton (uiScale_);

    repaint();
}

void ErraSynthEditor::setScaleFactor (float newScale)
{
    //  Recorded, not acted on. The base class turns this into the editor's own
    //  transform, and JUCE's note in editorResized (juce_AudioProcessorEditor
    //  .cpp:165) is explicit that nothing else may write that transform - which
    //  is also why our own scale lives on body_ instead.
    //
    //  What is worth keeping is the number: a host that never calls this is a
    //  host that will stretch whatever window it was given, and the interface
    //  then looks soft at exactly the right size - a report that reads like our
    //  rendering is broken. The summary prints this next to the window's
    //  physical size, and the pair tells the two apart.
    osui::diagnostics::windowScaling().hostScale.store (newScale);
    juce::AudioProcessorEditor::setScaleFactor (newScale);
    noteWindowScaling();
}

//  The three sizes the DIAGNOSTICS line reports: what we lay out in, what the
//  window actually is in the host's pixels, and (in setScaleFactor above) what
//  the host said. Written where they change rather than read where they are
//  wanted, because the peer is only valid on the message thread - and the
//  summary is asked for from a socket.
void ErraSynthEditor::noteWindowScaling()
{
    auto& w = osui::diagnostics::windowScaling();
    w.editorW.store (getWidth());
    w.editorH.store (getHeight());
}

void ErraSynthEditor::parentHierarchyChanged()
{
    juce::AudioProcessorEditor::parentHierarchyChanged();

    //  Standalone only, and the application name is what decides it - not the
    //  walk. A VST3/AU/AAX editor is a child of a component the host owns, so
    //  the walk would find no DocumentWindow anyway; but a host that keeps
    //  plugins in a DocumentWindow of its own (JUCE-based hosts do) would hand
    //  us one and get its title bar repainted in our skin. In a host the
    //  application instance is the DAW and reports the DAW's name; in the
    //  standalone it is this plugin's own app and reports JucePlugin_Name. Same
    //  reasoning as wantScale() above - the compile-time macro is true in all
    //  three formats, so it cannot separate them and is not used here.
    auto* app = juce::JUCEApplicationBase::getInstance();

    if (app == nullptr || app->getApplicationName() != juce::String (JucePlugin_Name))
        return;

    //  Compared rather than assumed: parentHierarchyChanged fires on every
    //  reparent and on teardown, and setLookAndFeel() rebuilds the window's
    //  three buttons through lookAndFeelChanged(), so repeating it would churn
    //  them.
    if (auto* top = findParentComponentOfClass<juce::DocumentWindow>())
        if (&top->getLookAndFeel() != &oslaf::StandaloneChromeLookAndFeel::instance())
            top->setLookAndFeel (&oslaf::StandaloneChromeLookAndFeel::instance());
}

void ErraSynthEditor::resized()
{
    // The body is the layout's own size no matter how big the window is: the
    // scale is a transform on it (see applyUiScale), not a size. So every number
    // below stays the number it has always been, and the window size only ever
    // decides one thing - the transform.
    body_.setBounds (0, 0, osui::metrics::kWidth, osui::metrics::kHeight);

    // A size we did not ask for is the host scaling us by resizing the view, and
    // taking it as the scale is the whole point of the range set in
    // applyUiScale: we then redraw the layout at that size instead of showing
    // the design-size picture in the corner of a bigger window. Redrawing is
    // vector work, so the interface stays sharp at any scale a host picks -
    // including the 1.5 a HiDPI host would otherwise reach by stretching a
    // bitmap.
    //
    // Not persisted: this is the host's size, not the user's choice. The SIZE
    // button still reads it back, because it reports the scale in force.
    if (getWidth() > 0)
    {
        const float fromWindow = juce::jlimit (osui::kUiScales.front(), osui::kUiScales.back(),
                                               juce::jmin ((float) getWidth()  / (float) osui::metrics::kWidth,
                                                           (float) getHeight() / (float) osui::metrics::kHeight));

        if (std::abs (fromWindow - uiScale_) > 0.001f)
        {
            uiScale_ = fromWindow;
            body_.setTransform (juce::AffineTransform::scale (uiScale_));
            bar_.updateSizeButton (uiScale_);
        }
    }

    // The page is not "whatever is left over" any more. Bar, tabs, dock and
    // keyboard come off first, and the remainder is already exactly
    // kPageHeight whenever the window is the size it was set up for; taking it
    // as a named box instead of as a remainder is what keeps a taller window
    // from silently making the pages taller, which is what a 159px hole under
    // the OSC train turned out to be. A window taller than kHeight (a host that
    // stretches the editor, a resize) grows the page, because a page is the one
    // thing here that can use the room; a window shorter than kHeight shrinks
    // it, and every page is a Viewport that scrolls.
    auto r = body_.getLocalBounds();
    bar_.setBounds (r.removeFromTop (osui::metrics::kBarHeight));

    // Both bands at the bottom - the dock above the keyboard - are given a
    // rectangle whether or not they are showing, and only the page's height is
    // conditional.
    //
    // Hiding a band is a visibility decision, not a layout one: setVisible
    // (false) already takes it off the screen, and the `if` below already gives
    // its height back to the page. Sizing only the visible one is what left
    // these two at 0 x 0 for as long as the launch tab did not ask for them -
    // the editor opens on AI, and AI is one of the pages that hides the dock,
    // so a fresh launch had never once given the dock a rectangle. Nothing
    // showed it until the skin designer was asked for the DOCK page: it
    // photographs the component, a 0 x 0 component makes a 0 x 0 image, an
    // invalid image paints nothing, and the region read as "there is nothing
    // here to click". Measured on one build: DOCK came back as 0 hits and an
    // empty palette when the editor had opened on AI, and as 214 hits with 12
    // slots when it had opened on OSC. KEYS is the same story with ROLL.
    //
    // The rectangles are the ones the bands have when every page shows them,
    // taken from the bottom up: the keyboard is the strip that never has
    // anything under it, and the dock is part of the instrument rather than
    // part of the input, so it sits above the keys and everything you edit is
    // above it.
    auto bands = r;
    const auto keysRect = bands.removeFromBottom (osui::metrics::kKeyboardBandHeight);
    const auto dockRect = bands.removeFromBottom (osui::metrics::kDockHeight);

    // The page keeps its height only on the pages that want each band - see
    // keyboardAppliesToCurrentPage() and dockAppliesToCurrentPage() - so the
    // page that wants neither (ROLL) gets 76 + 256 px of grid instead of a hole.
    //
    // kKeyboardBandHeight, not kKeyboardHeight: in the FX build there is no
    // keyboard band in the arithmetic at all (the constant is 0 there and
    // metrics::kHeight is 625 rather than 701). Reserving 76 for a band that
    // build can never show is what put the page 76px over the dock and left a
    // hole under it - the two halves of "the top is too tall, the bottom is
    // covered".
    const bool keysHere = keyboardAppliesToCurrentPage();
    keyboard_.setVisible (keysHere);
    keyboard_.setBounds (keysRect);

    const bool dockHere = dockAppliesToCurrentPage();
    dock_.setVisible (dockHere);
    dock_.setBounds (dockRect);

    if (keysHere)
        r.removeFromBottom (osui::metrics::kKeyboardBandHeight);
    if (dockHere)
        r.removeFromBottom (osui::metrics::kDockHeight);

    r.setHeight (juce::jmax (120, r.getHeight()));
    tabs_.setBounds (r);

    // Full window, including the bar and the keyboard: the report is about this
    // preset, and leaving half the editor live underneath it invites edits to a
    // patch the user is being told is incomplete.
    if (reportPanel_ != nullptr)
        reportPanel_->setBounds (body_.getLocalBounds());

    // Same overlay treatment as the report: the whole window, so the page
    // underneath is out of reach while the setup is being edited.
    if (settingsPanel_ != nullptr)
        settingsPanel_->setBounds (body_.getLocalBounds());

    // And the startup card, on the same terms: the whole window, because the
    // page behind it is not what it is about.
    if (startupCard_ != nullptr)
        startupCard_->setBounds (body_.getLocalBounds());

    // And the designer, which is the same overlay shape in the same bounds.
    if (skinDesigner_ != nullptr)
        skinDesigner_->setBounds (body_.getLocalBounds());

    // Notes are the fourth instance of that shape, so it takes the same bounds.
    if (notesPanel_ != nullptr)
        notesPanel_->setBounds (body_.getLocalBounds());

    // Same shape as the settings overlay. This one is created after the editor
    // already has its size when it is opened by a double click, but the
    // ERRA_SYNTH_WT_EDIT path builds it during construction - before setSize -
    // so both callers need the bounds set here as well.
    if (wtEditor_ != nullptr)
        wtEditor_->setBounds (body_.getLocalBounds());

    // Same shape again, for our own wavetable editor. Its layout is the whole
    // editor by construction - the page's regions add up to metrics::kHeight -
    // so it is given the editor's bounds and nothing else.
    if (wtPage_ != nullptr)
        wtPage_->setBounds (body_.getLocalBounds());

    //  And the zone map, which used to be positioned here for the same reason
    //  the two overlays above are: it filled the window, and the
    //  ERRA_SYNTH_ZONE_EDIT path builds it before setSize. It does not any more.
    //  It is a child of the SAMPLE page's picture, and SampleView::resized() is
    //  what places it - on the same layout that decides where that picture is.
    //  Re-asserting a rectangle from here would be a second opinion about the
    //  same few hundred pixels, and the one that would win is the wrong one on
    //  the first resize after a page change.
}

// ---- modulation drag, seen from the container ------------------------------
// These two brackets are what makes the drop targets legible before the user has
// picked one: for the length of a drag, every control that could take the source
// wears an outline. Doing it here rather than in the source chip means it also
// covers a drag that ends outside the window, which is where a dropped gesture
// most often dies.
void ErraSynthEditor::dragOperationStarted (const juce::DragAndDropTarget::SourceDetails& details)
{
    osui::moddrag::trace ("dragStart   " + osui::moddrag::sourceIn (details.description));

    if (osui::moddrag::sourceIn (details.description).isNotEmpty())
        setDropHintVisible (true);
}

void ErraSynthEditor::dragOperationEnded (const juce::DragAndDropTarget::SourceDetails& details)
{
    osui::moddrag::trace ("dragEnd     " + osui::moddrag::sourceIn (details.description));
    juce::ignoreUnused (details);
    setDropHintVisible (false);
}

void ErraSynthEditor::setDropHintVisible (bool on)
{
    for (auto* page : pages_)
        page->setDropHintVisible (on);

    for (auto* page : modulePages_)
        page->setDropHintVisible (on);

    for (auto* page : trainPages_)
        page->setDropHintVisible (on);

    for (auto* page : fxPedalPages_)
        page->setDropHintVisible (on);

    // MODULES is a tab of its own and is in none of the lists above, so its
    // dials had no idea a drag was in the air: the drop landed, and nothing on
    // screen had said it could.  Null-checked because the page is created with
    // the tabs, after this editor exists.
    if (modulesPage_ != nullptr)
        modulesPage_->setDropHintVisible (on);

    // The dock's own knobs take drops too, and it is the one place where the
    // source and the destination are on screen together.
    dock_.setDropHintVisible (on);
}

void ErraSynthEditor::setShowInMatrixHandler (std::function<void()> fn)
{
    for (auto* page : pages_)
        page->setShowInMatrixHandler (fn);

    for (auto* page : modulePages_)
        page->setShowInMatrixHandler (fn);

    for (auto* page : trainPages_)
        page->setShowInMatrixHandler (fn);

    dock_.setShowInMatrixHandler (fn);
}

void ErraSynthEditor::showPage (const juce::String& name)
{
    const auto names = tabs_.getTabbedButtonBar().getTabNames();
    for (int i = 0; i < names.size(); ++i)
    {
        if (names[i].equalsIgnoreCase (name))
        {
            tabs_.setCurrentTabIndex (i);
            return;
        }
    }
}

juce::StringArray ErraSynthEditor::pageNames() const
{
    return tabs_.getTabbedButtonBar().getTabNames();
}

juce::String ErraSynthEditor::currentPageName() const
{
    const auto names = tabs_.getTabbedButtonBar().getTabNames();
    const int index = tabs_.getTabbedButtonBar().getCurrentTabIndex();

    return juce::isPositiveAndBelow (index, names.size()) ? names[index]
                                                          : juce::String();
}

void ErraSynthEditor::openReport()
{
    if (reportPanel_ == nullptr)
        return;

    reportPanel_->refreshSettings();
    reportPanel_->setReport (importreport::build (proc_.lastImportNotes,
                                                  proc_.lastImportDropped,
                                                  proc_.lastImportMissing),
                             proc_.engine().getPresetName());
    reportPanel_->setVisible (true);
    reportPanel_->toFront (true);
    repaint();
}

void ErraSynthEditor::closeReport()
{
    if (reportPanel_ == nullptr)
        return;

    reportPanel_->setVisible (false);
    bar_.refresh();          // the preference may have just changed
    repaint();
}

void ErraSynthEditor::openSettings()
{
    if (settingsPanel_ == nullptr)
        return;

    if (presetsPage_ != nullptr) presetsPage_->setLibraryEditing (true);
    settingsPanel_->setVisible (true);
    settingsPanel_->toFront (true);
    // Re-answered on open rather than kept fresh in the background: the verdict
    // depends on folders another program owns, and a library someone installed
    // while this window was closed should not still read "missing".
    settingsPanel_->updateLibraryState();
    //  Same rule for the scaling line, and here it is also the only moment the
    //  numbers are correct: the window's size in the host's pixels cannot be
    //  asked for before this editor has a peer, which is after construction.
    noteWindowScaling();
    settingsPanel_->refreshDiagnosticsLine();
    settingsPanel_->refreshControlPort();

    // ERRA_SYNTH_SETUP_TAB=<0..3> lands on that partition of the parameter
    // table. Same reason as ERRA_SYNTH_SETUP above: the overlay has no tab to
    // select from outside and a screenshot test cannot click the strip, so
    // without this flag three of the four pages have no photographable entry
    // point at all. Out-of-range values are clamped rather than ignored, so a
    // probe that asks for a page this build does not have still gets an image
    // of the last one instead of silently photographing page 0.
    if (const char* setupTab = std::getenv ("ERRA_SYNTH_SETUP_TAB"))
        settingsPanel_->selectTab (juce::jlimit (0, 3, std::atoi (setupTab)));

    // ERRA_SYNTH_SETUP_SNAP=<file.png> writes this overlay out as a PNG and does
    // not photograph the screen. The difference matters: this build draws at the
    // desktop scale into a window sized in logical pixels, so a screen grab of
    // this page is both mis-aligned (JUCE re-positions the window after it is
    // measured) and the wrong size - and the same trap is already documented for
    // `page --snapshot`, which renders the component for exactly this reason.
    // Asking the overlay to draw itself is the only image whose pixels are the
    // layout's numbers.
    if (const char* snap = std::getenv ("ERRA_SYNTH_SETUP_SNAP"))
    {
        const juce::String path (snap);

        // Deferred by a frame or two rather than done here: openSettings() runs
        // from the editor's constructor, before this tree has been laid out, and
        // a snapshot taken then is a picture of zero-sized children.
        juce::Timer::callAfterDelay (900, [safe = juce::Component::SafePointer<osui::SettingsOverlay> (settingsPanel_.get()),
                                           path]
        {
            if (safe == nullptr)
                return;

            const auto image = safe->createComponentSnapshot (safe->getLocalBounds(), true, 1.0f);
            const juce::File file { path };
            file.getParentDirectory().createDirectory();
            file.deleteFile();

            if (juce::FileOutputStream stream { file }; stream.openedOk())
            {
                juce::PNGImageFormat png;
                png.writeImageToStream (image, stream);
            }
        });
    }

    repaint();
}

void ErraSynthEditor::openStartupCard()
{
    //  Built here rather than with the other overlays: it is the one overlay with
    //  a picture in it, and decoding a 1024px PNG per editor is a cost every
    //  instance would pay for a card only the first one shows.
    if (startupCard_ == nullptr)
    {
        startupCard_ = std::make_unique<osui::StartupCard>();
        startupCard_->onClose = [this] { closeStartupCard(); };
       #if JUCE_WINDOWS || JUCE_MAC
        if (aiPage_ != nullptr)
            startupCard_->onAgent = [this] {
                closeStartupCard();
                showPage ("AI");
                aiPage_->openAgent();
            };
       #endif
        body_.addChildComponent (*startupCard_);
    }

    startupCard_->setBounds (body_.getLocalBounds());
    startupCard_->setVisible (true);
    startupCard_->toFront (true);
    //  Idempotent on purpose: one fact per session, and one request to GitHub.
    startupCard_->begin();
}

void ErraSynthEditor::closeStartupCard()
{
    if (startupCard_ == nullptr)
        return;

    startupCard_->setVisible (false);
}

void ErraSynthEditor::closeSettings()
{
    if (settingsPanel_ == nullptr)
        return;

    settingsPanel_->setVisible (false);
    if (presetsPage_ != nullptr) presetsPage_->setLibraryEditing (false);
    repaint();
}

void ErraSynthEditor::openNotes()
{
    if (notesPanel_ == nullptr)
        return;

    //  One overlay up at a time, for the reason openSkinDesigner gives: they all
    //  occupy the same bounds, so stacking them would leave the lower one hidden
    //  but still on this editor's timer.
    closeSettings();
    closeSkinDesigner();

    const juce::String name = proc_.engine().getPresetName();
    notesPanel_->open (proc_.engine().getComments(),
                       name.isEmpty() ? juce::String ("Init") : name);
    notesPanel_->setVisible (true);
    notesPanel_->toFront (true);
    notesPanel_->grabFocus();
    repaint();
}

void ErraSynthEditor::closeNotes()
{
    if (notesPanel_ == nullptr)
        return;

    notesPanel_->setVisible (false);
    repaint();
}

void ErraSynthEditor::openSkinDesigner()
{
    if (skinDesigner_ == nullptr)
        return;

    // Not exclusive in principle, exclusive in practice: both are overlays in
    // the same bounds, so opening one over the other would leave the lower one
    // hidden but still on this editor's timer. Closing the other keeps "which
    // overlay is up" a one-line answer instead of a bitmask.
    closeSettings();
    skinDesigner_->setVisible (true);
    skinDesigner_->toFront (true);

    //  After the overlay is up, not before: the first snapshot has to be of a
    //  laid-out window, and the A baseline has to be the state the window is
    //  actually in when the user starts editing. Doing this in the constructor
    //  would photograph a body with no bounds yet.
    skinDesigner_->onShown();
    repaint();
}

void ErraSynthEditor::closeSkinDesigner()
{
    if (skinDesigner_ == nullptr)
        return;

    skinDesigner_->setVisible (false);
    bar_.updateSkinButton();
    repaint();
}

// The one place that puts this window right after the table moved.
//
// Two calls, and the honest split between what each one buys is measured rather
// than assumed, because the first guess here was wrong twice:
//
//   1. ostheme::refreshSkinTree (body_) - every widget that recorded the slot it
//      came from at construction (Theme.h skinColour). A repaint cannot fix
//      those: the component holds its own copy and findColour returns that copy.
//      **This is the half that does the work.**
//
//   2. laf_.refresh() - the colours this LookAndFeel caches, and only
//      ErraSynthLookAndFeel::refresh ever writes them. Its own comment has
//      claimed since it was written that "the editor calls it once a skin has
//      been read" and nothing ever did, until this round. It is kept for the
//      colours no component owns: a PopupMenu takes every colour from the
//      LookAndFeel it was handed at the moment it is shown, and a TooltipWindow
//      from the one it inherits, so without this the SKIN menu opens in the
//      skin before last. No client-area screenshot can see that - measured cost
//      on a NeuLight -> Default switch: 1222 of 1741149 px - so an absent line
//      here is not free.
//
//      (A menu used to take *nothing* from this LookAndFeel: its window is
//      top-level, so it resolved the desktop one and opened dark and in Arial.
//      It is the per-call menu.setLookAndFeel line that made the sentence above
//      true - see ErraSynthLookAndFeel.h. Deleting those lines would silently
//      bring the dark menu back and this refresh would go back to doing nothing
//      for menus.)
//
//   3. sendLookAndFeelChange() - **deliberately not called**, and that is the
//      second wrong guess. It reads as the obvious partner of (2) and it is not:
//      Slider::lookAndFeelChanged() re-applies getSliderTextBoxFont() to the
//      readout box of every dial, so notifying the tree after a *live* edit left
//      the readouts in a different font from the same skin loaded at launch.
//      Measured, C5Green edited to red against C5Red loaded: 4896 px of the
//      readout row differed, in glyph weight, and not one of them carried either
//      accent. Dropping the call took that to 0. A skin change moves colours; a
//      font is not a colour, and this window must not acquire one from a repaint
//      it did not ask for.
//
// The completeness judgement is the strongest available form of "right": the
// same table, reached the other way, has to render the same. ERRA_SYNTH_SKIN_EDIT
// rewrites one slot after startup, and that frame must equal a launch that had
// the value from the beginning. Measured on the OSC page, control-port readout
// excluded:
//
//      before this round                        75308 px
//      after the accent handles (the C3 tail)    4896 px
//      after dropping the LAF notification          0 px
//
// Order follows from (1): the LAF is rewritten first so anything that reads it
// later gets the new values; the tree walk follows; the repaint asks for the
// frame.
// Choosing a skin from the SKIN menu, on the window that is already up.
//
// Two steps and the order is the whole of it: the file replaces the table, then
// the window is put right by `applySkinChange` - the same call every designer
// edit goes through. What this deliberately is *not* is a second way to render
// a skin. The file is read by the same `applyByName` a launch uses, so "the
// skin you picked" and "the skin this window started on" have one reader, one
// table and one applier between them; the C5 judgement ("the same table,
// reached the other way, has to render the same") is what says they agree,
// rather than the argument that they should.
//
// applyByName validates before changing the table. Reloading the previous
// file on failure would discard edits that only exist in the designer.
juce::String ErraSynthEditor::switchSkin (const juce::String& name)
{
    const auto& skinsDir = ErraSynthAudioProcessor::erraSynthSkinsDir();
    const auto r = ostheme::applyByName (name, skinsDir);

    if (! r.ok)
    {
        const auto& problem = r.detail;
        osui::moddrag::trace ("skinswitch  refused \"" + name + "\"  " + problem
                              + "  wearing=\"" + ostheme::loadedName() + "\"");
        return problem;
    }

    // Written down only after the load succeeded, so a settings file never names
    // a skin this build refused. Canonical, because the menu's list already is:
    // the stock table must not become a file name nothing can load.
    osui::UiSettings::get().setThemeName (ostheme::canonicalSkinName (name));
    bar_.updateSkinButton();

    applySkinChange();
    return {};
}

void ErraSynthEditor::applySkinChange()
{
    ++skinRevision;
    refreshWindowSkin();
}

namespace
{
    // Only replace the bundled UI faces. Keep custom, symbol and monospace
    // labels intact, and preserve each label's nominal size and tracking.
    void refreshFamilyLabels (juce::Component& root, const osui::uifont::detail::Faces& old)
    {
        auto* label = dynamic_cast<juce::Label*> (&root);
        auto* field = dynamic_cast<juce::TextEditor*> (&root);
        if (label != nullptr || (field != nullptr && ! field->isMultiLine()))
        {
            const auto f = label != nullptr ? label->getFont() : field->getFont();
            const auto face = f.getTypefacePtr();
            if (face != nullptr && (face == old.regular || face == old.bold))
            {
                auto updated = osui::uifont::font (f.getHeight() / old.scale, face == old.bold);
                updated.setHorizontalScale (f.getHorizontalScale());
                updated.setExtraKerningFactor (f.getExtraKerningFactor());
                updated.setUnderline (f.isUnderlined());
                if (label != nullptr) label->setFont (updated);
                else field->applyFontToAllText (updated);
            }
        }
        for (auto* child : root.getChildren())
            refreshFamilyLabels (*child, old);
    }
}

void ErraSynthEditor::refreshWindowSkin()
{
    seenSkinRevision = skinRevision;
    osui::uifont::syncActiveFromSkin();
    const auto family = osui::uifont::currentId();
    if (drawnFamily != family)
    {
        const auto& old = osui::uifont::detail::storage()[osui::uifont::indexOf (drawnFamily)];
        refreshFamilyLabels (*this, old);
        for (int i = 0; i < tabs_.getNumTabs(); ++i)
            if (auto* page = tabs_.getTabContentComponent (i))
                if (page->getParentComponent() == nullptr)
                    refreshFamilyLabels (*page, old);
        drawnFamily = family;
    }
    bar_.updateSkinButton();
    laf_.refresh();

    // The one paint in the window that a table write cannot reach.
    //
    // `TabbedComponent::paint` fills the content area twice (juce_TabbedComponent.cpp:249
    // then :256): first with `findColour (backgroundColourId)`, which follows the
    // LookAndFeel and is therefore live, and *then* - clipped to the content, so
    // on top - with `tabs->getTabBackgroundColour (current)`. That second colour
    // is a plain `juce::Colour` stored per tab, and it was handed over as
    // `addTab (name, osui::kPageBg, page, true)` below: a handle read once, at
    // construction, against whatever table the launch had loaded.
    //
    // So the page background was the single value in the window that could not
    // change after startup, and the only place it shows is where the widgets are
    // not - the 9px margin left of the train, the gutters between four columns of
    // panels, and the hairlines above and below them. Measured on NeuLight ->
    // stock: 29 652 px of the old page left on screen, every one of them a gap
    // between things. That it was a *stored value* rather than a missed repaint
    // is what `ERRA_SYNTH_SKIN_EDIT=pageBg=#ff00ff` proved - the margins did not
    // turn magenta while the welcome strip, which reads the slot at paint time,
    // did.
    //
    // Setting `TabbedComponent::backgroundColourId` in the LookAndFeel does *not*
    // cover this, and finding that out cost a build cycle: it moved a NeuLight ->
    // stock switch from 33 527 px to 29 652 px and stopped, because the fill above
    // paints over it inside the content box.
    for (int i = 0; i < tabs_.getNumTabs(); ++i)
    {
        auto* page = tabs_.getTabContentComponent (i);
        ostheme::SectionScope scope (page != nullptr ? ostheme::sectionOf (*page) : ostheme::SectionId::none);
        tabs_.setTabBackgroundColour (i, juce::Colour (osui::kPageBg));
    }

    //  The walk starts at the editor, not at `body_`.
    //
    //  `body_` is where every *page* lives, and for a long time that was taken
    //  to mean it was where every widget lives. It is not: the keyboard, the AI
    //  panel and the tab strip are siblings of `body_`, not children of it, so a
    //  skin change walked past everything they own. Two things were measurably
    //  left on the old skin - the AI composer, a TextEditor dressed with
    //  `kCardBg`, kept 828x27 px of the previous card, and the keyboard's two
    //  end margins kept 18 px each - and neither page is reachable from a click
    //  in the designer either, because a component that was never re-coloured is
    //  a component whose slot record was never read. Starting at the editor
    //  costs one extra hop and closes the class: the walk now covers everything
    //  this window draws.
    const int reached = ostheme::refreshSkinTree (*this);

    // Three repaints, and each has a measured reason to be here.
    //
    // `body_` is the tree every widget lives in, and it is what the designer's
    // edits have always repainted. But it is not the whole window: the editor
    // paints `kBackground` behind it, and the slivers of that background which
    // are not covered - the margin beside the current page, the seams between
    // the page's panels - belong to the *editor*, not to the body. Repainting
    // only the body left them at the previous skin: on a live switch from
    // NeuLight to the stock look those slivers were 30 000 px of the old
    // background, and they are what made a complete switch look like a
    // rendering artifact.
    //
    // The top-level is the host's window in a DAW and our own in the standalone,
    // and `Component::repaint` on it is the one call that cannot be narrowed by
    // anything above us; it costs one invalidated rectangle.
    body_.repaint();
    repaint();

    if (auto* top = getTopLevelComponent())
        if (top != this)
            top->repaint();

    // The mascot is a top-level window of its own (MascotWindow), so it is not
    // under body_ and the walk above cannot reach it - and it is on screen at
    // the same time as this one, which is exactly when a stale skin is
    // conspicuous. It reads the table at paint time (`kWidgetBg` and friends are
    // handles, not copies), so a repaint is all it needs.
    if (mascot_ != nullptr)
        mascot_->repaint();

    // Which skin the window ended up wearing, after the change rather than
    // before it - the bootstrap's own `skin "..."` line reports the startup
    // load and so cannot answer this. Same trace channel, so one log answers
    // "what was asked for" and "what it became" together.
    //
    // `reached` is the count refreshSkinTree walked over. It is here because it
    // is the one number that separates "the tree was put right" from "the walk
    // found nothing to put right" - the two look the same on screen whenever
    // nothing moved, and conflating them is what made the accent class of bugs
    // invisible for a round.
    osui::moddrag::trace ("skinchg     \"" + ostheme::loadedName()
                          + "\"  shape=" + juce::String (ostheme::style().neu ? "neu" : "flat")
                          + "  reached=" + juce::String (reached));
}

// ---- the skin, reached without a mouse ---------------------------------
//
// Three small actions rather than a skin subsystem inside the control port. The
// port owns the wire format (ControlServer_Skin.cpp); everything that has to
// happen *in this window* - write the table, walk the tree, repaint, move the
// loader's name, tell the bar - already lives here, and is what the designer
// calls. A port that did its own table write and its own repaint would be the
// second renderer this codebase has spent three rounds deleting.
//
// The table itself is global (ostheme::table()), which is why these are members
// of the editor at all: the *write* is harmless from any thread, but the apply is
// not - refreshSkinTree walks live components, and the port runs on its own
// socket thread. ControlServer_Skin.cpp marshals every call onto the message
// thread; nothing here repeats that guard, because a second one would only make
// these look safe to call from anywhere.
juce::String ErraSynthEditor::applySkinColours (const juce::StringArray& names,
                                               const juce::Array<juce::Colour>& colours)
{
    const int n = juce::jmin (names.size(), colours.size());
    juce::StringArray refused;
    int applied = 0;

    for (int i = 0; i < n; ++i)
    {
        const auto slot = osui::skinSlotIndex (names[i]);
        if (slot < 0 || slot >= (int) ostheme::kColorCount)
        {
            // The name back, not "unknown colour": a batch of six with one typo
            // is five right answers and one thing to correct, and the correction
            // is a spelling only the caller still has.
            refused.add (names[i]);
            continue;
        }

        ostheme::table()[(std::size_t) slot] = colours[i];
        ++applied;
    }

    // Only when something landed. A batch that was all typos has not moved the
    // table, and walking the tree to find nothing to put right costs more than
    // the reply that says why.
    if (applied > 0)
        applySkinChange();

    if (refused.isEmpty())
        return {};

    return "no such colour: " + refused.joinIntoString (", ");
}

int ErraSynthEditor::applySkinStyle (const juce::Array<ostheme::StyleKey>& keys,
                                     const juce::Array<juce::var>& values)
{
    const int n = juce::jmin (keys.size(), values.size());
    int applied = 0;

    for (int i = 0; i < n; ++i)
    {
        const auto k = keys[i];
        if (k == ostheme::StyleKey::count)
            continue;

        // `font` is filtered by the port, which is where the read-only note
        // lives; reaching here with it would store a value nothing reads until
        // the next launch, so it is dropped rather than written.
        if (k == ostheme::StyleKey::font)
            continue;

        if (ostheme::patchBaseStyle (k, values[i]))
            ++applied;
    }

    // Same rule as the colours: a batch that wrote nothing has not moved the
    // style, and the tree walk costs more than the reply that says why.
    if (applied > 0)
        applySkinChange();

    return applied;
}

juce::String ErraSynthEditor::saveSkinAs (const juce::String& name,
                                          const juce::String& author,
                                          const juce::String& description)
{
    auto clean = name;
    juce::String detail;
    const auto error = ostheme::saveCurrentSkin (ErraSynthAudioProcessor::erraSynthSkinsDir(),
        ostheme::SaveIntent::named, clean, detail, author, description);
    if (error.isNotEmpty())
        return error;
    osui::UiSettings::get().setThemeName (clean);
    bar_.updateSkinButton();
    applySkinChange();

    osui::moddrag::trace ("skinsave    \"" + clean + "\"");
    return {};
}

juce::String ErraSynthEditor::selectSkin (const juce::String& name)
{
    return switchSkin (name);
}

// The designer, reached without a mouse. What matters here is that it does
// nothing the designer does not do - the same table write, the same "the table
// moved" call, in the same order.
//
// ERRA_SYNTH_SKIN is *not* here. It lives in ErraSynthSkinBootstrap, because
// "which skin does this launch wear" has to be answered before there are any
// widgets to re-colour; see the block there for the measurement that settled it.
void ErraSynthEditor::applySkinOverridesFromEnvironment()
{
    bool changed = false;

    // ENVIRONMENT: ERRA_SYNTH_SKIN_EDIT="name=#aarrggbb[,name=...]"
    //
    //  The designer, reached without a click: a control cannot be clicked from
    //  a test, which is the same reason ERRA_SYNTH_TAB is a flag rather than a
    //  tab index. It performs *exactly* what the designer's onChanged performs
    //  (write the slot, then applySkinChange), so running one binary over a skin
    //  and another over that skin plus one edit is the proof that "live" and
    //  "restart" land on the same picture. If they did not, live update would
    //  be a second renderer rather than the same one applied earlier, and every
    //  skin would have two correct answers.
    //
    //  The names are the ones the designer draws its grid from
    //  (osui::skinSlotItems), so a test says "osc=#ffff0000" rather than a slot
    //  index. An index would be a second spelling of the same table, and the
    //  one property this format is most careful about is having exactly one -
    //  the ids are load-bearing and only Theme.h may change them (Theme.h,
    //  "Order is load-bearing").
    const auto spec = juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_SKIN_EDIT", {});
    if (spec.isNotEmpty())
    {
        for (const auto& tok : juce::StringArray::fromTokens (spec, ",", ""))
        {
            const auto name = tok.upToFirstOccurrenceOf ("=", false, false).trim();

            juce::Colour c;
            if (name.isEmpty()
                || ! ostheme::colourFromVar (tok.fromFirstOccurrenceOf ("=", false, false).trim(), c))
                continue;

            for (const auto& item : osui::skinSlotItems())
                if (item.name == name)
                {
                    ostheme::table()[(std::size_t) item.slot] = c;
                    changed = true;
                    break;
                }
        }
    }

    if (! changed)
        return;

    // The designer's own onChanged, verbatim - one implementation, so a flag and
    // a click cannot drift into two different definitions of "applied".
    applySkinChange();
}

void ErraSynthEditor::openWavetableEditor (int oscIndex, int mode)
{
    // One at a time. The overlay binds an oscillator's WavetableCreator at
    // construction, so a second request is the same one - and rebuilding it
    // would tear a GL context down and put another one up for no visible gain.
    if (wtEditor_ != nullptr)
        return;

    // The other window-filling editor has to be down first - a page behind an
    // overlay would be invisible but still receiving this editor's timer, which
    // is a state with no visible symptom and no upside.
    //
    //  The zone table is deliberately not part of this pair any more. It does
    //  not fill the window: it is a region of the SAMPLE page. Closing it from
    //  here would mean opening a wavetable editor switched off part of a
    //  *different* page - a change with no visible cause, noticed only later,
    //  when the user went back to SAMPLE and found the waveform where the table
    //  had been.
    closeWavetablePage();

    wtEditor_ = std::make_unique<osui::WavetableEditorOverlay> (
        oscIndex, proc_.engine().getWavetableCreator (oscIndex), &proc_.engine(), mode);

    // Escape and the closing double click both arrive from the overlay's own
    // event handlers, and JUCE keeps using a component after one of those
    // returns - so the overlay cannot be destroyed inside it. Hop back to the
    // message queue and take it down from there. The SafePointer covers the
    // other half: this editor can be gone by the time the queue runs.
    juce::Component::SafePointer<ErraSynthEditor> safe (this);
    wtEditor_->onClose = [safe]
    {
        juce::MessageManager::callAsync ([safe]
        {
            if (safe != nullptr)
                safe->closeWavetableEditor();
        });
    };

    // The editor's own "Save As Wavetable" item reaches for the FullInterface
    // ancestor to do the saving, and there is none - so the section hands the
    // request back out here. It goes through the same helper the picture's right
    // click menu uses, which is what makes the two writes agree on the folder and
    // on never replacing an existing library entry.
    wtEditor_->onSaveWavetable = [this] (int index)
    {
        auto* creator = proc_.engine().getWavetableCreator (index);
        auto* table = proc_.engine().getWavetable (index);
        if (creator == nullptr || table == nullptr)
            return;

        const juce::File file = osui::saveWavetableToLibrary (creator,
                                                             juce::String (table->getName()));
        if (! file.existsAsFile())
            return;

        if (osui::moddrag::traceEnabled())
            osui::moddrag::trace ("wteditsave  osc " + juce::String (index + 1) + "  file "
                                  + file.getFileName());
    };

    body_.addAndMakeVisible (*wtEditor_);
    wtEditor_->setBounds (body_.getLocalBounds());
    wtEditor_->toFront (true);

    // Escape only reaches keyPressed while the overlay holds the focus, and the
    // section's controls are all click-driven, so nothing else wants it.
    wtEditor_->grabKeyboardFocus();

    repaint();
}

void ErraSynthEditor::closeWavetableEditor()
{
    if (wtEditor_ == nullptr)
        return;

    // Hide first: the destructor detaches the GL context, and a frame of the
    // editor left on screen while that happens reads as a flash of the page
    // underneath.
    wtEditor_->setVisible (false);
    wtEditor_.reset();
    repaint();
}

// O-1d: our own wavetable editor. Nothing here is a GL context or a Vital
// interface type - the page reads the table, the frame and the creator's
// component list and draws them itself - so unlike the overlay above it needs
// no mode, no fault trap and no fork patch, and it can hold keyboard focus for
// the duration because its own handlers are the only thing listening.
void ErraSynthEditor::openWavetablePage (int oscIndex)
{
    if (wtPage_ != nullptr)
        return;

    //  Only the other window-filling editor - see the note in
    //  openWavetableEditor for why the zone table is not part of this pair.
    closeWavetableEditor();

    wtPage_ = std::make_unique<osui::WavetableEditorPage> (proc_, oscIndex);

    // Escape and the page's own close button both arrive from its event
    // handlers, and JUCE keeps using a component after one of those returns -
    // so the page cannot be destroyed inside it. Hop back to the message queue
    // and take it down from there, with a SafePointer for the other half:
    // this editor can be gone by the time the queue runs.
    juce::Component::SafePointer<ErraSynthEditor> safe (this);
    wtPage_->onClose = [safe]
    {
        juce::MessageManager::callAsync ([safe]
        {
            if (safe != nullptr)
                safe->closeWavetablePage();
        });
    };

    body_.addAndMakeVisible (*wtPage_);
    wtPage_->setBounds (body_.getLocalBounds());
    wtPage_->toFront (true);
    wtPage_->grabKeyboardFocus();
    wtPage_->syncFromEngine();

    repaint();
}

void ErraSynthEditor::closeWavetablePage()
{
    if (wtPage_ == nullptr)
        return;

    wtPage_->setVisible (false);
    wtPage_.reset();

    //  The page covered the column it was opened from and drew into that
    //  oscillator's table while it was up. The table's version cannot report it -
    //  `setNumFrames` only bumps it when the frame *count* changes, and drawing
    //  into a frame does not (see WaveView::invalidateTablePicture) - so on a
    //  one-frame table every cache key below the page stayed valid and the
    //  column came back showing the wave from before the editor opened. Only the
    //  page knows an edit happened, so the close is where it says so.
    for (auto* page : trainPages_)
        if (page != nullptr)
            page->invalidateWavetablePictures();

    repaint();
}

// ---------------------------------------------------------------------------
//  M2b: the sampler's zone map.
//
//  Same shape as the wavetable editors above - fill the window, hold the focus
//  so Escape arrives, and report the leave gesture back out through a callback
//  that hops onto the message queue - and for the same two reasons: JUCE keeps
//  using a component after one of its own handlers returns, so the overlay can
//  never close itself; and only one thing can fill the window at a time.
// ---------------------------------------------------------------------------
void ErraSynthEditor::toggleZoneView()
{
    if (sampleView_ == nullptr)
        return;

    if (sampleView_->zoneViewOn())
        closeZoneView();
    else
        openZoneView();
}

//  The zone table is the SAMPLE page's other face, not a window over it.
//
//  What this does *not* do is as much of the design as what it does. It does
//  not close the wavetable editors - those fill the window and this no longer
//  does. It does not take the keyboard focus: the table is one region of a page
//  the user is still looking at, and stealing focus would take Escape and the
//  arrow keys away from the page they belong to. And it needs no close button,
//  because the dot that flipped it over is still there, still lit, and still
//  the way back.
//
//  What is left is two calls: build the table, and hand it to the view that
//  owns the rectangle. Everything about where that rectangle is - and about
//  what has to stand down while the table is inside it - belongs to SampleView,
//  which is the only object that knows the page's layout.
void ErraSynthEditor::openZoneView()
{
    if (zoneOverlay_ != nullptr || sampleView_ == nullptr)
        return;

    zoneOverlay_ = std::make_unique<osui::SampleZoneOverlay> (proc_);

    //  The three bands compact gives up - the title, the map, and the "KEYS"
    //  heading - are the three that repeat something the page or the table
    //  already says. See SampleZoneOverlay::setCompact.
    zoneOverlay_->setCompact (true);

    //  Escape still leaves, and it means "flip back" rather than "close" - the
    //  same gesture the dot makes. Deferred through the message queue for the
    //  reason the old overlay deferred it: JUCE goes on using a component after
    //  one of its own handlers returns, so this object cannot be torn down from
    //  inside keyPressed().
    juce::Component::SafePointer<ErraSynthEditor> safe (this);
    zoneOverlay_->onClose = [safe]
    {
        juce::MessageManager::callAsync ([safe]
        {
            if (safe != nullptr)
                safe->closeZoneView();
        });
    };

    sampleView_->setZoneView (zoneOverlay_.get());
    sampleView_->setZoneViewOn (true);
    if (auto* panel = sampleView_->findParentComponentOfClass<osui::ParamPanel>())
        panel->setSampleMapping (true);

    //  Focus, so that + / - / Delete and the up and down arrows reach the
    //  table. Those are the gestures a 17px row cannot be aimed at, and they
    //  are worth more than the page's own key handling for as long as the table
    //  is up. Escape comes with the same focus and means "flip back" - the
    //  gesture the dot already makes, from the one key everybody tries.
    zoneOverlay_->grabKeyboardFocus();

    // The constructor's probe ran at zero size; this one carries the geometry
    // the screenshot will actually show, which is what makes a published
    // rectangle worth reading.
    zoneOverlay_->publish ("open");
    repaint();
}

void ErraSynthEditor::closeZoneView()
{
    if (zoneOverlay_ == nullptr)
        return;

    //  The face and the dot are one fact, and the fact is now "off". openZoneView
    //  sets both through setZoneViewOn(true); this had only been clearing the
    //  pointer, which left zoneViewOn_ stuck at true - so the dot stayed lit over
    //  a picture that no longer had a table in it, the edit gate in SampleView's
    //  resized() stayed shut, and toggleZoneView() read the stale flag and took
    //  the close branch forever: the map could be opened exactly once and never
    //  again. Set it while the overlay is still a live component, because that
    //  is the call that reads zoneView_ and hides it.
    if (sampleView_ != nullptr)
    {
        sampleView_->setZoneViewOn (false);
        if (auto* panel = sampleView_->findParentComponentOfClass<osui::ParamPanel>())
            panel->setSampleMapping (false);

        //  Detached before it is destroyed, not after: the view holds a bare
        //  pointer to it, and that pointer has to be cleared while the thing it
        //  points at is still a Component.
        sampleView_->setZoneView (nullptr);
    }

    zoneOverlay_.reset();
    repaint();
}

void ErraSynthEditor::paint (juce::Graphics& g)
{
    g.fillAll (osui::kBackground);

    if (draggingOver_)
    {
        g.setColour (osui::kAccentOsc.base.withAlpha (0.55f));
        g.drawRect (getLocalBounds(), 2);
    }
}

// The sample slot reads whatever JUCE's basic formats cover, and the drop
// target has to accept exactly that list - the reader is what turns away a file
// that merely looks like audio. Kept beside the drag handling because the two
// have to agree.
static bool erraIsAudioFile (const juce::String& path)
{
    return path.endsWithIgnoreCase (".wav")
        || path.endsWithIgnoreCase (".aiff")
        || path.endsWithIgnoreCase (".aif")
        || path.endsWithIgnoreCase (".flac")
        || path.endsWithIgnoreCase (".ogg")
        || path.endsWithIgnoreCase (".mp3");
}

bool ErraSynthEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (f.endsWithIgnoreCase (".fxp")
            || f.endsWithIgnoreCase (".SerumPreset")
            || f.endsWithIgnoreCase (".vital")
            || f.endsWithIgnoreCase (".errasynth")
            || erraIsAudioFile (f))
            return true;
    return false;
}

void ErraSynthEditor::fileDragEnter (const juce::StringArray&, int, int)
{
    draggingOver_ = true;
    repaint();
}

void ErraSynthEditor::fileDragExit (const juce::StringArray&)
{
    draggingOver_ = false;
    repaint();
}

void ErraSynthEditor::filesDropped (const juce::StringArray& files, int, int)
{
    draggingOver_ = false;
    repaint();

    for (const auto& f : files)
    {
        // An audio file goes into the sample slot, not through the importer.
        // Deliberately not an import: the patch the user is working on stays
        // exactly as it is and only the noise layer's sample changes - the same
        // thing a drop on vital's own sample viewer does.
        //
        // And it goes into the zone the sample page is showing, the same as a
        // drop on that page's own waveform does. Two doors onto one slot that
        // disagreed about which zone they wrote would make "where did my file
        // go" depend on which pixel it landed on, which is not a rule anyone can
        // hold in their head.
        if (erraIsAudioFile (f))
        {
            const juce::File file (f);
            auto* sample = proc_.engine().getSample();
            proc_.loadSampleFile (file, file.getFileNameWithoutExtension(),
                                  sample != nullptr ? sample->selectedZone() : -1);
            continue;
        }

        if (bar_.selection()->load (proc_, juce::File (f)))
            break;
    }

    bar_.refresh();
}

void ErraSynthEditor::chooseAndImport()
{
    //  .errasynth belongs here: it is this synth's own preset format, and
    //  importPreset() dispatches on content, so it always loaded one - the
    //  filter was the only thing keeping the user's own library out of the
    //  dialog (a folder of .errasynth files showed as empty).
    chooser_ = std::make_unique<juce::FileChooser> (
        "Load a preset",
        proc_.lastPresetDir,
        "*.errasynth;*.fxp;*.SerumPreset;*.vital");

    const auto flags = juce::FileBrowserComponent::openMode
                     | juce::FileBrowserComponent::canSelectFiles;

    chooser_->launchAsync (flags, [this] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (file == juce::File())
            return;

        bar_.selection()->load (proc_, file);
        bar_.refresh();
        // the timer picks the new values up on its next tick
    });
}

void ErraSynthEditor::showStatus()
{
    bar_.refresh();
}
