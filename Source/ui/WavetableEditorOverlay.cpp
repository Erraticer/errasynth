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

    WavetableEditorOverlay::WavetableEditorOverlay (int oscIndex, WavetableCreator* creator,
                                                   SynthBase* synth, int mode)
        : openGl_ (std::make_unique<OpenGlWrapper> (context_)), mode_ (mode)
    {
        // Escape has to reach keyPressed, and nothing else on screen is
        // listening for it: the section's own controls are all mouse-driven.
        setWantsKeyboardFocus (true);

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

        // Two of the section's overlays only colour themselves when they can
        // find a SynthGuiInterface ancestor, and this host is not one - but it
        // has applied the Skin, so they can resolve the same colours. This flag
        // is how they are told. Cleared again in the destructor.
        SynthSection::hostRendersSkin = true;

        // And the same problem one level up: every menu the section opens goes
        // through SynthSection::showPopupSelector -> the FullInterface ancestor,
        // which does not exist here, so the menu button was a control that did
        // nothing. This is the answer the fork patch asks a non-FullInterface
        // host for. Cleared again in the destructor, because the callback
        // captures `this` and this object is the only thing that can serve it.
        SynthSection::hostPopupSelector =
            [this] (juce::Component* source, juce::Point<int> position, const PopupItems& options,
                    std::function<void (int)> callback, std::function<void ()> cancel)
            {
                showHostPopupSelector (source, position, options,
                                       std::move (callback), std::move (cancel));
            };

        // Three of the section's own controls reach for their host by walking up
        // the component tree, for FullInterface or SynthGuiInterface. Neither
        // exists here, and each of the three was a control that did nothing when
        // clicked. So this host hands the same three things over directly: the
        // synth for "Synthesize Preset to Table", and two callbacks behind
        // "Save As Wavetable" and the exit button. See the fork patch on
        // WavetableEditSection.
        section_->setHostSynth (synth);
        synth_ = synth;
        oscIndex_ = oscIndex;

        // Identity, logged rather than assumed. The section edits whichever
        // creator it was handed; the engine plays whichever one its own slot
        // holds. If those are two objects, a menu item that visibly worked in
        // the section would change a table no oscillator ever reads - and the
        // engine-side check would report it as broken. That is a wiring bug
        // wearing the same clothes as a rendering bug, so it is asserted here.
        // getSampleRate() is on the same line for the same reason: the
        // resynthesize item renders at that rate, and 0 makes it a no-op that
        // still renames the table.
        writeProbeLog ("host synth " + juce::String (synth != nullptr ? "present" : "NULL")
                       + ", sample rate " + juce::String (synth != nullptr ? synth->getSampleRate() : 0)
                       + ", engine slot " + juce::String (oscIndex) + " is "
                       + juce::String (synth != nullptr
                                       && synth->getWavetableCreator (oscIndex) == creator
                                       ? "the section's creator"
                                       : "A DIFFERENT OBJECT"));

        section_->setHostSaveWavetableCallback ([this] (int index)
        {
            if (onSaveWavetable != nullptr)
                onSaveWavetable (index);
        });
        section_->setHostCloseCallback ([this]
        {
            if (onClose != nullptr)
                onClose();
        });
        writeProbeLog ("host hooks installed");

        addAndMakeVisible (*section_);

        // A double click has to arrive here, and it will not do so on its own:
        // JUCE delivers mouse events to the component that was hit and does not
        // bubble them, and the section is a tree of components that take plenty
        // of clicks for themselves. Listening to the whole subtree is what makes
        // a double click anywhere on the picture reach this object. It is a
        // listener, not an interceptor - the section's own controls keep working
        // exactly as before.
        section_->addMouseListener (this, true);

        startContext();

        // resized() has already published the button positions, and at that
        // point getScreenPosition() still answered (0, 0) because the window had
        // not been placed yet. Republish from the message thread until it settles
        // - see publishButtonGeometry.
        startTimer (400);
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
        onClose = nullptr;
        onSaveWavetable = nullptr;
        SynthSection::hostRendersSkin = false;
        SynthSection::hostPopupSelector = nullptr;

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

    // Escape leaves. The editor owns the lifetime, so this only reports the
    // gesture - see onClose in the header for why there is no button. Returns
    // bool because Component::keyPressed does: true means "claimed", so the key
    // does not travel on to whatever else is listening.
    bool WavetableEditorOverlay::keyPressed (const juce::KeyPress& key)
    {
        if (key != juce::KeyPress::escapeKey || onClose == nullptr)
            return false;

        onClose();
        return true;
    }

    // The same double click that opened it, so the way out is the way in and
    // does not have to be learned separately.
    void WavetableEditorOverlay::mouseDoubleClick (const juce::MouseEvent&)
    {
        if (onClose != nullptr)
            onClose();
    }

    void WavetableEditorOverlay::mouseDown (const juce::MouseEvent& e)
    {
        const juce::Component* hit = e.eventComponent;
        writeProbeLog ("mousedown " + juce::String (e.getScreenX()) + ","
                       + juce::String (e.getScreenY()) + " on "
                       + (hit != nullptr && hit->getName().isNotEmpty() ? hit->getName()
                                                                       : juce::String ("<unnamed>")));
    }

    void WavetableEditorOverlay::resized()
    {
        if (section_ != nullptr)
            section_->setBounds (getLocalBounds());

        publishButtonGeometry();

        // The context can come up before the first resize, and the section's
        // GL components need real bounds; whichever happens second does the
        // init.  initSectionIfReady() is idempotent.
        initSectionIfReady();
    }

    // A test can only click what it is told the position of: PostMessage does not
    // reach JUCE components, so the two buttons have to be hit with a real mouse,
    // and both of them are private members of the section. The fork patch added
    // the two accessors, and this publishes the answer - the same rule the
    // quantize keyboard's key centres follow, because the same problem applies
    // (a guess about where a control is, is not evidence).
    //
    // Two things about the answer, both learned the hard way:
    //
    //   * It is in the app's own coordinates, which are LOGICAL. This process is
    //     not per-monitor DPI aware - a DPI aware reader measures the window at
    //     1593x1093 where the app believes 1060x727 - so a SetCursorPos of the
    //     raw number lands somewhere else entirely, and lands *silently*: the
    //     click simply never reaches this window and the feature under test
    //     looks broken. The scale is published alongside so the reader can
    //     convert instead of assume.
    //   * It is only meaningful once this component is on screen.
    //     getScreenPosition() answers (0, 0) before the window has been placed,
    //     and resized() runs before that, so the first publish is wrong. It is
    //     therefore published again a few times from the message thread (see
    //     timerCallback) and deduplicated, so the log ends up with the corrected
    //     line rather than a stale one.
    void WavetableEditorOverlay::publishButtonGeometry()
    {
        if (section_ == nullptr)
            return;

        const juce::Point<int> origin = section_->getScreenPosition();
        const float scale = section_->getDesktopScaleFactor();

        const juce::String line =
            "wtbutton  menu "
            + juce::String (origin.x + section_->getMenuButtonBounds().getCentreX()) + " "
            + juce::String (origin.y + section_->getMenuButtonBounds().getCentreY()) + " "
            + juce::String (section_->getMenuButtonBounds().getWidth())
            + "  exit "
            + juce::String (origin.x + section_->getExitButtonBounds().getCentreX()) + " "
            + juce::String (origin.y + section_->getExitButtonBounds().getCentreY()) + " "
            + juce::String (section_->getExitButtonBounds().getWidth())
            // A probe that clicks a button has to be able to tell "the click
            // missed" from "the click landed and the answer was nothing", and
            // the second one is where a broken hook hides.
            + "  hook " + (SynthSection::hostPopupSelector ? "1" : "0")
            + "  origin " + juce::String (origin.x) + " " + juce::String (origin.y)
            + "  scale " + juce::String (scale, 4);

        if (line == lastButtonGeometry_)
            return;

        lastButtonGeometry_ = line;
        writeProbeLog (line);
    }

    // Both of these are message-thread callbacks, which is what makes the
    // republish above safe to deduplicate with a plain member.
    void WavetableEditorOverlay::timerCallback()
    {
        publishButtonGeometry();
        if (++republishes_ >= 6)     // 6 x 400 ms, then silence
            stopTimer();
    }

    // The section asks for a menu, the fork patch asks this host instead of a
    // FullInterface, and this is where it is answered.
    void WavetableEditorOverlay::showHostPopupSelector (juce::Component* source,
                                                       juce::Point<int> position,
                                                       const PopupItems& options,
                                                       std::function<void (int)> callback,
                                                       std::function<void ()> cancel)
    {
        // Vital's own menu ids start at 0 (kCancelled) and run to 5, and 0 is
        // also what a PopupMenu callback reports when the menu was dismissed
        // without a pick - so the ids are renumbered here and translated back
        // below. Without that, one of the section's items would be indistin-
        // guishable from a cancelled menu, which is a silent failure in exactly
        // the shape this whole round is about.
        auto ids = std::make_shared<std::vector<int>>();

        std::function<void (juce::PopupMenu&, const PopupItems&)> addAll;
        addAll = [&ids, &addAll] (juce::PopupMenu& target, const PopupItems& node)
        {
            for (const PopupItems& item : node.items)
            {
                // PopupList paints anything with a negative id as a separator
                // line, and that is the only marker it has for one.
                if (item.id < 0)
                {
                    juce::PopupMenu::Item line;
                    line.isSeparator = true;
                    target.addItem (std::move (line));
                    continue;
                }

                juce::PopupMenu::Item entry (juce::String (item.name));
                entry.itemID = (int) ids->size() + 1;
                entry.isTicked = item.selected;
                ids->push_back (item.id);

                if (! item.items.empty())
                {
                    entry.subMenu = std::make_unique<juce::PopupMenu>();
                    addAll (*entry.subMenu, item);
                }

                target.addItem (std::move (entry));
            }
        };

        juce::PopupMenu menu;
        addAll (menu, options);

        if (menu.getNumItems() == 0)
        {
            if (cancel != nullptr)
                cancel();
            return;
        }

        // `position` is relative to `source` (the button hands over its own
        // bottom-left corner); the menu wants screen coordinates. Targeting the
        // source component as well means JUCE follows it in our window and
        // closes the menu if it goes away - which, for a section owned by this
        // overlay, is the same event as this overlay going away.
        const juce::Point<int> corner = source != nullptr ? source->localPointToGlobal (position)
                                                          : position;
        const juce::Rectangle<int> anchor (corner.x, corner.y, 1, 1);

        juce::PopupMenu::Options op;
        if (source != nullptr)
            op = op.withTargetComponent (source);
        op = op.withTargetScreenArea (anchor);

        writeProbeLog ("host popup: " + juce::String (menu.getNumItems()) + " items at "
                       + juce::String (corner.x) + "," + juce::String (corner.y)
                       + (source != nullptr ? " (attached to the source)" : " (free)"));

        // showMenuAsync, not showMenu: the synchronous call throws the result
        // away, so the click closes the menu and changes nothing. And the
        // callback outlives the call that set it up, so the result comes back
        // through a SafePointer - the same two rules the OSC page's menus
        // follow (showBarMenu, Visualisers.h).
        juce::Component::SafePointer<WavetableEditorOverlay> self (this);
        menu.setLookAndFeel (&getLookAndFeel());    // its own window: see ErraSynthLookAndFeel.h
        menu.showMenuAsync (op, [self, ids, callback, cancel] (int result)
        {
            // writeProbeLog is static on purpose: this is the one line here
            // that has to survive the overlay being gone.
            writeProbeLog ("host popup result " + juce::String (result));

            // The section went away with the menu open, and it owns `callback`.
            if (self == nullptr)
                return;

            if (result > 0 && callback != nullptr)
                callback ((*ids)[(size_t) (result - 1)]);
            else if (cancel != nullptr)
                cancel();

            // "The menu item ran" and "the table changed" are two claims, and
            // nothing above sits between them. This line does: it reads the
            // name back off the section's own creator after the callback has
            // returned. A line that never appears at all means the item threw.
            if (self != nullptr && self->section_ != nullptr)
            {
                juce::String section_name = juce::String (
                    self->section_->getWavetableJson().value ("name", std::string()));
                juce::String engine_name = "<no synth>";
                if (self->synth_ != nullptr)
                {
                    WavetableCreator* slot =
                        self->synth_->getWavetableCreator (self->oscIndex_);
                    engine_name = slot != nullptr
                                      ? juce::String (slot->stateToJson()
                                                          .value ("name", std::string()))
                                      : juce::String ("<no slot>");
                }

                writeProbeLog ("after item " + juce::String (result)
                               + ": section table " + section_name
                               + ", engine slot " + juce::String (self->oscIndex_)
                               + " " + engine_name
                               + (section_name == engine_name
                                      ? "" : "   <-- THE TWO ENDS DISAGREE"));
            }
        });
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
