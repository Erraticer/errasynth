#pragma once
#include "ErraSynthTheme.h"
#include "../ControlServer.h"
#include "../PluginProcessor.h"

namespace osui
{
class PatchReviewBar final : public juce::Component
{
public:
    PatchReviewBar (ErraSynthAudioProcessor& p, ControlServer& s) : processor (p), server (s)
    {
        setComponentID ("patchReview");
        for (auto* button : { &original, &trial, &confirm, &discard })
        {
            addAndMakeVisible (*button);
            button->setComponentID (button->getButtonText());
        }
        addAndMakeVisible (message);
        ostheme::skinColour (message, juce::Label::textColourId, kBodyText);
        addChildComponent (details);
        details.setMultiLine (true);
        details.setReadOnly (true);
        ostheme::skinColour (details, juce::TextEditor::textColourId, kBodyText);
        ostheme::skinColour (details, juce::TextEditor::outlineColourId, kBorder);
        original.onClick = [this] { listen (false); };
        trial.onClick = [this] { listen (true); };
        confirm.onClick = [this]
        {
            if (details.isVisible()) finish (true);
            else { details.setVisible (true); confirm.setButtonText ("Apply B"); layout(); }
        };
        discard.onClick = [this] { finish (false); };
    }

    std::function<void()> onLayout;
    int heightNeeded() const { return ! isVisible() ? 0 : (details.isVisible() ? 124 : 40); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6, 4);
        auto row = r.removeFromTop (32);
        for (auto* button : { &discard, &confirm, &trial, &original })
            button->setBounds (row.removeFromRight (96).reduced (3, 1));
        message.setBounds (row);
        details.setBounds (r.withTrimmedTop (4));
    }

    void stop()
    {
        if (processor.ownsWavePreview (owner)) processor.stopSamplePreview();
        owner = 0;
        original.setButtonText ("A  Original");
        trial.setButtonText ("B  Trial");
    }

    void tick()
    {
        if (owner && (! processor.ownsWavePreview (owner) || processor.samplePreviewPhase() < 0))
            stop();
        ControlServer::PatchReview next;
        if (! server.readPatchReview (next)) return;
        if (next.id != current.id)
        {
            stop();
            current = next;
            details.setVisible (false);
            details.setText (current.details, false);
            details.setCaretPosition (0);
            confirm.setButtonText ("Review");
            for (auto* button : { &discard, &confirm, &trial, &original })
                button->setVisible (current.id.isNotEmpty());
            if (current.id.isNotEmpty())
            {
                until = 0;
                message.setText (current.summary, juce::dontSendNotification);
            }
            else if (! until) notify ("Comparison expired.");
            setVisible (true);
            layout();
        }
        if (until && juce::Time::getMillisecondCounterHiRes() >= until)
        {
            until = 0;
            if (current.id.isEmpty()) { setVisible (false); layout(); }
            else message.setText (current.summary, juce::dontSendNotification);
        }
    }

private:
    void layout() { if (onLayout) onLayout(); }
    void notify (juce::String text)
    {
        message.setText (text, juce::dontSendNotification);
        until = juce::Time::getMillisecondCounterHiRes() + 4500;
    }
    void listen (bool b)
    {
        const bool toggleOff = processor.ownsWavePreview (owner) && alternative == b;
        stop();
        if (toggleOff) return;
        alternative = b;
        owner = server.listenPatchReview (current.id, b);
        if (owner) (b ? trial : original).setButtonText (b ? "Stop B" : "Stop A");
        else notify ("Preview unavailable. Try again.");
    }
    void finish (bool apply)
    {
        stop();
        const auto error = server.resolvePatchReview (current.id, apply);
        if (error.isNotEmpty()) notify (error);
        else notify (apply ? "Applied B. Use Undo in the main toolbar to revert." : "Comparison discarded.");
        tick();
    }

    ErraSynthAudioProcessor& processor;
    ControlServer& server;
    ControlServer::PatchReview current;
    juce::Label message;
    juce::TextEditor details;
    juce::TextButton original { "A  Original" }, trial { "B  Trial" }, confirm { "Review" }, discard { "Discard" };
    std::uint64_t owner = 0;
    double until = 0;
    bool alternative = false;
};
}
