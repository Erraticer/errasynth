#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Menu.h"                  // osui::menu: one way to open a popup

// The log's tool cards animate their own height. JUCE 8's animation code runs
// off the vblank of the display the component is on, which is the whole reason
// to use it rather than a timer: the reveal lands on a frame boundary instead of
// wherever 1/15s happens to fall.
#include <juce_animation/juce_animation.h>

#include "../ControlServer.h"
#if JUCE_WINDOWS
#include "AgentPanel.h"
#elif JUCE_MAC || JUCE_LINUX
#include "PosixAgentPanel.h"
#endif
#include "../FxBridge.h"
#include "../ErraTrace.h"           // which teardown step froze the host
#include "../ai/AIProvider.h"   // which dialect the configured endpoint speaks
#include "../ai/AiSession.h"    // the conversation and undo stack, which outlive this page
#include "../ai/AgentKnowledge.h"   // the persona and the loadable documents
#include "ErraSynthTheme.h"
#include "ModDrag.h"          // moddrag::trace, so a test can find the gate's buttons
#include "NeuStyle.h"         // the transcript groove and the floating hint
#include "UiSettings.h"
#include "ProviderFields.h"
#include "WaveCompareSession.h"
#include "PatchReviewBar.h"

#include <array>
#include <atomic>
#include <cmath>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace osui
{

// The AI page: a chat that can drive the synth.
//
// The model never touches the engine directly. Every tool call it makes is
// translated into the same flat JSON line an external TCP client would send,
// and handed to ControlServer::dispatchLocal - so the range clamping, the
// audible guards and the 785-name parameter table all apply to the model
// exactly as they apply to the scripts. Writes are automatic (that was the
// user's choice). The chat shows the answer by default; the tool steps
// behind it are one "process" toggle away, so the how is available without
// crowding out the what.

// ---- the page's three inks --------------------------------------------------
//
//  The transcript used to rank its text by diluting one ink: ten steps of
//  kBodyText between 0.25 and 0.92. That is not a hierarchy, because kBodyText
//  is already the lightest rank that clears 4.5:1 on the log's own field
//  (#d9dfea, 5.52) - every step down is a step out of legibility rather than a
//  rank down. Measured on a card's white: 0.62 is 2.84:1, 0.48 is 2.16, 0.30 is
//  1.57. So the pale levels were not quieter than the loud one, they were
//  unreadable - and the ranks they were meant to express came out *inverted*:
//  a tool's result at 0.48 sat under its own "result" label at 0.80, and a
//  card's headline at 0.80 under its cost at 0.34's neighbour 0.92.
//
//  Three inks at full strength, then, and rank below that is carried by type -
//  size, face, case, position - which is what the ranks actually differ in. A
//  tool's cost is a number at the end of a line; it never needed to be pale to
//  sit behind the tool's name.
//
//      inkPrimary  headingText   8.05 on the log's field, 9.75 on a card
//      inkBody     bodyText      5.52 / 6.69
//      inkMuted    offText       4.22 / 5.11
//
//  The same three ranks ControlCells uses (label bodyText, value headingText,
//  unit bodyText), so a card's headline and a chip's number are one decision.
//
//  inkMuted is a real floor, not a "quiet" colour: it clears 4.5 on a card and
//  on the log's own field, and it is never put on a deeper plate than kFieldBg -
//  a surface darker than that takes inkBody. The one place alpha still says
//  something honest is a *disabled* control, which the contrast rules exempt.
//  The return type is the slot handle rather than a resolved Colour on purpose:
//  `ostheme::skinColour` records *which* slot a widget took, so the skin
//  designer can put a new value back into a live window. A juce::Colour here
//  would have looked identical and silently dropped that record.
inline ostheme::ThemeColour inkPrimary() { return kHeadingText; }   // a block's own name
inline ostheme::ThemeColour inkBody()    { return kBodyText;    }   // what it says
inline ostheme::ThemeColour inkMuted()   { return kOffText;     }   // what it cost, what it is called

// ---- the frosted backdrop ---------------------------------------------------
//
// The message area is not a flat fill any more, and the reason is not decoration.
// A blur of a uniform field is the same uniform field: a glass panel over a plain
// background is a tinted rectangle with a border, whatever you blur it with. So
// the backdrop carries a texture, and the texture is the thing the glass erases.
//
// Grain rather than only a grid, because blur attenuates in proportion to feature
// size. A 1px line at 5% alpha comes out of a radius-3 blur as a 7px band under
// 1% - invisible. Fine grain keeps its contrast: it goes from "textured" to
// "smooth", which is what frosted glass looks like next to whatever it covers.
//
// Three facts set the shape of this, all from the JUCE community rather than
// assumed:
//
//  * JUCE's own ImageConvolutionKernel::createGaussianBlur is a CPU convolution.
//    The forum measurement is ~1.3 FPS at radius 25 on a full-window image; the
//    stack blurs people reach for instead are ~100x, and HISE's author still
//    dropped them - "for anything bigger than 100x100px it is completely
//    unusable". So the blurred thing here is one panel, not a window.
//  * melatonin_blur is the usual recommendation and it is good code, but it is a
//    JUCE module: adding it means adding JUCE_MODULE_AVAILABLE_melatonin_blur=1
//    to erra_add_engine_library(), which recompiles the whole vital engine to buy
//    an effect used on ~350x100 pixels. Its CachedBlur also blurs 1:1, i.e. at
//    exactly the size we do not need.
//  * The panel is drawn *under text*, so precision is worthless and the image can
//    be built once. A blur that recomputes while the user watches is precisely
//    what the forum threads warn about.
namespace frosted
{
    //  ★ 2026-10-15: the transcript stopped being graph paper.
    //
    //  The grid and the grain are still computed exactly as the note below
    //  describes; the switch is what is off. What changed is what the log is
    //  made of - once every message got a surface of its own (kCardBg), the
    //  row of cards became the thing the eye reads the transcript by, and a
    //  13px graticule under them stopped carrying information: it only made a
    //  chat look like an oscilloscope screen, which is the one thing a chat
    //  must not look like.
    //
    //  The panel's "crisp outside, soft inside" cue went with it and is not
    //  missed: a card's detail block now reads against the card's own flat
    //  white, which is a cleaner edge than a blurred line ever was.
    //
    //  Left as a switch rather than deleted because the arithmetic below is
    //  still the reason the numbers are the numbers, and a skin that wants the
    //  texture back should not have to rediscover it.
    constexpr bool  kTexture    = false;

    constexpr int   kPitch      = 13;      // the grid, in canvas pixels
    constexpr float kGridAlpha  = 0.050f;
    constexpr int   kTile       = 64;      // the grain tile
    constexpr float kGrainAlpha = 0.050f;

    // Every fourth line is wider and a little brighter, the way ruled paper and
    // every scope graticule is drawn. It is not decoration: the panel blurs a
    // copy of this backdrop, and a 1px line every 13px cannot survive any blur
    // worth the name. Simulated through the same four-pass box blur, that grid
    // keeps 18% of its 11 levels at radius 1 and nothing at all from radius 2 up
    // - so on a fine grid the panel measured 1.0 of contrast against the log's
    // 11.3 and read as a plain inset rectangle, however correct the blur was.
    // The coarse lines keep ~4 levels at radius 2, which is what makes "crisp
    // outside, soft inside" legible.
    constexpr int   kMajor      = kPitch * 4;
    constexpr int   kMajorW     = 3;
    constexpr float kMajorAlpha = 0.060f;

    inline juce::Colour base() { return osui::kFieldBg; }

    // Built once, from a fixed seed. A backdrop whose speckle was regenerated
    // every time a message arrived would crawl, and a crawling background under
    // a log is the one thing worse than a flat one.
    inline const juce::Image& grain()
    {
        static const juce::Image tile = []
        {
            juce::Image img (juce::Image::ARGB, kTile, kTile, true);
            juce::Graphics g (img);
            juce::Random rng (0x45525241);          // "ERRA"

            for (int y = 0; y < kTile; ++y)
                for (int x = 0; x < kTile; ++x)
                {
                    const auto n = rng.nextFloat();
                    if (n < 0.62f)
                        continue;                       // most pixels are bare

                    g.setColour (juce::Colours::white.withAlpha (kGrainAlpha * (n - 0.62f) / 0.38f));
                    g.fillRect (x, y, 1, 1);
                }

            return img;
        }();

        return tile;
    }

    // The backdrop as it appears at canvas position (originX, originY) - both
    // patterns are anchored to the canvas and not to this rectangle, so the same
    // function paints the log and the small image a panel samples and the two
    // cannot drift apart into "the glass is the wrong shade".
    inline void paint (juce::Graphics& g, int w, int h, int originX, int originY)
    {
        g.fillAll (base());

        if (! kTexture)
            return;

        g.setColour (juce::Colours::white.withAlpha (kGridAlpha));
        for (int x = -(((originX % kPitch) + kPitch) % kPitch); x < w; x += kPitch)
            g.fillRect (x, 0, 1, h);
        for (int y = -(((originY % kPitch) + kPitch) % kPitch); y < h; y += kPitch)
            g.fillRect (0, y, w, 1);

        g.setColour (juce::Colours::white.withAlpha (kMajorAlpha));
        for (int x = -(((originX % kMajor) + kMajor) % kMajor); x < w; x += kMajor)
            g.fillRect (x, 0, kMajorW, h);
        for (int y = -(((originY % kMajor) + kMajor) % kMajor); y < h; y += kMajor)
            g.fillRect (0, y, w, kMajorW);

        const auto& tile = grain();
        for (int y = -(((originY % kTile) + kTile) % kTile); y < h; y += kTile)
            for (int x = -(((originX % kTile) + kTile) % kTile); x < w; x += kTile)
                g.drawImageAt (tile, x, y);
    }

    // A running-sum box blur: the cost is O(pixels) and not O(pixels x radius),
    // because moving the window by one pixel is two additions rather than a
    // fresh sum. Applied twice per axis - two box passes approximate a Gaussian
    // closely enough that a third is invisible here, and this is the expensive
    // half of the feature.
    //
    // The image is opaque, so the three channels can be summed on their own.
    // Blurring straight-alpha pixels channel by channel would fringe, and there
    // are no alpha edges in a backdrop to fringe.
    inline void blur (juce::Image& img, int radius)
    {
        if (radius < 1)
            return;

        const int w = img.getWidth(), h = img.getHeight();
        if (w < 2 || h < 2)
            return;

        juce::Image::BitmapData bd (img, juce::Image::BitmapData::readWrite);
        const int div = 2 * radius + 1;
        std::vector<juce::Colour> line ((size_t) juce::jmax (w, h));

        auto passAxis = [&] (bool horizontal)
        {
            const int n = horizontal ? w : h;
            const int outer = horizontal ? h : w;

            for (int o = 0; o < outer; ++o)
            {
                for (int i = 0; i < n; ++i)
                    line[(size_t) i] = horizontal ? bd.getPixelColour (i, o)
                                                  : bd.getPixelColour (o, i);

                int r = 0, g = 0, b = 0;
                for (int i = -radius; i <= radius; ++i)
                {
                    const auto c = line[(size_t) juce::jlimit (0, n - 1, i)];
                    r += c.getRed(); g += c.getGreen(); b += c.getBlue();
                }

                for (int i = 0; i < n; ++i)
                {
                    const juce::Colour out ((juce::uint8) (r / div),
                                            (juce::uint8) (g / div),
                                            (juce::uint8) (b / div));
                    if (horizontal) bd.setPixelColour (i, o, out);
                    else            bd.setPixelColour (o, i, out);

                    const auto drop = line[(size_t) juce::jlimit (0, n - 1, i - radius)];
                    const auto take = line[(size_t) juce::jlimit (0, n - 1, i + radius + 1)];
                    r += take.getRed()   - drop.getRed();
                    g += take.getGreen() - drop.getGreen();
                    b += take.getBlue()  - drop.getBlue();
                }
            }
        };

        passAxis (true);
        passAxis (false);
        passAxis (true);
        passAxis (false);
    }
}

// ---- the chat log ---------------------------------------------------------
//  A chat, not a console dump. Each line is a typed row - what you asked, the
//  answer, the tool steps in between, notes and errors - and the type decides
//  colour and size, which is the whole visual hierarchy. Rows wrap at the
//  width the log has (a TextLayout per row, rebuilt only when the width
//  changes), so a long answer reads as a paragraph instead of one clipped
//  line. Step rows are stored even while hidden: flipping the toggle relayouts
//  rather than losing history.
//
//  A tool call is the one row that is more than a line of text, because it is
//  the only event in the log with a beginning, an end, a duration and something
//  of its own to show. So it gets a card: a caret, a state dot, the name and
//  what it cost on one line, and, when opened, the arguments the model sent and
//  what came back, on a frosted panel. The model's sentences are the answer; the
//  card is the receipt.
// One switch for every animation on this page.
//
// A test that wants the settled state and a machine that cannot spare the frame
// want the same thing, so there is one answer rather than a flag per effect.
// Read once: the environment does not change under a running process, and a
// std::getenv reached from a paint would be a lock taken in a paint.
inline bool animationsOff()
{
    static const bool off = std::getenv ("ERRA_SYNTH_NO_ANIM") != nullptr;
    return off;
}

// The one control that lives over the transcript rather than in it: a small
// disc in the log's bottom corner, shown while the reader has scrolled away
// from the newest line, that jumps back. It is the same deal every mainstream
// chat makes - new text never yanks the view, and the way back to it is one
// click in the corner - and without it, a forced stick-to-bottom is the only
// alternative, which during a streaming answer means the history cannot be
// read at all.
//
// A Button painted like FoldCaret, for the same reason: the look-and-feel's
// rounded rectangle is heavier than a 28px disc wants to be.
class JumpPill : public juce::Button
{
public:
    JumpPill() : juce::Button ("jump to latest")
    {
        setTooltip ("Jump back to the latest reply");
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)

        auto r = getLocalBounds().toFloat().reduced (1.0f);

        // The disc the transcript already uses for a surface, so the pill reads
        // as a thing sitting on the log rather than an OS control over it.
        //
        // raisedDisc, not raised. raised resolves its own corner and caps it at
        // 30% of the short side so a skin's radius cannot turn a short control
        // into a capsule - correct for a box, and on a 28px pill it is exactly
        // the difference between a disc and a rounded square. Measured on the
        // installed build: raised drew a squircle. This shape is meant to be
        // round, and the primitive for that already exists.
        const juce::Colour fill = kCardBg.withAlpha (down ? 0.95f : (highlighted ? 0.85f : 0.7f));
        neu::raisedDisc (g, r, fill, highlighted ? 0.7f : 0.45f);

        if (! neu::on())
        {
            g.setColour (kBorder.withAlpha (highlighted ? 0.6f : 0.4f));
            g.drawEllipse (r.reduced (0.5f), 1.0f);
        }

        const float cx = r.getCentreX();
        const float cy = r.getCentreY();
        juce::Path arrow;
        arrow.addTriangle (cx - 4.0f, cy - 1.5f, cx + 4.0f, cy - 1.5f, cx, cy + 3.0f);
        g.setColour (highlighted ? inkBody() : inkMuted());
        g.fillPath (arrow);
    }

    // The disc is the whole control, so the hit area must not be smaller than
    // what is drawn.
    bool hitTest (int, int) override { return true; }
};

// This JUCE's Viewport takes no listeners: visibleAreaChanged is a virtual for
// subclasses only, so the reader's scrolling reaches the log through a viewport
// that belongs to it. One member, forwarding - anything richer would be a
// second copy of what the override already says.
struct LogViewport : public juce::Viewport
{
    std::function<void (const juce::Rectangle<int>&)> onVisibleArea;

    void visibleAreaChanged (const juce::Rectangle<int>& area) override
    {
        if (onVisibleArea)
            onVisibleArea (area);
    }
};

class AiLog : public juce::Component,
              private juce::Timer
{
public:
    enum class Kind { you, ai, step, note, error };

    AiLog()
    {
        viewport_.setViewedComponent (&canvas_, false);
        viewport_.setScrollBarsShown (true, false);
        viewport_.setScrollBarThickness (10);
        addAndMakeVisible (viewport_);

        // Every scroll the reader makes passes through here, which is what
        // decides whether new text may move the view (see visibleAreaChanged).
        viewport_.onVisibleArea = [this] (const juce::Rectangle<int>& area)
        { visibleAreaChanged (area); };

        // Added after the viewport so it draws over it. Hidden to start: the
        // pill is an answer to a state the log is not in yet.
        addChildComponent (jump_);
        jump_.onClick = [this]
        {
            stickToBottom();
        };

        // The welcome block is the canvas's, so its chips reach the page through
        // here rather than through a pointer back up to it.
        canvas_.onSuggest = [this] (const juce::String& s)
        {
            if (onSuggest != nullptr)
                onSuggest (s);
        };
    }

    // A click on one of the welcome chips. It fills the message in rather than
    // sending it: half the value of a suggestion is being able to change it
    // before it costs a request.
    std::function<void (const juce::String&)> onSuggest;

    void clear()
    {
        // A row owns its animator, so dropping the rows drops the animations.
        // Nothing is unregistered here on purpose: the updater holds only weak
        // references, so a row that dies mid-animation takes its entry with it
        // (see ~Row for why that matters).
        rows_.clear();
        syncBreath();
        layout();
    }

    // The page's queue hands these over on the message thread only (the
    // timer drains its own deque), so no locking lives in here.
    void append (Kind kind, const juce::String& text)
    {
        auto row = std::make_unique<Row>();
        row->kind = kind;
        row->text = text;
        addRow (std::move (row));
    }

    // Appends to the row already on screen instead of starting a new one.
    //
    // This is what a streaming answer needs: it arrives a few words at a time,
    // and a row per fragment would read as a column of single words. A row is
    // re-measured only when its width changes, and a row being extended keeps
    // the width it was given - so the layout has to be told, or the new text
    // would be laid out against nothing and never appear.
    void extendLast (const juce::String& more)
    {
        if (rows_.empty() || rows_.back()->kind != Kind::ai)
        {
            append (Kind::ai, more);
            return;
        }

        // Read before layout(): the growth inside is exactly the event that
        // erases the answer, and a stream that keeps re-reading it would keep
        // yanking a reader who left the bottom mid-answer.
        const bool stick = atBottom_;
        rows_.back()->text += more;
        rows_.back()->thinkingRunning = false;   // the answer started; the thought is over
        rows_.back()->builtAtWidth = -1.0f;
        layout();
        if (stick)
            stickToBottom();
    }

    // ---- the thinking, as it arrives ---------------------------------------
    //
    // It goes into the same bubble the answer will use, so the first fragment
    // creates that bubble and every later one extends it. One bubble per turn is
    // the whole point: a thought and its answer are one exchange, and two rows
    // would read as two things the model said.
    //
    // The row is not created until there is something to put in it: most turns
    // through a tool call think for zero to eighteen tokens, and a bubble that
    // says "thought 0 chars" would be a receipt for nothing.
    void appendThinking (const juce::String& more)
    {
        if (more.isEmpty())
            return;

        if (rows_.empty() || rows_.back()->kind != Kind::ai)
        {
            auto row = std::make_unique<Row>();
            row->kind = Kind::ai;
            row->thinkingRunning = true;
            addRow (std::move (row));
        }

        const bool stick = atBottom_;
        rows_.back()->thinkingRunning = true;
        rows_.back()->thinking += more;
        rows_.back()->builtAtWidth = -1.0f;
        layout();
        if (stick)
            stickToBottom();
    }

    // The round is over. Nothing else has to happen except the header changing
    // its verb, but the row has to be re-measured for it.
    void finishThinking()
    {
        settleThinking();
        layout();
    }

    // The same thought, back from the saved conversation instead of off a
    // socket. Already settled - nobody is writing it - and carrying the length
    // it had before the store cut it, so the header keeps telling the truth.
    //
    // It creates the bubble when there is none to put it in: a round the user
    // stopped while the model was still thinking has no prose and no calls, and
    // dropping the thought there would lose exactly the turn somebody would
    // come back to read.
    void attachThinking (const juce::String& text, int chars = 0)
    {
        if (text.isEmpty())
            return;

        if (rows_.empty() || rows_.back()->kind != Kind::ai)
        {
            auto row = std::make_unique<Row>();
            row->kind = Kind::ai;
            addRow (std::move (row));
        }

        rows_.back()->thinking = text;
        rows_.back()->thinkingChars = chars;
        rows_.back()->thinkingRunning = false;
        rows_.back()->builtAtWidth = -1.0f;
        layout();
    }

    // ---- tool cards ---------------------------------------------------------
    //
    // One tool call is two calls here and one row on screen: the second edits
    // what the first created rather than adding a line under it, because a call
    // and its outcome are one event, and two rows would say "the model asked"
    // twice with an arrow in the middle.
    //
    // Why two at all: time. Most tools answer in well under a millisecond, so
    // their card is created and completed inside a single drain of the page's
    // queue and is only ever painted in its finished state - the running state
    // costs nothing to have. The ones that take seconds (sound generation, a
    // spectrum analysis, a preset scan) are what it is for: the card is on
    // screen while the work is happening, with the arguments the model sent
    // already visible, instead of the page going quiet and then printing a
    // result with no account of where it came from.
    void beginTool (const juce::String& name, const juce::String& args)
    {
        auto row = std::make_unique<Row>();
        row->kind = Kind::step;
        row->toolName = name;
        row->toolArgs = args;
        row->running = true;
        row->expanded = true;
        row->expandT = 1.0f;          // a card born open has nothing to reveal
        row->text = name;             // what a plain step line would have said

        // One open card at a time. The panel is ~440px tall and the newest card
        // is the one being watched; cards left open behind it would push it off
        // the bottom, which would make watching the run impossible.
        if (! keepCardsOpen())
            for (auto& r : rows_)
                if (r->isCard() && ! r->running)
                    r->animateTo (false);

        addRow (std::move (row));
    }

    void finishTool (const juce::String& name, const juce::String& brief, int millis,
                     bool failed, const juce::String& result)
    {
        Row* card = (! rows_.empty() && rows_.back()->isCard() && rows_.back()->running)
                        ? rows_.back().get() : nullptr;

        if (card == nullptr)
        {
            // Nothing open to close: the page was cleared mid-call, or the call
            // outlived the turn that started it. The work did happen, so it
            // gets a card of its own rather than a silence.
            auto row = std::make_unique<Row>();
            row->kind = Kind::step;
            row->toolName = name.isNotEmpty() ? name : juce::String ("tool");
            addRow (std::move (row));
            card = rows_.back().get();
        }

        card->running = false;
        card->failed = failed;
        card->toolBrief = brief;
        card->toolResult = result;
        card->millis = millis;

        // Open if it was on screen long enough to be read, or if it failed: a
        // card that flicked open and shut around a 2ms clamp would be movement
        // without information, while a failure is the one thing worth showing
        // without being asked.
        //
        // The card animates open rather than appearing open, and that is the
        // only place the 150ms is ever seen: beginTool sets a fresh card's
        // progress straight to 1, because a card that is born running is already
        // showing everything it has and has no earlier state to come from.
        card->animateTo (keepCardsOpen() || failed || millis >= kStayOpenMs);

        const bool stick = atBottom_;
        layout();
        if (stick)
            stickToBottom();
        syncBreath();
        card->repaint();              // same bounds, different text
    }

    void setShowSteps (bool on)
    {
        if (showSteps_ == on)
            return;
        showSteps_ = on;
        const bool stick = atBottom_;
        layout();
        if (stick)
            stickToBottom();
    }

    void paint (juce::Graphics& g) override
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
        // The transcript is the page's largest surface, and under neu it is the
        // one big thing that is cut into the page rather than standing on it -
        // the same reading as every plot in the editor, for the same reason:
        // what is inside is something you read down into.
        if (neu::on())
        {
            neu::inset (g, getLocalBounds().toFloat().reduced (0.5f), 5.0f, frosted::base(), 0.55f);
            return;
        }

        g.fillAll (frosted::base());
    }

    void resized() override
    {
        // The viewport is a plain child, not auto-sized: without this it stays
        // at 0x0 for its whole life and every width the rows wrap at collapses
        // to the 80px floor, which is another way of saying nothing shows.
        viewport_.setBounds (getLocalBounds());

        // Over the viewport's own corner, clear of the scrollbar it keeps
        // hidden while the pill is the only thing down there.
        jump_.setBounds (getWidth() - 40, getHeight() - 40, 28, 28);
        layout();
    }

