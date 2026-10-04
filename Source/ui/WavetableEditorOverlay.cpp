// The host for Vital's wavetable editor - see the banner in
// WavetableEditorOverlay.h for what it is and why it is still here.

#include "WavetableFaultTrap.h"

#include "WavetableEditorOverlay.h"

namespace osui
{
    namespace
    {
        // The probe reports through a file rather than stdout: a JUCE
        // standalone on Windows is a GUI-subsystem binary with no console, and
        // the GL thread is not the message thread, so neither printf nor the
        // window title would be reliable.  A file is readable from the test
        // script whatever the process does next.
        juce::File probeLogFile()
        {
            return juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("erra_wt_probe.txt");
        }

        // The thunk has to be a plain function pointer: the SEH wrapper lives in
        // its own translation unit and knows nothing about C++ types. The
        // animation flag is not passed because the probe only ever renders
        // animated - if that changes, put it in the struct.
        struct RenderCall
        {
            WavetableEditSection* section;
            OpenGlWrapper* openGl;
        };

        void renderThunk (void* context)
        {
            auto* call = static_cast<RenderCall*> (context);
            call->section->renderOpenGlComponents (*call->openGl, true);
        }

        juce::String describeFault (const ErraWtFault& fault)
        {
            return "code 0x" + juce::String::toHexString ((juce::int64) fault.code).toUpperCase()
                   + " at " + juce::String (fault.module)
                   + "+0x" + juce::String::toHexString ((juce::int64) fault.offset).toUpperCase()
                   + " (0x" + juce::String::toHexString ((juce::int64) fault.address).toUpperCase() + ")";
        }
    }

    void WavetableEditorOverlay::writeProbeLog (const juce::String& line)
    {
        auto f = probeLogFile();
        f.appendText (line + juce::newLine);
    }

    WavetableEditorOverlay::WavetableEditorOverlay (int oscIndex, WavetableCreator* creator, int mode)
        : openGl_ (std::make_unique<OpenGlWrapper> (context_)), mode_ (mode)
    {
        writeProbeLog ("--- probe start: osc index " + juce::String (oscIndex)
                       + ", creator " + (creator != nullptr ? "present" : "NULL")
                       + ", mode " + juce::String (mode) + " ---");

        if (mode == kNoSection)
        {
            writeProbeLog ("mode 3: GL host only, no section");
            startContext();
            return;
        }

        if (creator == nullptr)
        {
            writeProbeLog ("FATAL: the engine handed back no WavetableCreator");
            return;
        }

        // Order matters.  The section reads every padding and colour out of the
        // Skin during construction (setSkinOverride(Skin::kWavetableEditor) is
        // the last thing its own constructor does), so skin_ has to be alive
        // first and setSkinValues has to run before the section is shown.
        section_ = std::make_unique<WavetableEditSection> (oscIndex, creator);
        writeProbeLog ("section constructed");

        section_->setSkinValues (skin_, true);
        writeProbeLog ("skin values applied");

        addAndMakeVisible (*section_);
        startContext();
    }

    void WavetableEditorOverlay::startContext()
    {
        // FullInterface's recipe, full_interface.cpp:248-253.
        context_.setContinuousRepainting (true);
        context_.setOpenGLVersionRequired (juce::OpenGLContext::openGL3_2);
        context_.setSwapInterval (0);
        context_.setRenderer (this);
        context_.setComponentPaintingEnabled (false);
        context_.attachTo (*this);
        writeProbeLog ("OpenGLContext attached (awaiting newOpenGLContextCreated)");
    }

    WavetableEditorOverlay::~WavetableEditorOverlay()
    {
        onGlState = nullptr;

        // Detach first: the GL thread is rendering into section_, so it has to
        // stop before anything it touches is freed.
        context_.detach();
        context_.setRenderer (nullptr);

        section_.reset();
        shaders_.reset();
        openGl_.reset();
        writeProbeLog ("probe overlay destroyed");
    }

    void WavetableEditorOverlay::paint (juce::Graphics& g)
    {
        g.fillAll (juce::Colours::black);
    }

    void WavetableEditorOverlay::resized()
    {
        if (section_ != nullptr)
            section_->setBounds (getLocalBounds());

        // The context can come up before the first resize, and the section's
        // GL components need real bounds; whichever happens second does the
        // init.  initSectionIfReady() is idempotent.
        initSectionIfReady();
    }

    void WavetableEditorOverlay::newOpenGLContextCreated()
    {
        const double version = juce::OpenGLShaderProgram::getLanguageVersion();
        writeProbeLog ("newOpenGLContextCreated, GLSL " + juce::String (version, 2));

        if (version < 1.4)
        {
            report (false, "GLSL " + juce::String (version, 2));
            return;
        }

        // Shaders compile GLSL, so they can only be built with a current
        // context - full_interface.cpp:810.
        shaders_ = std::make_unique<Shaders> (context_);
        openGl_->shaders = shaders_.get();
        openGl_->display_scale = 1.0f;
        writeProbeLog ("Shaders built");

        report (true, "GLSL " + juce::String (version, 2));
        initSectionIfReady();
    }

    void WavetableEditorOverlay::initSectionIfReady()
    {
        if (sectionInitialised_ || section_ == nullptr || shaders_ == nullptr)
            return;
        if (getWidth() <= 0 || getHeight() <= 0)
            return;

        sectionInitialised_ = true;
        section_->initOpenGlComponents (*openGl_);
        writeProbeLog ("section GL components initialised at "
                       + juce::String (getWidth()) + "x" + juce::String (getHeight()));
    }

    void WavetableEditorOverlay::renderOpenGL()
    {
        if (shaders_ == nullptr)
            return;

        // The first few frames are logged, because "the context came up" and
        // "a frame was drawn" are different claims and the crash this probe is
        // chasing sits between them.
        const int frame = ++frames_;
        if (frame <= 5 || frame % 300 == 0)
            writeProbeLog ("render frame " + juce::String (frame)
                           + (section_ != nullptr ? " (section)" : " (idle)"));

        if (section_ == nullptr || mode_ == kNoRender || faulted_)
            return;

        const juce::ScopedLock sl (glLock_);
        openGl_->display_scale = 1.0f;

        RenderCall call { section_.get(), openGl_.get() };
        ErraWtFault fault;
        if (! erraWtRunGuarded (renderThunk, &call, &fault))
        {
            faulted_ = true;
            writeProbeLog ("FAULT " + describeFault (fault)
                           + "  (frame " + juce::String (frame) + ")");
            return;
        }

        if (frame <= 5)
            writeProbeLog ("render frame " + juce::String (frame) + " done");
    }

    void WavetableEditorOverlay::openGLContextClosing()
    {
        if (shaders_ == nullptr)
            return;

        writeProbeLog ("openGLContextClosing");

        const juce::ScopedLock sl (glLock_);
        if (section_ != nullptr && sectionInitialised_)
            section_->destroyOpenGlComponents (*openGl_);

        sectionInitialised_ = false;
        openGl_->shaders = nullptr;
        shaders_ = nullptr;
    }

    void WavetableEditorOverlay::report (bool ok, const juce::String& message)
    {
        writeProbeLog (juce::String (ok ? "GL OK: " : "GL UNSUPPORTED: ") + message);
        if (onGlState != nullptr)
            onGlState (ok, message);
    }
}
