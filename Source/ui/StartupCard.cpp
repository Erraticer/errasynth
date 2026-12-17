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

   #if JUCE_WINDOWS
    addAndMakeVisible (agent_);
    agent_.onClick = [this] { if (onAgent) onAgent(); };
   #endif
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
    //  first time they are told about it. See Facts.h - both pools are seeded,
    //  and the language picked here is the one the settings switch chose.
    facts::ensureFile();
    juce::Random rng;
    const auto lang = UiSettings::get().factLanguage();
    zh_ = lang.equalsIgnoreCase ("zh");
    const auto lines = facts::load (lang);
    factIndex_ = facts::pickIndex (lines, rng);
    fact_ = factIndex_ >= 0 ? lines[factIndex_] : juce::String();

    //  The button is the one painted-by-the-LnF string on the card, and the
    //  LnF's face is a Latin subset - a Chinese label on it would be squares
    //  unless the LnF picks the system face (it does, see
    //  ErraSynthLookAndFeel::getTextButtonFont).
    agent_.setButtonText (zh_ ? facts::utf8 ("连接外部 Agent") : juce::String ("EXTERNAL AGENT"));
    continue_.setButtonText (zh_ ? facts::utf8 ("继续") : juce::String ("CONTINUE"));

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
    if (! statusIsLink())
        statusHot_ = false;
    repaint (statusArea_);

    //  Only the status line is a link, and only while it says one; the rest of
    //  the card is a panel and keeps the arrow.
    setMouseCursor (statusIsLink() ? juce::MouseCursor::PointingHandCursor
                                   : juce::MouseCursor::NormalCursor);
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

//  The UI faces are Latin subsets and JUCE's glyph fallback does not reach
//  a typeface built from BinaryData: a line of Chinese drawn with them
//  comes out as squares (measured on the settings switch, 2026-12-06).
//  When a fact carries CJK, ask the OS for its face instead - the text is
//  content, and a system face there is what the browser fallback would do.
static bool needsCjkFace (const juce::String& s)
{
    for (const auto c : s)
        if ((juce::uint32) c >= 0x2E80)   // the CJK blocks start here
            return true;
    return false;
}