private:
    // A card's left gutter, and the two marks that live in it. The caret is
    // drawn rather than typed for the same reason FoldCaret is: the theme has
    // one font, and this is a glyph with states rather than a character. The
    // shape says open or closed; the colour says how it went.
    static constexpr int kCardIndent = 30;
    static constexpr int kCaretW = 11;
    static constexpr int kDotD = 5;

    // ---- a message's own surface -------------------------------------------
    //
    // Until now a row was text: the four kinds differed by colour and size, and
    // the whole transcript read as one column of paragraphs on a graticule. What
    // a chat needs and this did not have is *containers* - the thing that says
    // "this is one utterance" before you have read a word of it.
    //
    // So a message now has a fill and a shape of its own, and the padding is
    // what makes that shape read: text that runs to the edge of its card is text
    // with a rectangle drawn behind it.
    //
    // The two numbers are not the same because the box is not: text needs more
    // room at the sides than above and below before it looks over-padded, and a
    // 11px side inset is about 1.2 characters at the display size.
    static constexpr int   kBubblePadX   = 11;
    static constexpr int   kBubblePadY   = 7;
    static constexpr float kBubbleCorner = 10.0f;

    // A message's width is its own text's, not the column's - see bubbleWidth().
    // The cap is what stops a long answer from becoming a full-bleed band that
    // is indistinguishable from the page, and it is measured against the column
    // rather than being a pixel count so it holds at any window width.
    static constexpr float kBubbleMaxFrac = 0.86f;

    // How far apart two messages sit. It was 4 for everything, which is right
    // for a console listing and wrong for a conversation: at 4 a card's own
    // padding and the gap between cards are the same size, so nothing groups.
    static constexpr int kBubbleGap = 9;

    // The frosted panel. kGlassBleed is the ring the blur is allowed to read
    // past the panel's edge, so it has to be at least the radius or the border
    // sees clamped pixels - which is the artefact the margin exists to avoid.
    // They are separate numbers because the radius wants to be small: radius 2
    // keeps the coarse grid lines at ~4 levels, radius 4 keeps nothing of them.
    static constexpr int kGlassBleed = 4;
    static constexpr int kGlassBlur = 2;
    static constexpr float kGlassCorner = 5.0f;

    // A card that finished inside this was never seen running: both of its
    // queue lines drain in the same 1/15s tick, so the first state it is ever
    // painted in is "done". Opening it would be a card that appeared already
    // open, pushing the answer it belongs to off the bottom of a panel that is
    // only ~440px tall, to show arguments nobody waited for.
    static constexpr int kStayOpenMs = 400;

    // How long the drawer takes. Short on purpose: the plugin shares a frame
    // budget with the host, the JUCE forum's warning about plugins with a
    // permanent animation is real, and an open/close is the only movement in
    // here that is worth any of it.
    static constexpr double kExpandMs = 150.0;

    // How long a message takes to arrive, and how far it travels on the way.
    // Shorter than the drawer on purpose: a card opening is the user asking for
    // something and waiting for it, while a reply has usually been read before
    // an animation of the same length would have finished.
    static constexpr double kAppearMs = 120.0;
    static constexpr float  kAppearRise = 8.0f;

    // The running mark's breath. Driven off the clock rather than by an
    // animator - one timer for the log while a tool is in flight, the same shape
    // ThinkingDots already uses below, instead of one vblank callback per card.
    static constexpr int kPulseHz = 24;

    // A reveal is a state a test cannot reliably click its way into. This build's
    // window in the capture environment takes neither a posted WM_LBUTTONDOWN nor
    // a real cursor click - measured against the previously installed exe too, so
    // it is the environment rather than anything in here - and even where it did,
    // the drawer runs for 150ms and a shot lands wherever it lands. So
    // ERRA_SYNTH_AI_KEEPOPEN holds every finished card open, and
    // ERRA_SYNTH_AI_EXPAND_MS stretches the animation until a burst can catch it
    // in flight. Display only, the contract ERRA_SYNTH_TAB and ERRA_SYNTH_AI_SEND
    // already keep: a state you cannot reliably reach by hand is a state you
    // should be able to ask for.
    static bool keepCardsOpen()
    {
        static const bool keep = std::getenv ("ERRA_SYNTH_AI_KEEPOPEN") != nullptr;
        return keep;
    }

    static double expandMs()
    {
        static const double ms = []
        {
            if (const char* s = std::getenv ("ERRA_SYNTH_AI_EXPAND_MS"))
                return juce::jmax (1.0, juce::String (s).getDoubleValue());
            return kExpandMs;
        }();
        return ms;
    }

    static double appearMs()
    {
        static const double ms = []
        {
            if (const char* s = std::getenv ("ERRA_SYNTH_AI_APPEAR_MS"))
                return juce::jmax (1.0, juce::String (s).getDoubleValue());
            return kAppearMs;
        }();
        return ms;
    }

    // Declared here, ahead of Row, because Row's own methods call them and a
    // nested class referring to members of its enclosing class that are declared
    // later is a corner of the language MSVC has been known to disagree about.
    //
    // Every animator goes through one updater and unregisters itself when it
    // finishes. The JUCE demo does that removal by hand and it matters: an
    // updater keeps a finished animator in its queue and calls update() on it
    // every vblank for as long as it is registered - i.e. once per card the user
    // has ever opened.
    void runAnimation (std::optional<juce::Animator>& slot, juce::ValueAnimatorBuilder builder)
    {
        forgetAnimations (slot);

        slot = builder.build();
        slot->start();

        // The completion callback takes a strong reference on purpose: the
        // updater stores only a weak one, so without it the animator could be
        // collected while the updater is still iterating. ~Row takes the
        // registration back before it dies, which is what breaks the cycle.
        updater_.addAnimator (*slot, [this, anim = *slot] { updater_.removeAnimator (anim); });
    }

    void forgetAnimations (std::optional<juce::Animator>& slot)
    {
        if (slot.has_value())
        {
            updater_.removeAnimator (*slot);
            slot.reset();
        }
    }

    struct Row : public juce::Component
    {
        Kind kind = Kind::ai;
        juce::String text;
        juce::TextLayout layout;
        float builtAtWidth = -1.0f;

        // The width the text actually came out at, as opposed to the width it
        // was allowed. A TextLayout is built against a maximum, so its own
        // getWidth() answers the maximum and says nothing about where the glyphs
        // stopped - the per-line bounds are the only thing that knows. Measured
        // in build(), which is the one place the layout is made.
        float usedW = 0.0f;

        // A tool card, when the name is set. An empty name means an ordinary
        // step line, which is what append (Kind::step, ...) still produces.
        juce::String toolName, toolArgs, toolBrief, toolResult;
        int millis = -1;
        bool running = false, failed = false, expanded = false, hover = false;

        // What the model thought before it answered, when the service publishes
        // it - DeepSeek does, OpenAI does not.
        //
        // It lives in the answer's own bubble rather than in a row of its own,
        // because it is the same turn: a separate row would read as something
        // the model said to the user, and it is not. Shown folded to one line,
        // because a thought is not the thing the reader asked for - but shown,
        // because 12,000 tokens of it is why the answer took two minutes, and
        // "it is thinking" with nothing behind it is the silence this replaces.
        juce::String thinking;
        bool thinkingRunning = false;
        bool thinkingOpen = false;

        // How long the thought was before the store cut it. Zero means "the
        // string above is all of it", which is every live row. A restored row
        // carries 4000 characters and the real count, because the header is a
        // receipt for effort and "thought 4000 chars" on a question that took
        // two minutes would be a wrong receipt. See AiPage::kMaxStoredThinking.
        int thinkingChars = 0;

        juce::TextLayout argsLayout, resultLayout;
        int headH = 0, argsH = 0, resultH = 0;
        std::function<void()> onToggle, onGeometryChanged;

        // 0 = closed, 1 = fully open, and everything the open does is a function
        // of it: the row's height, the caret's angle, how much of the panel is
        // showing. One number rather than three animations that happen to run
        // together is what makes it read as a single gesture.
        float expandT = 0.0f;
        std::optional<juce::Animator> expand_;

        // How far this message has faded in: 0 the moment it is added, 1 once
        // it has settled. Only the rows that are a message get one - a step line
        // is a receipt, and arriving is not something a receipt does.
        float appearT = 1.0f;
        std::optional<juce::Animator> appear_;

        AiLog* owner = nullptr;

        // The frosted panel, and the geometry it was built for. Built on demand
        // and cached by that rectangle - see buildGlass.
        juce::Image glass_;
        juce::Rectangle<int> glassFor_;

        ~Row() override
        {
            // The updater's completion callback holds a shared reference to the
            // animation, so an animator outlives its row unless it is taken back
            // here - and it would then keep calling a value-changed lambda whose
            // `this` is gone. Unregistering drops that reference first. Both
            // slots, because a row can die mid-arrival as easily as mid-open.
            if (owner != nullptr)
            {
                owner->forgetAnimations (expand_);
                owner->forgetAnimations (appear_);
            }
        }

        bool isCard() const { return kind == Kind::step && toolName.isNotEmpty(); }

        // A message that gets a surface of its own.
        //
        // `note` deliberately does not. A note is the page talking to itself -
        // a fold, a save, a consent prompt - and putting it on a card would give
        // an aside the same weight as an answer, which is the one thing the
        // transcript's hierarchy exists to prevent.
        bool isBubble() const
        {
            return kind == Kind::you || kind == Kind::ai || kind == Kind::error;
        }

        // The surface a card is made of. Opaque and mixed from the well the log
        // is filled with, not a translucent accent laid over it: a translucent
        // fill would let the neu shading underneath show through the card, and
        // the card is supposed to be the thing on top.
        juce::Colour bubbleFill() const
        {
            if (kind == Kind::you)   return frosted::base().interpolatedWith (kAccentVoice.base, 0.16f);
            if (kind == Kind::error) return frosted::base().interpolatedWith (kDanger, 0.12f);
            return kCardBg;
        }

        juce::Colour bubbleEdge() const
        {
            if (kind == Kind::you)   return kAccentVoice.base.withAlpha (0.22f);
            if (kind == Kind::error) return kDanger.withAlpha (0.28f);
            return kBorder.withAlpha (0.45f);
        }

        // How wide that surface is: the widest line the text actually used, plus
        // the padding either side - not the column. A card as wide as the column
        // would erase the very distinction it exists to draw, and a two-word
        // answer would sit in a band of white.
        //
        // An answer that wrapped is the exception, and it is the same argument
        // reaching the other conclusion: what the paragraph above is protecting
        // is a one-line message, and an answer is not one. It is a document -
        // a heading, bullets, numbered steps - and a document's column is the
        // column. Measured on an eight-line answer, hugging put the card at
        // 595px inside a 1039px well, so every line but one ended ragged
        // against ~440px of empty surface. In the column the same text wraps to
        // the cap and the card *is* that cap - which is why filling it costs no
        // re-measure and cannot overflow the row: both numbers come from
        // kBubbleMaxFrac, see build() below.
        //
        // The question keeps hugging, and that is the point of the two-column
        // reading: a line that asks, and a column that answers.
        int bubbleWidth (int column) const
        {
            const int cap = juce::jmax (40, (int) (column * kBubbleMaxFrac));

            if (kind == Kind::ai && layout.getNumLines() > 1)
                return cap;

            const int used = (int) std::ceil (usedW) + 2 * kBubblePadX;
            return juce::jlimit (2 * kBubblePadX + 8, cap, used);
        }

        // A card's height, right now. Everything the detail block contains is
        // laid out at its final position and simply clipped by the row's bounds
        // while it is smaller - which is what makes the open a drawer rather than
        // a reflow, and what lets the panel be built once for the full height and
        // never rebuilt while the animation runs.
        int detailFull() const { return argsH + 3 + resultH; }

        // How many pixels of that the drawer has actually opened, in whole
        // pixels, and the one number the height, the clip and the panel all read.
        //
        // Which of them asked is what went wrong first. paintDetail asked whether
        // expandT was greater than zero, while the height asked what it rounded
        // to - so a card whose animation ended a hair above zero, which is what
        // an easing curve that lands on 1.0 eventually does in float, kept a live
        // paintDetail over a row that had no room for it. The whole detail block
        // was then drawn and clipped to the row, leaving the tops of the args and
        // result glyphs peeking out under a card that otherwise looked closed,
        // and it stayed that way: measured 4s after the turn, the sliver was
        // still there. Rounding once makes "is there room" and "should I draw"
        // the same question.
        int revealed() const
        {
            if (! isCard())
                return 0;
            return juce::jmax (0, (int) std::lround ((float) detailFull() * expandT));
        }

        int heightNow() const
        {
            // A card is its header plus as much of the drawer as is open. A
            // message is its header plus the padding its own surface adds - the
            // box has to be paid for in the layout, or the surface would be the
            // only thing in here that knows how tall it is.
            if (isCard())
                return headH + 6 + revealed();
            return headH + (isBubble() ? 2 * kBubblePadY : 6);
        }

        // ---- markdown-lite, for the answers ----------------------------------
        //
        // The model speaks markdown whether asked to or not: bold on the word
        // that matters, backticks around parameter names, dashes for lists.
        // Printing the markers raw turns every answer into a wall of
        // punctuation, and telling the model to stop does not survive the first
        // long conversation. So three inline markers are honoured here -
        // **bold**, *italic*, `code` - plus the two line shapes a 400px column
        // can actually cash: a bulleted line and a heading-as-bold-line. No
        // tables, no sized headings, no nested structure: a single TextLayout
        // in one column cannot render those, and pretending to is how a
        // markdown renderer ends up worse than none.
        //
        // A code span keeps its content and loses its backticks. The theme has
        // one font family by design - the hint panel made the same call - so
        // there is no honest way to set code apart typographically, and
        // keeping the backticks would be showing the markers while claiming to
        // render them: the worst of both.
        //
        // Unclosed markers stay literal. A streaming answer spends whole
        // seconds between an opening "**" and its pair, and half-finished
        // markup turning the rest of the line bold is worse than seeing the
        // markers at all - so every scanner below falls through to plain text
        // when it cannot find the closing half.
        //
        // style bits: 1 = bold, 2 = italic. A run carries both because bold
        // and italic nest in markdown, and a style int is cheaper than the
        // struct it would replace.
        static juce::Font richFont (int style)
        {
            int flags = 0;
            if ((style & 1) != 0)  flags |= juce::Font::bold;
            if ((style & 2) != 0)  flags |= juce::Font::italic;
            // Only Regular and Bold are embedded, so an italic run renders
            // upright - bold is the one markdown leans on, and it survives.
            return osui::uifont::font (osui::metrics::kFontDisplay,
                                       (flags & juce::Font::bold) != 0);
        }

        // The closing half of a doubled marker ("**"), as the position of the
        // first of the pair. indexOfChar is the only search String offers with
        // a start offset, so a doubled character is found as a single hit
        // whose successor matches.
        static int findDoubled (const juce::String& s, int from, juce::juce_wchar c)
        {
            for (int k = s.indexOfChar (from, c); k >= 0; k = s.indexOfChar (k + 1, c))
                if (k + 1 < s.length() && s[k + 1] == c)
                    return k;
            return -1;
        }

        // One line, split into runs at the inline markers. Recursion is the
        // nesting: the content of a bold span is re-scanned for italics and
        // code, and vice versa, which is what "**a *b* c**" and "`**not bold**`"
        // both need - the second only incidentally, since backticks strip
        // rather than style, but the first genuinely.
        static void appendRuns (juce::AttributedString& s, const juce::String& line, int style)
        {
            const int len = line.length();
            int i = 0;
            while (i < len)
            {
                const juce::juce_wchar c = line[i];

                if (c == '*' && i + 1 < len && line[i + 1] == '*')
                {
                    const int k = findDoubled (line, i + 2, '*');
                    if (k >= 0)
                    {
                        appendRuns (s, line.substring (i + 2, k), style | 1);
                        i = k + 2;
                        continue;
                    }
                }
                else if (c == '*' && i + 1 < len)
                {
                    const int k = line.indexOfChar (i + 1, '*');
                    if (k >= 0)
                    {
                        appendRuns (s, line.substring (i + 1, k), style | 2);
                        i = k + 1;
                        continue;
                    }
                }
                else if (c == '`' && i + 1 < len)
                {
                    const int k = line.indexOfChar (i + 1, '`');
                    if (k >= 0)
                    {
                        // Backticks off, content kept - there is no code font
                        // to restyle it with (see the block comment above).
                        s.append (line.substring (i + 1, k), richFont (style));
                        i = k + 1;
                        continue;
                    }
                }

                // Plain run: up to the next character that might open a
                // marker. An unclosed marker reaches this branch with the
                // marker itself as the first character and is copied as-is.
                int j = i + 1;
                while (j < len && line[j] != '*' && line[j] != '`')
                    ++j;
                s.append (line.substring (i, j), richFont (style));
                i = j;
            }
        }

        // Whole-message entry: line shapes first (they are decided per line,
        // before any inline scanning, because a "* " at the start of a list
        // item would otherwise read as an opening italic), then the runs.
        static void appendRich (juce::AttributedString& s, const juce::String& text)
        {
            const juce::StringArray lines = juce::StringArray::fromLines (text);
            for (int li = 0; li < lines.size(); ++li)
            {
                juce::String line = lines[li];
                const int len = line.length();
                int lead = 0;
                while (lead < len && line[lead] == ' ')
                    ++lead;

                int headingStyle = 0;
                if (lead < len && line[lead] == '#')
                {
                    int h = lead + 1;
                    while (h < len && line[h] == '#')
                        ++h;
                    // A heading is hashes *then a space*; "##no" is not one,
                    // and printing it without its hashes would eat a word.
                    if (h < len && line[h] == ' ')
                    {
                        headingStyle = 1;
                        line = line.substring (0, lead) + line.substring (h + 1);
                    }
                }
                else if (lead + 1 < len
                         && (line[lead] == '-' || line[lead] == '*')
                         && line[lead + 1] == ' ')
                {
                    // The log's own list marker stands in for the dash - the
                    // same middle dot a step line wears, so a list in an
                    // answer and the receipts around it read as one language.
                    // Leading spaces are kept, which is all the nesting one
                    // flat column can express honestly.
                    line = line.substring (0, lead)
                           + juce::String::fromUTF8 ("\xC2\xB7 ")
                           + line.substring (lead + 2);
                }

                if (li > 0)
                    s.append ("\n", richFont (0));
                appendRuns (s, line, headingStyle);
            }
        }

        // The header, and - for a card that is open - the two blocks under it.
        // All three are built together because the row's height depends on all
        // three, and the row is the only thing that knows them.
        // What the folded line says. Characters rather than tokens because the
        // stream carries text and not usage: the count has to be something the
        // reader can watch grow while the answer has not started yet, and this
        // is the only number on this side of the socket.
        juce::String thinkingHeader() const
        {
            const juce::String n = juce::String (thinkingChars > 0 ? thinkingChars
                                                                  : thinking.length());

            if (thinkingRunning)
                return "thinking   " + n + " chars";

            return (thinkingOpen ? "Hide thought   " : "Show thought   ") + n + " chars";
        }

        // A hard question once produced 48,902 characters of thought, which is
        // twenty pages inside a chat bubble. The beginning is kept because that
        // is where the plan is, and the cut is stated: a silent truncation reads
        // as the model stopping mid-sentence.
        //
        // Both cuts say so, because there are two: the one made here for
        // display, and the one the store made when it kept only the head of the
        // thought. A restored row is already at the store's limit, so its own
        // length says nothing about whether anything was lost - `thinkingChars`
        // is what says it.
        juce::String thinkingShown() const
        {
            constexpr int kMax = 4000;

            if (thinking.length() <= kMax && thinkingChars <= thinking.length())
                return thinking;

            return thinking.substring (0, kMax)
                   + juce::String::fromUTF8 ("\xE2\x80\xA6") + " (truncated)";
        }

        void build (float width)
        {
            juce::AttributedString s;

            // The thinking block's character ranges, recoloured after the
            // blanket setColour below - it writes over every run, including one
            // coloured at append time (see the note at the chevron).
            int thinkHeadStart = -1, thinkHeadLen = 0;
            int thinkBodyStart = -1, thinkBodyLen = 0;

            switch (kind)
            {
                case Kind::you:
                                  //  Appended without a colour on purpose - the two the line
                                  //  wants are applied by range after the default below.
                                  //  See the note there for why the order cannot be the
                                  //  other way round.
                                  s.append (youChevron(),
                                            osui::uifont::font (osui::metrics::kFontDisplay, true));
                                  s.append (text,
                                            osui::uifont::font (osui::metrics::kFontDisplay, true));
                                  break;
                // The one kind that carries the model's own markdown (see
                // appendRich). The user's text is what they typed, verbatim;
                // notes and errors are the page's own words - none of them get
                // restyled, because a renderer that touches text it was not
                // asked to render is how unrequested emphasis appears.
                case Kind::ai:
                {
                    // The thought, above the answer and in a smaller, greyer
                    // voice: it is context for the answer rather than the answer,
                    // and it must be skippable at a glance. Folded to one line
                    // by default - an unfolded thought is 585 characters on a
                    // simple arithmetic question and 48,902 on a hard one, and
                    // either would bury the reply it explains.
                    if (thinking.isNotEmpty())
                    {
                        const juce::Font note = osui::uifont::font (osui::metrics::kFontCaption);

                        thinkHeadStart = s.getText().length();
                        s.append (thinkingHeader(), note);
                        thinkHeadLen = s.getText().length() - thinkHeadStart;

                        if (thinkingOpen)
                        {
                            s.append ("\n", note);
                            thinkBodyStart = s.getText().length();
                            s.append (thinkingShown(), note);
                            thinkBodyLen = s.getText().length() - thinkBodyStart;
                        }

                        // Only when there is an answer to separate it from: a
                        // bubble that is still thinking would otherwise carry a
                        // blank line it has nothing to put under.
                        if (text.isNotEmpty())
                            s.append ("\n", note);
                    }

                    appendRich (s, text);
                    break;
                }
                case Kind::step:  appendStep (s);                                   break;
                case Kind::note:  s.append (text, osui::uifont::font (osui::metrics::kFontEmphasis));       break;
                case Kind::error: s.append (text, osui::uifont::font (osui::metrics::kFontEmphasis));       break;
            }
            s.setColour (colourOf (kind, failed));

            // The thought, in two inks: the header carries the verb and has to
            // be readable enough to click, the body is reference material and
            // sits one rank down. Two ranks and not four, and the sizes do the
            // rest - the header is the line you see when the block is folded,
            // the body only exists while it is open. Applied by range and only
            // after the line above, for the reason the chevron explains
            // underneath.
            if (thinkHeadLen > 0)
                s.setColour (juce::Range<int> (thinkHeadStart, thinkHeadStart + thinkHeadLen),
                             inkBody());
            if (thinkBodyLen > 0)
                s.setColour (juce::Range<int> (thinkBodyStart, thinkBodyStart + thinkBodyLen),
                             inkMuted());

            //  The chevron carries the accent and the sentence carries the ink.
            //
            //  The sentence used to be the accent as well, which is a violet drawn
            //  in violet: 2.9:1 against the log's own fill, legible only because
            //  it is bold. On a plate of that same hue it is worse rather than
            //  better - measured on the new one, 2.5:1. Splitting the two keeps
            //  the accent saying *whose* line this is without being the thing the
            //  words are made of, and the ink doing it is the theme's own
            //  high-contrast text: 6.6:1 here.
            //
            //  By range and *after* the line above, and that order is the whole
            //  subtlety: `AttributedString::setColour (Colour)` is
            //  `setColour ({0, length}, colour)` underneath
            //  (juce_AttributedString.cpp:264), so it writes over every run -
            //  including, it turned out, colours that were set at append time.
            //  Measured: with the ink passed to append() the sentence came back
            //  accent-violet and the ink was silently erased.
            if (kind == Kind::you)
            {
                const int chevron = youChevron().length();
                s.setColour (juce::Range<int> (0, chevron), kAccentVoice.base);
                s.setColour (juce::Range<int> (chevron, s.getText().length()), inkPrimary());
            }
            s.setLineSpacing (kind == Kind::ai ? 4.0f : 2.0f);

            // A card's header starts after the caret and the dot, so it wraps
            // 30px earlier than a plain row of the same width. A message wraps
            // against its own cap instead of the column, so the surface measured
            // from its text can never come out wider than the column it has to
            // fit in - the two numbers are derived from kBubbleMaxFrac and cannot
            // drift apart.
            const float textW = isCard()
                                    ? juce::jmax (40.0f, width - (float) kCardIndent)
                                    : (isBubble() ? juce::jmax (40.0f, width * kBubbleMaxFrac
                                                                          - 2.0f * (float) kBubblePadX)
                                                  : width);
            layout.createLayout (s, textW);
            headH = layoutHeight (layout);
            argsH = resultH = 0;

            // How wide it came out. See usedW for why this is not getWidth().
            usedW = 0.0f;
            for (int i = 0; i < layout.getNumLines(); ++i)
                usedW = juce::jmax (usedW, layout.getLine (i).getLineBounds().getWidth());

            // Measured while closing as well as while open, or the block would
            // be torn out of the measured height the instant the fold starts and
            // the drawer would close onto nothing: the text would vanish on frame
            // one and the row would then shrink around an empty gap.
            if (isCard() && (expanded || revealed() > 0))
            {
                argsH = buildDetail (argsLayout, "args", toolArgs, width, failed);
                resultH = buildDetail (resultLayout, "result", toolResult, width, failed);
            }

            builtAtWidth = width;
        }

        // How tall a layout really is, which is not the same as what it reports.
        //
        // A layout's own height leaves out any line that has no glyphs on it:
        // the blank line still pushes the lines under it down by a full pitch
        // but adds nothing to getHeight(). Measured on a reply with one blank
        // line - ten lines laid out at 20px pitch, the last baseline at 193,
        // and getHeight() answering 176. The row was sized from that 176, so
        // the closing paragraph was painted past the row's bounds and clipped
        // mid-word: an answer that visibly stops early, with the rest of it
        // under the edge.
        //
        // The last line knows where it ends, so it is asked - and the larger of
        // the two wins, because a layout with no blank lines reports correctly
        // and must not be padded by this.
        static int layoutHeight (const juce::TextLayout& tl)
        {
            int h = (int) std::ceil (tl.getHeight());
            if (tl.getNumLines() > 0)
            {
                const auto& last = tl.getLine (tl.getNumLines() - 1);
                h = juce::jmax (h, (int) std::ceil (last.lineOrigin.y + last.descent));
            }
            return h;
        }

        // One labelled block of the detail area. Returns the height it needs so
        // the row can size itself, rather than the caller keeping a second copy
        // of the line height and of how far the text wrapped.
        static int buildDetail (juce::TextLayout& tl, const char* label,
                                const juce::String& body, float width, bool failed)
        {
            juce::AttributedString a;

            // The label is a column key, so it is set as one: upper case at the
            // caption size, in the muted ink. It used to be the same lower-case
            // word at 0.30 - 1.57:1, which is a key nobody could find, on the
            // one line that says which of the two blocks below is the arguments
            // and which is the result.
            a.append (juce::String (label).toUpperCase() + "   ",
                      osui::uifont::font (osui::metrics::kFontCaption), inkMuted());
            a.append (body.isEmpty() ? juce::String ("-") : body, osui::uifont::font (osui::metrics::kFontTitle),
                      failed ? kDanger : inkBody());
            a.setLineSpacing (2.0f);
            tl.createLayout (a, juce::jmax (40.0f, width - (float) kCardIndent - 8.0f));
            return layoutHeight (tl);
        }

        // What ran, what it cost, what came of it - one line, and all three
        // stay when the card is closed. None of the three can be guessed from
        // the other two, and the reason to close a card is to see the answer
        // around it, not to lose track of which tool produced it.
        void appendStep (juce::AttributedString& s)
        {
            if (! isCard())
            {
                s.append (juce::String::fromUTF8 ("\xC2\xB7 ") + text, // middle dot
                          osui::uifont::font (osui::metrics::kFontTitle));
                return;
            }

            // The card's headline: the tool's name, in the primary ink. It is
            // the one word that says which receipt this is, and it was at 0.80
            // (4.15:1) - below the floor, on the line a reader looks for first.
            s.append (toolName, osui::uifont::font (osui::metrics::kFontTitle),
                      failed ? kDanger : inkPrimary());

            if (millis >= 0)
                s.append ("   " + juce::String (millis) + " ms",
                          osui::uifont::font (osui::metrics::kFontCaption), inkMuted());

            // Nothing to say and nothing happening: no arrow either. An arrow
            // with an empty brief on the other side of it is worse than the
            // silence it was meant to fill - it reads as a result that failed
            // to print.
            if (running || toolBrief.isNotEmpty())
                s.append (juce::String::fromUTF8 ("   \xE2\x86\x92   ")   // arrow
                              + (running ? juce::String ("running") : toolBrief),
                          osui::uifont::font (osui::metrics::kFontTitle),
                          failed  ? kDanger
                          : running ? kAccentVoice.base
                                    : inkBody());
        }

        // ---- a message's surface --------------------------------------------
        //
        // One rounded surface, drawn the way the current skin draws surfaces.
        //
        // On a neu skin the card *is* the fill plus its own shading, and the
        // outline is dropped: two soft shadows either side of a white box already
        // say where it ends, and a hairline on top of them is the one thing the
        // reference art never has. On a flat skin there is no shading to say it,
        // so the hairline is the whole of the edge.
        static void paintSurface (juce::Graphics& g, juce::Rectangle<float> r,
                                  juce::Colour fill, juce::Colour edge, float corner)
        {
            if (neu::on())
            {
                neu::raised (g, r, corner, fill, 0.55f);
                return;
            }

            g.setColour (fill);
            g.fillRoundedRectangle (r, corner);
            g.setColour (edge);
            g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
        }

        // The box, and the text inside it.
        //
        // The box hugs the text (bubbleWidth) and sits against the side its
        // speaker belongs to: what you said on the right, what came back on the
        // left - the same two-column reading every chat has. That is the whole
        // reason neither side needs a name printed over it.
        void paintBubble (juce::Graphics& g, juce::Rectangle<int> r) const
        {
            const int w = bubbleWidth (r.getWidth());
            const bool mine = (kind == Kind::you);

            const juce::Rectangle<int> box (mine ? r.getRight() - w : r.getX(),
                                            r.getY(), w, r.getHeight());

            paintSurface (g, box.toFloat().reduced (0.0f, 1.0f),
                          bubbleFill(), bubbleEdge(), kBubbleCorner);

            //  A bubble whose thought header can be expanded is clickable, so it
            //  gets a visible hover: an accent rim on the surface. The hand was
            //  the only change before, which is the "cursor moved, nothing else
            //  did" complaint (UX-003). The card form already raises on hover
            //  in paint() above.
            if (hover && kind == Kind::ai && thinking.isNotEmpty())
            {
                g.setColour (kAccentVoice.base.withAlpha (0.55f));
                g.drawRoundedRectangle (box.toFloat().reduced (0.5f, 1.5f), kBubbleCorner, 1.0f);
            }

            layout.draw (g, box.reduced (kBubblePadX, kBubblePadY).toFloat());
        }

        void paint (juce::Graphics& g) override
        {
            // The arrival, drawn rather than laid out.
            //
            // Moving the row's own bounds would change the log's height and make
            // everything under it jump, so the eight pixels live in the paint and
            // the geometry never hears about them. One value drives both the
            // offset and the alpha, which is why they read as one arrival rather
            // than as two effects that happen to run together.
            juce::Graphics::ScopedSaveState savedState (g);
            if (appearT < 0.999f)
            {
                g.setOpacity (appearT);
                g.addTransform (juce::AffineTransform::translation (
                    0.0f, (1.0f - appearT) * kAppearRise));
            }

            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            const auto r = getLocalBounds();
            const auto head = r.withHeight (headH);

            if (! isCard())
            {
                if (! isBubble())
                {
                    layout.draw (g, r.toFloat());
                    return;
                }

                paintBubble (g, r);
                return;
            }

            const float cy = layout.getNumLines() > 0
                                 ? layout.getLine (0).getLineBounds().getCentreY() : 8.0f;

            // The whole row is the hit area, not the 11px triangle, so the
            // hover has to say so: it raises the card rather than the caret.
            // kCardBg and not a wash of the text colour, because what the hover
            // is previewing is the surface the row will have when it is opened -
            // a darker wash on a light skin reads as a hole, which is the
            // opposite of what the click does.
            if (hover && ! running)
            {
                g.setColour (kCardBg.withAlpha (0.55f));
                g.fillRoundedRectangle (r.toFloat().reduced (0.0f, 1.0f), 3.0f);
            }

            drawCaret (g, cy);
            drawStateDot (g, cy);

            if (revealed() > 0)
                paintDetail (g);

            layout.draw (g, head.withTrimmedLeft (kCardIndent).toFloat());
        }

        // One triangle, rotated by the same progress value that drives the
        // height and the panel. The two shapes the old code switched between are
        // gone: a caret that changes shape is a caret that changes shape, and a
        // caret that turns is a lever being pulled.
        void drawCaret (juce::Graphics& g, float cy) const
        {
            const float cx = (float) kCaretW * 0.5f;

            juce::Path caret;
            caret.addTriangle (cx - 2.0f, cy - 4.5f, cx - 2.0f, cy + 4.5f, cx + 3.5f, cy);
            caret.applyTransform (juce::AffineTransform::rotation (
                                      expandT * juce::MathConstants<float>::halfPi, cx, cy));

            g.setColour (caretColour());
            g.fillPath (caret);
        }

        // Filled while it runs, hollow once it is over, hollow in red if it
        // failed. This is the mark that still reads when the card is closed and
        // the caret is doing nothing but pointing right.
        void drawStateDot (juce::Graphics& g, float cy) const
        {
            const float dx = (float) kCaretW + 5.0f;
            const float top = cy - (float) kDotD * 0.5f;

            if (! running)
            {
                g.setColour (stateColour());
                g.drawEllipse (dx, top, (float) kDotD, (float) kDotD, 1.0f);
                return;
            }

            // A ring expanding out of it on the same breath. A dot that only
            // fades is a dot that could be a rendering fault; a dot with a ring
            // has no other reading than "working".
            const float a = 0.40f + 0.60f * pulse();

            g.setColour (kAccentVoice.base.withAlpha (a));
            g.fillEllipse (dx, top, (float) kDotD, (float) kDotD);
            g.setColour (kAccentVoice.base.withAlpha (a * 0.30f));
            g.drawEllipse (dx - 2.0f, top - 2.0f, (float) kDotD + 4.0f, (float) kDotD + 4.0f, 1.0f);
        }

        // A cosine off the wall clock, so there is no phase to keep anywhere and
        // no state that can go stale while the page is hidden behind a tab.
        float pulse() const
        {
            constexpr double kPeriodMs = 1100.0;
            const double t = juce::Time::getMillisecondCounterHiRes() / kPeriodMs;
            return (float) (0.5 - 0.5 * std::cos (t * juce::MathConstants<double>::twoPi));
        }

        // ---- the panel ------------------------------------------------------
        //
        // Where the frosted block goes: the detail area, widened by a little on
        // the left so the rule sits inside it rather than on its edge. Empty
        // whenever there is nothing to show, which is what makes every caller
        // here free to ask without checking first.
        juce::Rectangle<int> glassArea() const
        {
            // `expanded || revealed() > 0` and not just `expanded`: while the
            // drawer is closing the panel is still on screen, and asking only
            // whether it is *meant* to be open would pop it out on the first
            // frame of the close.
            if (! isCard() || ! (expanded || revealed() > 0) || detailFull() <= 0)
                return {};

            const int x = kCardIndent - 14;
            const int w = getWidth() - x - 6;
            if (w <= 16)
                return {};

            return { x, headH + 1, w, detailFull() + 4 };
        }

        // Once per geometry - on the open, on a width change, on a move. Never
        // per frame: the animation clips this image rather than rebuilding it,
        // which is the one decision that makes the effect affordable at all.
        void buildGlass()
        {
            const auto area = glassArea();

            if (area == glassFor_ && glass_.isValid())
                return;

            glassFor_ = area;
            glass_ = {};

            if (area.isEmpty())
                return;

            // The ring the blur reads past the panel's own edge. Without it the
            // border would be blurred against whatever the image clamps to, and a
            // hairline of the wrong shade is the one artefact a frosted panel
            // cannot hide.
            const auto padded = area.expanded (kGlassBleed);
            glass_ = juce::Image (juce::Image::ARGB,
                                  padded.getWidth(), padded.getHeight(), true);

            {
                juce::Graphics g (glass_);
                // Authored at the panel's position on the canvas, so the grid
                // lines up across the panel's edge and there is no seam.
                frosted::paint (g, padded.getWidth(), padded.getHeight(),
                                padded.getX() + getX(), padded.getY() + getY());
            }

            frosted::blur (glass_, kGlassBlur);
        }

        void paintDetail (juce::Graphics& g)
        {
            const auto area = glassArea();
            if (area.isEmpty())
                return;

            buildGlass();

            juce::Path shape;
            shape.addRoundedRectangle (area.toFloat(), kGlassCorner);

            {
                juce::Graphics::ScopedSaveState save (g);
                g.reduceClipRegion (shape);

                if (glass_.isValid())
                    g.drawImage (glass_, area.expanded (kGlassBleed).toFloat(),
                                 juce::RectanglePlacement::stretchToFit);

                // Glass is a blur with a thickness, and the tint is where the
                // card's own state reaches the surface: a failed card's panel is
                // very slightly red, a running one very slightly violet. The same
                // information the dot carries, at the size of the panel instead of
                // the size of a full stop - which is what stops the two being
                // redundant.
                g.setColour (frosted::base().withAlpha (0.30f));
                g.fillPath (shape);
                g.setColour (stateColour().withAlpha (0.05f));
                g.fillPath (shape);

                // The light catch along the top edge. This is the part that stops
                // a rounded rectangle from reading as a hole cut in the log.
                const auto top = (float) area.getY();
                g.setGradientFill (juce::ColourGradient (
                                       juce::Colours::white.withAlpha (0.06f * expandT),
                                       (float) area.getCentreX(), top,
                                       juce::Colours::transparentWhite,
                                       (float) area.getCentreX(), top + 11.0f, false));
                g.fillRect (area.withHeight (11));
            }

            // A rule down the left of the detail block, so the arguments and the
            // result read as belonging to the line above them rather than to the
            // answer below.
            g.setColour (kBorder.withAlpha (0.7f * expandT));
            g.fillRect ((float) (kCardIndent - 11), (float) (headH + 2), 2.0f,
                        (float) detailFull());

            // The hairline last, so the sheen sits inside it.
            g.setColour (kBorder.withAlpha (0.55f * expandT));
            g.strokePath (shape, juce::PathStrokeType (1.0f));

            auto body = getLocalBounds().withTrimmedTop (headH + 2).withHeight (detailFull())
                         .withTrimmedLeft (kCardIndent).withTrimmedRight (8);
            argsLayout.draw (g, body.removeFromTop (argsH).toFloat());
            body.removeFromTop (osui::metrics::kGapChip);
            resultLayout.draw (g, body.removeFromTop (resultH).toFloat());
        }

        // Opening and closing in one place, and always from wherever the panel
        // currently is - so closing a card that is still opening reverses from
        // the halfway point instead of snapping to the end and then starting.
        void animateTo (bool open)
        {
            expanded = open;
            builtAtWidth = -1.0f;      // the detail blocks go with the fold

            const float target = open ? 1.0f : 0.0f;

            if (owner == nullptr || juce::approximatelyEqual (expandT, target))
            {
                expandT = target;
                return;
            }

            const float from = expandT;

            owner->runAnimation (expand_,
                                 juce::ValueAnimatorBuilder{}
                                     .withDurationMs (expandMs())
                                     .withEasing (juce::Easings::createEaseOut())
                                     .withValueChangedCallback ([this, from, target] (float v)
                                     {
                                         expandT = from + (target - from) * v;
                                         if (onGeometryChanged != nullptr)
                                             onGeometryChanged();
                                     }));
        }

        // A message arrives rather than appearing. Started by addRow, which is
        // also where it is decided which rows get one.
        void animateAppear()
        {
            // One line per arrival rather than one per frame: the value walk is
            // what a test would have to screenshot to see, and a trace that
            // writes a line every vblank turns a debug log into a wall.
            moddrag::trace ("appear      start  ms " + juce::String (appearMs(), 1)
                            + "   owner " + juce::String (owner != nullptr ? 1 : 0)
                            + "   off " + juce::String (animationsOff() ? 1 : 0));

            if (owner == nullptr || animationsOff())
            {
                appearT = 1.0f;
                return;
            }

            appearT = 0.0f;
            repaint();

            owner->runAnimation (appear_,
                                 juce::ValueAnimatorBuilder{}
                                     .withDurationMs (appearMs())
                                     .withEasing (juce::Easings::createEaseOut())
                                     .withValueChangedCallback ([this] (float v)
                                     {
                                         appearT = v;
                                         repaint();
                                     }));
        }

        // The two marks that say which line this is, in the same three inks as
        // the words: a finished card's dot and caret are furniture (muted), an
        // open one is being pointed at (body). No alpha, because these are the
        // only affordances a closed card has and "quiet" had made them 1.69:1 -
        // a caret you cannot see is a card that cannot be opened.
        juce::Colour stateColour() const
        {
            if (failed)  return kDanger;
            if (running) return kAccentVoice.base;
            return inkMuted();
        }

        juce::Colour caretColour() const
        {
            if (failed)  return kDanger;
            if (running) return kAccentVoice.base;
            return hover ? inkBody() : inkMuted();
        }

        // The raw text is what goes to the clipboard, not the rendered runs:
        // the markers are the source, and whatever reads the clipboard next -
        // a note, a chat, another model - renders them again. A card's
        // payload is its result (what a read tool printed, typically), which
        // is the thing worth carrying away; its args are the fallback, since
        // a card can be copied while it is still running.
        juce::String copyPayload() const
        {
            if (isCard())
                return toolResult.isNotEmpty() ? toolResult : toolArgs;
            return text;
        }

        void showCopyMenu()
        {
            const juce::String payload = copyPayload();
            if (payload.isEmpty())
                return;                     // nothing to copy, so no menu either

            // The payload by value and no component at all: the menu outlives
            // this row (see ~Row for the animators that had to be taken back
            // for the same reason), and a captured `this` would dangle with it.
            juce::PopupMenu menu;
            menu.addItem (1, "Copy");

            osui::menu::show (menu, *this,
                              [payload] (int choice)
            {
                if (choice == 1)
                    juce::SystemClipboard::copyTextToClipboard (payload);
            });
        }

        // Anywhere on the row, not only on the triangle: an 11px marker is a
        // thing to aim at, and the card is what opens. The right button never
        // toggled anything anyone wanted - a fold is not a thing you
        // right-click by accident - so it is the copy gesture, and the left
        // button keeps the whole row as its click target.
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isRightButtonDown())
            {
                showCopyMenu();
                return;
            }
            if (onToggle != nullptr)
                onToggle();
        }

        void mouseEnter (const juce::MouseEvent&) override
        {
            const bool clickable = isCard() || thinking.isNotEmpty();
            if (clickable && ! hover)
            {
                hover = true;
                repaint();
            }

            // The folded line is the only affordance the thinking has, so the
            // cursor says the whole bubble opens it - there is no link here and
            // no button, and without the cursor a reader has to guess. The
            // hover flag above gives the bubble its rim as well.
            if (! isCard() && thinking.isNotEmpty())
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (! isCard() && thinking.isNotEmpty())
                setMouseCursor (juce::MouseCursor::NormalCursor);

            if (hover)
            {
                hover = false;
                repaint();
            }
        }
    };

    // The chevron that marks a line as the user's, in one place.
    //
    // One place because two things need it and they must not disagree: the
    // string that is drawn, and the length the colour range for the accent ends
    // at. A literal written twice is a range that silently swallows a character
    // the day someone edits one of them.
    //
    // fromUTF8 for the same reason every non-ASCII literal in Source/ui/ is: a
    // `const char*` is read one byte per code point by this build's String
    // constructor, which mangles anything above ASCII.
    static const juce::String& youChevron()
    {
        static const juce::String s = juce::String::fromUTF8 ("\xE2\x80\xBA ");  // "> "
        return s;
    }

    static juce::Colour colourOf (Kind kind, bool failed)
    {
        // A step that failed is the one case where a card's colour is decided
        // by the outcome rather than by the kind: the point of turning red is
        // that it is visible from across the list.
        if (failed && (kind == Kind::step || kind == Kind::error))
            return kDanger;

        switch (kind)
        {
            case Kind::you:   return kAccentVoice.base;
            case Kind::ai:    return inkBody();
            case Kind::step:  return inkMuted();      // the machinery talking
            case Kind::note:  return inkBody();       // the page talking
            case Kind::error: return kDanger;
        }
        return inkBody();
    }

    // Takes ownership, wires the click and the resize, and lays out - the things
    // every new row needs, so no caller can add one and forget one.
    // A thought that has stopped being written, whichever row it is in.
    //
    // Called from two places because a turn can end two ways: the round closing
    // normally, and anything - a tool card, a new bubble, an error - arriving
    // after it. Without the second, a round that thought and then called a tool
    // would leave a bubble saying "thinking" for the rest of the session, since
    // the answer it would settle on is in the *next* bubble.
    void settleThinking()
    {
        for (auto& r : rows_)
            if (r->kind == Kind::ai && r->thinkingRunning)
            {
                r->thinkingRunning = false;
                r->builtAtWidth = -1.0f;
            }
    }

    void addRow (std::unique_ptr<Row> row)
    {
        settleThinking();
        // Before the layout at the end, which is where the canvas grows and
        // the reader's answer is erased - see visibleAreaChanged.
        const bool stick = atBottom_;
        Row* raw = row.get();
        raw->owner = this;
        raw->onToggle = [this, raw] { toggle (raw); };
        // Every frame the drawer moves, the rows under it move too, so the log
        // has to be relaid out. This is setBounds, not re-wrapping: a row only
        // re-measures its text when its width changes.
        //
        // atBottom_ is read inside, before layout() - the drawer opening is a
        // growth like any other, and a reader who has scrolled up must not be
        // dragged down by an animation.
        raw->onGeometryChanged = [this]
        {
            const bool stick = atBottom_;
            layout();
            if (stick)
                stickToBottom();
        };
        canvas_.addAndMakeVisible (*raw);
        rows_.push_back (std::move (row));

        // A message arrives; a step line just appears. A tool call can be three
        // of them a second, and an arrival each time would leave the transcript
        // permanently moving at the edge of the eye.
        if (raw->isBubble())
            raw->animateAppear();

        layout();
        if (stick)
            stickToBottom();
        syncBreath();
    }

    void toggle (Row* row)
    {
        if (row == nullptr)
            return;

        // An answer that carries a thought is also a switch: the folded line is
        // the only thing on screen saying the thinking is there, so it has to be
        // the thing that opens it. Measured: a 585-character thought folds to one
        // line under a five-paragraph answer, and a control anywhere else would
        // be a second target for a row that already has one.
        if (! row->isCard())
        {
            if (row->thinking.isEmpty())
                return;

            row->thinkingOpen = ! row->thinkingOpen;
            row->builtAtWidth = -1.0f;
            layout();
            row->repaint();
            return;
        }

        // A card that is still running is already showing everything it has,
        // and has nothing to open onto yet.
        if (row->running)
            return;

        row->animateTo (! row->expanded);
        layout();
    }

    // The breath is on only while a card is actually running, which is to say
    // while a tool call is in flight - a bounded, user-started window, the same
    // one ThinkingDots runs for, and nothing at all the rest of the time.
    void syncBreath()
    {
        bool want = false;
        for (auto& r : rows_)
            want = want || r->running;

        if (want == breathOn_)
            return;

        breathOn_ = want;
        want ? startTimerHz (kPulseHz) : stopTimer();
    }

    void timerCallback() override
    {
        // Hidden is not gone: a generation keeps running behind another tab.
        // Skipping the repaint is the whole fix - the timer is bounded by the
        // tool call, so this is a no-op for as long as one is in flight.
        if (! isShowing())
            return;

        for (auto& r : rows_)
            if (r->running)
                r->repaint();
    }

    // Whether anything has actually been said. The welcome block asks this, so
    // it is here rather than beside the rows it walks.
    bool hasExchange() const
    {
        for (const auto& r : rows_)
            if (r->kind != Kind::note)
                return true;
        return false;
    }

    void layout()
    {
        const int w = juce::jmax (80, viewport_.getMaximumVisibleWidth() - 14);
        int y = 8;
        for (auto& row : rows_)
        {
            if (row->kind == Kind::step && ! showSteps_)
            {
                row->setVisible (false);
                continue;
            }
            row->setVisible (true);
            if (row->builtAtWidth != (float) w)
            {
                row->build ((float) w);

                // Re-measured means the text changed, and that is the only
                // thing that repaints a row - setBounds below is a no-op when
                // none of x, y, w or h moves (juce_Component.cpp: it returns
                // unless wasMoved || wasResized). A streamed answer extending
                // the row it is already in is exactly that case: the text grows
                // and the row does not, because a wrapped line made of 20 words
                // is the same height with 21. So without this, everything typed
                // onto the current last line stayed invisible - the row had it,
                // the screen did not - until something unrelated invalidated
                // the window. That is the report: "the reply sometimes comes
                // out incomplete, and switching pages completes it", and a page
                // switch is precisely a full invalidate. Measured: with 70
                // fragments on a stub, the last six and the whole tail word
                // were missing from the screen and appeared in full after one
                // RedrawWindow.
                //
                // Here rather than at the callers: this is the one place that
                // knows a row's text was read again, so a future tool that
                // edits a row in place cannot forget it.
                row->repaint();
            }

            // An open card is its header plus as much of the detail block as the
            // drawer has revealed, and only the row knows those numbers - so the
            // height is asked for here rather than recomputed from the text,
            // which is what the wrapping already did once.
            const int h = row->heightNow();
            row->setBounds (10, y, w, h);
            y += h + kBubbleGap;
        }

        // The welcome block belongs to the empty transcript, and "empty" means
        // nobody has said anything yet: a note is the page talking to itself, so
        // a log holding only notes is still a log nobody has used.
        //
        // Guarded rather than assigned, and repainted here rather than left to
        // setBounds: the canvas's own bounds do not change when the last row
        // leaves, and a component whose only change is in what it draws is
        // exactly the case setBounds returns early on.
        const bool welcome = ! hasExchange();
        if (canvas_.welcome != welcome)
        {
            canvas_.welcome = welcome;
            canvas_.repaint();
        }

        // The backdrop covers the whole viewport, not just the rows. A canvas
        // that stopped at the last row would leave everything under it on the
        // log's own flat fill, and a panel further up would be sampling a texture
        // that is not there.
        canvas_.setSize (w + 10, juce::jmax (y + 6, viewport_.getMaximumVisibleHeight()));
    }

    void stickToBottom()
    {
        viewport_.setViewPosition (0, juce::jmax (0, canvas_.getHeight()
                                                    - viewport_.getMaximumVisibleHeight()));
    }

    // The reader's own position, which is the only thing that decides whether
    // new text may move the view. Within a slack of the newest line counts as
    // "at the bottom" - a wheel click or two is not a decision to leave.
    //
    // This fires for every scroll *and* every time the canvas grows, with the
    // view left where it was - which is why the growth sites below read
    // atBottom_ before they lay out, not after: by the time this callback has
    // run on a grown canvas, "was the reader at the bottom" is already gone.
    void visibleAreaChanged (const juce::Rectangle<int>& area)
    {
        const bool bottom = area.getBottom() + kBottomSlack >= canvas_.getHeight();
        if (bottom == atBottom_)
            return;

        atBottom_ = bottom;
        jump_.setVisible (! bottom);
    }

    // The scrolling surface, and the only thing in here that paints the
    // backdrop. It is a component rather than a plain fill because the panel's
    // blur has to have something to erase, and because both have to scroll with
    // the text they belong to.
    //
    // It also carries the welcome block, which is the one thing on this page
    // that belongs *behind* the text rather than in it. It is not a row, and
    // making it one would have been the wrong shape: a row is a thing someone
    // said, and this is the page speaking before anyone has.
    struct Backdrop : public juce::Component
    {
        static constexpr int kChipCount = 3;

        //  The transcript's ground is frosted::base(), which is fieldBg - not the
        //  page. Nothing recorded that, so the whole 85% of the AI page answered
        //  `pageBg`: clicking the log recoloured the page behind it and the log
        //  itself did not move. One slot, because the grain and the ruled lines
        //  are derived from this colour rather than being colours of their own.
        Backdrop() { ostheme::skinSlot (*this, osui::kFieldBg, 0); }

        static const char* chipText (int i)
        {
            switch (i)
            {
                case 0:  return "make an airy pad";
                case 1:  return "what does polyphony do?";
                default: return "read this preset and tweak it";
            }
        }

        // The welcome block is one group, not two: a name, and the three things
        // you can type under it. Both halves take their y from blockTop() so
        // the gap between them is stated once. It used to be two independent
        // offsets off getHeight() / 2 - -44 for the title, +26 for the chips -
        // and the 32px box the title was drawn into turned that into 65px of
        // air on screen, nearly three chip heights. At that distance the chips
        // stop reading as the second half of the name and start reading as a
        // separate band that happens to be nearby. 20 is a heading's gap to the
        // content it introduces.
        static constexpr int kTitleH   = 20;   // one line at kFontDisplay
        static constexpr int kBlockGap = 20;
        static constexpr int kChipH    = 23;

        static int blockTop (int h)
        {
            return h / 2 - (kTitleH + kBlockGap + kChipH) / 2;
        }

        // Where the chips are, derived from the bounds rather than cached from a
        // paint pass: a hit test that only starts working after the first
        // repaint is a hit test that misses the first click.
        std::array<juce::Rectangle<int>, kChipCount> chipRects() const
        {
            std::array<juce::Rectangle<int>, kChipCount> out {};
            const auto font = osui::labelFont (osui::metrics::kFontTitle);
            constexpr int kPadX = 11, kGap = 7;

            int widths[kChipCount] {};
            int total = -kGap;
            for (int i = 0; i < kChipCount; ++i)
            {
                widths[i] = (int) std::ceil (font.getStringWidthFloat (chipText (i))) + 2 * kPadX;
                total += widths[i] + kGap;
            }

            int x = (getWidth() - total) / 2;
            const int y = blockTop (getHeight()) + kTitleH + kBlockGap;
            for (int i = 0; i < kChipCount; ++i)
            {
                out[(size_t) i] = { x, y, widths[i], kChipH };
                x += widths[i] + kGap;
            }
            return out;
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            frosted::paint (g, getWidth(), getHeight(), 0, 0);

            if (! welcome)
                return;

            // The block is centred on the *visible* well, which is what its own
            // bounds are while there is nothing in the transcript to scroll.
            // Both halves sit off blockTop() rather than off cy directly - see
            // the note there: the two used to be placed independently, and the
            // gap between a heading and its own content is the one distance
            // here that cannot be left to two separate subtractions.
            const int w = juce::jmin (getWidth() - 40, 640);

            // The name on its own. A second line under it - "I can read and
            // change any parameter, and wire the modulation matrix." - used to
            // state in eleven words what the three chips below state by being
            // three things you can type, and it was the palest, smallest text
            // on an otherwise empty canvas, so it cost attention and bought
            // nothing. The chips are the sentence.
            juce::AttributedString s;
            s.append ("ErraSynth Agent",
                      osui::uifont::font (osui::metrics::kFontDisplay, true),
                      inkPrimary());
            s.setJustification (juce::Justification::centred);

            juce::TextLayout tl;
            tl.createLayout (s, (float) w);
            tl.draw (g, { (float) ((getWidth() - w) / 2), (float) blockTop (getHeight()),
                          (float) w, (float) kTitleH });

            const auto chips = chipRects();
            for (const auto& c : chips)
                Row::paintSurface (g, c.toFloat(), kCardBg, kBorder.withAlpha (0.45f), 8.0f);

            g.setFont (osui::labelFont (osui::metrics::kFontTitle));
            g.setColour (inkBody());
            for (int i = 0; i < kChipCount; ++i)
                g.drawText (chipText (i), chips[(size_t) i], juce::Justification::centred, false);
        }

        // Clicks land here only where no row covers them - the rows are children
        // of this component, so they get theirs first.
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! welcome || onSuggest == nullptr)
                return;

            const auto chips = chipRects();
            for (int i = 0; i < kChipCount; ++i)
                if (chips[(size_t) i].contains (e.getPosition()))
                {
                    onSuggest (chipText (i));
                    return;
                }
        }

        bool welcome = false;
        std::function<void (const juce::String&)> onSuggest;
    };

    // Declared before the rows on purpose: a row unregisters its animations from
    // this updater on the way out, so it has to outlive them.
    juce::VBlankAnimatorUpdater updater_ { this };
    LogViewport viewport_;
    Backdrop canvas_;
    std::vector<std::unique_ptr<Row>> rows_;
    bool showSteps_ = false;
    bool breathOn_ = false;

    // The pill that jumps back, shown only while the reader has left the
    // bottom (see visibleAreaChanged for how "left" is decided).
    JumpPill jump_;

    // Whether the reader is at the newest line, give or take the slack. Every
    // site that grows the canvas reads this before it lays out; the callback
    // below keeps it true. Starting true: an empty log is at its bottom.
    bool atBottom_ = true;

    // How far above the newest line still counts as "at the bottom". A wheel
    // notch is not a decision to leave - a pill that appears on the first
    // gesture is a second scrollbar.
    static constexpr int kBottomSlack = 24;
};
//
// The endpoint is an OpenAI-compatible /chat/completions URL. A local
// llama.cpp server and a cloud provider are therefore the same three fields
// - endpoint, model, key - with different values, and the key is only sent
// when the user typed one.
//
// The disclosure beside the connection rows. A plain juce::Button is the wrong
// shape here: the shared look-and-feel fills a rounded rectangle for every
// button, which is far too heavy for a 20px caret. This paints the same
// triangle the import report draws for its group headers, so the two read as
// one gesture, and draws it the way the rest of the editor draws glyphs - in
// paint(), from the component's own bounds.
class FoldCaret : public juce::Button
{
public:
    FoldCaret() : juce::Button ("settings fold") {}

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat();

