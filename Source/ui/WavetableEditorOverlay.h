#pragma once
// ============================================================================
//  The host for Vital's own wavetable editor, behind ERRA_SYNTH_WT_EDIT.
//
//  It began as a probe, and the question it asked is answered: yes, Vital's
//  WavetableEditSection can be hosted here.  It renders - mode 1 held 900+
//  frames with no fault, in _ws/shots_wt/mode1_screen.png - on top of one fork
//  patch to open_gl_component.cpp (patches/README.md, "the render anchor").
//
//  It is kept instead of deleted because it is the reproduction for that patch.
//  Nothing else in the tree instantiates this path, so without this class a
//  regression in the patch would surface as a crash in somebody's DAW rather
//  than in a build.  `python _ws/_wt_verify.py` is the one-line verdict.
//
//  Not a probe-only path any more: it opens by double clicking an oscillator's
//  picture on the OSC page.  The single click there already scrubs the frame -
//  the gesture Serum and Vital both use - so the editor takes the second one;
//  see WaveView::onEditRequest and ModuleTrainPage::setWavetableEditHandler.
//  Escape, or a second double click, closes it.
//
//  ERRA_SYNTH_WT_EDIT=1 still forces it open on oscillator 1 and still picks
//  how much of it to switch on (Mode below).  That is the regression path for
//  the fork patch, not the way in.
//
//  Why it is possible at all:
//    * the class is already compiled into this binary.  CMakeLists.txt builds
//      five of Vital's interface unity translation units unconditionally, and
//      interface_wavetable.cpp is one of them - so WavetableEditSection,
//      WaveSourceEditor, the two BarRenderers, WavetableOrganizer and the
//      overlays all exist as code.  They have simply never been instantiated
//      (the editor is ours, so FullInterface is never constructed).
//    * its constructor is already the shape we need:
//      WavetableEditSection(int index, WavetableCreator*), and SynthBase
//      already owns one WavetableCreator per oscillator and publishes it as
//      getWavetableCreator(index).
//
//  What FullInterface does that we do not, and this class therefore has to
//  redo - see full_interface.cpp:244-253, 795-843 for the original:
//    1. a Skin, purely so the section can find its paddings and colours
//       (Skin's constructor loads Vital's default skin and copies it into
//       DefaultLookAndFeel, which the editor already has installed).
//    2. an OpenGLContext attached to the host component, continuous
//       repainting, GL 3.2 core, component painting off.
//    3. Shaders, built inside newOpenGLContextCreated (they compile GLSL, so
//       a current context is required), handed to an OpenGlWrapper.
//    4. init / render / destroy pumped into the section by hand.
//
//  Measured, before the patch: it faulted on frame 1 - 0xC0000005 in
//  OpenGlComponent::setViewPort+0x89, dereferencing the FullInterface ancestor
//  that does not exist in this host.  That is the whole reason the patch exists.
// ============================================================================

#include <juce_opengl/juce_opengl.h>
#include <functional>

#include "JuceHeader.h"          // Vital's interface headers expect it
#include "shaders.h"             // Shaders + OpenGlWrapper
#include "skin.h"                // Skin
#include "wavetable_edit_section.h"
#include "wavetable_creator.h"

namespace osui
{
    class WavetableEditorOverlay : public juce::Component,
                                   private juce::OpenGLRenderer,
                                   private juce::Timer
    {
    public:
        // How much of the machinery to turn on. This is how "it crashes" was
        // turned into "it crashes in this layer": the original fault sat between
        // "context is up" and "a frame is on screen", and guessing which half
        // costs a build each time. Keep it - the next crash has to be bisected
        // the same way.
        //   1 host + init + render   the real thing
        //   2 host + init, no render
        //   3 host only, no section
        enum Mode { kFull = 1, kNoRender = 2, kNoSection = 3 };

        // `oscIndex` is 0-based, matching getWavetableCreator()/getWavetable().
        // `synth` is handed straight to the section, which needs it because the
        // resynthesize menu item upstream finds its synth by walking up to a
        // SynthGuiInterface - a class this host does not have. SynthBase is a
        // global class (src/common/synth_base.h:43), not a vital:: one.
        WavetableEditorOverlay (int oscIndex, WavetableCreator* creator,
                                SynthBase* synth, int mode = kFull);

        ~WavetableEditorOverlay() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        // Fired once from the GL thread. `ok` is false when the driver refused
        // a 3.2 core context, which is the one failure that would rule path A
        // out for good.
        std::function<void (bool, juce::String)> onGlState;

        // The user asked to leave - Escape, or a second double click. The
        // editor owns this object's lifetime, so it decides what "leave" means;
        // this class only reports the gesture. No button is drawn for it
        // because the GL context paints with component painting switched off
        // (setComponentPaintingEnabled(false), full_interface.cpp:250), so a
        // JUCE child here would be covered by the section's own GL output
        // rather than shown on top of it.
        std::function<void()> onClose;

        // The section's own "Save As Wavetable" menu item upstream asks the
        // FullInterface ancestor to do the saving. There is none here, so the
        // section hands the request back out through this instead, with its own
        // 0-based oscillator index. Left unset the item stays inert, which is
        // what it did before this hook existed.
        std::function<void (int)> onSaveWavetable;

        // Read by the probe so it can report what happened without a console.
        static void writeProbeLog (const juce::String& line);

    private:
        void newOpenGLContextCreated() override;
        void renderOpenGL() override;
        void openGLContextClosing() override;

        bool keyPressed (const juce::KeyPress&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        // Not a feature: a probe aid. This object already listens to the whole
        // section subtree (see the constructor), so every mouse-down that lands
        // anywhere in the editor arrives here, and reporting which component it
        // hit and where is what tells "the click missed the button" apart from
        // "the click landed and nothing answered".
        void mouseDown (const juce::MouseEvent&) override;
        void timerCallback() override;

        void startContext();
        void initSectionIfReady();
        void publishButtonGeometry();
        void report (bool ok, const juce::String& message);

        // The section's menu button, and every other menu it opens, asks the
        // FullInterface ancestor above it to do the showing - and this host is
        // not one, so the request used to end as a silent no-op and the button
        // did nothing at all. The fork patch lets a host answer instead
        // (SynthSection::hostPopupSelector) and this is that answer: a plain
        // PopupMenu at the button's own corner, the same one the OSC page's
        // table menu opens, so the editor's menu matches the rest of this UI.
        void showHostPopupSelector (juce::Component* source, juce::Point<int> position,
                                    const PopupItems& options,
                                    std::function<void (int)> callback,
                                    std::function<void ()> cancel);

        juce::OpenGLContext context_;
        std::unique_ptr<OpenGlWrapper> openGl_;
        std::unique_ptr<Shaders> shaders_;
        Skin skin_;
        std::unique_ptr<WavetableEditSection> section_;
        juce::CriticalSection glLock_;
        bool sectionInitialised_ = false;
        int mode_ = kFull;
        int frames_ = 0;
        bool faulted_ = false;
        juce::String lastButtonGeometry_;
        int republishes_ = 0;

        // Kept so a menu item's effect can be read off both ends of the same
        // pointer. The section's creator and the engine's slot are the same
        // object (asserted in the constructor), so if the two reads ever
        // disagree the difference is in the read, not in the object - and that
        // is a fact worth printing rather than reasoning about.
        SynthBase* synth_ = nullptr;
        int oscIndex_ = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WavetableEditorOverlay)
    };
}