/** The face for one painted string: the embedded Latin subset when the text
    is Latin, the OS CJK face when it is not. Every drawText on the card goes
    through here, because a card that localized its *words* but not its *face*
    would trade mixed languages for mixed tofu.
*/
static juce::Font faceFor (const juce::String& s, float height, bool bold)
{
    if (needsCjkFace (s))
        return juce::Font (juce::FontOptions ("Microsoft YaHei", height,
                                              bold ? juce::Font::bold : juce::Font::plain));
    return bold ? osui::valueFont (height) : osui::labelFont (height);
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
   #if JUCE_WINDOWS
    agent_.setVisible ((bool) onAgent);
    if (onAgent)
    {
        agent_.setBounds (bottom.removeFromRight (148));
        bottom.removeFromRight (12);
    }
   #endif
    noteArea_ = bottom;

    body.removeFromBottom (12);
    statusArea_ = body.removeFromBottom (18);
    body.removeFromBottom (14);

    auto head = body.removeFromTop (kHeadH);
    logoArea_ = head.removeFromLeft (kHeadH);
    head.removeFromLeft (24);

    //  Wordmark + version as one block, centred against the logo: the tagline
    //  is gone (erra, 2026-12-08), and a 50px block hung off the top of a 96px
    //  tile would read as a hole rather than as spacing.
    constexpr int kWordmarkH = 30, kVersionH = 16, kBlockGap = 4;
    head.removeFromTop ((kHeadH - (kWordmarkH + kBlockGap + kVersionH)) / 2);
    wordmarkArea_ = head.removeFromTop (kWordmarkH);
    head.removeFromTop (kBlockGap);
    versionArea_  = head.removeFromTop (kVersionH);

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

    //  The build identity is the one fact here a reader may need to quote back
    //  in a bug report, so it gets the title step rather than the caption one.
    g.setFont (osui::labelFont (osui::metrics::kFontTitle));
    g.setColour (osui::kBodyText.withAlpha (0.78f));
    g.drawText (versionLine(), versionArea_, juce::Justification::centredLeft, false);

    g.setColour (osui::kBorder.withAlpha (0.45f));
    g.fillRect (juce::Rectangle<int> (card_.getX() + kPad, ruleY_,
                                      card_.getWidth() - 2 * kPad, 1));

    {
        const juce::String title = zh_ ? facts::utf8 ("冷知识") : juce::String ("DID YOU KNOW");
        auto font = faceFor (title, osui::metrics::kFontCaption, false);
        font = font.withExtraKerningFactor (0.16f);
        g.setFont (font);
        g.setColour (osui::kOffText);
        g.drawText (title, factTitleArea_, juce::Justification::centredLeft, false);
    }

    if (fact_.isNotEmpty())
    {
        //  A layout, not drawFittedText: that one shrinks the type until the text
        //  fits its box, so a long fact written by a user would come out at 9px
        //  and the card would look broken rather than full. Here the type keeps
        //  its size and the box clips the tail - see Facts.h on keeping a fact to
        //  about two lines.
        juce::AttributedString as (fact_);
        as.setFont (needsCjkFace (fact_)
                        ? juce::Font (juce::FontOptions ("Microsoft YaHei",
                                                        (float) osui::metrics::kFontEmphasis,
                                                        juce::Font::plain))
                        : osui::labelFont (osui::metrics::kFontEmphasis));
        as.setColour (osui::kBodyText.withAlpha (0.88f));
        as.setWordWrap (juce::AttributedString::byWord);

        juce::TextLayout layout;
        layout.createLayout (as, (float) factArea_.getWidth());
        layout.draw (g, factArea_.toFloat());
    }

    {
        juce::String text;
        juce::Colour colour = osui::kBodyText;
        juce::Colour dot = osui::kOffText;
        bool bold = false;

        switch (update_.state)
        {
            case update::Result::State::checking:
                text = zh_ ? facts::utf8 ("正在检查更新...")
                           : juce::String ("CHECKING FOR UPDATES...");
                colour = osui::kOffText;
                break;

            case update::Result::State::upToDate:
                //  Up to date is the ordinary case, so its dot is ordinary ink -
                //  accenting it would make "nothing to do" look like news.
                text = zh_ ? facts::utf8 ("已是最新版本")
                           : juce::String ("UP TO DATE");
                dot = osui::kBodyText;
                break;

            case update::Result::State::newer:
                text = zh_ ? "v" + update_.version + facts::utf8 (" 有新版本 - 点击打开发布页")
                           : "v" + update_.version + " IS AVAILABLE - CLICK TO OPEN THE RELEASE PAGE";
                colour = osui::kAccentVoice.base;
                dot = osui::kAccentVoice.base;
                bold = true;
                break;

            case update::Result::State::failed:
                //  Quiet on purpose: this is a first launch, and a network the
                //  user does not control is not something to shout about on the
                //  welcome page. It is still said, and it can be retried - the
                //  amber dot says "speak to me" without shouting the words.
                text = zh_ ? facts::utf8 ("无法检查更新 - 点击重试")
                           : juce::String ("COULD NOT CHECK FOR UPDATES - CLICK TO RETRY");
                colour = osui::kBodyText.withAlpha (0.85f);
                dot = osui::kWarning;
                break;

            case update::Result::State::never:
            default:
                break;
        }

        if (text.isNotEmpty())
        {
            //  A link has to look like one under the pointer: the hand alone
            //  was the only change, which reads as "maybe clickable". A wash of
            //  the line's own ink behind it is the same step every control on
            //  the card takes for hover.
            if (statusIsLink() && statusHot_)
            {
                g.setColour (colour.withAlpha (0.10f));
                g.fillRoundedRectangle (statusArea_.toFloat().reduced (0.0f, 1.0f), 4.0f);
            }

            //  A status dot and a full title-step line, rather than the caption
            //  grey it used to be: this row is the card's *answer*, and an answer
            //  written smaller than the question is one the eye skips.
            const float d = 7.0f;
            const auto dotBox = statusArea_.toFloat().withWidth (d)
                                    .withSizeKeepingCentre (d, d);
            g.setColour (dot);
            g.fillEllipse (dotBox);

            auto textArea = statusArea_.withTrimmedLeft ((int) d + 11);
            g.setFont (faceFor (text, osui::metrics::kFontTitle, bold));
            g.setColour (colour);
            g.drawText (text, textArea, juce::Justification::centredLeft, false);
        }
    }

    //  The one line on the card that says how to get rid of it. It exists because
    //  a card with no visible way out except a button invites the question "is
    //  this every time?", and the honest answer names the switch.
    //
    //  It is written in the *other* language of the card (erra, 2026-12-07): a
    //  Chinese card reads an English hint and an English card a Chinese one,
    //  so the line doubles as the visible reminder that the language - and
    //  everything on this card - has a switch in SETTINGS at all.
    const juce::String note = zh_
        ? juce::String ("shown once per session - switch it off in SETTINGS")
        : facts::utf8 ("每次启动只显示一次 - 可在 SETTINGS 里关闭");
    g.setFont (faceFor (note, osui::metrics::kFontTiny, false));
    g.setColour (osui::kOffText.withMultipliedAlpha (0.75f));
    g.drawText (note, noteArea_, juce::Justification::centredLeft, false);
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
    if (link != statusHot_)
    {
        statusHot_ = link;
        repaint (statusArea_);
    }
    setMouseCursor (link ? juce::MouseCursor::PointingHandCursor
                         : juce::MouseCursor::NormalCursor);
}

void StartupCard::mouseExit (const juce::MouseEvent&)
{
    if (statusHot_)
    {
        statusHot_ = false;
        repaint (statusArea_);
    }
    setMouseCursor (juce::MouseCursor::NormalCursor);
}
}