        // Only the triangle is painted, so the button has no chrome of its own
        // and the row keeps its flat look. Hover and press move it up the ink
        // ranks instead of boxing it - and the one alpha left on a glyph is the
        // disabled one, which the contrast rules exempt and which says "off"
        // rather than "less important".
        auto col = isEnabled() ? inkMuted() : inkMuted().withAlpha (0.40f);
        if (down)             col = inkPrimary();
        else if (highlighted) col = inkBody();

        const float cx = r.getCentreX();
        const float cy = r.getCentreY();
        juce::Path caret;
        if (getToggleState())
            caret.addTriangle (cx - 4.5f, cy - 2.5f, cx + 4.5f, cy - 2.5f, cx, cy + 3.5f);
        else
            caret.addTriangle (cx - 2.5f, cy - 4.5f, cx - 2.5f, cy + 4.5f, cx + 4.0f, cy);

        g.setColour (col);
        g.fillPath (caret);
    }

    // The caret is the whole of the control, so it must not be clipped to a
    // smaller hit area than it draws.
    bool hitTest (int, int) override { return true; }
};

// The first thing a new user reads, and the only place that says the page needs
// a model they have to supply. Three lines of monospace in a panel, no buttons:
// the buttons that answer it are the provider row directly above, so the panel
// does not need any of its own.
//
// It hides itself the moment an endpoint is typed, which is the point - a hint
// that stays after it has been taken is a nag.
class ConnectionHint : public juce::Component
{
public:
    void paint (juce::Graphics& g) override
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
        if (! hint_.shown)
            return;

        auto r = getLocalBounds().toFloat();

        // A floating hint is the one surface on this page that is not part of
        // the page, so it is the one that is raised *and* has to say so from
        // inside a busy transcript - hence the full-depth raise rather than the
        // shallow one a card gets.
        if (neu::on())
            neu::raised (g, r, 5.0f, kWidgetBg.withAlpha (0.55f), 1.15f);
        else
        {
            g.setColour (kWidgetBg.withAlpha (0.55f));
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (kBorder.withAlpha (0.8f));
            g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
        }

        r = r.reduced (10.0f, 8.0f);

        g.setColour (inkPrimary());
        g.setFont (valueFont (12.5f));
        g.drawText (juce::String (hint_.title), r.removeFromTop (17.0f),
                    juce::Justification::centredLeft, true);

        // The body is fixed text and is laid out line by line rather than
        // wrapped: it contains a command, and a command that reflows with the
        // window width stops being copyable.
        g.setColour (inkBody());
        g.setFont (labelFont (11.5f));
        const juce::String body (hint_.body);
        int y = r.getY();
        for (const auto& line : juce::StringArray::fromLines (body))
        {
            // Anything indented is the command; the same string, told apart by
            // its own leading spaces, needs no second field to say which it is.
            //
            // It is drawn in the value face rather than a monospace one because
            // the theme has no monospace and inventing a second font family for
            // one line would be the only place in the plugin that used it.
            //
            // And in the primary ink rather than the accent's violet, which was
            // the third thing saying "command" and the only one that cost
            // something: #8f6fd8 is 3.08:1 on this panel, on the one line a
            // first-run reader has to copy correctly. Indent and weight already
            // say it.
            const bool isCommand = line.startsWith ("    ") && line.trim().isNotEmpty();
            g.setColour (inkPrimary());
            g.setFont (isCommand ? valueFont (11.5f) : labelFont (11.5f));
            g.drawText (line, r.getX(), y, r.getWidth(), 15, juce::Justification::centredLeft, true);
            y += 15;
            if (y > r.getBottom() - 2)
                break;
        }
    }

    // The panel is exactly as tall as its own text, so the caller can lay it out
    // without keeping a second copy of the line height.
    static int heightFor (const osai::FirstRunHint& h)
    {
        if (! h.shown)
            return 0;
        return 16 + 17 + 6 + juce::StringArray::fromLines (juce::String (h.body)).size() * 15;
    }

    void set (const osai::FirstRunHint& h)
    {
        const bool changed = h.shown != hint_.shown
                             || h.title != hint_.title
                             || h.body != hint_.body;
        hint_ = h;
        setVisible (h.shown);
        if (changed)
            repaint();
    }

private:
    osai::FirstRunHint hint_;
};

// A dialect badge used to stand where the dropdown's right-hand side is now.
// It printed dialectName() for the address in the field, which made picking
// "gemini" say gemini three times - in the box, in the badge, and again in the
// note - at a cost of 128px on every row. What it covered that nothing else
// does is a hand-typed address containing "claude" or "gemini" being read as
// Anthropic or Gemini while the note still calls it OpenAI-compatible. That was
// judged not worth the pixels; the dropdown already names what was picked.
// Removed 2026-10-02.

// A ComboBox that also reports a right-click.
//
// The saved connections need a way out of the list, and a third button in the
// row would compete for the width the dropdown was introduced to save. A
// right-click on the list is where a list's own entries are edited, and it
// costs no pixels at all.
class ConnectionBox : public juce::ComboBox
{
public:
    ConnectionBox() { setRepaintsOnMouseActivity (true); }   // hover face, see drawComboBox

    std::function<void()> onRightClick;

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (onRightClick)
                onRightClick();
            return;
        }
        juce::ComboBox::mouseDown (e);
    }
};

// Where the page talks, chosen from a list rather than from a row of buttons.
//
// The buttons this replaces were one per provider and split the row between
// them, so the row got narrower with every provider added - six of them would
// be unreadable - and the list could only grow by editing C++ and rebuilding.
// What is here instead is one dropdown of named addresses: the built-ins from
// the provider header, plus whatever the user has saved. A dropdown has one
// width no matter how many entries it holds, which is the whole point.
//
// It never carries the key: a key is the user's, and a preset that filled one
// in would either be someone else's or a placeholder that fails worse than an
// empty field does.
class PresetRow : public juce::Component,
                  public ostheme::SkinAware
{
public:
    // The verdict the note line is currently saying. Only kept so
    // refreshSkinColours() can put the same colour back after a skin change.
    bool noteBad_ = false;
    // One line of the list. `builtin` decides whether it can be forgotten:
    // the shipped entries are code, and forgetting one would only bring it back
    // on the next launch.
    struct Entry
    {
        juce::String label, baseUrl, model, note;
        bool builtin = false;
        bool needsKey = false;
    };

    std::function<void (const Entry&)> onPick;
    std::function<void()> onTest;
    std::function<void()> onSave;
    std::function<void (const juce::String&)> onForget;   // by address

    PresetRow()
    {
        // Item 1 is always "custom": it is what the box shows when the address
        // in the field is not one of the entries, so a hand-typed address reads
        // as itself rather than as whatever was picked last.
        box_.addItem ("custom - type an address below", 1);
        ostheme::skinColour (box_, juce::ComboBox::backgroundColourId, osui::kFieldBg);
        ostheme::skinColour (box_, juce::ComboBox::outlineColourId, kBorder);
        ostheme::skinColour (box_, juce::ComboBox::textColourId, kBodyText);
        ostheme::skinColour (box_, juce::ComboBox::arrowColourId, kAccentVoice.base);
        ostheme::skinColour (box_, juce::ComboBox::focusedOutlineColourId, kAccentVoice.base, 0.6f);
        box_.setTooltip (kCustomNote);
        box_.onChange = [this]
        {
            const int i = box_.getSelectedId() - 2;
            if (syncing_ || i < 0 || i >= (int) entries_.size())
                return;                   // "custom" is a label, not a choice
            if (onPick)
                onPick (entries_[(size_t) i]);
        };
        box_.onRightClick = [this] { showForgetMenu(); };
        addAndMakeVisible (box_);

        addAndMakeVisible (save_);
        save_.setButtonText ("SAVE");
        save_.setTooltip ("Keep this address in the list, under its own name");
        save_.onClick = [this] { if (onSave) onSave(); };

        addAndMakeVisible (test_);
        test_.setButtonText ("TEST");
        test_.setTooltip ("Send one tiny request to check the address answers");
        test_.onClick = [this] { if (onTest) onTest(); };

        note_.setFont (labelFont (11.5f));
        ostheme::skinColour (note_, juce::Label::textColourId, kOffText);
        note_.setJustificationType (juce::Justification::centredLeft);
        note_.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (note_);
    }

    // Rebuilt rather than appended to: an entry can be saved or forgotten at
    // any time, and a ComboBox id is a position - so the two have to be
    // re-derived together or the ids end up pointing at the wrong rows.
    void setEntries (std::vector<Entry> entries)
    {
        entries_ = std::move (entries);

        syncing_ = true;
        box_.clear (juce::dontSendNotification);
        box_.addItem ("custom - type an address below", 1);
        for (int i = 0; i < (int) entries_.size(); ++i)
        {
            const auto& e = entries_[(size_t) i];
            box_.addItem (e.builtin ? e.label : e.label + "  (saved)", i + 2);
        }
        syncing_ = false;
    }

    // Which entry the address in the field belongs to, and what the list's
    // tooltip says about it. Separate from setEntries because
    // this one runs on every keystroke and only reads the list.
    void setCurrentUrl (const juce::String& url)
    {
        int id = 1;
        for (int i = 0; i < (int) entries_.size(); ++i)
            if (entries_[(size_t) i].baseUrl == url)
            {
                id = i + 2;
                break;
            }

        syncing_ = true;
        box_.setSelectedId (id, juce::dontSendNotification);
        syncing_ = false;

        box_.setTooltip (id == 1 ? juce::String (kCustomNote) : entries_[(size_t) (id - 2)].note);

        // The row's right-hand text follows the selection, because an empty
        // stretch where a sentence belongs reads as a broken layout. It also
        // means a connection test's verdict is cleared by the next edit of the
        // address - which is right: the verdict was about the old one.
        setNote (id == 1 ? juce::String (kCustomNote) : entries_[(size_t) (id - 2)].note, false);
    }

    void setNote (const juce::String& s, bool bad)
    {
        note_.setText (s, juce::dontSendNotification);
        noteBad_ = bad;
        // The colour is a ternary on the verdict, so no slot can describe it -
        // the flag is kept so refreshSkinColours() can re-derive the same one
        // instead of guessing.
        note_.setColour (juce::Label::textColourId, bad ? kDanger : kOffText);
    }

    // SkinAware: the note line is coloured by a connection test's verdict, which
    // is runtime state. Kept as a flag so a skin change re-derives the colour the
    // verdict asked for rather than clearing it.
    void refreshSkinColours() override
    {
        note_.setColour (juce::Label::textColourId, noteBad_ ? kDanger : kOffText);
    }

    void setBusy (bool on)
    {
        test_.setEnabled (! on);
        test_.setButtonText (on ? "..." : "TEST");
    }

    // What the picked entry calls itself, for the folded line to print. Id 1 is
    // the "custom" label rather than a connection, so it answers "custom" -
    // which is what a hand-typed address is, and what the box says too.
    juce::String selectedLabel() const
    {
        const int i = box_.getSelectedId() - 2;
        if (i < 0 || i >= (int) entries_.size())
            return "custom";
        return entries_[(size_t) i].label;
    }

    void resized() override
    {
        auto r = getLocalBounds();

        // Fixed widths, in this order, and nothing is split proportionally:
        // that is what stops a seventh connection from narrowing the six before
        // it, which is the failure the buttons had.
        box_.setBounds (r.removeFromLeft (juce::jmin (196, r.getWidth())));
        r.removeFromLeft (osui::metrics::kGapRow);

        test_.setBounds (r.removeFromRight (52));
        r.removeFromRight (osui::metrics::kGapRow);
        save_.setBounds (r.removeFromRight (54));
        r.removeFromRight (osui::metrics::kGapField);
        note_.setBounds (r);
    }

private:
    static constexpr const char* kCustomNote =
        "any address the page does not already know is treated as OpenAI-compatible";

    void showForgetMenu()
    {
        juce::PopupMenu menu;
        juce::StringArray urls;          // parallel to the ids handed to the menu
        for (int i = 0; i < (int) entries_.size(); ++i)
        {
            const auto& e = entries_[(size_t) i];
            if (e.builtin)
                continue;
            menu.addItem (urls.size() + 1, "forget  " + e.label);
            urls.add (e.baseUrl);
        }

        if (urls.isEmpty())
            return;                      // nothing of the user's is in the list

        // The address is captured by value and the component by SafePointer:
        // the menu outlives this call, and an entry list that changed while it
        // was open would make a positional id point at the wrong row.
        osui::menu::show (menu, box_,
                          [safe = juce::Component::SafePointer<PresetRow> (this), urls] (int choice)
        {
            if (safe != nullptr && choice > 0 && choice <= urls.size() && safe->onForget)
                safe->onForget (urls[choice - 1]);
        });
    }

    std::vector<Entry> entries_;
    ConnectionBox box_;
    juce::TextButton save_ { "SAVE" }, test_ { "TEST" };
    juce::Label note_;
    bool syncing_ = false;
};

// The line a folded connection block shows, as a surface rather than a sentence.
//
// It used to be a Label reading "chat: https://api.deepseek.com     audio: off"
// - the summary of a form, printed in the form's own voice. What a folded block
// owes the eye is a *state*: which service this page talks to and where it
// lives. So this is drawn rather than typed - a state dot, the name of the
// picked service, its address in a quieter voice, and a chevron on the right.
//
// Three facts, not five. The audio service and an "edit" affordance were
// dropped from this row on 2026-11-12: the row is one question, and a word for
// how to change the answer sat next to the answer itself and read as a third
// service name.
//
// The whole row is the click target, which is why the chevron is painted rather
// than placed: a button in that corner would be a second target for one gesture.
class ConnSummary : public juce::Component
{
public:
    std::function<void()> onClick;

    void set (const juce::String& chatName, const juce::String& chatUrl,
              const juce::String& soundName, const juce::String& soundUrl)
    {
        if (chatName == chatName_ && chatUrl == chatUrl_
            && soundName == soundName_ && soundUrl == soundUrl_)
            return;

        chatName_ = chatName;
        chatUrl_ = chatUrl;
        soundName_ = soundName;
        soundUrl_ = soundUrl;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)

        const auto bounds = getLocalBounds();
        if (bounds.isEmpty())
            return;

        // A shallow raise, not the full-depth one a floating hint gets: this is
        // a strip in the page's own column, and the depth is what says "on the
        // page" rather than "over it". Hover deepens it, which is the only
        // thing on this row that moves.
        const auto surface = bounds.toFloat().reduced (0.0f, 1.5f);
        const juce::Colour fill = kCardBg.withAlpha (hover ? 0.9f : 0.5f);

        if (neu::on())
            neu::raised (g, surface, 4.0f, fill, hover ? 0.8f : 0.5f);
        else
        {
            g.setColour (fill);
            g.fillRoundedRectangle (surface, 4.0f);
            g.setColour (kBorder.withAlpha (hover ? 0.5f : 0.3f));
            g.drawRoundedRectangle (surface.reduced (0.5f), 4.0f, 1.0f);
        }

        auto row = bounds.reduced (8, 0);

        // The dot is the only coloured thing here, and it is coloured by whether
        // there is a chat address at all. An address that is filled in is the
        // normal case and has nothing to announce; "nothing configured" is the
        // one thing the folded line exists to report.
        const bool configured = chatUrl_.isNotEmpty();
        auto dot = row.removeFromLeft (17).withSizeKeepingCentre (8, 8);
        // The accent stays: this is a mark, not a word, and 3.08:1 clears the
        // 3:1 a graphic needs. What it must not be is 0.4 of the muted ink -
        // "nothing configured" is the one thing this line exists to report.
        g.setColour (configured ? kAccentVoice.base : inkMuted());
        g.fillEllipse (dot.toFloat());

        // The chevron is what is left of the affordance. "edit" was forty-two
        // pixels of a word for a gesture the whole row already accepts, and the
        // audio service was a third name on a line whose one job is to answer
        // "what am I talking to" - together they made the way in read as a
        // third service. A nine-pixel triangle says "there is more under this
        // line" for a sixteenth of the width, and it is the same triangle the
        // row's own caret draws when the block is open.
        auto chevron = row.removeFromRight (16);

        // The name at full size and bold: it is the answer to "what am I talking
        // to", which is the question a folded line exists to answer.
        g.setFont (valueFont (12.5f));
        const juce::String name = chatName_.isEmpty() ? juce::String ("not set") : chatName_;
        const int nameW = juce::jmin (row.getWidth(),
                                      (int) std::ceil (g.getCurrentFont().getStringWidthFloat (name)) + 4);
        g.setColour (configured ? inkPrimary() : inkMuted());
        g.drawText (name, row.removeFromLeft (nameW), juce::Justification::centredLeft, false);
        row.removeFromLeft (10);

        g.setFont (labelFont (11.5f));
        g.setColour (inkMuted());
        // The host without its scheme: a scheme is traffic between programs,
        // and this line is read by a person.
        juce::String host = chatUrl_;
        const int schemeEnd = host.indexOf ("://");
        if (schemeEnd > 0)
            host = host.substring (schemeEnd + 3);
        g.drawText (host.isEmpty() ? juce::String ("no address yet") : host,
                    row, juce::Justification::centredLeft, true);

        // Painted from the component's own bounds, the way FoldCaret does it,
        // so the two triangles are the same gesture in the same voice. A button
        // here would be a second click target on a row that is already one.
        const float cx = (float) chevron.getCentreX();
        const float cy = (float) chevron.getCentreY();
        juce::Path caret;
        caret.addTriangle (cx - 4.0f, cy - 1.5f, cx + 4.0f, cy - 1.5f, cx, cy + 3.0f);
        g.setColour (hover ? inkBody() : inkMuted());
        g.fillPath (caret);
    }

    void mouseEnter (const juce::MouseEvent&) override
    {
        if (! hover) { hover = true; repaint(); }
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        if (hover) { hover = false; repaint(); }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (onClick != nullptr && getLocalBounds().contains (e.getPosition()))
            onClick();
    }

private:
    juce::String chatName_, chatUrl_, soundName_, soundUrl_;
    bool hover = false;
};

