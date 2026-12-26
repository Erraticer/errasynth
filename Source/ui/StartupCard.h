#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

#include <BinaryData.h>

#include "ErraSynthTheme.h"
#include "Facts.h"
#include "UpdateCheck.h"

// ============================================================================
//  StartupCard - the page an editor shows once, the first time it opens.
//
//  What it is for
//  --------------
//  Three things a user cannot get from anywhere else at the moment they need
//  them: which build this is, whether there is a newer one, and what this thing
//  is. The bar is a strip of controls, the SETTINGS card is a table of knobs, and
//  neither is a place to read a sentence. So: one card, once per host session,
//  dismissible with a click, and switchable off in SETTINGS for anyone who has
//  read it.
//
//  Once per *process*, not once per editor
//  ---------------------------------------
//  A host that restores a project with six instances creates six editors, and six
//  copies of this card is a splash screen that will not go away. The editor
//  decides when to ask (see ErraSynthEditor::wantsStartupCard); this component
//  only knows how to be one.
//
//  It is not a dialog window
//  -------------------------
//  Same reason as ImportReportPanel and SettingsOverlay: a second top-level window
//  from a plugin outlives the editor, fights the host's focus handling, and does
//  not follow the editor's UI scale. Everything here is inside body_, so it scales
//  with the window and dies with it.
//
//  What it deliberately does not do
//  ---------------------------------
//  It does not take keyboard focus. The keyboard at the bottom of the editor plays
//  through the engine only while it has focus, and a welcome card that quietly
//  stops the synth from being playable until it is dismissed is a worse first
//  impression than no card. ESC therefore does nothing; a click closes it, and the
//  CONTINUE button is the click that says so.
// ============================================================================

namespace osui
{
    class StartupCard : public juce::Component
    {
    public:
        StartupCard();
        ~StartupCard() override = default;

        /** Picks the fact and starts the update check.

            Called when the card is actually shown rather than in the constructor:
            a check nobody is looking at is a request to GitHub for nothing, and the
            editor builds this component, like every other overlay, before it knows
            whether it will be used.
        */
        void begin();

        /** The version line, for the editor's own diagnostics or a probe. */
        static juce::String versionLine();

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;

        std::function<void()> onClose;
        std::function<void()> onAgent;

    private:
        void showNextFact();
        void setUpdate (const update::Result& r);
        bool statusIsLink() const;
        void openReleasePage();

        juce::TextButton agent_ { "EXTERNAL AGENT" };
        juce::TextButton nextFact_ { "NEXT TIP" };
        juce::TextButton continue_ { "CONTINUE" };
        juce::Image logo_;

        //  The card follows the facts language (ADR-5: picked once per process,
        //  in begin()). Every painted string branches on this, and the footer
        //  note branches the *other* way - see paint().
        bool zh_ = false;

        update::Checker checker_;
        update::Result update_;
        juce::StringArray facts_;
        juce::Random factRandom_;
        int factIndex_ = -1;
        bool began_ = false;

        juce::Rectangle<int> card_;
        juce::Rectangle<int> logoArea_, wordmarkArea_, versionArea_;
        juce::Rectangle<int> factTitleArea_, factArea_, statusArea_;
        int ruleY_ = 0;
        bool statusHot_ = false;   // pointer on the clickable status line (see mouseMove)
    };
}
