#include "StartupCard.h"

namespace osui
{
namespace
{
    //  The card's whole geometry. A fixed size rather than a measurement of its
    //  content: this is a page, not a popup around a label, and a card that is a
    //  different height for a long fact than for a short one would move the
    //  CONTINUE button on every launch.
    constexpr int kCardW   = 720;
    constexpr int kCardH   = 344;
    constexpr int kPad     = 26;
    constexpr int kHeadH   = 96;    // the logo tile's height, and the header's
    constexpr int kRuleGap = 20;    // above and below the hairline
}

StartupCard::StartupCard()
{
    setInterceptsMouseClicks (true, true);

    addAndMakeVisible (continue_);
    continue_.onClick = [this]
    {
        if (onClose != nullptr)
            onClose();
    };

    //  The application icon, out of BinaryData rather than off disk: a plugin has
    //  no asset folder beside it, and the same 1024px tile is what Explorer, the
    //  taskbar and this card show. Drawn at 96 and left at that - the file has no
    //  smaller copy, and a 96px draw of a 1024px drawing is what "one picture at
    //  every size" means here.
    logo_ = juce::ImageFileFormat::loadFrom (BinaryData::ErraSynth_png,
                                            (size_t) BinaryData::ErraSynth_pngSize);
}

juce::String StartupCard::versionLine()
{
    juce::String s = "v" + update::currentVersion()
                   + "  \xc2\xb7  " + juce::String (ERRA_GIT_COMMIT);

   #if ERRA_GIT_DIRTY
    s << "+dirty";
   #endif

    return s;
}

void StartupCard::begin()
{
    if (began_)
        return;
    began_ = true;

    //  Seeded before it is read, so the file a user is told about is there the
    //  first time they are told about it. See Facts.h.
    facts::ensureFile();
    juce::Random rng;
    fact_ = facts::pick (facts::load(), rng);

    checker_.start ([safe = juce::Component::SafePointer<StartupCard> (this)]
                    (const update::Result& r)
                    {
                        if (safe != nullptr)
                            safe->setUpdate (r);
                    });

    repaint();
}

void StartupCard::setUpdate (const update::Result& r)
{
    update_ = r;
    repaint (statusArea_);

    if (statusIsLink())
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

bool StartupCard::statusIsLink() const
{
    //  Two states are clickable and they do opposite things: a newer build opens
    //  the release page, a failed check tries again. The line says which - a hit
    //  area with no promise in its text is a button hiding as a caption.
    return update_.state == update::Result::State::newer && update_.url.isNotEmpty()
        || update_.state == update::Result::State::failed;
}

void StartupCard::openReleasePage()
{
    if (update_.state == update::Result::State::failed)
    {
        update_.state = update::Result::State::checking;
        update_.detail.clear();
        repaint (statusArea_);

        checker_.start ([safe = juce::Component::SafePointer<StartupCard> (this)]
                        (const update::Result& r)
                        {
                            if (safe != nullptr)
                                safe->setUpdate (r);
                        });
        return;
    }

    if (update_.url.isNotEmpty())
        juce::URL (update_.url).launchInDefaultBrowser();
}

void StartupCard::resized()
{
    card_ = juce::Rectangle<int> (kCardW, kCardH).withCentre (getLocalBounds().getCentre());

    auto body = card_.reduced (kPad);

    //  The bottom band first: CONTINUE is where the eye finishes, and it stays
    //  there whatever the fact above it turned out to be.
    auto bottom = body.removeFromBottom (26);
    continue_.setBounds (bottom.removeFromRight (96));
    bottom.removeFromRight (16);
    noteArea_ = bottom;

    body.removeFromBottom (12);
    statusArea_ = body.removeFromBottom (18);
    body.removeFromBottom (14);

    auto head = body.removeFromTop (kHeadH);
    logoArea_ = head.removeFromLeft (kHeadH);
    head.removeFromLeft (24);

    wordmarkArea_ = head.removeFromTop (30);
    versionArea_  = head.removeFromTop (16);
    head.removeFromTop (4);
    taglineArea_  = head;

    body.removeFromTop (kRuleGap);
    ruleY_ = body.getY();
    body.removeFromTop (1);
    body.removeFromTop (kRuleGap);

    factTitleArea_ = body.removeFromTop (12);
    body.removeFromTop (8);
    factArea_ = body;
}

void StartupCard::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.58f));

    //  The same shadow the SETTINGS card casts: at this size a short blur reads
    //  as a thick outline, and a page that floats over the synth should look like
    //  it floats.
    {
        const juce::DropShadow shadow (juce::Colours::black.withAlpha (0.30f), 40, { 0, 16 });
        shadow.drawForRectangle (g, card_);
    }

    g.setColour (osui::kCardBg);
    g.fillRoundedRectangle (card_.toFloat(), 6.0f);
    g.setColour (osui::kBorder.withAlpha (0.5f));
    g.drawRoundedRectangle (card_.toFloat().reduced (0.5f), 6.0f, 1.0f);

    if (logo_.isValid())
    {
        //  Two arguments that are easy to get wrong, and both once were:
        //
        //  * `centred` on its own does NOT scale the image - the 1024px tile
        //    would be drawn at 1024px and only its middle would land here.
        //    stretchToFit is what brings it down to the 96px tile.
        //  * the last parameter is `fillAlphaChannelWithCurrentBrush`. `true`
        //    fills the PNG's alpha silhouette with the *current brush* instead of
        //    drawing the picture - which is exactly how a cat became a plain grey
        //    rounded square in the first build of this card.
        g.drawImage (logo_, logoArea_.toFloat(),
                     juce::RectanglePlacement::centred
                         | juce::RectanglePlacement::stretchToFit,
                     false);
    }
    else
    {
        //  A missing resource is a build mistake, not a user state. Leave a mark
        //  that says so instead of a silent hole where the icon belongs.
        g.setColour (osui::kBorder.withAlpha (0.7f));
        g.drawRoundedRectangle (logoArea_.toFloat().reduced (1.0f), 6.0f, 1.0f);
    }

    {
        //  The wordmark is a *word*, not a logo file: one face, one size, and
        //  enough tracking that it reads as a mark rather than as a heading. 16px
        //  is the largest size the interface has (metrics::kFontDisplay) - a card
        //  that invented a 28px title would be the one surface in the app written
        //  in a dial no other surface can reach.
        auto font = osui::valueFont (osui::metrics::kFontDisplay);
        font = font.withExtraKerningFactor (0.16f);
        g.setFont (font);
        g.setColour (osui::kHeadingText);
        g.drawText ("ERRASYNTH", wordmarkArea_, juce::Justification::centredLeft, false);
    }

    g.setFont (osui::labelFont (osui::metrics::kFontCaption));
    g.setColour (osui::kOffText);
    g.drawText (versionLine(), versionArea_, juce::Justification::centredLeft, false);

    g.setFont (osui::labelFont (osui::metrics::kFontEmphasis));
    g.setColour (osui::kBodyText.withAlpha (0.80f));
    g.drawText ("A wavetable synthesiser you can play by hand, by MIDI, or by text.",
                taglineArea_, juce::Justification::centredLeft, false);

    g.setColour (osui::kBorder.withAlpha (0.45f));
    g.fillRect (juce::Rectangle<int> (card_.getX() + kPad, ruleY_,
                                      card_.getWidth() - 2 * kPad, 1));

    {
        auto font = osui::labelFont (osui::metrics::kFontCaption);
        font = font.withExtraKerningFactor (0.16f);
        g.setFont (font);
        g.setColour (osui::kOffText);
        g.drawText ("DID YOU KNOW", factTitleArea_, juce::Justification::centredLeft, false);
    }

    if (fact_.isNotEmpty())
    {
        //  A layout, not drawFittedText: that one shrinks the type until the text
        //  fits its box, so a long fact written by a user would come out at 9px
        //  and the card would look broken rather than full. Here the type keeps
        //  its size and the box clips the tail - see Facts.h on keeping a fact to
        //  about two lines.
        juce::AttributedString as (fact_);
        as.setFont (osui::labelFont (osui::metrics::kFontEmphasis));
        as.setColour (osui::kBodyText.withAlpha (0.88f));
        as.setWordWrap (juce::AttributedString::byWord);

        juce::TextLayout layout;
        layout.createLayout (as, (float) factArea_.getWidth());
        layout.draw (g, factArea_.toFloat());
    }

    {
        juce::String text;
        juce::Colour colour = osui::kOffText;

        switch (update_.state)
        {
            case update::Result::State::checking:
                text = "CHECKING FOR UPDATES...";
                break;

            case update::Result::State::upToDate:
                text = "UP TO DATE";
                break;

            case update::Result::State::newer:
                text = "v" + update_.version + " IS AVAILABLE - CLICK TO OPEN THE RELEASE PAGE";
                colour = osui::kAccentVoice.base;
                break;

            case update::Result::State::failed:
                //  Quiet on purpose: this is a first launch, and a network the
                //  user does not control is not something to shout about on the
                //  welcome page. It is still said, and it can be retried.
                text = "COULD NOT CHECK FOR UPDATES - CLICK TO RETRY";
                colour = osui::kOffText.withMultipliedAlpha (0.85f);
                break;

            case update::Result::State::never:
            default:
                break;
        }

        if (text.isNotEmpty())
        {
            g.setFont (osui::labelFont (osui::metrics::kFontCaption));
            g.setColour (colour);
            g.drawText (text, statusArea_, juce::Justification::centredLeft, false);
        }
    }

    //  The one line on the card that says how to get rid of it. It exists because
    //  a card with no visible way out except a button invites the question "is
    //  this every time?", and the honest answer names the switch.
    g.setFont (osui::labelFont (osui::metrics::kFontTiny));
    g.setColour (osui::kOffText.withMultipliedAlpha (0.75f));
    g.drawText ("shown once per session - switch it off in SETTINGS",
                noteArea_, juce::Justification::centredLeft, false);
}

void StartupCard::mouseDown (const juce::MouseEvent& e)
{
    //  A click on the card is not a dismissal; a click on the mask is. The status
    //  line is inside the card, so it keeps its own meaning.
    if (statusIsLink() && statusArea_.contains (e.getPosition()))
    {
        openReleasePage();
        return;
    }

    if (! card_.contains (e.getPosition()) && onClose != nullptr)
        onClose();
}

void StartupCard::mouseMove (const juce::MouseEvent& e)
{
    const bool link = statusIsLink() && statusArea_.contains (e.getPosition());
    setMouseCursor (link ? juce::MouseCursor::PointingHandCursor
                         : juce::MouseCursor::NormalCursor);
}

void StartupCard::mouseExit (const juce::MouseEvent&)
{
    setMouseCursor (juce::MouseCursor::NormalCursor);
}
}