class AiPage : public juce::Component,
               public ostheme::SkinAware,
               private juce::Thread,
               private juce::Timer,
               private juce::ComponentListener
{
public:
    AiPage (ErraSynthAudioProcessor& processorIn, ControlServer& serverIn)
        : juce::Thread ("errasynth-ai"), processor_ (processorIn), server_ (serverIn),
          session_ (processorIn.aiSession())
    {
        buildTools();

       #if JUCE_WINDOWS || JUCE_MAC || JUCE_LINUX
        for (auto* b : { &inside_, &outside_ })
        {
            addAndMakeVisible (*b);
            ostheme::skinColour (*b, juce::TextButton::buttonColourId, osui::kFieldBg);
            ostheme::skinColour (*b, juce::TextButton::textColourOffId, osui::kHeadingText);
        }
        inside_.onClick = [this] { setSettingsOpen (true); };
        inside_.setTooltip ("Use your own API endpoint, model and key to chat in ErraSynth");
        outside_.onClick = [this] { openAgent(); };
        outside_.setTooltip ("Copy a prompt for your desktop agent or connect an MCP host. No API key here.");
       #endif

        addAndMakeVisible (status_);
        status_.setFont (labelFont (11.5f));
        ostheme::skinColour (status_, juce::Label::textColourId, kOffText);
        // Empty at rest. The line is where "thinking...", an error and a wait
        // for consent appear; a word announcing that nothing is happening was
        // on every screenshot of this page and said only that.
        status_.setText ({}, juce::dontSendNotification);

        addAndMakeVisible (dots_);
        dots_.setVisible (false);

        addAndMakeVisible (log_);
        addAndMakeVisible (process_);
        // Named for what it does rather than for the word the transcript uses
        // for its rows. It is a reading preference, not a property of the
        // page's main surface, so it lives in the fold with the other
        // preferences - see resized().
        process_.setButtonText ("show tool steps");
        ostheme::skinColour (process_, juce::ToggleButton::textColourId, inkBody());
        ostheme::skinColour (process_, juce::ToggleButton::tickColourId, kAccentVoice.base);
        ostheme::skinColour (process_, juce::ToggleButton::tickDisabledColourId, inkMuted());
        process_.setToggleState (UiSettings::get().aiShowProcess(), juce::dontSendNotification);
        process_.onClick = [this]
        {
            UiSettings::get().setAiShowProcess (process_.getToggleState());
            log_.setShowSteps (process_.getToggleState());
        };
        log_.setShowSteps (process_.getToggleState());

        addAndMakeVisible (input_);
        input_.setMultiLine (false, false);
        input_.setReturnKeyStartsNewLine (false);
        input_.setFont (labelFont (15.5f));
        //  The composer stands *on* the chat well rather than being cut into a
        //  page, and the well is already fieldBg - so a fieldBg composer was a
        //  rounded outline with the same colour on both sides of it, which is
        //  to say no field at all: measured off the running build, the well and
        //  the input both came back (217,223,234). The card surface is the one
        //  sheet this page has, and spending it here gives the page its two
        //  edges back - the connection strip above the well and the composer
        //  below it are the raised things, and the transcript between them is
        //  the one that is sunk. Which is also what makes the placeholder
        //  readable: kOffText is a step up when the ground under it moves from
        //  the well to the sheet.
        ostheme::skinColour (input_, juce::TextEditor::backgroundColourId, osui::kCardBg);
        ostheme::skinColour (input_, juce::TextEditor::textColourId, kBodyText);
        ostheme::skinColour (input_, juce::TextEditor::outlineColourId, kBorder);
        input_.onReturnKey = [this] { send(); };

        addAndMakeVisible (send_);
        send_.setButtonText ("SEND");
        applySendSkin (false);
        send_.onClick = [this]
        {
            // One button, two jobs, and which job is decided by the same fact
            // that drew the label: whether there is work to stop.
            if (stopping_ || isThreadRunning())
                stopWork();
            else
                send();
        };

        // The disclosure for the two connection rows. The caret is painted from
        // the toggle state rather than being a text glyph, and the same triangle
        // appears on the import report's group headers - so opening a group and
        // opening the settings read as the same gesture.
        addAndMakeVisible (settingsFold_);
        settingsFold_.setTooltip ("Show or hide the connection settings");
        // A Button does not flip its own state unless it is told to; without
        // this the click runs the handler with the old value and the row never
        // folds. The toggle state is the single source of truth for the fold,
        // which is also what the caret is painted from.
        settingsFold_.setClickingTogglesState (true);
        settingsFold_.setToggleState (UiSettings::get().aiSettingsOpen(),
                                      juce::dontSendNotification);
        settingsFold_.onClick = [this]
        {
            setSettingsOpen (settingsFold_.getToggleState());
        };
        // The stored preference is applied once, at the end of this constructor
        // - not here, because the rows it hides have not been added yet. See
        // the note down there.

        // The folded line is a click target of its own as well as the caret's,
        // so the same gesture opens the block from either state. A 20px triangle
        // is a thing to aim at and the row is what the click is about.
        addChildComponent (summary_);
        summary_.onClick = [this]
        {
            setSettingsOpen (! settingsOpen_);
        };

        // Group headers and field labels. Labels rather than text painted out of
        // resized()'s own arithmetic: a second copy of the geometry kept in the
        // painter is a copy that drifts away from the layout.
        // Lower case like the field labels below them: the group header names a
        // region, and a header that shouts competes with the fields under it.
        chatGroup_.setText ("chat", juce::dontSendNotification);
        soundGroup_.setText ("sound", juce::dontSendNotification);
        for (auto* group : { &chatGroup_, &soundGroup_ })
        {
            addAndMakeVisible (*group);
            group->setFont (labelFont (11.0f));
            ostheme::skinColour (*group, juce::Label::textColourId, kAccentVoice.base, 0.9f);
            group->setJustificationType (juce::Justification::centredLeft);
            group->setInterceptsMouseClicks (false, false);
        }

        // Lower case on purpose: these name the field they sit next to, and a
        // label that shouts competes with the group header above it.
        urlLbl_.setText ("url", juce::dontSendNotification);
        modelLbl_.setText ("model", juce::dontSendNotification);
        keyLbl_.setText ("key", juce::dontSendNotification);
        genUrlLbl_.setText ("url", juce::dontSendNotification);
        genModelLbl_.setText ("model", juce::dontSendNotification);
        genKeyLbl_.setText ("key", juce::dontSendNotification);
        for (auto* field : { &urlLbl_, &modelLbl_, &keyLbl_,
                             &genUrlLbl_, &genModelLbl_, &genKeyLbl_ })
        {
            addAndMakeVisible (*field);
            field->setFont (labelFont (11.5f));
            ostheme::skinColour (*field, juce::Label::textColourId, kOffText);
            field->setJustificationType (juce::Justification::centredRight);
            field->setInterceptsMouseClicks (false, false);
        }

        // ---- the connections, above the fields they fill in ----
        //
        // There is one field a user cannot guess (the address) and most of the
        // services they might point at have a fixed address, so the shortest
        // path from "AI tab" to "a reply" is a list they pick from. The row
        // sits above the fields rather than beside them so the choice and its
        // effect are in the same column of the page.
        addAndMakeVisible (presets_);
        presets_.onPick = [this] (const PresetRow::Entry& p)
        {
            // The preset supplies no key. Resolve the binding before returning
            // from the click, even if an editor notification is still queued.
            endpointEditor_.setText (p.baseUrl, juce::dontSendNotification);
            modelEditor_.setText (p.model, juce::dontSendNotification);
            // setText with dontSendNotification skips onTextChange, so the
            // settings file and the summary have to be told by hand - otherwise
            // the pick looks like it worked and is forgotten on the next launch.
            chatFields_.sync();
            UiSettings::get().setAiEndpoint (p.baseUrl);
            UiSettings::get().setAiModel (p.model);
            refreshSummary();
            refreshHint();
            presets_.setCurrentUrl (p.baseUrl);
            presets_.setNote (p.note
                                  + (p.needsKey && keyEditor_.isEmpty() ? " - enter key" : ""),
                              false);
        };
        presets_.onTest = [this] { testConnection(); };
        presets_.onSave = [this] { saveCurrentConnection(); };
        presets_.onForget = [this] (const juce::String& url)
        {
            // The list is the settings file's, so forgetting is too: this is the
            // one thing about a connection that is not a preference.
            const juce::String gone = url;
            UiSettings::get().removeAiConnection (gone);
            refreshConnections();
            presets_.setNote ("forgot " + gone, false);
        };

        addChildComponent (hint_);

        // The three connection fields. The endpoint may be a base URL (the
        // /v1/chat/completions suffix is added for you) or the full path.
        for (auto* ed : { &endpointEditor_, &modelEditor_, &keyEditor_ })
        {
            addAndMakeVisible (ed);
            ed->setMultiLine (false, false);
            ed->setFont (labelFont (13.0f));
            ostheme::skinColour (*ed, juce::TextEditor::backgroundColourId, osui::kFieldBg);
            ostheme::skinColour (*ed, juce::TextEditor::textColourId, kBodyText);
            ostheme::skinColour (*ed, juce::TextEditor::outlineColourId, kBorder);
        }
        keyEditor_.setPasswordCharacter (L'*');

        endpointEditor_.setText (UiSettings::get().aiEndpoint(), juce::dontSendNotification);
        modelEditor_.setText (UiSettings::get().aiModel(), juce::dontSendNotification);
        // Test hook: a saved endpoint would win over the mock's 127.0.0.1:8080,
        // and a test must not depend on (or spend) the user's cloud account.
        // Read through envUtf8 like every other text-valued variable: a URL is
        // ASCII in practice, but the rule is the rule, and one exception is how
        // the next Chinese sentence ends up mojibake.
        const juce::String forcedEndpoint = osai::envUtf8 ("ERRA_SYNTH_AI_ENDPOINT");
        if (forcedEndpoint.isNotEmpty())
            endpointEditor_.setText (forcedEndpoint, juce::dontSendNotification);
        // The list is built after the fields, because the field is what decides
        // which entry reads as selected - and after the test hook, so a forced
        // endpoint is reflected rather than the shipped one.
        refreshConnections();
        endpointEditor_.onTextChange = [this]
        {
            chatFields_.sync();
            UiSettings::get().setAiEndpoint (endpointEditor_.getText());
            refreshSummary();
            refreshHint();
            // Typing an address that is in the list has to select it, and one
            // that is not has to fall back to "custom" - otherwise the box keeps
            // showing a service the page is no longer pointing at.
            presets_.setCurrentUrl (endpointEditor_.getText().trim());
        };
        modelEditor_.onTextChange = [this]
        { UiSettings::get().setAiModel (modelEditor_.getText()); };
        keyEditor_.onTextChange = [this] { chatFields_.sync(); };

        // The sound-generation connection, and the ceiling on one request.
        for (auto* ed : { &genEndpointEditor_, &genModelEditor_, &genKeyEditor_ })
        {
            addAndMakeVisible (ed);
            ed->setMultiLine (false, false);
            ed->setFont (labelFont (13.0f));
            ostheme::skinColour (*ed, juce::TextEditor::backgroundColourId, osui::kFieldBg);
            ostheme::skinColour (*ed, juce::TextEditor::textColourId, kBodyText);
            ostheme::skinColour (*ed, juce::TextEditor::outlineColourId, kBorder);
        }
        refreshSkinColours();
        genKeyEditor_.setPasswordCharacter (L'*');

        genEndpointEditor_.setText (UiSettings::get().genEndpoint(), juce::dontSendNotification);
        genModelEditor_.setText (UiSettings::get().genModel(), juce::dontSendNotification);
        // The same test hook the chat endpoint has, for the same reason: a test
        // must point at a stub, not at whatever the user has configured.
        const juce::String forcedGenEndpoint = osai::envUtf8 ("ERRA_SYNTH_GEN_ENDPOINT");
        if (forcedGenEndpoint.isNotEmpty())
            genEndpointEditor_.setText (forcedGenEndpoint, juce::dontSendNotification);
        audioFields_.sync();
        genEndpointEditor_.onTextChange = [this]
        {
            audioFields_.sync();
            UiSettings::get().setGenEndpoint (genEndpointEditor_.getText());
            refreshSummary();
            // Which kind of place this address is follows the address, the same
            // way the chat row's dropdown does: a typed address is never
            // described by a pick that has stopped being true.
            refreshGenCurrent();
        };
        genModelEditor_.onTextChange = [this]
        { UiSettings::get().setGenModel (genModelEditor_.getText()); };
        genKeyEditor_.onTextChange = [this]
        { audioFields_.sync(); };

        // The audio row leads with a dropdown of its own - two entries that are
        // code, "local" and "custom", plus whatever one SAVE has kept.
        //
        // There is no TEST button on this row, deliberately: the chat row's test
        // is one tiny request with a token cap, while testing an audio model
        // means asking it to generate something, which is a different order of
        // cost for the answer "does this address exist".
        addAndMakeVisible (genBox_);
        ostheme::skinColour (genBox_, juce::ComboBox::backgroundColourId, osui::kFieldBg);
        ostheme::skinColour (genBox_, juce::ComboBox::outlineColourId, kBorder);
        ostheme::skinColour (genBox_, juce::ComboBox::textColourId, kBodyText);
        ostheme::skinColour (genBox_, juce::ComboBox::arrowColourId, kAccentVoice.base);
        ostheme::skinColour (genBox_, juce::ComboBox::focusedOutlineColourId, kAccentVoice.base, 0.6f);
        genBox_.setTooltip ("Where the sound-generation model lives");
        genBox_.onChange = [this]
        {
            if (genSyncing_)
                return;
            const int id = genBox_.getSelectedId();
            if (id == 2)
            {
                // "local" is the same address the chat row's local entry fills
                // in - one machine, one convention, and a user whose server is
                // somewhere else edits the field, which is right there.
                genEndpointEditor_.setText (kLocalGenUrl, false);
                genEndpointEditor_.onTextChange();
            }
            else if (id > 2)
            {
                const auto& conns = UiSettings::get().genConnections();
                const size_t i = (size_t) (id - 3);
                if (i < conns.size())
                {
                    genEndpointEditor_.setText (conns[i].baseUrl, false);
                    genModelEditor_.setText (conns[i].model, false);
                    genEndpointEditor_.onTextChange();
                    genModelEditor_.onTextChange();
                }
            }
        };
        genBox_.onRightClick = [this] { showGenForgetMenu(); };
        refreshGenConnections();

        addAndMakeVisible (genSecondsLabel_);
        // "cap", not "cap s": the label now sits in a row of labels, and the
        // unit belongs in the field's tooltip. What it is for has not changed -
        // it is what stops "8" being read as a port or a version.
        genSecondsLabel_.setText ("cap", juce::dontSendNotification);
        genSecondsLabel_.setFont (labelFont (11.5f));
        ostheme::skinColour (genSecondsLabel_, juce::Label::textColourId, kOffText);
        genSecondsLabel_.setJustificationType (juce::Justification::centredRight);

        addAndMakeVisible (genSeconds_);
        genSeconds_.setMultiLine (false, false);
        genSeconds_.setFont (labelFont (13.0f));
        genSeconds_.setJustification (juce::Justification::centred);
        ostheme::skinColour (genSeconds_, juce::TextEditor::backgroundColourId, osui::kFieldBg);
        ostheme::skinColour (genSeconds_, juce::TextEditor::textColourId, kBodyText);
        ostheme::skinColour (genSeconds_, juce::TextEditor::outlineColourId, kBorder);
        genSeconds_.setText (juce::String (UiSettings::get().genMaxSeconds()),
                             juce::dontSendNotification);
        genSeconds_.onTextChange = [this]
        {
            const int n = genSeconds_.getText().getIntValue();
            if (n > 0)
                UiSettings::get().setGenMaxSeconds (n);
        };

        // ---- the notes row ----
        // The agent keeps a file of what it has learned about this user, and
        // this row is the whole of its interface: how much is in it, a way to
        // open it, and a way to throw it away. Reading and editing happen in the
        // user's own editor, which is the point of it being a file rather than
        // another field.
        addAndMakeVisible (notesLabel_);
        notesLabel_.setFont (labelFont (11.5f));
        ostheme::skinColour (notesLabel_, juce::Label::textColourId, kOffText);

        addAndMakeVisible (notesOpen_);
        notesOpen_.setTooltip ("Open the agent's notes about you in your file manager");
        notesOpen_.onClick = [this] { openNotes(); };

        addAndMakeVisible (notesClear_);
        notesClear_.setTooltip ("Delete every note the agent has written; asks twice");
        notesClear_.onClick = [this] { clearNotes(); };

        refreshNotesRow();

        // ---- the consent bar ----
        // Only visible while a request is waiting. The model cannot call the
        // service on its own: it asks, this appears, and nothing is sent until
        // the user says so.
        addChildComponent (genBar_);
        genBar_.setFont (labelFont (13.0f));
        ostheme::skinColour (genBar_, juce::Label::textColourId, kAccentVoice.base);
        genBar_.setJustificationType (juce::Justification::centredLeft);

        addChildComponent (genAllow_);
        genAllow_.setButtonText ("GENERATE");
        genAllow_.onClick = [this] { resolveGeneration (true); };

        addChildComponent (genDeny_);
        genDeny_.setButtonText ("USE SYNTH");
        genDeny_.onClick = [this] { resolveGeneration (false); };

        // ---- the undo bar ----
        // A notice shields earlier history when a turn has no restorable changes.
        addChildComponent (undoBar_);
        undoBar_.setComponentID ("aiUndo");
        undoBar_.onClick = [this] { doUndo(); };

        // ---- new conversation ----
        // Beside the field it applies to, because "start again" is a statement
        // about what you are typing. It asks twice: the conversation is kept on
        // disk, so nothing is destroyed, but the transcript on screen is the only
        // record of where you were in it.
        addChildComponent (review_);
        review_.onLayout = [this] { resized(); };
        addChildComponent (waves_.view);
        waves_.view.onHeightChanged = [this]
        {
            waves_.view.setVisible (waves_.view.preferredHeight() > 0);
            resized();
        };
        waves_.undoChanged = [this] { refreshUndoBar(); };
        waves_.report = [this] (juce::String text) { push (AiLog::Kind::note, text); };
       #if ! ERRA_FX_ONLY
        addAndMakeVisible (waveExample_);
        waveExample_.setComponentID ("waveExample");
        waveExample_.setTooltip ("对比当前 OSC 1 波表的三档相位弯曲，保留原有帧和调制。无需连接模型。");
        waveExample_.onClick = [this]
        {
            if (! stopping_ && ! isThreadRunning())
                openComparison (WaveProposal::example());
        };
       #endif
        addAndMakeVisible (newChat_);
        newChat_.setTooltip ("Start a new conversation; this one is kept on disk");
        newChat_.onClick = [this] { startNewConversation(); };

        // ★ 2026-10-15: the greeting is not a row any more.
        //
        // It was a Kind::note at the top of the transcript. A note dies with the
        // first exchange, so what it actually did was leave the page's opening
        // state as one grey sentence floating in a large empty well - and it was
        // also the reason the log could never be empty enough to say anything
        // else. The welcome block behind the rows says the same thing in the
        // space that is empty until someone talks, and it can offer the three
        // routes the persona actually sends the model down.
        //
        // A row is someone speaking. Nobody has spoken yet.
        log_.onSuggest = [this] (const juce::String& s)
        {
            input_.setText (s, juce::dontSendNotification);
            input_.moveCaretToEnd();
            input_.grabKeyboardFocus();
        };

        refreshHint();

        // ERRA_SYNTH_AI_SEND puts the first message straight into the loop, the
        // same way ERRA_SYNTH_TAB lands on a page: a state a test cannot
        // reliably type its way into is a state it should be able to ask for.
        // Synthetic clicks open the chat and focus the editor fine, but posted
        // WM_CHAR text is at the mercy of the key hook, and a flaky inject is
        // worse than an honest hook.
        //
        // envUtf8, not getenv: the page's main input is Chinese, and this hook
        // read it back as GBK bytes decoded as UTF-8 - so a probe asking
        // "把 Filter 1 的截止频率设到 900 Hz" handed the model "°Ñ Filter 1 µÄ...".
        // The model noticed before I did; its own thinking said "mojibake -
        // likely GBK-encoded Chinese".
        const juce::String seeded = osai::envUtf8 ("ERRA_SYNTH_AI_SEND");
        if (seeded.isNotEmpty())
        {
            input_.setText (seeded, juce::dontSendNotification);
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
            {
                if (safe != nullptr)
                    safe->send();
            });
        }

        // ERRA_SYNTH_AI_STOP_MS presses STOP on its own, that many milliseconds
        // after the question goes out.
        //
        // Same contract as the hook above, for the same reason: stopping needs a
        // click on a button that only exists while a turn is running, at a moment
        // that depends on how fast the stream is - a state a test cannot type its
        // way into. What made it worth a hook is that the half-round it leaves
        // behind is the case with the least coverage: the thought exists, no
        // answer does, and until now nothing wrote it down.
        const juce::String stopAfter = osai::envUtf8 ("ERRA_SYNTH_AI_STOP_MS");
        if (stopAfter.getIntValue() > 0)
            juce::Timer::callAfterDelay (stopAfter.getIntValue(),
                                         [safe = juce::Component::SafePointer (this)]
                                         {
                                             if (safe != nullptr)
                                                 safe->stopWork();
                                         });

        // Last, once every child has been added. addAndMakeVisible is
        // addChildComponent followed by setVisible (true), so a fold applied
        // earlier in this constructor is undone by the next row that adds
        // itself: that is how a page left folded came back with its dropdown
        // showing and its note printed over the summary. Applying the stored
        // state here - after the last add, before the timer - is what makes
        // "folded" survive a restart.
        //
        // A page that has never been pointed anywhere opens regardless of the
        // stored state, because a folded line can report a configured service
        // and cannot fill one in. That is the one case the fold is not an
        // improvement on, and it is a case this is the only place that can see.
        const bool neverConfigured = endpointEditor_.getText().trim().isEmpty()
                                     && genEndpointEditor_.getText().trim().isEmpty();
        const int forced = forcedFold();
        const bool wantOpen = forced >= 0 ? forced == 1
                                         : (neverConfigured || UiSettings::get().aiSettingsOpen());

        // A page that comes up folded does not animate into it - the same rule
        // the cards keep, that a thing born in a state has no earlier state to
        // come from. Setting foldT_ here is what makes the call below a jump
        // rather than a slide the user watches on every launch.
        foldT_ = wantOpen ? 1.0f : 0.0f;
        applySettingsFold (wantOpen);

        // The conversation may already exist: it was loaded with the project, or
        // this is the window being reopened while the plugin kept running. Either
        // way the transcript is drawn from it before the first frame, so reopening
        // the window looks like coming back to the conversation rather than like
        // starting one.
        seenGeneration_ = session_.generation();
        restoreTranscript();
        refreshUndoBar();

        startTimerHz (15);
    }

    void refreshSkinColours() override
    {
        input_.setTextToShowWhenEmpty ("ask the synth something...", kOffText);
        endpointEditor_.setTextToShowWhenEmpty ("http://127.0.0.1:8080  (local / OpenAI-compatible)",
                                                kOffText);
        modelEditor_.setTextToShowWhenEmpty ("model name", kOffText);
        chatFields_.show (kOffText);
        genEndpointEditor_.setTextToShowWhenEmpty ("sound generation: endpoint (blank = off)",
                                                   kOffText);
        genModelEditor_.setTextToShowWhenEmpty ("model", kOffText);
        audioFields_.show (kOffText);
    }

    void visibilityChanged() override
    {
        if (! isShowing()) { waves_.stopListening(); review_.stop(); }
    }

    ~AiPage() override
    {
        // Order is the whole fix here, and it is worth stating as a rule because
        // this destructor runs on the message thread - the thread the host pumps
        // its own messages on. Every step that can *release* a blocked worker has
        // to run before any step that *waits* for one, or the wait is a frozen
        // host. Removing the plugin from a rack used to freeze FL Studio for
        // minutes, and this is why: the waits below had no release in front of
        // them that could reach a thread parked on a socket. The generation
        // bridge only set a flag a blocked read cannot see, the chat abort was
        // issued after the joins rather than before them, and the connection
        // test's provider was a local object nobody outside its own thread held.
        //
        //   1. cut the sockets. All three cancel by closing the live stream,
        //      which is the only thing a read already blocked on it can see.
        //   2. release the consent gate, or the generation worker stays parked
        //      on a question nobody can answer any more.
        //   3. only then wait.
        ERRA_TRACE ("  ~AiPage enter");
        stopTimer();
        review_.stop();
        waves_.view.onHeightChanged = nullptr;
        waves_.close();
        waveOrigin_.reset();

        // As early as it can be set, and earlier than stopThread would set it.
        // The flag is what the tool loop reads between two tools, so every step
        // between here and the join below - a generation cancel, a join on the
        // connection test - is a chance for the worker to start winding down
        // instead of starting one more tool. It does not reach a tool that is
        // already running; nothing does, which is what the timeout below is
        // about.
        signalThreadShouldExit();

        // Detach from the window before anything else. A listener left on a
        // component that outlives this one is a dangling pointer the moment
        // this returns, and the destructor is the last chance to ask for
        // removal - the window is what outlives a page.
        if (auto* top = tracedTop_.getComponent())
            top->removeComponentListener (this);

        genBridge_->cancel();
        ERRA_TRACE ("  ~AiPage generation bridge cancelled");
        chatProvider_.abort();      // in case a stop never came
        ERRA_TRACE ("  ~AiPage chat provider aborted");

        {
            std::shared_ptr<osai::AIProvider> testing;
            {
                const juce::ScopedLock sl (testProviderLock_);
                testing = testProvider_.lock();
            }

            // Off this thread on purpose, and for the same reason FxBridge does
            // it: abort() takes the internal lock the connect path holds, so
            // calling it inline could wait out a connect - on the message
            // thread, which is the freeze being removed. The shared_ptr is the
            // keep-alive; nothing waits for this thread.
            if (testing != nullptr)
                juce::Thread::launch ([testing] { testing->abort(); });
        }

        // A worker parked on the consent gate has to be let go before the join,
        // or stopThread waits out its whole timeout on a question nobody can
        // answer any more. Answering it "declined" is honest: the user never
        // said yes, so nothing is generated.
        {
            const juce::ScopedLock sl (genLock_);
            if (genPending_ != nullptr && ! genAnswered_)
            {
                genAnswered_ = true;
                genApproved_ = false;
                genAnswer_.signal();
            }
        }

        // A connection test may be parked on a socket; the thread owns its own
        // provider, so joining is the only way to be sure it is done touching
        // this page before the members below it are destroyed. The abort above
        // is what makes this join return promptly instead of at the socket
        // timeout.
        if (testThread_.joinable())
        {
            ERRA_TRACE_BEGIN ("  ~AiPage joining the connection-test thread");
            testThread_.join();
            ERRA_TRACE ("  ~AiPage connection-test thread joined");
        }

        // Above the chat provider's socket timeout (10 s, AIProvider.h), and
        // that is the point of the number. stopThread() does not just give up
        // when it runs out - it kills the thread (juce_Thread.cpp:229-241, whose
        // own comment calls it "very bad karma ... bound to be locks and events
        // left in silly states"), and a thread killed mid-socket-read is the
        // shape that turns a wait into a deadlock. With the abort above landing,
        // this returns in well under a second.
        //
        // That abort only started reaching the connect on 2026-10-07. Until
        // then the one case it could not touch was a worker inside
        // createInputStream, waiting for response headers: the stream did not
        // exist yet, so there was nothing to cancel, and this ceiling was set
        // deliberately above the socket timeout so that worker would exit on its
        // own rather than be shot in the head one second early. The cost of that
        // arrangement was a host that froze for the full timeout, which is what
        // "removing the plugin from a rack freezes FL Studio" turned out to be.
        //
        // AIProvider::send() now builds the WebInputStream itself and publishes
        // it before connect(), so cancel() reaches a connect in progress and the
        // worker stops in milliseconds. Measured through the real host sequence
        // (tools/vst2_close_probe.c + tools/vst2_ai_close_probe.py, a silent stub
        // parking the worker exactly where the abort could not reach it), this
        // step went from dt=+9062 ms on the host thread to dt=+16 ms.
        ERRA_TRACE_BEGIN ("  ~AiPage stopThread (chat worker)");
        if (! stopThread (15000))
        {
            // Returning false is not "gave up waiting": JUCE kills the thread by
            // force at that point (juce_Thread.cpp:245-277, whose own comment
            // calls it "very bad karma", because a thread shot mid-call strands
            // whatever lock it held). Nothing left in this destructor can undo
            // it - the members are about to be freed around a dead thread. The
            // note exists so the crash that follows has a cause on record
            // instead of looking like a random one.
            //
            // The shape that makes this reachable: the worker is inside
            // executeTool, where abort() has no socket to cut and the exit flag
            // is not read at all - so a tool that runs longer than 15 s wins.
            // Removing the wait from the message thread is the fix; see
            // docs/AI_GUIDANCE_DESIGN.md, section 17.
            ERRA_TRACE ("  ~AiPage chat worker KILLED by force - a stranded lock is possible");
        }
        ERRA_TRACE ("  ~AiPage chat worker stopped");

        // The worker's own guard does not run when the line above had to kill it
        // by force - a thread shot mid-call unwinds nothing - so a note it was
        // holding would keep sounding with no page left to release it. This is
        // the only place that covers that shape, and the last one: the notes are
        // held by the engine, which outlives the editor by exactly this long.
        if (server_.releaseHeldNotes() > 0)
            ERRA_TRACE ("  ~AiPage released notes the page was still holding");

        ERRA_TRACE ("  ~AiPage exit");
    }

    void paint (juce::Graphics& g) override
    {
        ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
        g.fillAll (kPageBg);
    }

    // Fold the two connection rows away, leaving the disclosure and a one-line
    // summary of what is configured.
    //
    // Nothing is cleared when they fold - the fields keep their text and their
    // onTextChange handlers, so a fold is a display choice and never an edit.
    // The summary line replaces them because a folded strip that says nothing
    // would leave the user unable to tell a configured page from an empty one
    // without unfolding it.
    // The fold has one entry point because it has two targets: the caret and the
    // folded line both toggle it, and each has to leave the other agreeing. The
    // caret owns the toggle state - it is what the caret is painted from - so it
    // is set here rather than in two click handlers that could drift apart.
   #if JUCE_WINDOWS || JUCE_MAC || JUCE_LINUX
    void openAgent()
    {
        waves_.stopListening();
        if (! external_ || external_->bridgeLocationChanged())
        {
           #if JUCE_WINDOWS
            external_ = std::make_unique<AgentPanel> (&server_);
           #else
            external_ = std::make_unique<posixagent::Panel> (&server_, ErraSynthAudioProcessor::erraSynthFactoryModulesDir());
           #endif
            addChildComponent (*external_);
        }
        external_->setBounds (getLocalBounds().withTrimmedTop (review_.heightNeeded()));
        external_->setVisible (true);
        external_->toFront (true);
    }
   #endif

    void setSettingsOpen (bool open)
    {
        settingsFold_.setToggleState (open, juce::dontSendNotification);
        UiSettings::get().setAiSettingsOpen (open);
        applySettingsFold (open);
    }

    // Which state the block comes up in, for a test that cannot reach it by
    // hand: settings.json can hold either value, and the never-configured rule
    // overrides both. -1 means "decide it the normal way". Display only, the
    // contract ERRA_SYNTH_TAB and ERRA_SYNTH_AI_SEND already keep - a state you
    // cannot reliably reach by hand is a state you should be able to ask for.
    static int forcedFold()
    {
        static const int want = []
        {
            const char* s = std::getenv ("ERRA_SYNTH_AI_FOLD");
            if (s == nullptr)
                return -1;
            return juce::String (s).equalsIgnoreCase ("open") ? 1 : 0;
        }();
        return want;
    }

    // How long the fold takes. The same 150ms the card drawer uses, because the
    // two are the same gesture - a block under something else getting out of its
    // way - and two different durations for one gesture is what makes an
    // interface feel assembled rather than designed.
    static double foldMs()
    {
        static const double ms = []
        {
            if (const char* s = std::getenv ("ERRA_SYNTH_AI_FOLD_MS"))
                return juce::jmax (1.0, juce::String (s).getDoubleValue());
            return 150.0;                 // AiLog::kExpandMs, which is private to it
        }();
        return ms;
    }

    // The two helpers AiLog has, for the same two reasons: one updater, and
    // every animator taken back out of it when it finishes. An updater keeps a
    // finished animator registered and calls update() on it every vblank for as
    // long as it is there - which is once per fold the user has ever opened.
    void runAnimation (std::optional<juce::Animator>& slot, juce::ValueAnimatorBuilder builder)
    {
        forgetAnimations (slot);

        slot = builder.build();
        slot->start();

        // The completion callback takes a strong reference on purpose: the
        // updater stores only a weak one, so without it the animator could be
        // collected while the updater is still iterating.
        animUpdater_.addAnimator (*slot, [this, anim = *slot] { animUpdater_.removeAnimator (anim); });
    }

    void forgetAnimations (std::optional<juce::Animator>& slot)
    {
        if (slot.has_value())
        {
            animUpdater_.removeAnimator (*slot);
            slot.reset();
        }
    }

    // Opening and closing from wherever the fold currently is, so a click during
    // the other direction reverses from the halfway point instead of snapping to
    // the end and then starting - which is what a fixed-duration animation
    // restarted from a stale value does.
    //
    // Without an animation this is a jump, and that is the whole difference:
    // ERRA_SYNTH_NO_ANIM and a fold with nowhere to go (already there) both land
    // in the same branch.
    void animateFoldTo (float target)
    {
        if (animationsOff() || juce::approximatelyEqual (foldT_, target))
        {
            foldT_ = target;
            resized();
            repaint();
            return;
        }

        const float from = foldT_;

        runAnimation (foldAnim_,
                      juce::ValueAnimatorBuilder{}
                          .withDurationMs (foldMs())
                          .withEasing (juce::Easings::createEaseOut())
                          .withValueChangedCallback ([this, from, target] (float v)
                          {
                              foldT_ = from + (target - from) * v;
                              resized();
                          }));
    }

    void applySettingsFold (bool open)
    {
        settingsOpen_ = open;

        // The caret is painted from its toggle state, and the state it is born
        // with comes from the stored setting - which is not always the state
        // that ends up applied, because the never-configured rule and the test
        // hook both override it. Measured: a page that came up folded with the
        // caret reading "open", reporting caretState 1 while settingsOpen_ was
        // 0. Setting it here makes every entry point leave the two agreeing,
        // including the constructor's, which is the one that did not.
        settingsFold_.setToggleState (open, juce::dontSendNotification);

        // Nothing is hidden here any more.
        //
        // The rows the fold covers are sized to nothing by resized() instead,
        // and that is on purpose: it is the same code path the animation runs
        // on. A setVisible would be correct at the two ends of the slide and
        // wrong on every frame in between - a block half way open would be
        // drawn in full while its rows were still collapsing. A row with no
        // height cannot be painted or clicked, which is the whole of what the
        // hiding was for.
        refreshSummary();
        refreshHint();

        // After refreshHint(), not before: ConnectionHint::set answers with
        // setVisible (shown), so a hide issued first would be undone on the
        // spot. The hint belongs to the fields it explains and goes when they
        // do, but only while folded - unfolding on a page that is already
        // configured must not make it appear, which the call above decides.
        if (! open)
            hint_.setVisible (false);

        animateFoldTo (open ? 1.0f : 0.0f);
    }

    // The fold's published rectangle, written from resized() rather than from
    // applySettingsFold(). The constructor calls the latter before the page has
    // any bounds, so a trace taken there reports a 0x0 rectangle at the window
    // corner - and a test aiming at it clicks the frame instead of the caret.
    // resized() runs once the layout is real and again on every fold, so this
    // is both the first correct reading and the one that follows a click.
    //
    // Two rectangles, because the screen one goes stale the moment the window
    // moves: a move does not run resized(), so the line keeps saying where the
    // caret *was*. `local` is the one a test should aim with - it is relative to
    // the page, and the page's own screen position is something the test can
    // measure after the window has stopped moving. Measured: aiming with
    // `screen` clicked the title bar and the fold never opened.
    //
    // Where the disclosure caret is, published so a test can aim at the thing
    // the user aims at.
    //
    // The rectangle is asked of the component - the caret's own screen bounds -
    // rather than composed here from the page's position plus the caret's
    // offset. Composing it was a second copy of the layout, and it is what made
    // two probe runs miss: the line read "screen 85 339   window 9 93" for a
    // caret that was at client 22 140 by the time anything was clicked. Both
    // numbers were correct when written and both were useless a moment later.
    //
    // Two things were wrong, and the second is the one that matters:
    //
    //   - the two rectangles were in different coordinate systems, which is one
    //     more thing to get right than the job needs. Screen bounds is the one a
    //     click wants, because SetCursorPos takes screen pixels.
    //
    //   - geometry was only published from resized(), and neither the launch
    //     nor a window move runs it again - so the page went on describing the
    //     layout it had *before* the window got its real size, and then before
    //     the window was moved by keep_on_screen. Nudging the size to force a
    //     layout pass did not help either, because a window with size
    //     constraints ignores the request. followWindow() is what closes this.
    //
    // What is published is therefore the caret, the page it belongs to, and the
    // fold's state - and the staleness is answered by publishing again rather
    // than by publishing more.
    //
    // The page's own rectangle is on the line because a run builds more than one
    // of these: the trace showed a page that had attached to a 128x128 component
    // named ErraSynth while the window being photographed was 1593x1093, and a
    // bare "the caret is here" reads exactly the same from either. With the page
    // on the line, a test picks the caret inside the window it is looking at.
    void traceFold()
    {
        // Asked before the rectangle is composed, not inside the call: this now
        // runs on every move the window makes, and building a string per frame
        // of a drag is work the trace being off should not cost.
        if (! moddrag::traceEnabled() || ! isShowing())
            return;

        // The rectangle is whatever the user would actually click: the caret
        // while the block is open, the state line itself once folded - its slot
        // has collapsed away, and aiming at a zero-width rectangle aims between
        // pixels.
        const auto& target = settingsOpen_
                               ? static_cast<juce::Component&> (settingsFold_)
                               : static_cast<juce::Component&> (summary_);

        moddrag::trace ("aifold      page " + getScreenBounds().toString()
                        + "   screen " + target.getScreenBounds().toString()
                        + "   open " + juce::String (settingsOpen_ ? 1 : 0));
    }

    // The picked audio service's own short name.
    //
    // The dropdown's text carries a "  (saved)" suffix, which belongs in a list
    // being chosen from rather than on a status line being read at a glance - so
    // the name is looked up in the same records the box was built from, not
    // copied out of the box.
    juce::String genSelectedLabel() const
    {
        const auto url = genEndpointEditor_.getText().trim();
        if (url.isEmpty())
            return {};

        for (const auto& c : UiSettings::get().genConnections())
            if (c.baseUrl == url)
                return c.label;

        return "custom";
    }

    // Pull the folded line's content from the live fields, so a fold after an
    // edit never shows the state before it.
    //
    // The [dialect] tag used to be printed on this line, and it is still not
    // here: which dialect an address is read as is only ever a finding when the
    // address is not OpenAI-compatible, and an unrecognised one is exactly the
    // OpenAI-compatible fallback rather than a surprise. The picked entry's own
    // name is what the line answers with, which is what the dropdown says too.
    void refreshSummary()
    {
        summary_.set (presets_.selectedLabel(), endpointEditor_.getText().trim(),
                      genSelectedLabel(), genEndpointEditor_.getText().trim());
    }

    // Show the first-run explanation when, and only when, it still applies.
    // The wording is decided in the protocol layer so it can be asserted
    // offline; this only measures it and hands it to the component.
    void refreshHint()
    {
        hint_.set (osai::firstRunHintFor (endpointEditor_.getText().trim().toStdString(),
                                          modelEditor_.getText().trim().toStdString(),
                                          {}));
        resized();
        repaint();
    }

    // Rebuild the connection list: the shipped addresses, then the ones the
    // user saved.
    //
    // The shipped set comes from the protocol header, which is the same list
    // dialectForUrl and the key guard consult - so an address can never be
    // offered here and then not be understood by the request builder. The saved
    // ones are read from the settings file rather than cached, because the file
    // is what survives a launch and a cache would be a second source of truth.
    void refreshConnections()
    {
        std::vector<PresetRow::Entry> entries;
        entries.reserve (osai::connectionPresets().size()
                         + UiSettings::get().aiConnections().size());

        for (const auto& p : osai::connectionPresets())
        {
            PresetRow::Entry e;
            e.label    = p.label;
            e.baseUrl  = p.baseUrl;
            e.model    = p.model;
            e.note     = p.note;
            e.builtin  = true;
            e.needsKey = p.needsKey;
            entries.push_back (e);
        }

        for (const auto& c : UiSettings::get().aiConnections())
        {
            PresetRow::Entry e;
            e.label   = c.label;
            e.baseUrl = c.baseUrl;
            e.model   = c.model;
            e.note    = "Saved locally. Right-click to remove.";
            entries.push_back (e);
        }

        presets_.setEntries (std::move (entries));
        presets_.setCurrentUrl (endpointEditor_.getText().trim());
    }

    // The audio row's list, read from the settings file for the same reason the
    // chat one is: the file is what survives a launch, and a cache would be a
    // second source of truth. A user who never saves anything gets an empty list
    // and the two entries that are code.
    //
    // The ids are positional, so the whole list is rebuilt whenever it changes -
    // an entry can be saved or forgotten at any moment, and an id that outlived
    // its row would point at a different connection than the one it was handed
    // out for.
    void refreshGenConnections()
    {
        genSyncing_ = true;
        genBox_.clear (juce::dontSendNotification);
        genBox_.addItem ("custom - type an address below", 1);
        genBox_.addItem ("local", 2);
        int id = 3;
        for (const auto& c : UiSettings::get().genConnections())
            genBox_.addItem (c.label + "  (saved)", id++);
        genSyncing_ = false;

        refreshGenCurrent();
    }

    // Which entry the address in the field belongs to, derived rather than
    // remembered - the address is the truth, and a stored selection would
    // eventually disagree with it.
    void refreshGenCurrent()
    {
        const juce::String url = genEndpointEditor_.getText().trim();

        int id = 1;
        if (isLocalUrl (url))
            id = 2;
        else if (url.isNotEmpty())
        {
            int i = 3;
            for (const auto& c : UiSettings::get().genConnections())
            {
                if (url == c.baseUrl)
                {
                    id = i;
                    break;
                }
                ++i;
            }
        }

        genSyncing_ = true;
        genBox_.setSelectedId (id, juce::dontSendNotification);
        genSyncing_ = false;
    }

    // Anything on this machine reads as "local". It matches the host rather than
    // the whole address, so a server on a second port - a normal thing to have -
    // is not described as something it is not.
    static bool isLocalUrl (const juce::String& url)
    {
        const auto host = ProviderKey::hostFor (url);
        return host == "127.0.0.1" || host.equalsIgnoreCase ("localhost") || host == "[::1]";
    }

    // The audio list's own way out, the same shape and for the same reason as
    // the chat list's: an entry the user saved is edited where the entry is,
    // rather than by a third button competing for the row's width.
    void showGenForgetMenu()
    {
        const auto& conns = UiSettings::get().genConnections();
        if (conns.empty())
            return;                        // nothing of the user's is in the list

        juce::PopupMenu menu;
        juce::StringArray urls;
        for (const auto& c : conns)
        {
            menu.addItem (urls.size() + 1, "forget  " + c.label);
            urls.add (c.baseUrl);
        }

        osui::menu::show (menu, genBox_,
                          [safe = juce::Component::SafePointer<AiPage> (this), urls] (int choice)
        {
            if (safe != nullptr && choice > 0 && choice <= urls.size())
            {
                UiSettings::get().removeGenConnection (urls[choice - 1]);
                safe->refreshGenConnections();
            }
        });
    }

    // Keep whatever the two rows point at, so it can be picked next time.
    //
    // One button, two lists. The rows are configured together - they are the two
    // halves of "where does this page talk to" - and chosen apart, which is why
    // the records are not merged into one: the chat model and the audio model
    // are often two services on two machines, and a combined record would move
    // one when the other was picked.
    //
    // The name is the address's own host rather than something typed, because
    // the address is the one part the user has certainly already supplied - and
    // asking for a second name to describe the same thing is how a save button
    // turns into a form. A name that collides is not an error: one address is
    // one connection, so saving over it is an edit.
    void saveCurrentConnection()
    {
        chatFields_.sync();
        audioFields_.sync();
        const juce::String url = endpointEditor_.getText().trim();
        const juce::String audio = genEndpointEditor_.getText().trim();

        if (url.isEmpty() && audio.isEmpty())
        {
            presets_.setNote ("nothing to save - both addresses are empty", true);
            return;
        }

        juce::StringArray said;

        if (url.isNotEmpty())
        {
            // A shipped address is already in the list; saving it again would add
            // a second row that behaves identically and cannot be told apart.
            bool shipped = false;
            for (const auto& p : osai::connectionPresets())
                if (url == juce::String (p.baseUrl))
                {
                    said.add (juce::String ("chat already in the list as ") + p.label);
                    shipped = true;
                }

            if (! shipped)
            {
                UiSettings::AiConnection c;
                c.label = juce::String (osai::connectionLabelForUrl (url.toStdString()));
                if (c.label.isEmpty())
                    c.label = "connection";
                c.baseUrl = url;
                c.model   = modelEditor_.getText().trim();

                bool already = false;
                for (const auto& e : UiSettings::get().aiConnections())
                    if (e.baseUrl == url)
                        already = true;

                UiSettings::get().addAiConnection (c);
                said.add ((already ? "updated " : "saved as ") + c.label);
            }
        }

        // An address on this machine is not saved: it is code. "local" is one of
        // the two entries the dropdown always carries, so keeping a copy would
        // make the same server appear twice under two names.
        if (audio.isNotEmpty())
        {
            if (isLocalUrl (audio))
            {
                said.add ("audio is local, which the list already has");
            }
            else
            {
                UiSettings::AiConnection c;
                c.label = juce::String (osai::connectionLabelForUrl (audio.toStdString()));
                if (c.label.isEmpty())
                    c.label = "audio connection";
                c.baseUrl = audio;
                c.model   = genModelEditor_.getText().trim();

                bool already = false;
                for (const auto& e : UiSettings::get().genConnections())
                    if (e.baseUrl == audio)
                        already = true;

                UiSettings::get().addGenConnection (c);
                said.add ((already ? "updated audio " : "saved audio as ") + c.label);
            }
        }

        refreshConnections();
        refreshGenConnections();
        presets_.setNote (said.joinIntoString (" - "), false);
    }

    // Hand the connection test's verdict back to the message thread. Defined
    // here rather than lower down because the lambda inside testConnection
    // names it, and a member function is not visible to a lambda whose body is
    // parsed before the enclosing class is complete.
    void applyTestVerdict (const juce::String& note, bool bad)
    {
        if (testThread_.joinable())
            testThread_.join();

        // A long server error is worth reading but not worth pushing the row
        // off the page, so it is shortened to the part that names the problem.
        juce::String shown = note.replaceCharacter ('\n', ' ');
        if (shown.length() > 90)
            shown = shown.substring (0, 90) + "...";

        presets_.setNote (shown, bad);
        presets_.setBusy (false);
    }

    // Validate the same destination and credential for TEST and SEND.
    static juce::String chatProblem (const ProviderRequest& request)
    {
        if (! ProviderKey::validAddress (request.address))
            return "Enter a complete HTTP or HTTPS address.";
        if (request.key.isEmpty() && osai::keyIsRequiredFor (request.address.toStdString()))
            return "Enter a key for this service.";
        return {};
    }

    void testConnection()
    {
        if (testThread_.joinable())
            return;                        // one at a time; the button is disabled meanwhile

        const auto request = chatFields_.capture();
        if (auto why = chatProblem (request); why.isNotEmpty())
        {
            presets_.setNote (why, true);
            return;
        }

        presets_.setBusy (true);
        presets_.setNote ("Testing connection...", false);

        testThread_ = std::thread ([this, request]
        {
            juce::String note;
            bool bad = false;
            const juce::uint32 t0 = juce::Time::getMillisecondCounter();

            // On the heap, and published, because this is the only handle anyone
            // outside this thread can reach while the request is in flight - and
            // the destructor needs one, or its join waits on the socket.
            auto p = std::make_shared<osai::AIProvider> (request.address);
            p->model = request.model;
            p->apiKey = request.key;

            {
                const juce::ScopedLock sl (testProviderLock_);
                testProvider_ = p;
            }
            // Withdrawn before p is destroyed, on every exit path: declared
            // after the publish so it is destroyed before the shared_ptr it
            // names, which is what stops the destructor from upgrading into a
            // provider that is already being torn down.
            struct Withdraw
            {
                AiPage& page;
                ~Withdraw()
                {
                    const juce::ScopedLock sl (page.testProviderLock_);
                    page.testProvider_.reset();
                }
            } withdraw { *this };

            try
            {
                p->complete (osai::testRequestBody (request.model.toStdString()));
                const juce::uint32 ms = juce::Time::getMillisecondCounter() - t0;
                note = "ok - " + juce::String (p->name()) + " answered in "
                       + juce::String ((int) ms) + " ms";
            }
            catch (const std::exception& e)
            {
                note = request.safeError (juce::String (e.what()));
                bad = true;
            }

            // Back to the message thread, which is where every widget lives.
            //
            // The hop goes through a std::function rather than a second lambda
            // reaching through SafePointer: an inner lambda here cannot name a
            // member whose body the compiler has not finished reading, and MSVC
            // reports that as "not a member" even when it plainly is.
            //
            // The page is held weakly, and that is not decoration. Joining this
            // thread stops it running, but a call it already posted still runs
            // afterwards, on a page that may be gone - waiting for a thread is
            // not the same as cancelling what it has already sent. Reaching
            // presets_ through a dead page is a crash rather than a wrong note.
            auto page = juce::Component::SafePointer (this);
            std::function<void()> post = [page, note, bad, request]
            {
                if (page != nullptr)
                {
                    const bool current = request.matches (page->chatFields_.capture());
                    page->applyTestVerdict (current ? note : "Connection changed. Test again.",
                                            current && bad);
                }
            };
            juce::MessageManager::callAsync (post);
        });
    }

    // Stop: ask the worker to exit, then cut the socket it is parked on.
    //
    // Two steps because one is not enough. signalThreadShouldExit() is only
    // read at the top of each round of the tool loop, so on its own it would
    // wait out the request already in flight - which on a slow model is the
    // exact wait the user pressed the button to avoid. Cancelling the live
    // stream makes that read return at once.
    void stopWork()
    {
        waveOrigin_.reset();
        signalThreadShouldExit();
        chatProvider_.abort();

        // Now rather than when the worker unwinds: aborting a read returns in
        // milliseconds, but a worker inside a slow tool (a render, a model call
        // that ignores the closed socket) can take seconds, and the notes it is
        // holding do not have to wait for it. The turn's own guard releases
        // again on the way out, which catches anything pressed in between.
        server_.releaseHeldNotes();

        // A worker parked on the consent gate is not reading anything, so the
        // abort above cannot reach it; releasing the gate is what lets it see
        // the exit flag.
        {
            const juce::ScopedLock sl (genLock_);
            if (genPending_ != nullptr && ! genAnswered_)
            {
                genAnswered_ = true;
                genApproved_ = false;
                genAnswer_.signal();
            }
        }

        setStatus ("stopping...");
        send_.setEnabled (false);          // until the worker is really gone
    }

    // The one button, switched between its two jobs.
    void setStopping (bool on)
    {
        if (on == stopping_)
            return;
        stopping_ = on;
        send_.setButtonText (on ? "STOP" : "SEND");
        applySendSkin (on);
        send_.setEnabled (true);
        undoBar_.setEnabled (! on);
        waveExample_.setEnabled (! on);
    }

    // SEND is this page's primary action, and it was drawn exactly like SAVE,
    // TEST, CLEAR and USE SYNTH - four buttons of three different ranks, all in
    // the same widget grey. That is a loss of information rather than a missed
    // decoration: the one control the row exists for was the least visible thing
    // in it.
    //
    // A tonal plate rather than a saturated fill, and that is a decision about
    // skins rather than about taste. The accent is #8f6fd8 on the light skin and
    // #aa88ff on the dark one, so a white label on a filled accent is 3.9:1 on
    // the first and 2.3:1 on the second - one of those is unreadable, and a
    // literal white would have to know which skin it was drawn on. A 30% plate
    // carries the accent as hue instead of as ink, and kHeadingText is the
    // theme's own high-contrast text: 5.7:1 on the light plate, 7.4:1 on the
    // dark one.
    //
    // Both colours go through skinColour, so both are recorded as slots and a
    // skin switch re-applies them. A computed colour here would be the one thing
    // on the page that a new skin failed to move.
    void applySendSkin (bool running)
    {
        ostheme::skinColour (send_, juce::TextButton::buttonColourId,
                             running ? kDanger : kAccentVoice.base, 0.30f);
        ostheme::skinColour (send_, juce::TextButton::textColourOffId, kHeadingText);
        ostheme::skinColour (send_, juce::TextButton::textColourOnId,  kHeadingText);
    }

    // Late enough that the page has a peer and a real screen position, and
    // early enough that a test launching with ERRA_SYNTH_TAB=AI sees the caret
    // without having to poke the window first. resized() alone is not enough:
    // it can run while the page is still detached, and traceFold() declines to
    // publish a rectangle it cannot place.
    void parentHierarchyChanged() override
    {
        juce::Component::parentHierarchyChanged();
        followWindow();
        traceFold();
    }

    // Keep the published caret rectangle true across a window move.
    //
    // A move runs moved() on the window and nothing at all on its descendants -
    // measured in juce_Component.cpp's sendMovedResizedMessages, which notifies
    // children only when the *size* changed. So a page that published geometry
    // from resized() alone went on claiming the caret was where it had been,
    // and a probe that aimed with the stale rectangle clicked the tab strip:
    // the run published "screen 85 339" for a caret whose client position was
    // 22 140 in a window that had since moved to (115,370).
    //
    // A listener is the smallest thing that closes this: no timer, no polling,
    // and it fires on exactly the event resized() does not see. The alternative
    // - having the probe nudge the window to force a layout pass - does not
    // work when the window has size constraints, which is how this was found.
    void componentMovedOrResized (juce::Component& moved, bool wasMoved, bool wasResized) override
    {
        // Compared against the page's own top-level rather than asking the
        // component whether it is one: this JUCE has no isTopLevelComponent(),
        // and the question worth asking is narrower anyway - did the frame this
        // page sits in move, not is that component a frame.
        if (&moved != tracedTop_.getComponent())
            return;

        // Two lines of diagnosis rather than one line of hope. Whether the page
        // ever attached to the window, and whether the callback arrives, are
        // exactly the two things that cannot be told apart from "the geometry
        // is still stale" - and the cost of finding out was three build-and-run
        // cycles. Cheap, and only when the trace is on.
        moddrag::trace ("aimoved     moved " + juce::String (wasMoved ? 1 : 0)
                        + " resized " + juce::String (wasResized ? 1 : 0));

        traceFold();
    }

    // Point the listener at whichever component is currently on top, and at no
    // other. addComponentListener asserts on a duplicate, and parentHierarchyChanged
    // can run more than once as the page is moved between windows, so the
    // previous target has to be let go of explicitly.
    void followWindow()
    {
        auto* top = getTopLevelComponent();

        if (top == tracedTop_.getComponent())
            return;

        if (auto* previous = tracedTop_.getComponent())
            previous->removeComponentListener (this);

        tracedTop_ = top;

        if (top != nullptr)
            top->addComponentListener (this);

        // What it attached to, in the two numbers that tell a window from an
        // intermediate container. A page that registered on something that is
        // not the window never hears about the window moving, and the symptom
        // is identical to a callback that never fires.
        moddrag::trace ("aifollow    top " + juce::String (top != nullptr ? 1 : 0)
                        + " size " + juce::String (top != nullptr ? top->getWidth() : 0)
                        + "x" + juce::String (top != nullptr ? top->getHeight() : 0)
                        + " name " + (top != nullptr ? top->getName() : juce::String ("-")));
    }

    // A field label and the gap between it and its box. One width for all of
    // them rather than one each: they are three-letter words and "model", so a
    // width per word is a width per accident, and four accidents is how the same
    // word ended up 20px wide in one row and 34px in another.
    static constexpr int kFieldLabelW = 40;
    static constexpr int kFieldGap    = 6;

    // One row of "url [box]  model [box]  key [box]", laid out from the right
    // hand edge inwards.
    //
    // Both connection groups draw this row, and before this was one function
    // each group laid it out with its own copy of the numbers. The copies had
    // drifted - the labels were 20 / 26 / 34 / 38 pixels for three-letter words,
    // and the audio row's "cap" label was set flush against its box at the same
    // x with no gap at all - so the two rows did not share a single column and
    // the same word sat at a different width depending on which group it was in.
    //
    // Taking the labels from the right edge *before* the boxes is what puts each
    // label before the box it names: the alternative, a label taken off after
    // its box, prints "url" to the right of the address where it reads as the
    // name of the next field.
    static void layoutFieldRow (juce::Rectangle<int> row,
                                juce::Label& urlLbl, juce::TextEditor& urlBox,
                                juce::Label& modelLbl, juce::TextEditor& modelBox,
                                juce::Label& keyLbl, juce::TextEditor& keyBox)
    {
        keyBox.setBounds (row.removeFromRight (160));
        row.removeFromRight (kFieldGap);
        keyLbl.setBounds (row.removeFromRight (kFieldLabelW));
        row.removeFromRight (osui::metrics::kGapRow);
        modelBox.setBounds (row.removeFromRight (180));
        row.removeFromRight (kFieldGap);
        modelLbl.setBounds (row.removeFromRight (kFieldLabelW));
        row.removeFromRight (osui::metrics::kGapRow);
        urlLbl.setBounds (row.removeFromLeft (kFieldLabelW));
        row.removeFromLeft (kFieldGap);
        urlBox.setBounds (row);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        review_.setBounds (area.removeFromTop (review_.heightNeeded()));
        auto r = area.reduced (osui::metrics::kPageEdgeX);

       #if JUCE_WINDOWS || JUCE_MAC || JUCE_LINUX
        auto routes = r.removeFromTop (34);
        inside_.setBounds (routes.removeFromLeft (routes.getWidth() / 2).reduced (3, 0));
        outside_.setBounds (routes.reduced (3, 0));
        r.removeFromTop (8);
        if (external_) external_->setBounds (area);
       #endif

        // The block is seven rows tall open and one folded, and foldT_ decides
        // which: 0 folded, 1 open. Every row the fold covers is sized by it, so
        // opening is the content sliding out from under the caret rather than
        // one layout replacing another - and the same arithmetic serves the
        // settled state and every frame of the animation between.
        //
        // It used to be four rows: a dropdown above two rows of six unlabelled
        // boxes, which read as one form printed twice rather than as two
        // services. The two extra rows buy a header per service and a label per
        // field; what pays for them is the fold, which is where the page now
        // starts.
        const float t = foldT_;

        const int foldW = 20;      // the disclosure's own column
        const int rowH = 24;
        const int headH = 18;      // a group header, when the block is open

        // Where the fields start: under the caret, so a group header and the
        // rows it names share one left edge.
        const int indent = foldW + osui::metrics::kGap;

        // The first-run hint belongs to the fields it explains, so it is
        // measured before anything is placed - it decides how much the log gets
        // back, and that has to be known before the log is handed its rectangle.
        const int hintH = ConnectionHint::heightFor (
            osai::firstRunHintFor (endpointEditor_.getText().trim().toStdString(),
                                   modelEditor_.getText().trim().toStdString(),
                                   {}));

        // A row, or a gap, that the fold covers: its full size when open and
        // nothing at all when closed. Rounded per row rather than accumulated,
        // so a row can never be a pixel taller than the animation says it is.
        auto openRow = [&r, t] (int baseH)
        {
            return r.removeFromTop (juce::jmax (0, (int) std::lround ((float) baseH * t)));
        };
        auto openGap = [&r, t] (int baseH)
        {
            r.removeFromTop (juce::jmax (0, (int) std::lround ((float) baseH * t)));
        };

        // The caret belongs to the open state, where it is the way back out:
        // folded, the state line itself is the click target and starts at the
        // row padding, with no triangle in front of the dot. Its slot therefore
        // collapses with the fold, on the same rounded-per-row terms as every
        // other height here.
        auto head = r.removeFromTop (rowH);
        settingsFold_.setBounds (head.removeFromLeft (
            juce::jmax (0, (int) std::lround ((float) foldW * t))));

        auto beside = head;
        beside.removeFromLeft (osui::metrics::kGap);
        summary_.setBounds (beside);
        chatGroup_.setBounds (beside);

        // The state line waits until the block is more than half gone before it
        // starts to appear, for the reason above.
        const float summaryAlpha = juce::jlimit (0.0f, 1.0f, (1.0f - t) * 2.0f - 1.0f);
        summary_.setAlpha (summaryAlpha);
        summary_.setVisible (summaryAlpha > 0.01f);

        chatGroup_.setAlpha (t);
        soundGroup_.setAlpha (t);

        {
            // CHAT: the service picker, then the three fields under it. The
            // dropdown, its note and the SAVE/TEST pair are one component
            // because they are the group's own actions rather than the page's.
            auto presetRow = openRow (rowH);
            presetRow.removeFromLeft (indent);
            presets_.setBounds (presetRow);

            auto urlRow = openRow (rowH);
            urlRow.removeFromLeft (indent);
            layoutFieldRow (urlRow, urlLbl_, endpointEditor_,
                            modelLbl_, modelEditor_, keyLbl_, keyEditor_);
        }

        if (hintH > 0)
        {
            openGap (osui::metrics::kGap);
            auto hintArea = openRow (hintH);
            hintArea.removeFromLeft (indent);
            hint_.setBounds (hintArea);
        }

        openGap (osui::metrics::kGapChip);
        {
            auto soundHead = openRow (headH);
            soundHead.removeFromLeft (indent);
            soundGroup_.setBounds (soundHead);
        }

        {
            // The audio group has one field the chat group does not - its own
            // ceiling - and that was the whole of the crowding: five things on
            // one row pushed the three shared ones 82px left of where the row
            // above put them, so "model" and "key" started at two different x
            // depending on which service you were looking at.
            //
            // The ceiling is a setting for the whole group rather than a
            // property of the connection, so it moves up to the picker's row,
            // where it costs the address field nothing and sits where SAVE and
            // TEST sit in the group above. What is left below is the same three
            // fields in the same three columns.
            auto genPickRow = openRow (rowH);
            genPickRow.removeFromLeft (indent);

            // The label goes with the box, off the right edge in that order, so
            // the gap between them is the label's own and not the field's.
            genSeconds_.setBounds (genPickRow.removeFromRight (44));
            genPickRow.removeFromRight (kFieldGap);
            genSecondsLabel_.setBounds (genPickRow.removeFromRight (kFieldLabelW));
            genPickRow.removeFromRight (osui::metrics::kGapField);

            // Wide enough for the longest shipped name without the box having to
            // ellipsise it: the picker has a row to itself now, and a name the
            // user cannot read is a pick they cannot check.
            genBox_.setBounds (genPickRow.removeFromLeft (juce::jmin (300, genPickRow.getWidth())));
        }

        {
            auto genRow = openRow (rowH);
            genRow.removeFromLeft (indent);
            layoutFieldRow (genRow, genUrlLbl_, genEndpointEditor_,
                            genModelLbl_, genModelEditor_, genKeyLbl_, genKeyEditor_);
        }

        openGap (osui::metrics::kGapChip);
        {
            // The notes row is configured in the same breath as the address:
            // the file is where the model is pointed, and pointing it somewhere
            // else is the same kind of decision as the address is.
            auto notesRow = openRow (rowH);
            notesRow.removeFromLeft (indent);
            notesClear_.setBounds (notesRow.removeFromRight (64));
            notesRow.removeFromRight (osui::metrics::kGapRow);
            notesOpen_.setBounds (notesRow.removeFromRight (64));
            notesRow.removeFromRight (osui::metrics::kGapField);
            notesLabel_.setBounds (notesRow);
        }

        openGap (osui::metrics::kGapChip);
        {
            // The tool-step switch is a reading preference, not a connection,
            // and it is the last row of the fold for that reason: the rows
            // above change who the page talks to, this one changes what the
            // transcript shows. It used to sit beside the status line under
            // the input box, where it was a word with no sentence around it
            // on a row that only otherwise carries news.
            auto stepsRow = openRow (rowH);
            stepsRow.removeFromLeft (indent);
            process_.setBounds (stepsRow);
        }

        r.removeFromTop (osui::metrics::kGap);
        auto statusRow = r.removeFromBottom (18);
        dots_.setBounds (statusRow.removeFromRight (24));
        status_.setBounds (statusRow);

        // The consent bar only exists while there is a request to answer, so it
        // takes no room when idle - the log gets it back.
        if (genBar_.isVisible())
        {
            r.removeFromBottom (osui::metrics::kGapChip);
            auto bar = r.removeFromBottom (30);
            genDeny_.setBounds (bar.removeFromRight (120));
            bar.removeFromRight (osui::metrics::kGapRow);
            genAllow_.setBounds (bar.removeFromRight (120));
            bar.removeFromRight (osui::metrics::kGapField);
            genBar_.setBounds (bar);
        }
        // The undo bar only exists while there is a turn to take back, so it
        // takes no room otherwise - same bargain as the consent bar above it.
        if (undoBar_.isVisible())
        {
            r.removeFromBottom (osui::metrics::kGapChip);
            undoBar_.setBounds (r.removeFromBottom (26));
        }
        r.removeFromBottom (osui::metrics::kGapChip);

        auto inputRow = r.removeFromBottom (32);
        send_.setBounds (inputRow.removeFromRight (64));
        inputRow.removeFromRight (osui::metrics::kGapRow);
        // Far left of the same row as the field: starting over is a statement
        // about what you are about to type, so it sits where the typing starts
        // rather than up with the connection settings.
        newChat_.setBounds (inputRow.removeFromLeft (52));
        inputRow.removeFromLeft (osui::metrics::kGapRow);
        if (waveExample_.isVisible())
        {
            waveExample_.setBounds (inputRow.removeFromLeft (84));
            inputRow.removeFromLeft (osui::metrics::kGapRow);
        }
        input_.setBounds (inputRow);

        r.removeFromBottom (osui::metrics::kGap);
        if (const int h = waves_.view.preferredHeight(); h > 0)
        {
            waves_.view.setBounds (r.removeFromBottom (h));
            r.removeFromBottom (osui::metrics::kGapChip);
        }
        log_.setBounds (r);

        // Last, so the rectangle published is the one this pass just laid out.
        traceFold();
    }

private:
    using Json = nlohmann::json;

    // Tool rounds per user message. A round is one exchange with the model and
    // it can carry several tool calls at once, so this caps how long one
    // request may keep going - not how many tools it may use.
    //
    // The loop has exactly one natural exit: the model answers without asking
    // for a tool. A model that keeps calling them has nothing else to stop it,
    // which is the whole reason the cap exists. 12 was the number it was born
    // with and it had stopped fitting: the persona now sends the model through
    // a route (pick a wavetable, read the preset, wire modulation, check the
    // result) and a patch built that way reaches the old cap before it has
    // anything to say. What makes raising it safe is the closing round below -
    // the cap now costs a shorter answer, not silence.
    static constexpr int kMaxRounds = 20;
    static constexpr int kMaxToolChars = 16000;

    // How much of a thought is kept once the turn is over.
    //
    // The same 4000 the row already cuts to for display: a thought longer than
    // that is a wall of text nobody reads to the end, and the session file is
    // rewritten whole at the end of every turn, so its size is a cost paid on
    // every turn rather than once. What is *not* cut is the count - a restored
    // row still says "thought 48902 chars", because that number is the receipt
    // for why the answer took two minutes. See Row::thinkingChars.
    static constexpr int kMaxStoredThinking = 4000;

    // kKeepMessages moved with the storage: osai::AiSession::kKeepMessages.

    // Where "local" points on the audio row. The chat row's local entry fills in
    // the same address (see connectionPresets), so the plugin has one idea of
    // where a server on this machine lives rather than one per row.
    static constexpr const char* kLocalGenUrl = "http://127.0.0.1:8080";

    // ---- tool schema -------------------------------------------------------

    // nlohmann here is the 3.1.2 vital vendors, which predates contains():
    // membership is asked with count(). docs/AGENT_PITFALLS.md collects this and
    // the rest of the traps in this corner of the tree - that file exists because
    // this comment used to point at nothing.
    static bool hasKey (const Json& object, const char* key) { return object.count (key) != 0; }

    static Json pStr (const char* desc) { return { {"type", "string"}, {"description", desc} }; }
    static Json pNum (const char* desc) { return { {"type", "number"}, {"description", desc} }; }
    static Json pArr (const char* desc)
    {
        return { {"type", "array"}, {"items", Json { {"type", "string"} }}, {"description", desc} };
    }

    static Json curvePoints (const char* desc)
    {
        return { { "type", "array" }, { "minItems", 2 }, { "maxItems", 100 },
                 { "items", { { "type", "array" }, { "minItems", 2 }, { "maxItems", 3 },
                              { "items", { { "type", "number" } } } } },
                 { "description", desc } };
    }

    static Json tool (const char* name, const char* desc, Json props, Json required = Json::array())
    {
        // A provider rejects the whole request if any tool schema is malformed, and
        // the failure names the one function, so a single bad entry costs the user
        // every reply until it is found. "required" is the easy one to get wrong:
        // it is an array of names, and an empty object there ({} instead of [])
        // reads as valid JSON but fails the schema check with "{} is not of type
        // array". Measured: one bad measure() call refused 400 on every turn.
        if (! required.is_array())
        {
            jassertfalse;                    // debug: catch it at the call site
            required = Json::array();        // ship: degrade to "all optional"
        }

        if (! props.is_object())
        {
            jassertfalse;
            props = Json::object();
        }

        // An empty "required" says exactly what leaving it out says - every
        // argument is optional - and costs 14 bytes in every request, for every
        // tool that has no argument it must have. Seventeen of them here, so the
        // key was worth 240 bytes a request to say nothing. Leaving it out is
        // also the shape that cannot be got wrong: the bug this function already
        // shipped once was `"required": {}` in that slot, and neither `{}` nor a
        // missing key can be mistaken for an array of names.
        Json parameters = { { "type", "object" }, { "properties", props } };
        if (! required.empty())
            parameters["required"] = required;

        return {
            { "type", "function" },
            { "function",
              { { "name", name },
                { "description", desc },
                { "parameters", std::move (parameters) } } }
        };
    }

    // The four tools that make a sound in the room. `measure` is deliberately not
    // one of them: it renders offline and plays nothing, which is why it stays
    // available with audition switched off - the model keeps its way of finding
    // out what a change did, and loses only the way of doing it out loud.
    static bool isAuditionTool (const std::string& name)
    {
        return name == "note_on" || name == "note_off"
            || name == "note_chord" || name == "sound_off";
    }

    // What the model is offered. Read per request rather than filtered once in
    // buildTools, because SETTINGS can be opened and the switch flipped while a
    // page is up, and a tool list built at construction would keep offering the
    // keyboard for the rest of that window's life.
    Json toolsForRequest() const
    {
        const bool audition = UiSettings::get().aiAudition();
        Json kept = Json::array();
        for (const auto& t : tools_)
        {
            const auto name = t["function"].value ("name", std::string());
            if (name == "apply_parameter_preview" && ! processor_.supportsPresetEdit()) continue;
            if (waveTurn_ ? WaveProposal::allowedTool (name)
                          : (name != "wave_compare" && (audition || ! isAuditionTool (name))))
            {
                kept.push_back (t);
                if (name == "set_many" && ! processor_.supportsPresetEdit())
                    kept.back()["function"]["parameters"]["properties"].erase ("presetEdit");
            }
        }

        return kept;
    }

    void buildTools()
    {
        const Json waveRow {
            { "type", "object" },
            { "properties", Json {
                { "name", pStr ("Short descriptive name") },
                { "change", pStr ("One short line describing the actual partials") },
                { "listenFor", pStr ("A brief listening cue, not a claim about the result") },
                { "harmonics", Json { { "type", "array" }, { "items", Json { { "type", "number" } } },
                    { "description", "1-128 amplitudes in [-1,1] from fundamental up. At least one nonzero." } } }
            } },
            { "required", Json::array ({ "name", "change", "listenFor", "harmonics" }) }
        };
        tools_ = Json::array ({
            tool ("wave_compare", "Only for an explicit request to compare wavetables. Propose exactly two "
                  "distinct harmonic recipes for one oscillator, then stop. Never plays or applies. "
                  "The user chooses whether to listen and apply.",
                  Json { { "slot", Json { { "type", "integer" }, { "description", "OSC 1 = 0, OSC 2 = 1, OSC 3 = 2" } } },
                         { "candidates", Json { { "type", "array" }, { "items", waveRow },
                                                { "minItems", 2 }, { "maxItems", 2 } } } },
                  Json { "slot", "candidates" }),
            tool ("list", "List controls matching a prefix, with min/max, units, enum labels "
                          "and the current value. An empty prefix lists everything. A control "
                          "that names a frequency (every cutoff, the filter/eq/phaser/flanger "
                          "centres, the reverb shelves) is measured in semitones but also "
                          "reports `hz` - use that rather than converting by hand.",
                  Json { { "prefix", pStr ("e.g. osc_1_, filter, reverb; empty = all") } }),
            processor_.supportsPresetEdit()
                ? tool ("get", "Read names OR pass checkId alone after applying a preview. Check again after audio resumes "
                               "and before saving. matches_now cannot guarantee later host input. Never auto-reapply.",
                        Json { { "names", pArr ("parameter names") }, { "checkId", pStr ("From apply_parameter_preview, 5 min") } })
                : tool ("get", "Read one or more current values.",
                        Json { { "names", pArr ("parameter names") } }, Json { "names" }),
            tool ("set", "Write one control. Give value (a number inside the range from "
                         "list) or label (an enum name); the engine clamps either way. The "
                         "reply echoes what landed, and for a frequency control (cutoff, "
                         "centre, shelf) it also returns `hz` - that is the confirmation, no "
                         "follow-up read needed.",
                  Json { { "name", pStr ("parameter name") },
                         { "value", pNum ("target value") },
                         { "label", pStr ("enum label alternative") } },
                  Json { "name" }),
            tool ("set_many", "Validate all, then write one undo group. dryRun=true previews only. "
                  "Use raw numbers, enum labels or unit objects: env_1_attack {ms:3}, "
                  "lfo_1_frequency {hz:2} with lfo_1_sync=0, filter_1_cutoff {hz:900}, volume {db:-6}.",
                  Json { { "values", { { "type", "object" },
                                       { "description", "map of parameter name to value" } } },
                         { "dryRun", { { "type", "boolean" }, { "default", false } } },
                         { "presetEdit", { { "type", "boolean" }, { "default", false },
                             { "description", "For revising an existing patch use with dryRun=true. Review changes, then use apply_parameter_preview. Host automation may arrive after preview." } } } },
                  Json { "values" }),
            tool ("apply_parameter_preview", "Apply the exact reviewed set_many preview once without automation points. "
                  "PREVIEW_NEEDS_AUDIO writes nothing. Ask to resume processing, never bypass or retry automatically. "
                  "If stale, keep the user's edits and read back. Never retry with a direct write. "
                  "If you offered an A/B for user review, wait for the user.",
                  Json { { "previewId", pStr ("From a valid dryRun=true presetEdit=true preview, within 5 minutes") },
                         { "allowStoppedAudio", { { "type", "boolean" }, { "default", false },
                            { "description", "VST3 only, with explicit permission to edit while audio processing is stopped." } } } },
                  Json { "previewId" }),
            tool ("reset", "Return controls to their default.",
                  Json { { "name", pStr ("one parameter") }, { "prefix", pStr ("or a prefix") } }),
            tool ("mod_list", "List the modulation matrix: source -> destination, amount, slot.",
                  Json::object()),
            tool ("mod_connect", "Wire a modulation source to a destination.",
                  Json { { "source", pStr ("e.g. env_1, lfo_3, macro_control_2, key_pressure") },
                         { "destination", pStr ("parameter name") },
                         { "amount", pNum ("optional depth, default 0.25") } },
                  Json { "source", "destination" }),
            tool ("mod_disconnect", "Remove a modulation connection.",
                  Json { { "source", pStr ("source name") },
                         { "destination", pStr ("parameter name") } },
                  Json { "source", "destination" }),
            tool ("mod_set", "Change the knobs of one modulation connection. Name it by "
                             "source and destination (the pair mod_connect takes), not by "
                             "slot number - a slot means a different link the moment the "
                             "matrix is rewired.",
                  Json { { "source", pStr ("source name from mod_sources") },
                         { "destination", pStr ("destination name") },
                         { "amount", pNum ("optional depth") },
                         { "power", pNum ("optional curve power") },
                         { "bipolar", pNum ("optional: 1 or 0") },
                         { "stereo", pNum ("optional: 1 or 0") },
                         { "bypass", pNum ("optional: 1 or 0") } },
                  Json { "source", "destination" }),
            tool ("lfo_shape", "Read or edit the LFO shared by all its routes. Inspect mod_list and get "
                               "first. Preview returns 33 levels without writing. Check them before set. "
                               "Use mod_curve for one link only. Rate, trigger and routing are separate.",
                  Json { { "lfo", { { "type", "integer" }, { "minimum", 1 }, { "maximum", 8 } } },
                         { "op", { { "type", "string" }, { "enum", Json::array ({ "get", "preview", "set" }) },
                                   { "default", "get" } } },
                         { "points", curvePoints ("For preview/set use [phase, level, optional power] rows. "
                                                 "Phase strictly increases from 0 to 1. Level 0 low, 1 high. "
                                                 "Power -20..20. Example [[0,0],[0.5,1],[1,0]].") },
                         { "smooth", { { "type", "boolean" }, { "default", false } } } },
                  Json { "lfo" }),
            // The shape of a modulation rather than its depth, and until now the one
            // part of the matrix nothing could reach. A curve is what turns a source
            // into something musical - a rise that waits and then snaps, a sag in the
            // middle - instead of a straight line, which is the difference between a
            // modulation that is heard as movement and one that is heard as a fade.
            tool ("mod_curve", "Read or rewrite one modulation connection's remap curve. "
                               "Name the link by slot (from mod_list) or by "
                               "source+destination. op=get (default) reads, op=set writes "
                               "`points`, op=preset applies a named shape, op=reset, "
                               "op=flip (axis), op=samples, op=probe.",
                  Json { { "op", pStr ("get (default), set, preset, reset, flip, samples "
                                       "or probe - the shape names for op=preset are "
                                       "linear, triangle, square, sin, saw_up, saw_down") },
                         { "slot", pNum ("the link's slot, from mod_list") },
                         { "source", pStr ("or name the link by source") },
                         { "destination", pStr ("...and destination") },
                         { "points", curvePoints ("For op=set use [[x, y], [x, y, power], ...]. x "
                                           "and y run 0..1. x is the source input and must not decrease. "
                                           "y is screen position: 0 gives full output, 1 gives zero. "
                                           "For a rising map use [[0,1],[1,0]]. Verify op=get samples "
                                           "in output units. Power bends the segment between points") },
                         { "name", pStr ("for op=preset: the shape name") },
                         { "axis", pStr ("for op=flip: horizontal or vertical") },
                         { "smooth", pNum ("for op=set: 1 or 0") } }),
            // The two lists the server has always had and nothing could ask for.
            // Without them a connection was built by guessing names, and a guess
            // that missed came back as "not a modulation destination" with no way
            // to find the real one. Sources are few enough to hand over whole.
            tool ("mod_sources", "List every modulation source you may wire from - the "
                                 "exact names mod_connect accepts as its source. Read "
                                 "this before wiring rather than guessing one.",
                  Json::object()),
            tool ("mod_destinations", "Check which controls may be modulated, and by "
                                      "which kind of source. There are hundreds, so this "
                                      "answers with the two totals plus a sample; pass "
                                      "`prefix` to get every match for one family (osc_1_, "
                                      "filter_1_, env_2_, reverb_). A destination is a "
                                      "control name, so list is the other half of this: a "
                                      "name in list that this refuses is simply not "
                                      "modulatable.",
                  Json { { "prefix", pStr ("optional: osc_1_, filter_1_, lfo_2_, reverb_ ...") } }),
            tool ("note_on", "Play the built-in keyboard so the user hears it live. What "
                             "you hold is released when your turn ends, so this is for "
                             "auditioning while you work - never tell the user a note is "
                             "still sounding after you have answered.",
                  Json { { "note", pNum ("midi note") }, { "velocity", pNum ("0..1") } },
                  Json { "note" }),
            tool ("note_off", "Release a held note.",
                  Json { { "note", pNum ("midi note") } }, Json { "note" }),
            tool ("note_chord", "Press several notes at once, so the user hears a chord "
                                "rather than one note after another. They stay down until "
                                "sound_off, a note_off for each, or the end of your turn - "
                                "and the end of the turn always happens.",
                  Json { { "notes", pArr ("midi note numbers, e.g. [60, 64, 67]") },
                         { "velocity", pNum ("0..1") } },
                  Json { "notes" }),
            tool ("sound_off", "Silence everything now (all notes off, the user's too).",
                  Json::object()),
            // The one tool that answers "what does it actually sound like".
            // You cannot hear, and until this existed every judgement about a
            // change was an inference. It renders one note offline and reports
            // measurements of the result - see howto/measure.md for how to read
            // them and why one measurement per idea is the budget.
            tool ("measure", "Render a note offline and measure it: level (rmsDb, peakDb, "
                             "crest), brightness (centroidHz, bandwidthHz, zcr), "
                             "eight-band profile (bandsDb), width (sideToMidDb, "
                             "correlation), attack time, fingerprint. Nothing is played "
                             "aloud - you cannot hear, so this is how you learn whether a "
                             "change did what you meant. Measure at the note the patch is "
                             "for: a bass read at C4 looks bright and thin, which is the "
                             "note's fault. The render pauses the audio briefly, so "
                             "measure once per idea, and compare fingerprints to tell "
                             "'nothing moved' from 'moved a little'.",
                  Json { { "phrase", { { "type", "object" },
                                { "description", "Use {source:project} for the instrument's PROJECT or {source:demo} for its preset DEMO. Alternatively use notes [{note,velocity (1..127),start,length}], units seconds or beats, optional bpm. 30s total including tailSeconds. Isolated instrument and built-in FX only." } } },
                         { "offerPatch", { { "type", "boolean" }, { "description",
                             "With phrase + patchTrial only. Offer matched A/B on the AI page. Wait for the user and do not write the proposed edits." } } },
                         { "patchTrial", { { "type", "object" },
                                { "description", "With phrase only. Compare current A with coordinated B without writing. Optional parameters array of 1..8 {name,from,value} with exact raw continuous knob values. Optional routes array of 1..4 {slot,source,destination,fromAmount,amount} for existing active slots. Supply at least one array. No routeTrial or reference options. Read current values and mod_list first." } } },
                         { "routeTrial", { { "type", "object" },
                                { "description", "With phrase only. Compare current vs one modulation depth without live edits. Copy slot, source, destination, fromAmount from mod_list, add amount -1..1. No reference options." } } },
                         { "keepReference", { { "type", "boolean" }, { "description", "Keep this phrase as A. Replaces previous A." } } },
                         { "comparePhrase", pStr ("Prior referenceId. Repeat identical phrase for loudness delta, not quality.") },
                         { "note", pNum ("midi note to measure, default 60") },
                         { "seconds", pNum ("how much to render, 0.05 to 30, default 2 - shorter is noisier") },
                         { "velocity", pNum ("0 to 1, default 0.8") } }),
            // The two reads that answer "why is this control not what I set" and
            // "what is already in the piano roll". Both existed on the control
            // server and neither was reachable from here.
            tool ("readout", "Explain what a control is actually doing right now: its raw "
                             "value, whether a modulation is driving it, and the value "
                             "that drive produces. Use this when get returns something you "
                             "did not set - the control is wired to a source, and what a "
                             "plain get reports is the driven value, not yours.",
                  Json { { "name", pStr ("parameter name") } }, Json { "name" }),
            tool ("pattern_get", "Read the piano roll's note pattern: length and swing, "
                                 "every note (start, pitch, velocity, length in ticks, 96 "
                                 "to the quarter), and the serialised form. Read this "
                                 "before writing notes, so what you add sits with what is "
                                 "already there rather than replacing it.",
                  Json::object()),
            tool ("pattern_set", "Replace the piano roll's notes - it replaces, it does not "
                                 "add, so read pattern_get first and pass back the notes you "
                                 "mean to keep. Positions are in steps (a sixteenth, 24 "
                                 "ticks; 16 steps is one bar of 4/4) unless units=ticks. "
                                 "Each note is {start, pitch, velocity, length} or "
                                 "[start, pitch, velocity, length].",
                  Json { { "length", pNum ("loop length in steps, default 16") },
                         { "swing", pNum ("0..1, default 0") },
                         { "notes", pArr ("[{start, pitch, velocity, length}, ...]") },
                         { "units", pStr ("steps (default) or ticks - use ticks to feed "
                                          "pattern_get back unchanged") } }),
            tool ("pattern_clear", "Empty the piano roll, and silence anything still "
                                   "sounding from it.", Json::object()),
            tool ("pattern_load", "Put a pattern back from the `data` string pattern_get "
                                  "returns. Exact where pattern_set speaks in steps and "
                                  "would round, so this is how you restore a pattern you "
                                  "read earlier or hand one back the way you found it.",
                  Json { { "data", pStr ("the data string from pattern_get") } },
                  Json { "data" }),
            tool ("pattern_export", "Write one pass of the pattern as a .mid file in the "
                                    "synth's MIDI folder - the same file the user drags "
                                    "into a DAW. Answers with the path and its size.",
                  Json::object()),
            tool ("preset", "Name of the currently loaded preset.", Json::object()),
            tool ("preset_list", "List the user's presets: errasynth (the synth's own "
                                 "folder), serum (Serum 1) and vital, indexed where they "
                                 "already live - thousands of patches that import "
                                 "faithfully. Serum 2 is never listed: its importer is "
                                 "unfinished, so a patch from there does not arrive as the "
                                 "patch it is. Answers with each root and its count, then a "
                                 "page of names; pass `library` to work through one of them. "
                                 "Most of this library carries no style label, so find a "
                                 "sound by what it is called with `q` - a few words from "
                                 "the name, in any order ('deep bass' finds 'BA - Deep "
                                 "Bass'). Use the library as style material to learn from.",
                  Json { { "library", pStr ("optional: errasynth, serum or vital") },
                         { "q", pStr ("optional: words from the name, any order - every "
                                      "word must appear. Results with the word starting "
                                      "the file name come first") },
                         { "offset", pNum ("optional: skip this many, for paging") } }),
            tool ("preset_load", "Load a preset by the name preset_list gave you. That "
                                 "name carries its library and its path, e.g. "
                                 "'Serum/Factory/Bass/BA - Deep' - pass it "
                                 "back unchanged. The study loop: load one, list its "
                                 "parameter family, read the values, then build on them "
                                 "or restore by resetting what you change.",
                  Json { { "name", pStr ("the name from preset_list, unchanged") } },
                  Json { "name" }),
            tool ("import_preset", "Load a preset from an absolute path - .fxp, "
                                   ".SerumPreset, .vital or .errasynth - including files "
                                   "outside the libraries preset_list indexes. The same "
                                   "load as preset_load, addressed by path: for a preset "
                                   "the user names by where it sits rather than by what it "
                                   "is called.",
                  Json { { "path", pStr ("absolute path to a preset file") } },
                  Json { "path" }),
            // The other half of the preset pair. Without it the page could load a
            // sound and never keep one, which is a strange shape for a tool set a
            // user is meant to work in and walk away from.
            tool ("save", "Write the current sound to disk as a preset, so the user keeps "
                          "it after this session. Give an absolute path; the extension "
                          "picks the format (.errasynth is plain readable text, .vital is "
                          "the engine's own, .fxp is Serum 1). A file that already exists "
                          "is refused unless you pass overwrite - if the name is taken, "
                          "save under a different one instead of forcing it. "
                          "Also write what the preset is FOR while you still remember: "
                          "`note` is the only thing a later session can read back about "
                          "why this sound sounds the way it does, and `style` files it "
                          "where the browser's filter can find it. Keep the note to what "
                          "another person would need: what it is, which three decisions "
                          "make it work, and which knobs to turn for a variant. A preset "
                          "saved without a note is a number nobody can borrow from.",
                  Json { { "path", pStr ("absolute path, e.g. "
                                         "C:/Users/me/Documents/ErraSynth/Presets/My Patch.errasynth") },
                         { "note", pStr ("what this sound is for and why it works, in a few "
                                         "lines; stored as the preset's comments and read "
                                         "back by preset_read/list. Not available on .fxp "
                                         "(62 bytes there)") },
                         { "style", pStr ("one of: Bass, Keys, Pad, Percussion, Sequence, "
                                          "SFX, Experiment, Template, Lead") },
                         { "author", pStr ("optional: who made it") },
                         { "overwrite", pNum ("optional: 1 to replace an existing file") } },
                  Json { "path" }),
            tool ("settings", "Read the editor preferences: the library folders, the "
                              "sound-generation connection (whose key comes back as a "
                              "length only, never in clear) and the theme name. Pass `set` "
                              "to change them. The generation endpoint, model and key are "
                              "the user's connection rather than a parameter of the sound "
                              "and are deliberately not writable from here.",
                  Json { { "set", { { "type", "object" },
                                    { "description", "optional map of preference to new "
                                                     "value: themeName, flagImportGaps, "
                                                     "aiSettingsOpen, genMaxSeconds, "
                                                     "serumDir, serum2Dir, vitalDir, contentDir" } } } }),
            // ---- the skin ---------------------------------------------------
            //
            // Four tools over the editor's colour table. The table is the one part
            // of this instrument a user can see without hearing, and until these
            // existed "make it darker" had no answer from here at all: the theme
            // name was reachable through `settings`, which swaps a whole skin, and
            // the slots themselves were reachable only by a hand editing a
            // .erratheme and restarting.
            //
            // They are tools rather than one generic "skin" passthrough for the
            // same reason every other family is: a model that has to remember the
            // wire spelling of seven actions will use four of them.
            tool ("skin_list", "List every colour slot the editor paints with - its "
                               "short name, which group it belongs to, and the colour it "
                               "holds now - plus this build's skins, the window's current "
                               "SHAPE (shape, radius, shadow, depth, lightBias, light, "
                               "dark) with the accepted range of each key, and any "
                               "`sections` this skin pins: a region that keeps its own "
                               "copy of a slot says so in that slot's `overriddenIn`. Read "
                               "both before setting anything: those names are the whole "
                               "vocabulary, and one you invent is refused by name.",
                  Json::object()),
            tool ("skin_set", "Set one or more colour slots and apply them at once. Give "
                              "`values` as a map of slot name to colour, where a colour is "
                              "'#aarrggbb', '#rrggbb', or [r, g, b] with 0..255 channels. "
                              "Read the slot names from skin_list rather than guessing. "
                              "Live and NOT written to disk - the undo button takes it "
                              "back - so use this to show the user a direction, and "
                              "skin_save only once they want to keep it.",
                  Json { { "values", { { "type", "object" },
                                       { "description", "slot name -> colour, e.g. "
                                                        "{\"pageBg\": \"#ff101014\"}" } } } },
                  Json { "values" }),
            tool ("skin_save", "Write the colours as they are now to disk as a skin and "
                               "wear it - the name becomes the one in the SKIN menu and "
                               "the one the next launch opens with. Call it only after the "
                               "user has seen the result and said to keep it.",
                  Json { { "name", pStr ("the name the SKIN menu will list") },
                         { "author", pStr ("optional") },
                         { "description", pStr ("optional, one line") } },
                  Json { "name" }),
            tool ("skin_load", "Wear an existing skin by name; the names come from "
                               "skin_list's skins. This is the SKIN menu's pick, so it "
                               "also becomes the skin the next launch wears.",
                  Json { { "name", pStr ("a name from skin_list") } },
                  Json { "name" }),
            tool ("skin_style", "Set the skin's SHAPE - the half no colour list shows: "
                                "shape ('neu' | 'flat'), radius, shadow, depth, "
                                "lightBias, light, dark. Call skin_list for the current "
                                "values and each key's range. Reach for this whenever "
                                "the user asks for a different *mood* rather than a "
                                "different hue: a dark skin wants shape 'flat' and a dark "
                                "`light`. Live, not written to disk - the undo button takes "
                                "it back, and skin_save keeps it.",
                  Json { { "values", { { "type", "object" },
                                       { "description", "style key -> value, e.g. "
                                                        "{\"shape\": \"flat\", "
                                                        "\"depth\": 1.5}" } } } },
                  Json { "values" }),
            tool ("library_list", "List folders and files in one of the user's preset "
                                  "libraries (serum | serum2 | vital | errasynth). "
                                  "Explore here before loading anything.",
                  Json { { "library", pStr ("serum, serum2, vital or errasynth") },
                         { "path", pStr ("optional subfolder, relative to the library root") } },
                  Json { "library" }),
            tool ("library_wavetables", "List wavetable files in a library, recursive. "
                                        "serum and serum2 match .wav, vital matches only "
                                        ".vitaltable, and errasynth matches .errawt, "
                                        ".vitaltable and .wav - so its one-shots under "
                                        "Samples/ are listed alongside the tables. "
                                        "Capped at 300 paths.",
                  Json { { "library", pStr ("serum, serum2, vital or errasynth") },
                         { "path", pStr ("optional subfolder, e.g. 'Tables/User' or 'Wavetables'") } },
                  Json { "library" }),
            tool ("library_wavetable_load", "Load a wavetable file from a library into "
                                            "wavetable slot 0..2; slot 0/1/2 feed "
                                            "osc 1/2/3 respectively.",
                  Json { { "library", pStr ("serum, serum2, vital or errasynth") },
                         { "path", pStr ("file path from library_wavetables") },
                         { "slot", pNum ("0..2, default 0") } },
                  Json { "library", "path" }),
            tool ("library_preset_read", "Read a preset file from a library WITHOUT loading "
                                         "it: format, wavetable names and every parameter "
                                         "that differs from default. Study material. Only "
                                         "serum (Serum 1), vital and errasynth patches can "
                                         "be read - serum2 is refused, its importer being "
                                         "unfinished. Its wavetables are unaffected. "
                                         "The answer is a difference, not a dump: "
                                         "`nondefault` holds only the parameters that left "
                                         "their default, `defaulted` counts the rest, "
                                         "`modulations` lists the live matrix slots with "
                                         "source, destination and amount, `wavetables` "
                                         "names the tables it loads, and `notes` is what "
                                         "the author wrote about it - read `notes` first, "
                                         "because two presets can differ by forty numbers "
                                         "and only the note says which three matter. Pass "
                                         "full:1 only if you truly need every value.",
                  Json { { "library", pStr ("serum, vital or errasynth "
                                            "(serum2 is refused for presets)") },
                         { "path", pStr ("file path relative to the library root") },
                         { "full", pNum ("optional: 1 to return every parameter, not just "
                                         "the ones that differ from default") } },
                  Json { "library", "path" }),
            tool ("generate_sample", "Ask a sound-generation model for a short clip and put "
                                     "it in the sample oscillator. Only for what synthesis "
                                     "cannot reach - a real room, a field recording, a "
                                     "voice, an object being struck - never what an "
                                     "oscillator, a filter or an effect could do. It costs "
                                     "a paid call and the user approves each one: if they "
                                     "decline, build the sound from the synthesizer "
                                     "instead and say so. Replaces whatever is in the "
                                     "sample slot.",
                  Json { { "prompt", pStr ("what to generate, e.g. 'a heavy wooden door "
                                           "slamming shut in a stone corridor'") },
                         { "seconds", pNum ("length in seconds; short is better and the cap "
                                            "is enforced") },
                         { "name", pStr ("optional short file name stem") } },
                  Json { "prompt" }),

            // Built in the protocol header rather than here, so the schema can
            // be asserted offline like every other request shape. It never
            // reaches the control server: what it reads is compiled in.
            osai::loadSkillTool(),

            // The notes, off the same shelf and for the same reason - the file
            // belongs to the user rather than to the engine, so these never
            // reach the control server either.
            osai::readNoteTool(),
            osai::writeNoteTool(),
        });
    }

    // ---- undo --------------------------------------------------------------
    //
    // Compare the start and end of a turn with the state at button press.
    // The user may have edited the patch since the model finished.
    //
    // The snapshot is taken lazily, right before the first tool of the turn that
    // can change anything, so a turn that only reads never takes one - which is
    // what keeps a plain question from leaving an undo button behind.

    // The step itself is osai::UndoStep now, because the stack it goes on lives
    // on the processor (AiSession.h) and a conversation kept across the window
    // closing came with an undo stack that had to be kept the same way. Note the
    // lifetime difference: the conversation also goes to disk, the stack does not.

    // Reads are separate local commands. Reject incomplete or misaligned slots.
    bool takeSnapshot (osai::UndoSnapshot& out)
    {
        try
        {
            const Json list = Json::parse (
                server_.dispatchLocal ("{\"cmd\":\"list\"}").toStdString());
            const Json mod = Json::parse (
                server_.dispatchLocal ("{\"cmd\":\"mod\",\"action\":\"list\"}").toStdString());
            // Busy and failed reads must never look like an empty matrix.
            if (! list.value ("ok", false) || ! list.at ("params").is_array()
                || ! mod.value ("ok", false) || ! mod.at ("connections").is_array())
                return false;
            out = osai::snapshotFromReplies (list, mod);
            if (out.params.size() != list.at ("params").size()
                || out.connections.size() != mod.at ("connections").size())
                return false;
            // A successful preview checks these counters up to commit.
            // Read locally so generations never enter the model transcript.
            if (processor_.wrapperType == juce::AudioProcessor::wrapperType_VST3)
                for (auto p = out.params.begin(); p != out.params.end(); ++p)
                    if (const auto input = processor_.presetInputEpoch (p.key()))
                        out.hostInputs.emplace (p.key(), input);

            const Json curves = Json::parse (server_.dispatchLocal (
                R"({"cmd":"mod","action":"curve","op":"list"})").toStdString());
            if (! curves.value ("ok", false) || ! curves.at ("curves").is_array()
                || curves.at ("curves").size() != out.connections.size())
                return false;
            out.curves = curves.at ("curves");
            for (std::size_t i = 0; i < out.curves.size(); ++i)
            {
                const auto& c = out.curves.at (i);
                const auto& link = mod.at ("connections").at (i);
                out.routeGenerations.push_back (processor_.routeGeneration (c.at ("slot").get<int>()));
                if (c.at ("slot") != link.at ("index").get<int>() + 1
                    || c.at ("source") != link.at ("source")
                    || c.at ("destination") != link.at ("destination")
                    || ! c.at ("points").is_array())
                    return false;
            }

            // Read for the same reason the matrix is: the pattern write tools
            // can replace the piano roll, so a snapshot without it would leave a
            // button that cannot bring the notes back.
            const Json pattern = Json::parse (
                server_.dispatchLocal ("{\"cmd\":\"pattern\",\"action\":\"get\"}").toStdString());
            if (! pattern.value ("ok", false) || ! pattern.at ("data").is_string()
                || pattern.at ("data").get_ref<const std::string&>().empty())
                return false;
            osai::attachPattern (out, pattern);

            // And the colours. Read on every step rather than only when the turn
            // named a skin tool: the snapshot is taken *before* the first tool
            // that mutates, so what the turn will go on to do is not known yet.
            // It costs one local dispatch - no socket, no model - and it is what
            // makes "undo" true for a colour the model changed as its fourth
            // call after three parameter writes.
            const Json skin = Json::parse (
                server_.dispatchLocal ("{\"cmd\":\"skin\",\"action\":\"get\"}").toStdString());
            if (! skin.value ("ok", false) || ! skin.at ("values").is_object()
                || ! skin.at ("style").is_object())
                return false;
            osai::attachSkin (out, skin);
        }
        catch (const std::exception&)
        {
            return false;
        }

        // An empty map is not a snapshot of a synthesizer: every engine has
        // hundreds of controls. It means the reply was not what this thinks it
        // was, and restoring it would write nothing while reporting success.
        return out.params.is_object() && ! out.params.empty();
    }

    // Runs on the worker thread, from the tool loop.
    void beginUndoStep()
    {
        pending_ = osai::UndoSnapshot();
        pendingPartial_ = false;
        pendingAssets_ = {};
        pendingGeneration_ = session_.generation();
        lastTool_ = {};
        havePending_ = true;  // Never rebase on a later tool if the first read fails.
        if (! takeSnapshot (pending_))
            pending_ = {};
    }

    // Runs on the worker thread, on every exit from run() - the normal end, a
    // stop, and a throw.
    //
    // All three need it, and the stop is the one that matters most: the changes
    // a stopped turn made are already in the engine, and a user who stopped it
    // is exactly the user who wants them back.
    void finishUndoStep()
    {
        if (! havePending_)
            return;
        havePending_ = false;

        osai::UndoStep step;
        if (pendingGeneration_ != session_.generation()) return;
        step.instance = server_.instanceId().toStdString();
        step.generation = pendingGeneration_;
        // The editor may already be joining this worker. Never dispatch a
        // final read on exit, or include hand edits made after the last tool.
        if (pending_.params.empty() || lastTool_.params.empty())
        {
            pendingAssets_ = {};
            step.notice = "Undo unavailable. Could not read the full turn.";
        }
        else
        {
            step.after = std::move (lastTool_);
            step.assets = std::move (pendingAssets_);
            // Move the three sample controls out of the scalar plan even
            // when the PCM was over budget or the zone map was unsupported.
            if (step.assets.sampleLoaded)
                for (const char* key : osai::TurnAssets::sampleKeys)
                {
                    if (! pending_.params.count (key) || ! step.after.params.count (key)) continue;
                    for (auto& edit : step.assets.edits)
                        if (edit.key == "sample")
                        {
                            if (! edit.controlsBefore.count (key))
                                edit.controlsBefore[key] = pending_.params.at (key);
                            edit.controlsAfter[key] = step.after.params.at (key);
                        }
                    pending_.params[key] = step.after.params.at (key);
                }
            // Newly connected routes disappear when undo disconnects them.
            // Do not subsequently write their curves into a recycled slot.
            auto& edits = step.assets.edits;
            edits.erase (std::remove_if (edits.begin(), edits.end(), [&] (const auto& e)
            {
                // Consecutive AI writes A -> B -> A can bump a render
                // counter even though there is nothing to undo this turn.
                // record() breaks the chain at any intervening edit.
                if (e.before->same (*e.after) && e.controlsBefore == e.controlsAfter)
                {
                    session_.restoredAsset (e, e.expected, true);
                    return true;
                }
                if (e.key.find ("curve ") != 0) return false;
                const auto original = Json::parse (e.before->data);
                const auto sameRoute = [&] (const Json& curve)
                {
                    return original.at ("slot") == curve.at ("slot")
                        && original.at ("source") == curve.at ("source")
                        && original.at ("destination") == curve.at ("destination");
                };
                return std::none_of (pending_.curves.begin(), pending_.curves.end(), sameRoute)
                    || std::none_of (step.after.curves.begin(), step.after.curves.end(), sameRoute);
            }), edits.end());
            const auto undo = osai::planTurnUndo (pending_, step.after, step.after);
            const auto& plan = undo.plan;
            step.partial = pendingPartial_ || ! undo.skipped.empty() || ! step.assets.unavailable.empty();
            if (plan.empty() && step.assets.edits.empty())
            {
                if (! step.partial) return;
                step.assets.edits.clear();
                step.notice = ! step.assets.unavailable.empty()
                    ? "No safe snapshot for " + step.assets.unavailable + "."
                    : undo.skipped.empty()
                    ? "Undo unavailable for asset, curve or skin selection changes."
                    : "Undo unavailable for this matrix layout or remap.";
            }
            else
            {
                step.before = std::move (pending_);
                step.controls = plan.controls;
                step.links = plan.links;
                step.patterns = plan.patterns;
                step.colours = plan.colours;
                step.styles = plan.styles;
            }
        }
        if (step.generation != session_.generation()) return;
        if (! step.notice.empty())
            push (AiLog::Kind::note, juce::String (step.notice));
        session_.pushUndo (std::move (step));

        // Back to the message thread, where every widget lives.
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
        {
            if (safe != nullptr)
                safe->refreshUndoBar();
        });
    }

    // Rebuilt from the top of the stack. Message thread only.
    void refreshUndoBar()
    {
        osai::UndoStep top;
        std::string original;
        if (session_.peekUndo (top))
        {
            original = osai::undoCounts (top.controls, top.links, top.patterns, top.colours, top.styles);
            for (const auto& e : top.assets.edits)
            {
                if (! original.empty()) original += ", ";
                original += e.key;
            }
        }
        const auto text = osai::undoButtonText (original, top.partial, ! top.notice.empty());
        undoBar_.setTooltip (juce::String (text.hint));
        undoBar_.setButtonText (juce::String (text.label));
        undoBar_.setVisible (! text.label.empty());

        // Not while a turn is running: the step this would take back is still
        // being written, and half of it has not happened yet.
        undoBar_.setEnabled (! stopping_);

        resized();
    }

    void doUndo()
    {
        if (isThreadRunning() || stopping_ || ! undoBar_.isEnabled()) return;
        waves_.stopListening();
        // Held across the whole thing, so a step cannot be pushed underneath the
        // one being read. It costs the worker nothing: the bar is disabled while
        // it runs, so there is no turn in flight to push one.
        const juce::ScopedLock sl (session_.undoLock());

        osai::UndoStep top;
        if (! session_.peekUndo (top))
            return;

        if (top.instance != server_.instanceId().toStdString() || top.generation != session_.generation())
        {
            push (AiLog::Kind::error, "Undo refused. This step belongs to another instance or project.");
            return;
        }
        if (! top.notice.empty())
        {
            session_.popUndo();
            push (AiLog::Kind::note, juce::String (top.notice) + " Nothing changed.");
            refreshUndoBar();
            return;
        }

        osai::UndoSnapshot now;
        if (! top.retryAssets && ! takeSnapshot (now))
        {
            push (AiLog::Kind::error,
                  "could not read the current state, so nothing was undone");
            return;
        }

        auto undo = top.retryAssets ? osai::TurnUndo()
                                    : osai::planTurnUndo (top.before, top.after, now);
        const auto& plan = undo.plan;
        // Stop at the first refusal. A batch can succeed at the protocol
        // level while reporting individual failures. Keep the step until
        // readback confirms that the tracked state was actually restored.
        for (const auto& command : plan.commands)
        {
            bool accepted = false;
            try
            {
                const Json reply = Json::parse (
                    server_.dispatchLocal (juce::String (command.dump())).toStdString());
                accepted = reply.value ("ok", false)
                        && (! reply.count ("errors") || reply.at ("errors").empty());
            }
            catch (const std::exception&)
            {
                accepted = false;
            }

            if (! accepted)
            {
                push (AiLog::Kind::error,
                      "undo stopped: a change was refused. Check the current state before retrying.");
                return;
            }
        }

        osai::UndoSnapshot restored;
        if (! plan.empty() && (! takeSnapshot (restored)
            || ! osai::restorePlan (undo.target, restored).empty()
            || ! osai::sameMatrix (undo.target, restored)))
        {
            push (AiLog::Kind::error,
                  "undo could not verify the result. Check the current state before retrying.");
            return;
        }

        std::string assets;
        for (std::size_t i = 0; i < top.assets.edits.size(); ++i)
        {
            const auto& e = top.assets.edits[i];
            int revision = -1;
            const auto status = server_.restoreAiAsset (e, revision);
            waves_.undoResult (e, status);
            if (status == osai::AssetResult::failed)
            {
                if (! undo.skipped.empty())
                    push (AiLog::Kind::error, "Undo skipped to protect edits: " + juce::String (undo.skipped));
                session_.keepPendingAssets (i, revision);
                refreshUndoBar();
                push (AiLog::Kind::error, "Undo stopped at " + juce::String (e.key)
                    + ". Earlier changes may have been restored. Check and retry.");
                return;
            }
            if (status == osai::AssetResult::conflict) undo.skip (e.key);
            if (status == osai::AssetResult::restored)
            {
                session_.restoredAsset (e, revision);
                if (! assets.empty() || ! plan.empty()) assets += ", ";
                assets += e.key;
            }
        }
        session_.popUndo();
        const auto counts = osai::undoCounts (plan.controls, plan.links, plan.patterns,
                                              plan.colours, plan.styles) + assets;
        if (! counts.empty() || ! undo.skipped.empty() || (! top.partial && top.assets.unavailable.empty()))
            push (AiLog::Kind::note, juce::String (osai::undoResultText (counts, undo.skipped)));
        if (! top.assets.unavailable.empty())
            push (AiLog::Kind::error, "Could not restore " + juce::String (top.assets.unavailable) + ".");
        else if (top.partial)
            push (AiLog::Kind::note, "Some assets, routing or the skin selection could not be restored.");

        // Safely called with the lock held above: it is recursive, and it takes
        // it again only to read one string under the same guard.
        refreshUndoBar();
    }

    // ---- conversation ------------------------------------------------------

    void openComparison (WaveProposal proposal)
    {
        if (settingsOpen_) applySettingsFold (false);
        waves_.open (std::move (proposal));
    }

    void send()
    {
        if (stopping_ || isThreadRunning())
        {
            // The button is showing STOP in this state, so this is only reached
            // by the env hook or a race - but it stays a no-op rather than a
            // queue, because a second request is never what was meant.
            push (AiLog::Kind::note, "still working - press STOP to abandon it");
            return;
        }

        const juce::String text = input_.getText().trim();
        if (text.isEmpty())
            return;
        const auto chat = chatFields_.capture();
        if (auto why = chatProblem (chat); why.isNotEmpty())
        {
            setSettingsOpen (true);
            presets_.setNote (why, true);
            return; // Keep the draft.
        }
        waves_.close();
        turnWaves_.reset();
        waveOrigin_.reset();
       #if ! ERRA_FX_ONLY
        waveTurn_ = WaveProposal::requested (text);
        if (waveTurn_) waveOrigin_ = waves_.origin();
       #endif
        input_.clear();

        // Publish both rows together. The worker never re-reads a key or
        // endpoint from mutable preferences, even after waiting for consent.
        turnChat_ = chat;
        turnAudio_ = audioFields_.capture();

        // The worker's provider, kept as a member so stopWork() can reach the
        // socket it is blocked on. Rebuilt in place per request because the
        // address can change between two of them - and in place rather than by
        // assignment, because the critical section inside it makes the provider
        // non-copyable, which is the correct trade: the lock is what lets
        // stopWork() cancel a stream belonging to this thread.
        chatProvider_.baseUrl = chat.address;
        chatProvider_.model = chat.model;
        chatProvider_.apiKey = chat.key;

        // SETTINGS > AI DEEP THINKING, read per request rather than cached, so a
        // flip takes effect on the next message instead of on the next window.
        //
        // Handed over as a flag and reconciled in osai::effectiveDialect, which
        // is the only place that knows /v1/responses is an OpenAI path: an
        // Anthropic or Gemini address with this on keeps its own dialect instead
        // of being sent to a URL that does not exist on it.
        chatProvider_.useResponses = UiSettings::get().aiDeepThink();

        // Before the question joins the array, not after: a turn that was cut in
        // half last time - STOP pressed while its second tool was still pending -
        // is sitting in the conversation with a reply missing, and appending here
        // would bury it in the middle where no tail-shaped check can see it. The
        // provider's answer to that shape is a 400 that reads like a bad key.
        // `load` repairs a session that came off the disk; this repairs the one
        // that never left the process. See AiSession::dropIncompleteRounds.
        session_.dropIncompleteRounds();

        appendConvo (Json { { "role", "user" }, { "content", text.toStdString() } });
        push (AiLog::Kind::you, text);
        setStatus ("thinking...");
        setStopping (true);
        if (! startThread())
        {
            waveOrigin_.reset();
            setStopping (false);
            setStatus ("idle");
            push (AiLog::Kind::error, "Could not start the chat worker. Please retry.");
        }
    }

    void run() override
    {
        // Everything that has to happen however the turn ends, as one guard
        // rather than as calls at each exit.
        //
        // This is not tidiness. There are four ways out of the loop below and
        // three of them are `return`s, and the button reset used to sit after
        // the loop - so a turn that ended in a plain answer never reached it. The
        // page then went on showing STOP with no thread behind it, and the next
        // press took the stop path, which disables the send button and leaves it
        // that way: unusable until the plugin window is rebuilt. The exits that
        // skip the cleanup are exactly the ones nobody thinks to test.
        struct OnExit
        {
            AiPage& page;

            ~OnExit()
            {
                page.chatProvider_.abort();     // in case a stop never came
                page.finishUndoStep();

                // First, before the disk write and whatever else may take
                // milliseconds: let go of every note the model pressed and did
                // not release. `note_on` is an audition, and the turn is the
                // audition's end; a note the model forgot - or pressed in the
                // call before a stop - used to ring on into the user's session,
                // which on a long-release patch reads as "the synth is stuck".
                page.server_.releaseHeldNotes();

                // Last, and on every way out including a stop and the window
                // being closed mid-turn: the conversation now outlives this page,
                // and a turn that ends because the user looked away is exactly the
                // one whose messages have to reach the disk. `save` settles a
                // half-finished round on its way out, so what lands on disk is
                // already a conversation that can be sent again - the load-time
                // repair then only has older files to deal with.
                page.session_.save();

                // The widget half goes to the message thread, which is where
                // every widget lives - and is what the old direct call got away
                // with only because it so rarely ran.
                if (page.threadShouldExit()) page.turnWaves_.reset();
                juce::MessageManager::callAsync (
                    [safe = juce::Component::SafePointer<AiPage> (&page),
                     proposal = std::move (page.turnWaves_)] () mutable
                    {
                        if (safe == nullptr) return;
                        safe->setStopping (false);
                        const auto origin = std::exchange (safe->waveOrigin_, std::nullopt);
                        if (! proposal || ! origin) return;
                        if (*origin == safe->waves_.origin())
                            safe->openComparison (std::move (*proposal));
                        else
                            safe->push (AiLog::Kind::note, "音色已切换，请重新请求波表对比。");
                    });
            }
        } onExit { *this };

        try
        {
            for (int round = 0; round < kMaxRounds && ! threadShouldExit(); ++round)
            {
                // The closing round goes out without tools, so the model has to
                // answer with what the earlier rounds gave it. That is what
                // makes the cap cost a shorter answer instead of silence: it
                // was going to be cut off at this round either way, and one
                // round spent asking it to summarise beats the same round spent
                // setting a tenth parameter nobody will hear about.
                const bool wrapUp = (round == kMaxRounds - 1);

                if (wrapUp)
                    push (AiLog::Kind::note, "last round - answering with what it has");

                // Cleared per round, because each round's answer is its own row:
                // a round that streams and then calls a tool must not have the
                // next round's prose appended to the text it already showed.
                sawDelta_ = false;
                Json response = postChat (! wrapUp);

                if (threadShouldExit())
                    break;

                if (! response.count ("choices") || response["choices"].empty())
                    throw std::runtime_error ("no choices in the response");

                const Json& message = response["choices"][0]["message"];

                if (message.count ("tool_calls") != 0 && message["tool_calls"].is_array()
                    && ! message["tool_calls"].empty())
                {
                    // A server that answers a request carrying no tools with a
                    // tool call anyway leaves nothing to show. Say what it asked
                    // for rather than print an empty row - and do not run it,
                    // because there is no round left to report its result in.
                    if (wrapUp)
                    {
                        appendConvo (withThinking (Json { { "role", "assistant" },
                                                          { "content", "(stopped at the tool round limit)" } }));
                        push (AiLog::Kind::note,
                              "the model asked for a tool on the closing round; it was not run");
                        setStatus ("idle");
                        return;
                    }

                    Json stored = message;
                    // DeepSeek can send "content": null when the turn is tool
                    // calls only; a null trips later value() reads and some
                    // backends reject it on the way back, so normalise it.
                    if (stored.count ("content") != 0 && stored["content"].is_null())
                        stored["content"] = "";
                    appendConvo (withThinking (std::move (stored)));
                    runToolCalls (message["tool_calls"]);
                    if (turnWaves_ && ! threadShouldExit())
                    {
                        const std::string text = "准备两版波表供比较。点击应用后才会修改音色。";
                        appendConvo (Json { { "role", "assistant" }, { "content", text } });
                        push (AiLog::Kind::ai, juce::String (text));
                        setStatus ("idle");
                        return;
                    }
                    continue;
                }

                const std::string content
                    = message.count ("content") != 0 && message["content"].is_string()
                        ? message["content"].get<std::string>() : std::string();
                appendConvo (withThinking (Json { { "role", "assistant" }, { "content", content } }));

                // A streamed answer is already on screen, a fragment at a time.
                // Pushing it here as well would print the whole reply a second
                // time - which is exactly what happens with a server that
                // ignored the streaming request, and nothing else.
                if (! sawDelta_)
                    push (AiLog::Kind::ai, juce::String (content));

                setStatus ("idle");
                return;
            }

            // Only the break above reaches this - the closing round returns
            // from inside the loop - so the one way to arrive here is the user
            // pressing STOP. Saying "stopped after 20 tool rounds" would blame
            // the cap for something the user did.
            keepStoppedRound();
            push (AiLog::Kind::note, "stopped");
            setStatus ("idle");
        }
        catch (const std::exception& e)
        {
            // A stop tears the socket down, which surfaces here as a read
            // failure. Reporting that as an error would blame the server for
            // something the user did, so the exit flag is checked first.
            if (threadShouldExit())
            {
                keepStoppedRound();
                push (AiLog::Kind::note, "stopped");
            }
            else
            {
                // A real failure keeps no message. The error line is that
                // round's whole record, and an empty answer wedged in front of
                // the next question would tell the model it had replied.
                push (AiLog::Kind::error, turnChat_.safeError (juce::String (e.what())));
                setStatus ("error");
                return;
            }
        }

        // The abort and the button reset are in the guard at the top of this
        // function, because two of the four exits are `return`s above this line.
    }

    void rebasePending (const osai::UndoSnapshot& live)
    {
        // A hand edit to a loader control also protects the PCM.
        if (pendingAssets_.sampleLoaded)
            for (const char* key : osai::TurnAssets::sampleKeys)
                if (lastTool_.params.count (key) && live.params.count (key)
                    && (lastTool_.params.at (key) != live.params.at (key)
                        || pending_.hostTookOver (key, lastTool_, live)))
                {
                    pendingAssets_.record ({}, "sample", {}, {});
                    break;
                }
        osai::rebaseTurn (pending_, lastTool_, live);
    }

    void prepareWrite (bool reviewed = false)
    {
        if (! havePending_)
        {
            beginUndoStep();
            if (reviewed) lastTool_ = pending_;
        }
        else if (! lastTool_.params.empty() && ! pending_.params.empty())
        {
            osai::UndoSnapshot live;
            if (! takeSnapshot (live)) pending_ = {};
            else
            {
                rebasePending (live);
                if (reviewed) lastTool_ = std::move (live);
            }
        }
        // Only a reviewed parameter edit has a precise write receipt.
        if (! reviewed) lastTool_ = {};
    }

    void completeWrite (const Json* reviewed = nullptr)
    {
        osai::UndoSnapshot settled;
        if (! pending_.params.empty() && takeSnapshot (settled))
        {
            if (reviewed != nullptr)
            {
                osai::projectPreviewWrites (pending_, lastTool_, *reviewed);
                rebasePending (settled);
            }
            lastTool_ = std::move (settled);
        }
        else
            pending_ = {};
    }

    bool landGeneratedSample (const juce::File& file, const juce::String& name)
    {
        return server_.landAiSample (pendingAssets_, file, name, [this] (bool before)
        {
            if (before) prepareWrite();
            else completeWrite();
        }, generationStamp_);
    }

    void runToolCalls (const Json& calls)
    {
        if (! calls.is_array())
            return;

        std::size_t ran = 0;

        for (const auto& call : calls)
        {
            if (threadShouldExit())
                break;

            const std::string id = call.value ("id", std::string());
            const Json& fn = call.count ("function") != 0 ? call["function"] : Json::object();
            const std::string name = fn.value ("name", std::string());

            Json args = Json::object();
            try
            {
                if (fn.count ("arguments") != 0)
                    args = Json::parse (fn.value ("arguments", std::string()));
            }
            catch (const std::exception&)
            {
                args = Json::object();
            }

            // Before the first tool of the turn that can write, remember what
            // the engine looked like. Here rather than at the top of the turn
            // because that is what makes the step's window exact: a turn that
            // reads and then writes takes its snapshot at the write, not at the
            // question. The trace flag is set after, since starting a step
            // clears it.
            const std::string op = (name == "mod_curve" || name == "lfo_shape") && args.is_object()
                && args.count ("op") && args.at ("op").is_string()
                    ? args.at ("op").get<std::string>() : "get";
            const bool readCurve = (name == "lfo_shape" && op != "set")
                || (name == "mod_curve" && (op == "get" || op == "list" || op == "samples" || op == "probe"));
            // Gate again at dispatch. Providers can emit unadvertised calls
            // or append more calls in the same round after a proposal.
            const bool blocked = turnWaves_.has_value()
                || (waveTurn_ ? ! WaveProposal::allowedTool (name) : name == "wave_compare");
            const bool previewBatch = name == "set_many" && args.is_object()
                && args.count ("dryRun") && args.at ("dryRun") == true;
            const bool writes = ! blocked && name != "wave_compare" && ! readCurve && ! previewBatch
                                && name != "generate_sample" && osai::toolMutates (name);
            const bool reviewed = name == "apply_parameter_preview";
            if (writes) prepareWrite (reviewed);

            pushToolStart (juce::String (name), name == "wave_compare" ? juce::String() : juce::String (args.dump()));

            Json result;
            const double startedAt = juce::Time::getMillisecondCounterHiRes();
            try
            {
                if (blocked) throw std::runtime_error ("Tool unavailable in this turn. No change was made.");
                result = Json::parse (executeTool (name, args).toStdString());
            }
            catch (const std::exception& e)
            {
                result = Json { { "error", e.what() } };
            }

            if (writes && ! pending_.params.empty())
            {
                completeWrite (reviewed ? &result : nullptr);
                if (name != "library_wavetable_load" && name != "mod_curve" && name != "lfo_shape"
                    && osai::toolLeavesTrace (name)
                    && result.is_object() && result.value ("ok", false))
                    pendingPartial_ = true;
            }

            // The result is settled before anything looks at it, and the one
            // line the card shows is drawn afterwards, behind its own guard.
            //
            // This is not tidiness. The description used to be the last thing
            // inside the try above, so a describer that threw landed in the catch
            // and - because the tool had already run by then - replaced what it
            // did with an error. note_on played its note and then threw while
            // being described, and the model was handed the throw as the tool's
            // result, so it told the user the note had failed. A reader of a
            // result must never be able to change it.
            const bool failed = hasKey (result, "error");
            juce::String brief;
            try
            {
                brief = describeResult (name, result);
            }
            catch (const std::exception&)
            {
                // describeResult is total for every reply the server sends, so
                // this is not a path a user should ever reach. It exists so that
                // reaching it costs a vaguer card rather than the whole turn.
                brief = failed ? juce::String ("error") : juce::String ("ok");
            }

            // Timed around the call and nothing else: the number on the card is
            // what the tool cost, not what the exchange that asked for it cost.
            pushToolDone (juce::String (name), brief,
                          (int) std::lround (juce::Time::getMillisecondCounterHiRes() - startedAt),
                          failed, juce::String (result.dump()));

            // Clipped by structure rather than by bytes. The byte cut this
            // replaced took the first 16000 characters and appended
            // "...(truncated)", which left the model holding invalid JSON and
            // kept whichever keys sorted first - a preset listing lost `roots`
            // and `total`, the two things that say what it was not being shown.
            // osai::clipToolResult cuts the arrays instead and marks the cut.
            const std::string content
                = osai::clipToolResult (result, (size_t) kMaxToolChars);
            appendConvo (Json { { "role", "tool" },
                                { "tool_call_id", id },
                                { "content", content } });
            ++ran;
        }

        // Every call the model asked for is answered, including the ones that
        // never ran. A round is one `assistant` message carrying N `tool_calls`
        // and N replies, and stopping between two of them used to leave N-1: the
        // request that fails is not this one - it is the *next* one, minutes
        // later, and it fails with a 400 about message structure, which names
        // neither the stop nor the tool. One line per skipped call is a cheap
        // price for a conversation that stays sendable.
        //
        // The window closing takes the other way out of the loop above (the page
        // signals the flag before it starts waiting), so this runs on that path
        // too - and then `save` writes a file that is already whole.
        for (std::size_t k = ran; k < (std::size_t) calls.size(); ++k)
            appendConvo (Json { { "role", "tool" },
                                { "tool_call_id", calls[k].value ("id", std::string()) },
                                { "content",
                                  Json { { "error",
                                           "not run: the turn was stopped before this call" } }
                                      .dump() } });
    }

    juce::String describeResult (const std::string& tool, const Json& result) const
    {
        if (tool == "apply_parameter_preview" && hasKey (result, "code"))
        {
            if (result["code"] == "PREVIEW_NEEDS_AUDIO") return "未写入 · 请恢复音频处理后再确认";
            if (result["code"] == "STALE_PREVIEW") return "未写入 · 参数已变，请重新预览";
        }
        if (tool == "wave_compare" && result.is_object() && result.value ("queued", false))
            return "已提出两版波表";
        if (hasKey (result, "error"))
        {
            // The reason is what lets the model correct itself - "unknown
            // control: xyz" means the name was wrong, not the value.
            std::string why = result["error"].is_string()
                ? result["error"].get<std::string>() : result["error"].dump();
            return juce::String ("error: ") + juce::String (why);
        }
        if (hasKey (result, "value"))
            return juce::String (result["value"].get<double>(), 3);
        // A read of several controls answers with a map, and there is no one
        // value to print: "ok" would be a card that says nothing about the
        // thing it was asked to report. Bounded, because a read of forty names
        // would otherwise be the whole panel.
        if (tool == "get" && hasKey (result, "state") && hasKey (result, "differences"))
        {
            const auto state = result.value ("state", std::string());
            if (state == "changed") return "复核 · " + juce::String ((int) result["differences"].size()) + " 项不同";
            if (state == "pending") return "复核 · 等待宿主处理";
            if (state == "awaiting_audio") return "复核 · 恢复音频后再查";
            if (state == "matches_now") return "复核 · 当前一致";
        }
        if (hasKey (result, "values") && result["values"].is_object())
        {
            juce::String s;
            int shown = 0;
            const int total = (int) result["values"].size();
            for (auto it = result["values"].begin();
                 it != result["values"].end() && shown < 3; ++it, ++shown)
            {
                if (s.isNotEmpty())
                    s << ", ";
                s << juce::String (it.key()) << "="
                  << (it.value().is_number() ? juce::String (it.value().get<double>(), 3)
                                             : juce::String (it.value().dump()));
            }
            if (total > shown)
                s << " (+" << juce::String (total - shown) << " more)";
            return s.isNotEmpty() ? s : juce::String ("nothing");
        }
        if (hasKey (result, "applied") && hasKey (result, "style")
            && result["style"].is_object())
        {
            // The shape half answers with `applied` as well, and "2 applied" would
            // not say what kind of thing moved. Named before the generic count for
            // that reason; the two lines after it are the ones a user can see.
            const auto& st = result["style"];
            auto s = juce::String (result["applied"].get<int>()) + " shape, now "
                   + juce::String (st.value ("shape", std::string()))
                   + " r" + juce::String (st.value ("radius", 0.0), 0)
                   + " d" + juce::String (st.value ("depth", 0.0), 1);
            // A section that names this key keeps its own value, so the count is
            // right and the window is not all that moved. Said in the card as
            // well as in the JSON: the card is what the user reads.
            if (hasKey (result, "pinned") && result["pinned"].is_object())
                s << " (some sections keep their own)";
            return s;
        }
        if ((tool == "set_many" || tool == "apply_parameter_preview")
            && hasKey (result, "applied") && result["applied"].is_object())
        {
            if (hasKey (result, "errors") && ! result["errors"].empty())
                return "未写入 · 请检查参数";
            if (result.value ("dryRun", false))
                return "仅预览 · " + juce::String ((int) result.at ("changes").size()) + " 项参数";
            const int count = (int) result["applied"].size()
                            - (hasKey (result, "unchanged") ? (int) result["unchanged"].size() : 0);
            if (tool == "apply_parameter_preview" && count == 0) return "参数未变";
            return "已写入 " + juce::String (count) + " 项参数";
        }
        if (hasKey (result, "applied"))
        {
            auto s = juce::String (result["applied"].get<int>()) + " applied";
            if (hasKey (result, "shadowed") && result["shadowed"].is_object())
                s << " (some sections keep their own)";
            return s;
        }
        if (hasKey (result, "reset"))
            return juce::String (result["reset"].get<int>()) + " reset";
        // The skin's own three answers. Order matters: a `skin set` reply carries
        // both `applied` and `skin`, and the count above is the more useful half
        // of it - "wearing Classic" would hide how many colours moved.
        if (hasKey (result, "slots") && result["slots"].is_array())
            return juce::String ((int) result["slots"].size()) + " colours, wearing "
                 + juce::String (result.value ("skin", std::string()));
        if (hasKey (result, "file") && hasKey (result, "name"))
            return "saved " + juce::String (result.value ("name", std::string()));
        if (hasKey (result, "skin"))
            return "wearing " + juce::String (result.value ("skin", std::string()));
        // The name lists have no single value to print and the list *is* what
        // was asked for, so the card counts them rather than saying "ok".
        if (hasKey (result, "sources") && result["sources"].is_array())
            return juce::String ((int) result["sources"].size()) + " modulation sources";
        if (hasKey (result, "monoTotal"))
            return juce::String (result["monoTotal"].get<int>()) + " mono + "
                 + juce::String (result["polyTotal"].get<int>()) + " poly destinations";
        // Ahead of the generic count branch below: a pattern reply carries a
        // count of its own, and "7 entries" would be a card about the wrong
        // thing.
        if (hasKey (result, "notes") && hasKey (result, "lengthSteps"))
            return juce::String (result["count"].get<int>()) + " note(s), "
                 + juce::String (result.value ("lengthSteps", 0)) + " steps";
        if (hasKey (result, "driven"))
            return juce::String (result.value ("name", std::string ("?"))) + " raw "
                 + juce::String (result["raw"].get<double>(), 3);
        if (hasKey (result, "saved"))
            return result["saved"].get<bool>()
                       ? "saved " + juce::String (result.value ("file", std::string()))
                       : juce::String ("not saved");
        if (hasKey (result, "loaded"))
            return "slot " + juce::String (result.value ("slot", 0)) + ": "
                 + juce::String (result.value ("name", std::string ("?")));
        // `slot` before `index`, and after `loaded` because that reply has a
        // slot of its own (a sample slot) with more to say about it.
        //
        // The matrix counts connections from 0 in the engine and from 1 on the
        // page, and this card is where a caller reads a number to type back
        // into mod_curve. Printing the raw index is how "slot 4" came to mean
        // the fifth connection. Replies carry both numbers now; the card prints
        // the one that is safe to pass back.
        if (hasKey (result, "slot"))
            return "slot " + juce::String (result["slot"].get<int>());
        if (hasKey (result, "index"))
            return "slot " + juce::String (result["index"].get<int>() + 1);
        if (hasKey (result, "count"))
            return juce::String (result["count"].get<int>()) + " entries";
        if (hasKey (result, "preset"))
        {
            const std::string name = result["preset"].is_string()
                                         ? result["preset"].get<std::string>() : std::string();
            // The standalone has no preset loaded until one is loaded, and half
            // an arrow with nothing after it says less than this does.
            return name.empty() ? juce::String ("none loaded") : juce::String (name);
        }
        if (hasKey (result, "skill"))
            return juce::String (osai::describeSkillLoad (
                result["skill"].get<std::string>(), (std::size_t) result.value ("chars", 0)));
        // Which reply this is comes from the tool and not from the keys in it:
        // "note" is a kind word to read_note, the midi note to note_on, and a
        // sentence to generate. Guessing from the key is what made a note that
        // had already played report failure, so the protocol layer owns the rule
        // and the test pins it.
        {
            const std::string line = osai::describeNoteToolReply (tool, result);
            if (! line.empty())
                return juce::String (line);
        }
        return "ok";
    }

    // ---- tool execution through the control dispatcher ---------------------

    juce::String executeTool (const std::string& name, const Json& args)
    {
        if (args.count ("checkId") && name != "get")
            throw std::runtime_error ("Use get with checkId only.");
        if ((args.count ("previewId") || args.count ("allowStoppedAudio")) && name != "apply_parameter_preview")
            throw std::runtime_error ("Use previewId and allowStoppedAudio only with apply_parameter_preview.");
        if (args.count ("dry_run") || args.count ("audition")
            || (name != "set_many" && (args.count ("dryRun") || args.count ("presetEdit"))))
            throw std::runtime_error ("Use set_many with dryRun=true to preview, or measure for a phrase.");
        // The toolsForRequest() filter is what keeps the model from asking; this
        // is what keeps a call from *arriving* anyway - a turn that was already
        // in flight when the switch was flipped still carries the four names, and
        // "the switch is off" has to be true of the note that was already on the
        // wire. Refused in words, so the model stops instead of retrying.
        if (name == "wave_compare")
        {
            if (! waveTurn_ || turnWaves_)
                throw std::runtime_error ("An explicit wavetable comparison request is required.");
            turnWaves_ = WaveProposal::parse (args);
            if (! turnWaves_)
                throw std::runtime_error ("Expected slot 0..2 and two distinct candidates with name, change, "
                                          "listenFor and 1..128 harmonic amplitudes in [-1,1].");
            return R"({"ok":true,"queued":true,"applied":false})";
        }
        if (isAuditionTool (name) && ! UiSettings::get().aiAudition())
            throw std::runtime_error ("audition is switched off in SETTINGS: the AI may not play "
                                      "the keyboard. Do not try again; describe the sound instead, "
                                      "or use measure, which plays nothing.");

        // Answered here rather than by the control server, because what it reads
        // is a document compiled into the plugin instead of engine state. It
        // returns before the dispatcher is reached, and it changes nothing -
        // which is why toolMutates() in AiProviderProtocol.h leaves it out.
        if (name == "load_skill")
        {
            const std::string wanted = args.count ("name") != 0 && args["name"].is_string()
                                           ? args["name"].get<std::string>()
                                           : std::string();
            const agent::Doc* doc = agent::findDoc (agent::docs(), wanted);

            if (doc == nullptr)
                return juce::String (osai::unknownSkillReply (wanted,
                                                              agent::availableNames()).dump());

            // The document's own id, not what was asked for: the two differ only
            // in case, and answering with the canonical one keeps the log honest
            // about which document was actually opened.
            return juce::String (osai::skillLoadedReply (doc->id, doc->body).dump());
        }

        // The notes, answered here for load_skill's reason: what they touch is
        // the user's file, not the engine, and the control server has never
        // heard of it. write_note is the only tool in this page that puts
        // anything on disk, and it only ever appends.
        if (name == "read_note" || name == "write_note")
            return runNoteTool (name, args);

        Json req;
        auto opt = [&] (const char* key)
        { return args.count (key) != 0 && ! args[key].is_null(); };

        if (name == "list")
        {
            req = { { "cmd", "list" } };
            if (opt ("prefix"))
                req["prefix"] = args["prefix"].get<std::string>();
        }
        else if (name == "get")
        {
            if (args.count ("checkId"))
            {
                if (args.size() != 1 || ! processor_.supportsPresetEdit())
                    throw std::runtime_error ("Pass checkId alone on the original instrument.");
                req = { { "cmd", "get" }, { "checkId", args.at ("checkId") } };
            }
            else if (args.count ("names") && args.at ("names").is_array())
                req = { { "cmd", "get" }, { "names", args.at ("names") } };
            else
                throw std::runtime_error ("Pass parameter names or a checkId.");
        }
        else if (name == "set")
        {
            req = { { "cmd", "set" }, { "name", args["name"] } };
            if (opt ("label"))
                req["label"] = args["label"].get<std::string>();
            else if (opt ("value"))
                req["value"] = args["value"].get<double>();
            else
                throw std::runtime_error ("set needs a value or a label");
        }
        else if (name == "set_many")
        {
            if (! args.is_object() || ! args.count ("values")
                || args.size() != 1 + args.count ("dryRun") + args.count ("presetEdit")
                || (args.count ("dryRun") && ! args.at ("dryRun").is_boolean())
                || (args.count ("presetEdit") && ! args.at ("presetEdit").is_boolean()))
                throw std::runtime_error ("set_many takes values and optional boolean dryRun and presetEdit");
            if (args.value ("presetEdit", false) && ! args.value ("dryRun", false))
                throw std::runtime_error ("For presetEdit, first request dryRun=true then use apply_parameter_preview.");
            req = { { "cmd", args.value ("dryRun", false) ? "previewParameters" : "setManyStrict" },
                    { "values", args.at ("values") } };
            if (args.value ("presetEdit", false)) req["presetEdit"] = true;
        }
        else if (name == "apply_parameter_preview")
        {
            if (! args.is_object() || args.size() != 1 + args.count ("allowStoppedAudio") || ! opt ("previewId"))
                throw std::runtime_error ("Use the original previewId. Do not resend values.");
            req = { { "cmd", "applyParameterPreview" }, { "previewId", args.at ("previewId") } };
            if (args.count ("allowStoppedAudio")) req["allowStoppedAudio"] = args.at ("allowStoppedAudio");
        }
        else if (name == "reset")
        {
            req = { { "cmd", "reset" } };
            if (opt ("name"))
                req["name"] = args["name"].get<std::string>();
            if (opt ("prefix"))
                req["prefix"] = args["prefix"].get<std::string>();
        }
        else if (name == "mod_list")
        {
            req = { { "cmd", "mod" }, { "action", "list" } };
        }
        else if (name == "mod_connect")
        {
            req = { { "cmd", "mod" },
                    { "action", "connect" },
                    { "source", args["source"] },
                    { "destination", args["destination"] } };
            if (opt ("amount"))
                req["amount"] = args["amount"].get<double>();
        }
        else if (name == "mod_disconnect")
        {
            req = { { "cmd", "mod" },
                    { "action", "disconnect" },
                    { "source", args["source"] },
                    { "destination", args["destination"] } };
        }
        else if (name == "mod_set")
        {
            // Addressed by pair, never by slot: the slot knobs are ordinary
            // controls and `set` can already write them, but only a pair keeps
            // its meaning across a rewire.
            req = { { "cmd", "mod" },
                    { "action", "set" },
                    { "source", osai::requireStringArg (args, "source", "mod_set") },
                    { "destination", osai::requireStringArg (args, "destination", "mod_set") } };
            if (opt ("amount"))
                req["amount"] = osai::requireNumberArg (args, "amount", "mod_set");
            if (opt ("power"))
                req["power"] = osai::requireNumberArg (args, "power", "mod_set");
            if (opt ("bipolar"))
                req["bipolar"] = osai::requireNumberArg (args, "bipolar", "mod_set") != 0.0;
            if (opt ("stereo"))
                req["stereo"] = osai::requireNumberArg (args, "stereo", "mod_set") != 0.0;
            if (opt ("bypass"))
                req["bypass"] = osai::requireNumberArg (args, "bypass", "mod_set") != 0.0;
        }
        else if (name == "lfo_shape")
        {
            // Keep the integer index and boolean smoothing intact for the wire validator.
            req = { { "cmd", "mod" }, { "action", "lfo_shape" } };
            for (const auto* field : { "lfo", "op", "points", "smooth" })
                if (args.count (field) != 0) req[field] = args.at (field);
        }
        else if (name == "mod_curve")
        {
            // One branch for the whole curve family, because every op addresses
            // the same link and differs only in which fields it reads. The
            // server rejects the combinations that do not make sense; nothing
            // is decided here beyond which fields to carry over.
            req = { { "cmd", "mod" }, { "action", "curve" } };
            if (opt ("op"))
                req["op"] = osai::requireStringArg (args, "op", "mod_curve");
            if (opt ("slot"))
                req["slot"] = osai::requireNumberArg (args, "slot", "mod_curve");
            if (opt ("source"))
                req["source"] = osai::requireStringArg (args, "source", "mod_curve");
            if (opt ("destination"))
                req["destination"] = osai::requireStringArg (args, "destination", "mod_curve");
            if (opt ("points"))
                req["points"] = args["points"];
            if (opt ("name"))
                req["name"] = osai::requireStringArg (args, "name", "mod_curve");
            if (opt ("axis"))
                req["axis"] = osai::requireStringArg (args, "axis", "mod_curve");
            if (opt ("smooth"))
                req["smooth"] = osai::requireNumberArg (args, "smooth", "mod_curve") != 0.0;
        }
        else if (name == "mod_sources")
        {
            req = { { "cmd", "mod" }, { "action", "sources" } };
        }
        else if (name == "mod_destinations")
        {
            Json r = { { "cmd", "mod" }, { "action", "destinations" } };
            const bool narrowed = opt ("prefix");

            if (narrowed)
                r["prefix"] = osai::requireStringArg (args, "prefix", "mod_destinations");

            // A narrowed request comes back whole - that is what the prefix is
            // for. A bare one is the reply that would not fit in a tool result,
            // so the protocol layer reshapes it instead of letting the page
            // truncate it into half a JSON array.
            const Json rep = Json::parse (server_.dispatchLocal (Json (r).dump()).toStdString());
            return juce::String ((narrowed ? rep : osai::trimDestinations (rep)).dump());
        }
        else if (name == "note_on")
        {
            // Read through the protocol layer rather than with a raw get<double>,
            // so the model spelling the note "48" costs nothing and a note that
            // is missing or unusable is refused in words instead of with C++.
            req = { { "cmd", "note" },
                    { "action", "on" },
                    { "note", osai::requireNumberArg (args, "note", "note_on") } };
            if (opt ("velocity"))
                req["velocity"] = osai::requireNumberArg (args, "velocity", "note_on");
        }
        else if (name == "note_off")
        {
            req = { { "cmd", "note" },
                    { "action", "off" },
                    { "note", osai::requireNumberArg (args, "note", "note_off") } };
        }
        else if (name == "note_chord")
        {
            // Checked here rather than left to the server, because "chord needs
            // 'notes'" is the same sentence either way but this way the round
            // does not spend a dispatch finding it out.
            if (! opt ("notes") || ! args["notes"].is_array())
                throw std::runtime_error ("note_chord needs an array of midi notes");

            req = { { "cmd", "note" }, { "action", "chord" }, { "notes", args["notes"] } };
            if (opt ("velocity"))
                req["velocity"] = osai::requireNumberArg (args, "velocity", "note_chord");
        }
        else if (name == "sound_off")
        {
            req = { { "cmd", "note" }, { "action", "allOff" } };
        }
        else if (name == "measure")
        {
            // Same reasoning as note_on's: read the numbers through the
            // protocol layer so a model writing "60" costs nothing and a
            // missing value is refused in words.
            req = { { "cmd", opt ("phrase") ? "analyzeIsolated" : "analyze" } };
            for (const auto* key : {"phrase", "keepReference", "comparePhrase", "routeTrial", "patchTrial", "offerPatch"})
                if (opt (key)) req[key] = args.at (key);
            if (opt ("note"))
                req["note"] = osai::requireNumberArg (args, "note", "measure");
            if (opt ("seconds"))
                req["seconds"] = osai::requireNumberArg (args, "seconds", "measure");
            if (opt ("velocity"))
                req["velocity"] = osai::requireNumberArg (args, "velocity", "measure");
        }
        else if (name == "readout")
        {
            req = { { "cmd", "readout" },
                    { "name", osai::requireStringArg (args, "name", "readout") } };
        }
        else if (name == "pattern_get")
        {
            req = { { "cmd", "pattern" }, { "action", "get" } };
        }
        else if (name == "pattern_set")
        {
            req = { { "cmd", "pattern" }, { "action", "set" } };
            if (opt ("length"))
                req["length"] = osai::requireNumberArg (args, "length", "pattern_set");
            if (opt ("swing"))
                req["swing"] = osai::requireNumberArg (args, "swing", "pattern_set");
            if (opt ("units"))
                req["units"] = osai::requireStringArg (args, "units", "pattern_set");
            if (opt ("notes"))
                req["notes"] = args["notes"];
        }
        else if (name == "pattern_clear")
        {
            req = { { "cmd", "pattern" }, { "action", "clear" } };
        }
        else if (name == "pattern_load")
        {
            req = { { "cmd", "pattern" },
                    { "action", "load" },
                    { "data", osai::requireStringArg (args, "data", "pattern_load") } };
        }
        else if (name == "pattern_export")
        {
            req = { { "cmd", "pattern" }, { "action", "export" } };
        }
        else if (name == "preset_list")
        {
            // Bounded on purpose, and bounded twice.  The library is four roots
            // (~7900 presets), of which three are visible, and this result goes
            // straight into the model's context - a bare call used to answer
            // with 741 names and would now answer with thousands.  So: a page of
            // 100, and osai::clipToolResult behind it for the case where a
            // hundred long names still do not fit.  Either way the reply carries
            // each root and its count, the total and the offset it was read at,
            // so the model can always see what it is not being shown and ask for
            // the rest - by library, by `q`, or by offset.
            req = { { "cmd", "preset" }, { "action", "list" }, { "limit", 100 } };
            if (opt ("library"))
                req["library"] = args["library"].get<std::string>();
            if (opt ("q"))
                req["q"] = args["q"].get<std::string>();
            if (opt ("offset"))
                req["offset"] = args["offset"].get<int>();

            // Serum 2 is left out of every listing, always - including a call
            // that names it, which comes back empty with the reason in
            // `excluded` rather than quietly full. Its importer is unfinished, so
            // a patch from there does not arrive as the patch its name claims,
            // and a model reading names out of a listing has no way to see that
            // by itself. Filtering the answer, rather than trusting a sentence in
            // the persona to hold across a long conversation, is what makes this
            // a rule instead of a hope. Serum 1 is untouched and is what the
            // borrow route exists for.
            req["exclude"] = Json::array ({ "Serum 2" });
        }
        else if (name == "preset_load")
        {
            req = { { "cmd", "preset" }, { "action", "load" }, { "name", args["name"] } };
        }
        else if (name == "import_preset")
        {
            req = { { "cmd", "import" },
                    { "path", osai::requireStringArg (args, "path", "import_preset") } };
        }
        else if (name == "save")
        {
            req = { { "cmd", "save" },
                    { "path", osai::requireStringArg (args, "path", "save") } };

            // Read as a number rather than a bool: the model writes 1, and a
            // schema that asked for a boolean would make it guess a keyword.
            if (opt ("overwrite"))
                req["overwrite"] = osai::requireNumberArg (args, "overwrite", "save") != 0.0;

            //  What the preset is for. Passed through when present and left out
            //  when not: an empty string means "clear it", which is a different
            //  request from "do not touch it", and the server reads the
            //  difference the same way.
            for (const char* key : { "note", "style", "author" })
                if (opt (key))
                    req[key] = osai::requireStringArg (args, key, "save");
        }
        else if (name == "settings")
        {
            req = { { "cmd", "settings" } };

            // A whitelist rather than a pass-through. The settings command also
            // accepts the generation endpoint, model and key, and those are the
            // user's connection rather than a parameter of the sound: nothing
            // reached through here should be able to point the synth at an
            // address of its own choosing. What it may write is what describes
            // the user's library and their view of it.
            if (opt ("set") && args["set"].is_object())
            {
                static const char* const writable[] = { "themeName", "flagImportGaps",
                                                        "aiSettingsOpen", "genMaxSeconds",
                                                        "serumDir", "serum2Dir", "vitalDir",
                                                        "contentDir" };
                for (const char* key : writable)
                    if (args["set"].count (key) != 0)
                        req[key] = args["set"][key];
            }
        }
        else if (name == "skin_list" || name == "skin_set"
                 || name == "skin_save" || name == "skin_load"
                 || name == "skin_style")
        {
            // One branch for the five, because they are one command family and
            // differ only in which fields they carry - the server decides what a
            // missing field means. `values` is handed over untouched: it is the
            // map the model built, and re-keying it here would be a second
            // spelling of the slot names that the server's lookup never sees.
            if (name == "skin_list")
            {
                req = { { "cmd", "skin" }, { "action", "list" } };
            }
            else if (name == "skin_set")
            {
                req = { { "cmd", "skin" }, { "action", "setMany" },
                        { "values", args["values"] } };
            }
            else if (name == "skin_style")
            {
                req = { { "cmd", "skin" }, { "action", "setStyle" },
                        { "values", args["values"] } };
            }
            else if (name == "skin_save")
            {
                req = { { "cmd", "skin" }, { "action", "save" },
                        { "name", osai::requireStringArg (args, "name", "skin_save") } };
                if (opt ("author"))
                    req["author"] = osai::requireStringArg (args, "author", "skin_save");
                if (opt ("description"))
                    req["description"] = osai::requireStringArg (args, "description", "skin_save");
            }
            else
            {
                req = { { "cmd", "skin" }, { "action", "load" },
                        { "name", osai::requireStringArg (args, "name", "skin_load") } };
            }
        }
        else if (name == "library_list")
        {
            req = { { "cmd", "library" }, { "action", "list" }, { "library", args["library"] } };
            if (opt ("path"))
                req["path"] = args["path"].get<std::string>();
        }
        else if (name == "library_wavetables")
        {
            req = { { "cmd", "library" }, { "action", "wavetables" }, { "library", args["library"] } };
            if (opt ("path"))
                req["path"] = args["path"].get<std::string>();
        }
        else if (name == "library_wavetable_load")
        {
            req = { { "cmd", "library" },
                    { "action", "wavetable_load" },
                    { "library", args["library"] },
                    { "path", args["path"] } };
            if (opt ("slot"))
                req["slot"] = args["slot"].get<double>();
        }
        else if (name == "library_preset_read")
        {
            // The same rule as preset_list, one door over: the listing hides
            // Serum 2, so reading one of its patches directly would be the way
            // around the hiding. Refused with the reason rather than answered
            // empty, because the reason is something the model can pass on to
            // the user. Serum 2's wavetables go through library_wavetable_load
            // and are unaffected - this is about patches.
            if (juce::String (args.value ("library", std::string()))
                    .equalsIgnoreCase ("serum2"))
                throw std::runtime_error ("serum2 patches are not readable: its importer is "
                                          "unfinished, so a patch from there would not load "
                                          "as the patch it is. Read a serum (Serum 1) patch "
                                          "instead; serum2 wavetables are a separate matter.");

            req = { { "cmd", "library" },
                    { "action", "preset_read" },
                    { "library", args["library"] },
                    { "path", args["path"] } };
            //  Read as a number, like `save`'s overwrite: the model writes 1, and
            //  a schema that asked for a boolean would make it guess a keyword.
            if (opt ("full"))
                req["full"] = osai::requireNumberArg (args, "full", "library_preset_read") != 0.0;
        }
        else if (name == "preset")
        {
            req = { { "cmd", "preset" } };
        }
        else if (name == "generate_sample")
        {
            // Not dispatched here: this one leaves the tool loop entirely and
            // comes back through askToGenerate, because it needs a human to say
            // yes before anything is sent. Everything below it is the ordinary
            // dispatcher path.
            if (! opt ("prompt"))
                throw std::runtime_error ("generate_sample needs a prompt");
            const juce::String prompt = juce::String (args["prompt"].get<std::string>());
            double seconds = 0.0;
            if (opt ("seconds"))
                seconds = args["seconds"].get<double>();
            const juce::String genName = opt ("name")
                                             ? juce::String (args["name"].get<std::string>())
                                             : juce::String();
            generationStamp_ = server_.aiSampleStamp();
            const juce::ScopeGuard clearStamp { [this] { generationStamp_ = Json(); } };
            if (generationStamp_.is_null())
                return R"({"error":"Sample is busy. No audio was requested."})";
            return askToGenerate (prompt, seconds, genName);
        }
        else
        {
            throw std::runtime_error ("unknown tool " + name);
        }

        const auto op = req.value ("op", std::string ("get"));
        if (havePending_ && (name == "library_wavetable_load"
            || (name == "lfo_shape" && op == "set")
            || (name == "mod_curve" && (op == "set" || op == "reset" || op == "preset" || op == "flip"))))
            return server_.editAiAsset (pendingAssets_, req);
        return server_.dispatchLocal (Json (req).dump());
    }

    // ---- the consent gate, worker side -------------------------------------

    // Called on the chat worker thread, from inside the tool loop. It parks
    // that thread until the user answers - which is the point: the model's turn
    // does not continue until it knows whether it may generate, so it cannot
    // plan around a clip it is not going to get.
    juce::String askToGenerate (const juce::String& prompt, double seconds,
                                const juce::String& name)
    {
        const int cap = UiSettings::get().genMaxSeconds();
        double want = seconds > 0.0 ? seconds : (double) cap;
        const double capped = juce::jlimit (0.5, (double) cap, want);
        const bool clamped = capped < want;

        if (! audioAvailable())
        {
            Json e;
            e["error"] = "no sound-generation model is connected; build this sound with "
                         "the synthesizer instead";
            e["generation_available"] = false;
            return juce::String (e.dump());
        }

        {
            const juce::ScopedLock sl (genLock_);
            genPending_ = std::make_unique<PendingGen>();
            genPending_->prompt = prompt;
            genPending_->seconds = capped;
            genPending_->name = name;
            genAnswered_ = false;
        }
        // Whatever the user decided last time is not this time's answer.
        genAnswer_.reset();

        // Put the question in front of the user. This is the only place the
        // worker touches the UI, and it does it by posting, not by reaching in.
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this),
                                          prompt, capped, clamped]
        {
            if (safe == nullptr)
                return;
            safe->showGenerationPrompt (prompt, capped, clamped);
        });

        // Wait, but not forever: a page that is being torn down signals this,
        // and a user who walks away should not hold the chat thread for the
        // rest of the session.
        const bool answered = genAnswer_.wait (300000);

        PendingGen pending;
        {
            const juce::ScopedLock sl (genLock_);
            if (genPending_ != nullptr)
                pending = *genPending_;
            genPending_.reset();
        }

        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
        {
            if (safe != nullptr)
                safe->hideGenerationPrompt();
        });

        if (! answered || ! genAnswered_ || ! genApproved_)
        {
            Json e;
            e["declined"] = true;
            e["error"] = "the user declined to generate audio and asked you to use the "
                         "synthesizer instead; build the sound from oscillators, filters, "
                         "effects and modulation, and do not ask again for this request";
            return juce::String (e.dump());
        }

        Json result = runGeneration (pending.prompt, pending.seconds, pending.name);
        if (clamped && result.value ("ok", false))
            result["seconds_note"] = ("the length was capped at " + juce::String (cap)
                                      + " s").toStdString();
        return juce::String (result.dump());
    }

    // ---- the request itself ------------------------------------------------

    // Which dialect the configured endpoint speaks.
    //
    // Chosen from the address rather than made into a fourth field. There are
    // two dialects and one of them has a fixed host and path, so a URL that
    // names that host already says which one it is - and a dropdown beside the
    // URL would be a second place to be wrong about the same fact. Anything
    // that is not recognisably Seed-Audio is treated as the OpenAI-shaped one,
    // which keeps the field usable for any service that speaks it.
    bool audioAvailable() const
    {
        return ProviderKey::validAddress (turnAudio_.address)
               && (turnAudio_.key.isNotEmpty()
                   || (protocol() != FxBridge::Protocol::SeedAudio
                       && ! osai::keyIsRequiredFor (turnAudio_.address.toStdString())));
    }

    FxBridge::Protocol protocol() const
    {
        const auto& e = turnAudio_.address;
        if (e.containsIgnoreCase ("bytedance") || e.containsIgnoreCase ("bytepluses")
            || e.containsIgnoreCase ("/api/v3/tts"))
            return FxBridge::Protocol::SeedAudio;
        return FxBridge::Protocol::OpenAiAudio;
    }

    // The prompt that actually goes out.
    //
    // Seed-Audio is asked in prose rather than in numbers: it has no seconds
    // field, and its own docs put the length under the prompt's control. So the
    // duration is appended in English, because a duration clause the model
    // cannot read is a duration it will not honour. The other half of the
    // sentence matters as much - this model's whole purpose is that one prompt
    // can produce dialogue, music and effects together, so a caller that wants
    // only the effect has to say so or it gets a score underneath it.
    //
    // Kept here rather than in the bridge so that the wording has one author:
    // the control port's generate command appends the same clause by calling
    // this, and the bridge stays a transport that sends what it is given.
public:
    static juce::String withDurationClause (const juce::String& prompt, double seconds)
    {
        const int secs = juce::jmax (1, (int) std::lround (seconds));
        juce::String text = prompt.trim();
        text += ". Sound effect only: no music, no speech. Keep the total duration to about "
                + juce::String (secs) + " second" + (secs == 1 ? "" : "s") + ".";
        return text;
    }

private:
    juce::String promptForService (const juce::String& prompt, double seconds) const
    {
        if (protocol() != FxBridge::Protocol::SeedAudio)
            return prompt;
        return withDurationClause (prompt, seconds);
    }

    // Runs on the chat worker thread, after the user has said yes. The worker
    // does the HTTP fetch and the engine write in one go, then this waits for
    // the write to land - the tool result has to describe a sound that is
    // actually in the synth, not one that is on its way there.
    Json runGeneration (const juce::String& prompt, double seconds, const juce::String& name)
    {
        juce::String stem = juce::File::createLegalFileName (name);
        if (stem.isEmpty())
            stem = juce::File::createLegalFileName (prompt);
        if (stem.length() > 40)
            stem = stem.substring (0, 40).trim();
        if (stem.isEmpty())
            stem = "generated";
        stem += "_" + juce::String (juce::Time::currentTimeMillis() % 1000000);

        const juce::File out = ErraSynthAudioProcessor::generatedAudioDir()
                                   .getChildFile (stem + ".wav");

        juce::String whyNot;
        if (! genBridge_->start (turnAudio_.address, turnAudio_.model, turnAudio_.key,
                                promptForService (prompt, seconds), seconds, out, whyNot,
                                protocol()))
        {
            Json e;
            e["error"] = turnAudio_.safeError (whyNot).toStdString();
            return e;
        }

        // The bridge would normally be polled, but here we are already on a
        // thread that has nothing else to do, and the tool loop is waiting for
        // this answer either way - so blocking is simpler and gives the same
        // behaviour with one less state machine. The ceiling is above the
        // bridge's own socket timeout so a slow-but-working render is not cut
        // off here, which would look like the service failing.
        const double began = juce::Time::getMillisecondCounterHiRes();
        while (genBridge_->isRunning()
               && juce::Time::getMillisecondCounterHiRes() - began < 320000.0
               && ! threadShouldExit())
            juce::Thread::sleep (50);

        if (genBridge_->isRunning())
        {
            genBridge_->cancel();
            Json e;
            e["error"] = "the sound-generation service did not answer in time";
            return e;
        }

        const FxBridge::Result r = genBridge_->takeResult();
        if (! r.ok)
        {
            Json e;
            e["error"] = turnAudio_.safeError (r.error).toStdString();
            e["http_status"] = r.httpStatus;
            if (r.note.isNotEmpty())
                e["detail"] = turnAudio_.safeError (r.note).toStdString();
            return e;
        }

        Json b;
        if (! landGeneratedSample (r.file, stem))
        {
            b["error"] = "Generated file kept. Sample changed, was busy or could not be loaded.";
            b["file"] = r.file.getFullPathName().toStdString();
            return b;
        }

        b["ok"] = true;
        b["generated"] = true;
        b["landed_in"] = "sample";
        b["file"] = r.file.getFullPathName().toStdString();
        b["name"] = stem.toStdString();
        b["seconds"] = seconds;
        if (r.note.isNotEmpty())
            b["detail"] = turnAudio_.safeError (r.note).toStdString();
        b["note"] = "the sample oscillator now holds this clip; sample_on, sample_level "
                    "and sample_destination were set so it can be heard (Filter 1 is "
                    "left as the patch had it)";
        return b;
    }

    // ---- the consent gate, message thread side -----------------------------

    // Which language the page should write its own strings in.
    //
    // Read from the user's most recent message, not from the system locale and
    // not from the prompt the model passed to the tool: the prompt is written
    // by the model, which may have translated it, and the locale is a property
    // of the machine rather than of the conversation. Scanned newest-first so
    // a user who switched language mid-thread is followed rather than pinned.
    bool lookupLanguage (const juce::String& fallback) const
    {
        const auto messages = session_.messages();
        for (int i = (int) messages.size() - 1; i >= 0; --i)
        {
            const Json& m = messages[(std::size_t) i];
            if (m.count ("role") == 0 || ! m["role"].is_string())
                continue;
            if (m["role"].get<std::string>() != "user")
                continue;
            if (m.count ("content") == 0 || ! m["content"].is_string())
                continue;
            const juce::String text (m["content"].get<std::string>());
            if (text.trim().isNotEmpty())
                return looksChinese (text);
        }
        return looksChinese (fallback);
    }

    // Does this text look Chinese? Used to pick the language of the strings
    // this page writes itself (the consent bar, its log note, its buttons).
    //
    // Counting CJK codepoints rather than testing the locale on purpose: the
    // user's own message is the only reliable evidence of which language they
    // want, and a system locale can disagree with what they just typed. A
    // single Han character is enough - Han appears in no other language the
    // synth is likely to be driven in, so it cannot fire on English.
    static bool looksChinese (const juce::String& s)
    {
        for (auto c : s)
            if (c >= 0x4E00 && c <= 0x9FFF)
                return true;
        return false;
    }

    // The language of the *reply*, said again at the very end of the system
    // message.
    //
    // The persona carries the same rule and that was not enough: a user asking
    // for a bass patch in Chinese, with one English term in the sentence, got
    // English back. The reason is not the rule's wording but its position - the
    // model continues the language of the turns it can see, and every tool step
    // in that history is English, so a rule in the middle of a long persona
    // loses that pull. A line at the end does not have to win the argument.
    //
    // Who is writing, and in which language, is a question about the
    // conversation, so the gate is answered here, off the newest user message
    // the same way the page's own strings are. The text itself lives in the
    // agent layer (agent::replyLanguageNote) so that the offline check can hold
    // both of its branches.
    juce::String languageNote() const
    {
        return juce::String (agent::replyLanguageNote (lookupLanguage (juce::String())));
    }

    void showGenerationPrompt (const juce::String& prompt, double seconds, bool clamped)
    {
        // The buttons keep their English short labels - they are the fixed
        // vocabulary of this page, the same as every other control in the
        // editor. The sentence around them is the part that has to be read
        // without effort, so that is the part that follows the user.
        //
        // Every Chinese literal below goes through String::fromUTF8, and that is
        // load-bearing rather than tidy. juce::String's `const char*` constructor
        // decodes one byte to one codepoint - latin-1, so UTF-8 arrives as the
        // pile of garbage one user reported - while operator+= and fromUTF8
        // decode the same bytes as UTF-8. Which of the two a literal reaches
        // depends on where it sits in the expression: as the left operand of a
        // `+` it took the constructor, and that is why the head of this line was
        // mangled while the sentence after it, on the right of a `+`, came out as
        // Chinese. Handing every literal to fromUTF8 takes the position out of
        // the question, and tools/scan_utf8_literals.py is what keeps it that way.
        const bool zh = lookupLanguage (prompt);

        if (zh)
            genBar_.setText (juce::String::fromUTF8 ("\xe7\x94\x9f\xe6\x88\x90 \xe2\x80\x9c") + prompt
                             + juce::String::fromUTF8 ("\xe2\x80\x9d  \xef\xbc\x88")
                             + juce::String (seconds, 1) + " s"
                             + juce::String::fromUTF8 (clamped
                                     ? "\xef\xbc\x8c\xe5\xb7\xb2\xe9\x99\x90\xe9\x95\xbf" : "")
                             + juce::String::fromUTF8 ("\xef\xbc\x89  \xe2\x80\x94  \xe8\xbf\x99\xe4\xbc\x9a\xe8\xb0\x83"
                                                       "\xe7\x94\xa8\xe4\xbd\xa0\xe7\x9a\x84\xe5\xa3\xb0\xe9\x9f\xb3"
                                                       "\xe7\x94\x9f\xe6\x88\x90\xe6\x9c\x8d\xe5\x8a\xa1\xef\xbc\x8c"
                                                       "\xe9\x9c\x80\xe8\xa6\x81\xe5\x87\xa0\xe7\xa7\x92\xe3\x80\x82"),
                             juce::dontSendNotification);
        else
            genBar_.setText ("generate \"" + prompt + "\"  ("
                             + juce::String (seconds, 1) + " s"
                             + (clamped ? ", capped" : "") + ")  -  this calls your "
                             + "sound-generation service and takes a few seconds.",
                             juce::dontSendNotification);

        genBar_.setVisible (true);
        genAllow_.setVisible (true);
        genDeny_.setVisible (true);
        resized();

        // The question goes in the log too, so a user who scrolled away - or
        // who has the tool steps hidden - still has it on the record. The whole
        // ternary is decoded, not its branches: a ?: over two `const char*` is
        // still a `const char*`, and handing that to juce::String picks the
        // one-byte-one-codepoint constructor that made this line mojibake.
        push (AiLog::Kind::note,
              juce::String::fromUTF8 (zh ? "\xe7\xad\x89\xe4\xbd\xa0\xe5\x9c\xa8\xe4\xb8\x8a\xe6\x96\xb9\xe9\x80\x89"
                                            "\xe6\x8b\xa9\xef\xbc\x9a\xe7\x94\x9f\xe6\x88\x90\xe8\xbf\x99\xe4\xb8\xaa"
                                            "\xe5\xa3\xb0\xe9\x9f\xb3\xef\xbc\x8c\xe8\xbf\x98\xe6\x98\xaf\xe7\x94\xa8"
                                            "\xe5\x90\x88\xe6\x88\x90\xe5\x99\xa8\xe5\x81\x9a\xef\xbc\x9f"
                                          : "waiting for your answer above: generate this sound, "
                                            "or build it with the synth?"));
        setStatus (juce::String::fromUTF8 (zh ? "\xe7\xad\x89\xe5\xbe\x85\xe4\xbd\xa0\xe7\x9a\x84\xe7\xa1\xae\xe8\xae\xa4..."
                                               : "waiting for your go-ahead..."));

        // Published the way every other clickable rectangle in this editor is:
        // a test has no other way to be sure where a button ended up, and
        // guessing an offset is how a test ends up testing nothing.
        moddrag::trace ("genprompt   screen " + genAllow_.getScreenBounds().toString()
                        + "   deny " + genDeny_.getScreenBounds().toString()
                        + "   seconds " + juce::String (seconds, 2));
    }

    void hideGenerationPrompt()
    {
        genBar_.setVisible (false);
        genAllow_.setVisible (false);
        genDeny_.setVisible (false);
        resized();
    }

    void resolveGeneration (bool allow)
    {
        if (allow && ! turnAudio_.matches (audioFields_.capture()))
        {
            push (AiLog::Kind::note, "Audio connection changed. Send again to generate.");
            allow = false;
        }
        // Traced first, before any early return: when a click does not take, the
        // useful question is whether the handler ran at all or whether it ran
        // and refused, and those two look identical from outside.
        moddrag::trace ("genanswer   allow=" + juce::String (allow ? 1 : 0)
                        + " pending=" + juce::String (genPending_ != nullptr ? 1 : 0)
                        + " answered=" + juce::String (genAnswered_ ? 1 : 0));

        const juce::ScopedLock sl (genLock_);
        if (genPending_ == nullptr || genAnswered_)
            return;                       // already answered, or nothing waiting
        genAnswered_ = true;
        genApproved_ = allow;
        genAnswer_.signal();
    }

    // ---- HTTP --------------------------------------------------------------

    // The model call.
    //
    // What is assembled here is the *canonical* request - OpenAI's shape - and
    // the provider layer (Source/ai/) turns it into whatever the configured
    // address actually speaks, then turns the answer back into the same shape.
    // Which dialect that is follows from the address alone, so a local llama.cpp
    // server, DeepSeek, Anthropic and Gemini are all this one code path.
    //
    // The default endpoint is a local OpenAI-compatible server, and for it the
    // request and the error messages are byte-for-byte what they were before the
    // layer existed - a silent change there would read as the server's fault.
    // withTools is false on the closing round of the loop. No tools are sent
    // at all, rather than tools with tool_choice "none": a server that ignores
    // "none" would leave the turn with nothing to show, while a request with no
    // tools in it is one the model cannot answer with a call. The history
    // travels unchanged, so the tool results from the earlier rounds are still
    // there to summarise.
    Json postChat (bool withTools = true)
    {
        // The round's own thought starts empty here rather than in run(), so
        // there is no path that reads last round's thought as this one's.
        roundThinking_.clear();

        Json messages = Json::array();
        messages.push_back (Json { { "role", "system" }, { "content", systemPrompt().toStdString() } });
        // requestMessages, not messages: the conversation keeps the model's
        // thoughts so the transcript can show them again after the window is
        // reopened, and this is the one place they must stop being visible.
        for (auto& m : session_.requestMessages())
            messages.push_back (std::move (m));

        const std::string model = turnChat_.model.isEmpty() ? std::string ("local") : turnChat_.model.toStdString();
        Json body = { { "model", model },
                      { "messages", messages } };

        // Sent only where it is accepted. A reasoning model refuses it outright
        // ("Unsupported value: 'temperature' does not support 0.4 with this
        // model"), and a refusal is a 400 - so on one of those the field is the
        // difference between an answer and no answer at all.
        //
        // Decided here, on the canonical request, rather than in planFor: planFor
        // is shared by all three dialects and Anthropic takes temperature for
        // every model it serves, so dropping it there would take it away from
        // Claude too. Here it only ever affects the one request being built.
        if (! osai::looksLikeReasoningModel (model))
            body["temperature"] = 0.4;

        if (withTools)
        {
            body["tools"] = toolsForRequest();
            body["tool_choice"] = "auto";

            // A model that can only have tools *or* thinking on this endpoint
            // has to be told which. Without this line gpt-6-luna - the one model
            // a free OpenAI account can call at all - refuses every turn with
            //   400 Function tools with reasoning_effort are not supported ...
            // so the request never reaches the model and no amount of retrying
            // helps. Sent only when there are tools, because the field is what
            // silences the thinking: with no tools in the turn there is nothing
            // to trade away, and the thinking is the reason to pick this model.
            if (osai::toolsNeedNoEffort (model))
                body["reasoning_effort"] = "none";
        }

        // The member, not a local: stopWork() needs a handle on whatever
        // socket this is about to block on, and a stack copy would be
        // unreachable from the message thread.
        setStatus (juce::String ("waiting for the model [") + chatProvider_.name() + "]...");

        // Read as it arrives rather than in one piece. The provider hands each
        // fragment over on this thread - the worker's - and the queue carries it
        // to the log, so nothing here touches the UI.
        //
        // A fragment is a complete JSON string on the wire, so it is complete
        // UTF-8 and can be shown without waiting for the next one. That matters
        // for the languages this page is actually used in: a fragment-per-
        // character would be a mess of replacement glyphs if it were not.
        // The thinking rides beside the answer, on the services that publish it.
        // Same thread, same queue, different destination: the log puts it in the
        // answer's bubble and folds it away once the answer starts. It is not
        // added to the reply, so it never reaches the request. It *is* kept on
        // the side for the message this round is about to leave behind - see
        // withThinking - which is what makes it survive the window closing.
        auto reply = chatProvider_.completeStreaming (body, [this] (const std::string& piece)
        {
            sawDelta_ = true;
            pushDelta (juce::String::fromUTF8 (piece.c_str(), (int) piece.size()));
        },
        [this] (const std::string& piece)
        {
            auto text = juce::String::fromUTF8 (piece.c_str(), (int) piece.size());
            roundThinking_ += text;
            pushThinking (text);
        });

        // A round can end without an answer - the model thought and then called
        // a tool - and the bubble would otherwise keep saying "thinking" until
        // the next round replaced it.
        pushThinkingDone();
        return reply;
    }

    // Three parts, and the split is the point.
    //
    // The persona and the index are documents now - Source/ai/prompts/system.md
    // and the headers of Source/ai/skills/** - so the agent's education can be
    // written, reviewed and versioned without editing C++. Only the *index* goes
    // in front of the model on every call; the documents themselves arrive
    // through load_skill when it decides it needs one. That is what keeps this
    // string tied to the number of documents rather than to how much has been
    // written about them.
    //
    // See docs/AI_AGENT_KNOWLEDGE.md, and tools/validate_agent_docs.py for the
    // rules the documents are held to.
    juce::String systemPrompt() const
    {
        juce::String s = juce::String (agent::corePersona());
        s += "\n\n";

        // The user's notes, before the index rather than after it. They are
        // about this person, and a general document about how to make a pad has
        // to be read in the light of "when they say bass they mean sub bass" -
        // not the other way round.
        const juce::String notes
            = juce::String (agent::formatNotes (agent::loadNotes (notesPath())));
        if (notes.isNotEmpty())
            s += notes + "\n\n";

        const juce::String index = juce::String (agent::skillIndex());
        if (index.isNotEmpty())
            s += index + "\n";

        s += liveState();
        if (waveTurn_)
            s += "\nFor this turn, only if the user explicitly asks to compare wavetables, call "
                 "wave_compare once with two different harmonic recipes for the requested OSC. "
                 "Use short labels and listening cues in the user's language. Stop after the call. "
                 "The user alone decides to play or apply a candidate. Do not edit the patch.\n";

        // The switch takes the four tools out of the request; this sentence is
        // what keeps the howto pages - which tell the model to audition, because
        // for years that was the only way to hear what it had built - from
        // reading as an instruction it cannot follow. One line, and only when it
        // is true of this session.
        if (! UiSettings::get().aiAudition())
            s += "\nThe audition tools are off for this session (SETTINGS > AI MAY AUDITION), "
                 "so you cannot play the keyboard. Where a guide tells you to listen, use "
                 "measure instead: it renders one note offline and plays nothing aloud.\n";

        // After the state, not before it: being the last thing the model reads
        // is the whole point of a per-turn line. See languageNote().
        s += languageNote();
        return s;
    }

    // ---- the user's notes --------------------------------------------------
    //
    // One markdown file, written by the agent through write_note and readable by
    // the user in any editor. It lives under Documents/ErraSynth rather than in
    // AppData on purpose: half the value of a file the agent writes for itself
    // is that the user can find it, read it and delete a line, and a path under
    // AppData is one nobody ever opens.
    //
    // The file is read once per request on the worker thread and never cached,
    // so a line the user edits takes effect on the next message instead of on
    // the next restart. A note file is a few hundred bytes; that is cheaper than
    // deciding when a cache is stale.

    juce::File notesFile() const
    {
        // ERRA_SYNTH_AI_NOTES points the notes somewhere else, on the same
        // contract as ERRA_SYNTH_TAB: it changes what is shown and where the
        // agent writes, never what a shipped plugin would do, and its only
        // reader is a test. "The file I have been appending to all week" is a
        // state a test cannot type its way into.
        const juce::String elsewhere = osai::envUtf8 ("ERRA_SYNTH_AI_NOTES");
        if (elsewhere.isNotEmpty())
            return juce::File (elsewhere);

        return processor_.erraSynthContentDir()
                   .getChildFile ("agent-notes")
                   .getChildFile ("mine.md");
    }

    // The path in the form the JUCE-free layer takes it.
    std::string notesPath() const { return notesFile().getFullPathName().toStdString(); }

    // Runs on the worker thread, from the tool loop.
    juce::String runNoteTool (const std::string& name, const Json& args)
    {
        const std::string path = notesPath();

        if (name == "read_note")
        {
            // wholeNotes() rather than the resident budget: this call is the
            // model saying it wants everything, and this is the one place it
            // pays for that.
            const agent::Notes notes = agent::loadNotes (path, agent::wholeNotes());
            return juce::String (osai::noteReadReply (notes.body, notes.present).dump());
        }

        const std::string text = args.count ("text") != 0 && args["text"].is_string()
                                     ? args["text"].get<std::string>()
                                     : std::string();

        // An empty append is a turn that believes it recorded something and did
        // not, so it is refused rather than written as a blank line the user
        // then has to wonder about.
        if (juce::String (text).trim().isEmpty())
            return juce::String (osai::noteErrorReply (
                "write_note needs some text: write the note as one sentence").dump());

        std::string error;
        if (! agent::appendNote (path, text, error))
            return juce::String (osai::noteErrorReply (error).dump());

        // The row that counts the lines is refreshed on the message thread, so
        // the file is read once rather than twice.
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
        {
            if (safe != nullptr)
                safe->refreshNotesRow();
        });

        return juce::String (osai::noteWrittenReply (text).dump());
    }

    // ---- the notes row in SETTINGS -------------------------------------------

    void refreshNotesRow()
    {
        const juce::File file = notesFile();
        if (! file.existsAsFile())
        {
            notesLabel_.setText ("notes: empty - the agent writes here when it learns "
                                 "something about you",
                                 juce::dontSendNotification);
            notesClear_.setEnabled (false);
            return;
        }

        // Counted the same way the agent's own reader counts it, so the number
        // on screen is the number of lines in the file the user is about to
        // open - not a second opinion about how many notes there are.
        const int lines = (int) agent::loadNotes (notesPath()).lines;
        notesLabel_.setText ("notes: " + juce::String (lines) + (lines == 1 ? " line" : " lines"),
                             juce::dontSendNotification);
        notesClear_.setEnabled (true);
    }

    // OPEN reveals rather than launches: what an .md file should open in is the
    // user's decision, and revealing is the one action that still does something
    // when nothing is associated with the extension. The file is created empty
    // first, so that revealing it lands on a file the user can type into rather
    // than on a folder where they have to make one.
    void openNotes()
    {
        const juce::File file = notesFile();
        file.getParentDirectory().createDirectory();
        if (! file.existsAsFile())
            file.create();
        refreshNotesRow();
        file.revealToUser();
    }

    // Two presses, because there is no undo for this one: the file is the only
    // copy of what the agent has learned, and the button sits one click away
    // from the fields the user is typing in. The first press arms it, the timer
    // below disarms it again, so a click meant for something else deletes
    // nothing.
    void clearNotes()
    {
        if (! notesFile().existsAsFile())
            return;

        if (clearArmedUntil_ == 0)
        {
            clearArmedUntil_ = juce::Time::getMillisecondCounter() + 3000;
            notesClear_.setButtonText ("SURE?");
            return;
        }

        clearArmedUntil_ = 0;
        notesClear_.setButtonText ("CLEAR");
        notesFile().deleteFile();
        refreshNotesRow();
    }

    // Starts a new conversation without losing the old one: the session keeps its
    // file on disk, so what is thrown away is the *view*, not the record. Asked
    // twice for the same reason CLEAR is - the button sits beside the field being
    // typed in - and refused outright while a turn is running, because the
    // messages of a half-finished turn would land in the conversation that
    // replaced it.
    void startNewConversation()
    {
        if (stopping_)
            return;

        if (newChatArmedUntil_ == 0)
        {
            newChatArmedUntil_ = juce::Time::getMillisecondCounter() + 3000;
            newChat_.setButtonText ("SURE?");
            return;
        }

        newChatArmedUntil_ = 0;
        newChat_.setButtonText ("NEW");

        // Rotates the id, empties the conversation and the undo stack, writes the
        // new session out immediately, and bumps the generation - which is the
        // signal the timer rebuilds the transcript on. Nothing else has to know
        // that a new conversation happened.
        waves_.close();
        waveOrigin_.reset();
        session_.startNew();
        setStatus ("idle");
    }

    // The part that cannot be a document, because it differs between requests:
    // which preset is loaded, how much modulation is already wired, and whether
    // a sound-generation service is reachable. Kept as its own method so that
    // moving the fixed text out of here could not quietly take any of it along -
    // there is an assertion on each of the three in _ws/_ai_provider_test.cpp.
    juce::String liveState() const
    {
        juce::String mods = "none";
        try
        {
            Json list = Json::parse (
                server_.dispatchLocal (Json { { "cmd", "mod" }, { "action", "list" } }.dump())
                    .toStdString());
            if (list.count ("connections") != 0 && list["connections"].is_array()
                && ! list["connections"].empty())
                mods = juce::String ((int) list["connections"].size()) + " active";
        }
        catch (...)
        {
        }

        juce::String presetName = "untitled";
        try
        {
            Json preset = Json::parse (
                server_.dispatchLocal (Json { { "cmd", "preset" } }.dump()).toStdString());
            presetName = juce::String (preset.value ("preset", std::string ("untitled")));
        }
        catch (...)
        {
        }

        // Whether a generation service is connected, so the model does not have
        // to find out by calling the tool and being refused. The tool itself
        // still checks - this is a courtesy to save a round, not the guard.
        //
        // Only the connection and the one rule the tool description does not
        // carry: the when-and-how-expensive half is written in generate_sample's
        // schema, and saying it twice in one request cost ~300 bytes a round.
        const bool canGenerate = audioAvailable();
        const juce::String genLine
            = canGenerate
                  ? juce::String ("A sound-generation model is connected, so generate_sample "
                                  "is available. Say why in one short sentence before you "
                                  "call it.")
                  : juce::String ("No sound-generation model is connected, so generate_sample will "
                                  "refuse and you must build every sound from the synthesizer. Do not "
                                  "ask the user to connect one unless they ask you why a sound is "
                                  "missing.");

        return "Current preset: " + presetName + ". Modulation: " + mods + ".\n" + genLine;
    }

    // ---- conversation storage ----------------------------------------------
    //
    // The storage itself lives in osai::AiSession, held by the processor, and
    // only the two calls below remain: the page is a child of the editor and dies
    // with the window, so a conversation kept here was a conversation lost on
    // reopen. Trimming, the orphaned-tool-reply rule and the size cap went with
    // it - see AiSession.h, which states them once instead of twice.

    void appendConvo (Json message)
    {
        session_.appendMessage (std::move (message));
    }

    // The round's thought, attached to the message that round leaves behind.
    //
    // `_thinking` is a private key: the store keeps it and strips it before the
    // conversation goes out (AiSession::requestMessages). That is what makes a
    // thought survive the two things a page cannot - the window closing, and the
    // project being saved and opened again - without a second table to keep in
    // step with the messages it describes. A thought with no answer beside it
    // (a tool-calling round, or a turn stopped mid-thought) is stored the same
    // way and shows as a folded line with nothing under it, which is exactly
    // what it looked like when it arrived.
    Json withThinking (Json message)
    {
        if (roundThinking_.isEmpty())
            return message;

        // Handed over rather than copied: one thought belongs to one message,
        // and a turn that leaves two messages behind (a reply, then the half
        // round a STOP kept) would otherwise wear the same thought twice.
        const auto utf8 = roundThinking_.toStdString();
        roundThinking_.clear();

        message["_thinking"] = osai::AiSession::cutUtf8 (utf8, (std::size_t) kMaxStoredThinking);

        // The header is a receipt: a thought of 9000 characters that the store
        // could only keep the first 4000 of still says 9000, and the body under
        // it says it was cut. See thinkingShown().
        if (message["_thinking"].get<std::string>().size() < utf8.size())
            message["_thinkingChars"] = juce::String::fromUTF8 (utf8.c_str(), (int) utf8.size()).length();

        return message;
    }

    // A round that was cut in half.
    //
    // The user pressed STOP while the model was still thinking, so no answer was
    // ever appended and the thought was, until now, only ever on screen - reopen
    // the window and the evidence of what had been tried was gone, which made
    // STOP read as an eraser.
    //
    // The round gets a message of its own with no text in it. Empty rather than a
    // placeholder sentence, because a placeholder is drawn as something the model
    // said, and it never said it. restoreTranscript only pushes a bubble when
    // there is text, and attachThinking makes the row anyway - so what comes back
    // is the folded line with nothing under it, which is exactly what the screen
    // looked like when it was stopped.
    //
    // An empty `content` on an assistant message is legal on this dialect. The
    // shape that is not - a `tool_calls` with fewer replies than it promised - is
    // what dropIncompleteRounds exists for, and it leaves this message alone.
    void keepStoppedRound()
    {
        if (roundThinking_.isEmpty())
            return;

        appendConvo (withThinking (Json { { "role", "assistant" }, { "content", "" } }));
    }

    // ---- rebuilding the transcript from the conversation -------------------
    //
    // Everything the reader sees is derived from the conversation: a user
    // message is a bubble, an assistant message is a bubble, an assistant
    // tool_calls followed by its replies is one tool card, and the replies are
    // the card's outcome.
    //
    // What is *not* in the conversation, and therefore not restored: the note
    // and error lines (they were remarks about a moment - "last round",
    // "stopped", a socket error - not part of the exchange) and how long each
    // tool took. A restored card passes millis = -1, which is the value the card
    // already treats as "no time to show".
    //
    // Rebuilt through the same queue the worker pushes into, so a restored
    // transcript is drawn by exactly the code that draws a live one. The
    // alternative - a second renderer - is the one that drifts.
    void restoreTranscript()
    {
        log_.clear();

        const auto messages = session_.messages();

        for (std::size_t i = 0; i < messages.size(); ++i)
        {
            const Json& m = messages[i];
            const std::string role = m.value ("role", std::string());

            if (role == "user")
            {
                const std::string text = m.value ("content", std::string());
                if (! text.empty())
                    push (AiLog::Kind::you, juce::String::fromUTF8 (text.c_str(), (int) text.size()));
                continue;
            }

            if (role == "assistant")
            {
                // A message that carries both prose and calls is shown as both:
                // the model saying what it is about to do, then doing it.
                const std::string text = m.value ("content", std::string());
                if (! text.empty())
                    push (AiLog::Kind::ai, juce::String::fromUTF8 (text.c_str(), (int) text.size()));

                // The thought, folded above the answer exactly as it looked
                // when it arrived. Read straight off the message rather than
                // through any request path: `_thinking` is private to the store
                // and this is the only reader it has.
                //
                // Queued even when there is no text above it, so a turn that
                // thought and then called a tool comes back as one bubble with
                // a folded line and a card under it, which is what it was.
                const std::string thought = m.value ("_thinking", std::string());
                if (! thought.empty())
                    pushThinkingRestore (juce::String::fromUTF8 (thought.c_str(), (int) thought.size()),
                                         (int) m.value ("_thinkingChars", 0));

                if (m.count ("tool_calls") == 0 || ! m["tool_calls"].is_array())
                    continue;

                for (const auto& call : m["tool_calls"])
                {
                    const Json& fn = call.count ("function") != 0 ? call["function"] : Json::object();
                    const juce::String name (fn.value ("name", std::string()));
                    const juce::String args (fn.value ("arguments", std::string()));

                    pushToolStart (name, name == "wave_compare" ? juce::String() : args);

                    // The reply that belongs to this call, looked up by id rather
                    // than by position: a restored session may have had a reply
                    // dropped by the tail guard, and pairing by position would put
                    // one tool's outcome on another's card.
                    const std::string id = call.value ("id", std::string());
                    const Json* reply = nullptr;
                    for (std::size_t k = i + 1; k < messages.size(); ++k)
                    {
                        const Json& candidate = messages[k];
                        if (candidate.value ("role", std::string()) == "tool"
                            && candidate.value ("tool_call_id", std::string()) == id)
                        {
                            reply = &candidate;
                            break;
                        }
                    }

                    Json result = Json::object();
                    if (reply != nullptr)
                    {
                        try
                        {
                            result = Json::parse (reply->value ("content", std::string()));
                        }
                        catch (const std::exception&)
                        {
                            result = Json { { "error", "the reply from this step was not kept" } };
                        }
                    }

                    const bool failed = hasKey (result, "error");
                    juce::String brief;
                    try
                    {
                        brief = describeResult (name.toStdString(), result);
                    }
                    catch (const std::exception&)
                    {
                        brief = failed ? juce::String ("error") : juce::String ("ok");
                    }

                    pushToolDone (name, brief, -1, failed, juce::String (result.dump()));
                }
            }
        }

        // Drawn now rather than on the next tick, so reopening the window does
        // not show the empty-transcript greeting for a frame before the restored
        // conversation lands on top of it.
        drainQueue();
    }

    // ---- UI plumbing -------------------------------------------------------

    // Everything the worker queued, onto the log. Split out of timerCallback so
    // the restore above can flush its own lines immediately instead of waiting
    // for the timer.
    void drainQueue()
    {
        std::deque<Line> lines;
        juce::String status;
        {
            const juce::ScopedLock sl (queueLock_);
            lines.swap (queue_);
            status.swapWith (statusLine_);
        }

        for (const auto& line : lines)
        {
            // A tool call and its outcome are two queued lines and one row on
            // screen: the second edits what the first created, so the log shows
            // the call once, with what it cost and what it returned attached to
            // it. An ordinary line still joins the one above it while it is
            // still being written, or gets its own.
            if (line.toolStage == 1)
                log_.beginTool (line.toolName, line.toolArgs);
            else if (line.toolStage == 2)
                log_.finishTool (line.toolName, line.toolBrief, line.millis,
                                 line.failed, line.toolResult);
            else if (line.thinkingRestore)
                log_.attachThinking (line.text, line.thinkingChars);
            else if (line.thinking)
                log_.appendThinking (line.text);
            else if (line.thinkingDone)
                log_.finishThinking();
            else if (line.append)
                log_.extendLast (line.text);
            else
                log_.append (line.kind, line.text);
        }

        const bool running = status.contains ("thinking") || status.contains ("working");
        dots_.setVisible (running);
        dots_.setRunning (running);
        // Compared rather than guarded on emptiness. "idle" now arrives as an
        // empty string, and that empty string is exactly the update that has
        // to land: guarded, the last "thinking..." would stay on screen for
        // the rest of the session, because setStatus() already swapped the
        // word out of statusLine_ and nothing would ever replace it.
        if (status != status_.getText())
            status_.setText (status, juce::dontSendNotification);
    }

    void timerCallback() override
    {
        review_.tick();
        // The CLEAR button's arming window, counted down here because this timer
        // is already running - a second timer for one button would be a thread
        // spent on a stopwatch.
        if (clearArmedUntil_ != 0 && juce::Time::getMillisecondCounter() >= clearArmedUntil_)
        {
            clearArmedUntil_ = 0;
            notesClear_.setButtonText ("CLEAR");
        }

        if (newChatArmedUntil_ != 0 && juce::Time::getMillisecondCounter() >= newChatArmedUntil_)
        {
            newChatArmedUntil_ = 0;
            newChat_.setButtonText ("NEW");
        }

        // Somebody else replaced the conversation: a project load with this window
        // already open, or the NEW button below. Rebuild rather than append -
        // the transcript is derived from the conversation, so this is the only
        // place that has to know a rebuild exists.
        if (const auto generation = session_.generation(); generation != seenGeneration_)
        {
            seenGeneration_ = generation;
            waveOrigin_.reset();
            waves_.invalidate (WaveCompare::Reason::presetChanged);
            restoreTranscript();       // clears the log and flushes its own lines
            refreshUndoBar();
            return;
        }

        waves_.tick();
        drainQueue();
    }

    void push (AiLog::Kind kind, const juce::String& text)
    {
        const juce::ScopedLock sl (queueLock_);
        queue_.push_back ({ kind, text });
    }

    // A card holds three lines of detail at most, so there is no reason for the
    // row to keep the whole tool result - a parameter dump can run to tens of
    // kilobytes that will never be painted.
    static juce::String clampForCard (const juce::String& s)
    {
        constexpr int kMax = 320;
        return s.length() <= kMax
                   ? s
                   : s.substring (0, kMax) + juce::String::fromUTF8 ("\xE2\x80\xA6"); // ellipsis
    }

    // Queued before the tool runs, so a slow one is on screen while it is
    // happening rather than after.
    void pushToolStart (const juce::String& name, const juce::String& args)
    {
        Line l { AiLog::Kind::step, name };
        l.toolStage = 1;
        l.toolName = name;
        l.toolArgs = clampForCard (args);
        const juce::ScopedLock sl (queueLock_);
        queue_.push_back (std::move (l));
    }

    // Queued when it is over, and lands on the row the start made.
    void pushToolDone (const juce::String& name, const juce::String& brief, int millis,
                       bool failed, const juce::String& result)
    {
        Line l { AiLog::Kind::step, name };
        l.toolStage = 2;
        l.toolName = name;
        l.toolBrief = brief;
        l.toolResult = clampForCard (result);
        l.millis = millis;
        l.failed = failed;
        const juce::ScopedLock sl (queueLock_);
        queue_.push_back (std::move (l));
    }

    // One fragment of an answer that is still arriving. Queued like everything
    // else so the log is only ever touched on the message thread - the worker
    // calls this from inside its read loop, once per fragment.
    void pushDelta (const juce::String& piece)
    {
        const juce::ScopedLock sl (queueLock_);
        queue_.push_back ({ AiLog::Kind::ai, piece, true });
    }

    // One fragment of thinking, queued exactly like an answer fragment. Nothing
    // here knows where it will be shown.
    void pushThinking (const juce::String& piece)
    {
        Line l { AiLog::Kind::ai, piece };
        l.thinking = true;
        const juce::ScopedLock sl (queueLock_);
        queue_.push_back (std::move (l));
    }

    void pushThinkingDone()
    {
        Line l { AiLog::Kind::ai, juce::String() };
        l.thinkingDone = true;
        const juce::ScopedLock sl (queueLock_);
        queue_.push_back (std::move (l));
    }

    // A thought that was already over when it was stored. Queued rather than
    // attached straight to the log, because the answer it belongs to is queued
    // too and has not been drawn yet - see restoreTranscript.
    void pushThinkingRestore (const juce::String& text, int chars)
    {
        Line l { AiLog::Kind::ai, text };
        l.thinkingRestore = true;
        l.thinkingChars = chars;
        const juce::ScopedLock sl (queueLock_);
        queue_.push_back (std::move (l));
    }

    void setStatus (const juce::String& s)
    {
        // "idle" is the absence of news, and it is stored as nothing, so the
        // line under the input box holds words only while there are some. The
        // mapping lives here rather than at the five call sites: a caller that
        // asks for the word back gets the same nothing as the rest.
        const juce::ScopedLock sl (queueLock_);
        statusLine_ = (s == "idle") ? juce::String() : s;
    }

    ErraSynthAudioProcessor& processor_;
    ControlServer& server_;
    WaveCompareSession waves_ { processor_, server_ };
    PatchReviewBar review_ { processor_, server_ };
    juce::TextButton waveExample_ { "本地对比" };
    bool waveTurn_ = false; // fixed before the chat worker starts
    std::optional<WaveProposal> turnWaves_; // worker -> message thread on exit
    std::optional<WaveCompareSession::Origin> waveOrigin_; // message thread only

    // The worker's connection, and the handle stopWork() cancels it through.
    // Owned here rather than built inside postChat() so a STOP arriving while
    // the read is blocked has something to reach.
    osai::AIProvider chatProvider_;

    // Whether the round just posted streamed anything. Set from the provider's
    // delta callback and read in run() - both on the worker thread, so it needs
    // no lock and no atomic.
    bool sawDelta_ = false;

    // What the model thought on the way to the round just posted, accumulated
    // here as well as in the log.
    //
    // Two copies on purpose: the log's is what the reader sees and is built on
    // the message thread, this one is what gets attached to the message that
    // goes into the conversation - and there is no way to read a row off the
    // worker thread. Same thread as sawDelta_ above; cleared at the top of
    // every postChat.
    juce::String roundThinking_;

    // The connection test runs on its own thread so a dead address cannot make
    // the editor unresponsive for the whole ten-second connect timeout.
    std::thread testThread_;

    // The provider that test thread is asking through, published so the
    // destructor has something to cut. Without it the test's request is
    // reachable from nowhere, and the join in the destructor can only wait out
    // whatever the socket does - on the message thread. Weak, because the test
    // thread owns it; the destructor upgrades it under the lock and keeps the
    // result alive on the thread that aborts it.
    //
    // Declared after testThread_ so it is destroyed before it, the same
    // ordering argument the comment inside the test lambda makes.
    juce::CriticalSection testProviderLock_;
    std::weak_ptr<osai::AIProvider> testProvider_;

    // Three dots pulsing in sequence while a request is in flight. The timer
    // only runs while the dots are visible; pumpCycle flips it from whatever
    // status text is about to land in the status label.
    struct ThinkingDots : public juce::Component, private juce::Timer
    {
        ThinkingDots() { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            const float t = (float) juce::Time::getMillisecondCounterHiRes() / 170.0f;
            for (int i = 0; i < 3; ++i)
            {
                const float a = 0.25f + 0.75f * (0.5f + 0.5f * std::sin (t + i * 1.1f));
                // White dots on white paper are three invisible dots. The panel
                // this row sits on is a widget surface, so ask it which ink reads
                // rather than assuming the page is dark.
                g.setColour (ostheme::inkOn (kWidgetBg, juce::Colours::white, a * 0.85f));
                g.fillEllipse (i * 9.0f, (getHeight() - 5.0f) * 0.5f, 5.0f, 5.0f);
            }
        }
        void setRunning (bool on)
        {
            if (on == isTimerRunning())
                return;
            on ? startTimerHz (20) : stopTimer();
        }

    private:
        void timerCallback() override { repaint(); }
    };

    juce::Label status_;
    ThinkingDots dots_;
    AiLog log_;
    juce::ToggleButton process_;
    juce::TextEditor input_;
    juce::TextButton send_ { "SEND" };
    juce::TextButton newChat_ { "NEW" };

    // The same button, wearing the other label while there is something to
    // stop. One button rather than two, because the two are never both useful:
    // a SEND that queues behind a running request is the thing this replaces.
    bool stopping_ = false;

    // ---- undo state ---------------------------------------------------------
    //
    // The stack itself is in the processor now (osai::AiSession), for the reason
    // the conversation is: it has to outlive this page. It is still shared by two
    // threads - the worker pushes where a turn ends, the message thread takes
    // where the button is pressed - so it still has a lock; the lock just belongs
    // to the stack instead of to the page (session_.undoLock()).

    // The turn in flight, live only while it is running and touched only by the
    // worker thread - the tool loop takes it, the end of the turn reads it.
    // Nothing on the message thread sees these until the step is pushed.
    osai::UndoSnapshot pending_, lastTool_;
    osai::TurnAssets pendingAssets_;
    Json generationStamp_;
    std::uint32_t pendingGeneration_ = 0;
    bool havePending_ = false;
    bool pendingPartial_ = false;

    // Visible only while there is a step to take back; see refreshUndoBar().
    juce::TextButton undoBar_;

    // The four starting points and the connection test.
    PresetRow presets_;

    // The first-run explanation, laid out above the connection fields.
    ConnectionHint hint_;

    // The disclosure for the connection rows and the line shown in their place
    // when they are folded away.
   #if JUCE_WINDOWS || JUCE_MAC || JUCE_LINUX
    juce::TextButton inside_ { "CHAT IN ERRASYNTH    /    Set up your API" };
    juce::TextButton outside_ { "EXTERNAL AGENT    /    Copy prompt or connect MCP" };
   #if JUCE_WINDOWS
    std::unique_ptr<AgentPanel> external_;
   #else
    std::unique_ptr<posixagent::Panel> external_;
   #endif
   #endif
    FoldCaret settingsFold_;
    ConnSummary summary_;

    // One label per box, plus one per group. A box with no label is a box you
    // have to remember, and six of them in two identical rows was exactly that:
    // the fields were told apart by their width and nothing else.
    juce::Label chatGroup_, soundGroup_;
    juce::Label urlLbl_, modelLbl_, keyLbl_;
    juce::Label genUrlLbl_, genModelLbl_, genKeyLbl_;

    bool settingsOpen_ = true;

    // How far open the block is: 0 folded, 1 open. A float rather than the bool
    // beside it because the fold is animated, and every row it hides is sized by
    // this one number - which is what makes the open the content sliding out
    // from under the caret, instead of one layout replacing another.
    // settingsOpen_ stays the target, and the thing the caret is painted from.
    float foldT_ = 1.0f;

    // The fold's animator, through an updater of its own. A second updater is
    // not a second timer: VBlankAnimatorUpdater shares one vblank monitor
    // between all of them, so the cost is one more pass over an empty list on
    // the frames where nothing is moving.
    juce::VBlankAnimatorUpdater animUpdater_ { this };
    std::optional<juce::Animator> foldAnim_;

    // The component this page publishes geometry against, which is the window
    // it is currently inside. SafePointer rather than a raw pointer: the window
    // is not this page's to keep alive, and a listener that outlived its
    // target would be a dangling this.
    juce::Component::SafePointer<juce::Component> tracedTop_;

    juce::TextEditor endpointEditor_, modelEditor_, keyEditor_;

    // The sound-generation connection, the list it is picked from, and its
    // ceiling.
    ConnectionBox genBox_;
    bool genSyncing_ = false;
    juce::TextEditor genEndpointEditor_, genModelEditor_, genKeyEditor_, genSeconds_;
    ProviderFields chatFields_ { ProviderFields::Row::chat, endpointEditor_, modelEditor_, keyEditor_ };
    ProviderFields audioFields_ { ProviderFields::Row::audio, genEndpointEditor_, genModelEditor_, genKeyEditor_ };
    juce::Label genSecondsLabel_;

    // What the agent has written down about this user, how to get at it, and how
    // to get rid of it. clearArmedUntil_ is the CLEAR button's confirmation
    // window - non-zero means the next press really deletes.
    juce::Label notesLabel_;
    juce::TextButton notesOpen_ { "OPEN" }, notesClear_ { "CLEAR" };
    juce::uint32 clearArmedUntil_ = 0;

    // The NEW button's confirmation window, the same bargain as the one above:
    // non-zero means the next press really starts a new conversation.
    juce::uint32 newChatArmedUntil_ = 0;

    // ---- the consent gate ----
    //  A generation request that is waiting on the user. The worker thread puts
    //  it here and then parks; the message thread fills it in and wakes it.
    //
    //  This is the one place the tool loop blocks on a human, and it has to be
    //  safe to abandon: if the page is destroyed while a request is pending,
    //  the destructor releases the thread with "declined" rather than leaving it
    //  waiting forever on an event nobody will signal.
    struct PendingGen
    {
        juce::String prompt;
        double seconds = 0.0;
        juce::String name;
    };

    juce::Label genBar_;
    juce::TextButton genAllow_ { "GENERATE" }, genDeny_ { "USE SYNTH" };
    juce::CriticalSection genLock_;
    std::unique_ptr<PendingGen> genPending_;      // guarded by genLock_
    bool genAnswered_ = false;                    // guarded by genLock_
    bool genApproved_ = false;                    // guarded by genLock_
    juce::WaitableEvent genAnswer_;               // signalled by the message thread

    // The fetch worker. One job at a time by construction: the tool loop is a
    // single thread, so it cannot issue a second request while one is running.
    // The audio-generation worker. Held by shared_ptr, not by value, and that is
    // a requirement of the class rather than a preference: the worker keeps
    // itself alive for as long as a request runs, which is what lets destroying
    // this page return at once instead of waiting out the generation socket's
    // 300-second response timeout on the message thread. A bridge held by value
    // refuses to start at all (FxBridge::start checks).
    std::shared_ptr<FxBridge> genBridge_ = std::make_shared<FxBridge>();

    struct Line
    {
        AiLog::Kind kind;
        juce::String text;
        bool append = false;

        // A tool card arrives as two lines - the call and its outcome - and the
        // second one edits the row the first one made. Stage 0 is an ordinary
        // line and is handled exactly as it always was.
        int toolStage = 0;              // 1 = started, 2 = finished
        juce::String toolName, toolArgs, toolBrief, toolResult;
        int millis = 0;
        bool failed = false;

        // A fragment of the model's thinking, or the end of it. Not a row of its
        // own: it belongs to the answer underneath, which may not exist yet.
        bool thinking = false;
        bool thinkingDone = false;

        // A thought that came back from the saved conversation rather than off
        // a socket: nothing streams it, so it arrives whole. `thinkingChars` is
        // the length it had before the store cut it - see Row::thinkingChars.
        bool thinkingRestore = false;
        int thinkingChars = 0;
    };
    juce::CriticalSection queueLock_;
    std::deque<Line> queue_;
    juce::String statusLine_;

    // Immutable during a turn, including the audio consent check.
    ProviderRequest turnChat_, turnAudio_;
    Json tools_ = Json::array();

    // The conversation is not here any more. It belongs to the processor
    // (osai::AiSession, reached through this reference) because this page is a
    // child of the editor, and the editor is destroyed every time the window
    // closes - which used to take the conversation, the transcript and the undo
    // stack with it.
    osai::AiSession& session_;

    // The session generation this page has drawn. A change means somebody else
    // replaced the conversation - a project load with the window open, or "new" -
    // and the transcript has to be rebuilt rather than appended to.
    std::uint32_t seenGeneration_ = 0;
};

} // namespace osui
