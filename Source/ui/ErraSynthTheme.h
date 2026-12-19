#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <string>
#include "ErraSynthLookAndFeel.h"
#include "Theme.h"
#include "UiFont.h"

// ============================================================================
//  Theme constants for the ErraSynth editor.
//
//  Sections are one product decision apart from Vital's: the palette is the
//  same stock skin (so the two plugins sit next to each other without
//  clashing) but every module here is a clickable panel with its own accent,
//  where Vital paints everything in one flat teal.
//
//  Nothing in this header touches parameters or the engine.
// ============================================================================
namespace osui
{
    // ---- palette, re-using the vital skin values from ErraSynthLookAndFeel ----
    using oslaf::kBackground;
    using oslaf::kWidgetBg;
    using oslaf::kHeadingBg;
    using oslaf::kBody;
    using oslaf::kBodyText;
    using oslaf::kHeadingText;
    using oslaf::kBorder;
    using oslaf::kTextBg;
    using oslaf::kArcUnselect;

    inline const ostheme::ThemeColour kPageBg    { ostheme::ColorId::pageBg   };  // behind the module panels
    inline const ostheme::ThemeColour kOffText   { ostheme::ColorId::offText  };  // label of a disabled module
    inline const ostheme::ThemeColour kDanger    { ostheme::ColorId::danger   };

    // ---- surfaces and verdicts, promoted from loose literals ----------------
    //  Every value below used to be a hex literal at its call site. They belong
    //  here for the same reason the palette above does: a skin has to be able to
    //  move every pixel from one place, and a colour that is only reachable by
    //  reading a paint routine is not a colour a theme can name.
    inline const ostheme::ThemeColour kFieldBg     { ostheme::ColorId::fieldBg     };  // text editors, combo boxes
    inline const ostheme::ThemeColour kFieldBgDeep { ostheme::ColorId::fieldBgDeep };  // the same, under filled text
    inline const ostheme::ThemeColour kPlotBg      { ostheme::ColorId::plotBg      };  // under a plot, behind a panel edge

    //  A surface that lies *on* the page rather than being cut into it - a
    //  message in the chat log, and anything else that has to read as a sheet
    //  laid on top of what is behind it. The distinction from kWidgetBg is the
    //  whole point: kWidgetBg is furniture (bar, tabs, panels) and sits at the
    //  page's own level, while this one is one step up the elevation ladder.
    inline const ostheme::ThemeColour kCardBg      { ostheme::ColorId::cardBg      };

    //  Verdicts. kMinor happens to equal the filter's amber (kAccentFilter.base)
    //  and is still a separate key on purpose: "mapped, but not the same" is not
    //  a failure, and a skin that recolours the filter must not recolour a
    //  severity badge along with it. The two agree today only because the first
    //  was copied from the second.
    inline const ostheme::ThemeColour kMinor       { ostheme::ColorId::minor   };  // mapped, but not the same
    inline const ostheme::ThemeColour kWarning     { ostheme::ColorId::warning };  // works, but not as declared
    inline const ostheme::ThemeColour kRemove      { ostheme::ColorId::remove  };  // a module mid-teardown

    // ---- the on-screen keyboard --------------------------------------------
    //  Literal rather than derived from the palette, because a keyboard is not
    //  the palette: a key is a picture of a piano, and the surrounding furniture
    //  darkening should not darken the piano with it.
    inline const ostheme::ThemeColour kKeyWhite    { ostheme::ColorId::keyWhite };
    inline const ostheme::ThemeColour kKeyBlack    { ostheme::ColorId::keyBlack };
    inline const ostheme::ThemeColour kKeyLabel    { ostheme::ColorId::keyLabel };

    // ---- per-module accents -------------------------------------------------
    //  Keyed by parameter prefix so a control can ask "who do I belong to" and
    //  inherit that module's colour without a second lookup table.
    //  The members are slot handles, so an accent is part of a skin like every
    //  other colour - a skin can move the oscillator without touching the panel.
    struct Accent { ostheme::ThemeColour base, tip; };

    inline const Accent kAccentOsc     { oslaf::kOsc,     oslaf::kOsc2     };
    inline const Accent kAccentEnv     { oslaf::kEnv,     oslaf::kEnv2     };
    inline const Accent kAccentFilter  { oslaf::kFilter,  oslaf::kFilter2  };
    inline const Accent kAccentLfo     { ostheme::ThemeColour { ostheme::ColorId::accentLfo    },
                                         ostheme::ThemeColour { ostheme::ColorId::accentLfo2   } };
    inline const Accent kAccentRandom  { ostheme::ThemeColour { ostheme::ColorId::accentRandom },
                                         ostheme::ThemeColour { ostheme::ColorId::accentRandom2} };
    inline const Accent kAccentMatrix  { ostheme::ThemeColour { ostheme::ColorId::accentMatrix },
                                         ostheme::ThemeColour { ostheme::ColorId::accentMatrix2} };
    inline const Accent kAccentFx      { oslaf::kFlanger, oslaf::kFlanger2 };
    inline const Accent kAccentReverb  { oslaf::kReverb,  oslaf::kReverb2  };
    inline const Accent kAccentDelay   { oslaf::kDelay,   oslaf::kDelay2   };
    inline const Accent kAccentDistort { ostheme::ThemeColour { ostheme::ColorId::accentDistort },
                                         ostheme::ThemeColour { ostheme::ColorId::accentDistort2} };
    inline const Accent kAccentEq      { ostheme::ThemeColour { ostheme::ColorId::accentEq     },
                                         ostheme::ThemeColour { ostheme::ColorId::accentEq2    } };
    inline const Accent kAccentComp    { ostheme::ThemeColour { ostheme::ColorId::accentComp   },
                                         ostheme::ThemeColour { ostheme::ColorId::accentComp2  } };
    inline const Accent kAccentVoice   { oslaf::kMaster,  oslaf::kMaster2  };

    //  The "FX" family, split into the four colours upstream never gave it.
    //
    //  vital assigns one colour per module *family*, and chorus, flanger,
    //  phaser and the frequency shifter are one family there - so all four
    //  arrived as the flanger's yellow, and on the pedal strip that put the
    //  same #ffd740 on five of the ten cards (the fifth being Filter FX). Five
    //  cards in one colour is not a subtlety at 16px: the lamp, the name plate,
    //  the frame and the mix bar all carry it, and the strip stops being
    //  readable across.
    //
    //  Split here rather than inside FxPedals' spec table on purpose: the
    //  source train (ModuleTrain) and the modulation dots resolve their colour
    //  through accentForName, so a card-local table would have the same effect
    //  one colour on the FX page and another in the train. One table, one
    //  answer. The flanger keeps the family colour, because it is the module
    //  that colour was taken from.
    inline const Accent kAccentChorus  { ostheme::ThemeColour { ostheme::ColorId::accentChorus },
                                         ostheme::ThemeColour { ostheme::ColorId::accentChorus2} };
    inline const Accent kAccentPhaser  { ostheme::ThemeColour { ostheme::ColorId::accentPhaser },
                                         ostheme::ThemeColour { ostheme::ColorId::accentPhaser2} };
    inline const Accent kAccentShift   { ostheme::ThemeColour { ostheme::ColorId::accentShift  },
                                         ostheme::ThemeColour { ostheme::ColorId::accentShift2 } };

    //  The accent an engine view falls back to when what it draws belongs to no
    //  module: the wavetable strip drawn above a page, and the source chip of a
    //  modulation source outside the four named families (LFO / ENV / RND /
    //  MACRO). There is no module for a skin to key it to, so it gets its own.
    inline const Accent kAccentEngine  { ostheme::ThemeColour { ostheme::ColorId::accentEngine },
                                         ostheme::ThemeColour { ostheme::ColorId::accentEngine2} };

    // Resolve a control name to its module accent. Longest prefix wins, so
    // "filter_fx_..." does not get caught by "filter_".
    inline Accent accentForName (const std::string& name)
    {
        struct Entry { const char* prefix; Accent accent; };
        static const Entry table[] = {
            { "filter_fx_",  kAccentFilter  },
            { "filter_",     kAccentFilter  },
            { "osc_",        kAccentOsc     },
            { "sample_",     kAccentOsc     },
            { "env_",        kAccentEnv     },
            { "lfo_",        kAccentLfo     },
            { "random_",     kAccentRandom  },
            { "modulation_", kAccentMatrix  },
            { "chorus_",     kAccentChorus  },
            { "flanger_",    kAccentFx      },
            { "phaser_",     kAccentPhaser  },
            //  Was missing from this table until 2026-10-07, and the fallback
            //  below is silent: the frequency shifter's source chip and its
            //  modulation dots were drawn in the *oscillator's* teal. Adding the
            //  row is the whole fix - the longest-prefix rule then does the rest.
            { "frequency_shifter_", kAccentShift },
            { "reverb_",     kAccentReverb  },
            { "delay_",      kAccentDelay   },
            { "distortion_", kAccentDistort },
            { "eq_",         kAccentEq      },
            { "compressor_", kAccentComp    },
            { "macro_",      kAccentVoice   },
            { "voice_",      kAccentVoice   },
        };

        Accent best = kAccentOsc;
        size_t bestLen = 0;
        for (const auto& e : table)
        {
            const size_t len = std::char_traits<char>::length (e.prefix);
            if (len > bestLen && name.compare (0, len, e.prefix) == 0)
            {
                bestLen = len;
                best = e.accent;
            }
        }
        return best;
    }

    // ---- metrics ------------------------------------------------------------
    namespace metrics
    {
        constexpr int kBarHeight     = 34;   // top toolbar
        constexpr int kTabHeight     = 24;   // main tab strip (matches the sub strips)
        constexpr int kKeyboardHeight = 76;

        //  How much height the keyboard band takes *in this build*. The FX build
        //  has no keyboard on any page - keyboardAppliesToCurrentPage() returns
        //  false there for every page - so the band does not exist and its
        //  height is 0: not "76 that never gets used", which is the same number
        //  spent twice.
        //
        //  This is not bookkeeping. The editor lays the bands out from the
        //  bottom up and gives the page whatever is left over, so a band that is
        //  reserved but never shown is charged to the page *and* to the dock's
        //  distance from the bottom:
        //      dock sits 76 above the bottom  -> a hole under the dock
        //      page keeps the same 76         -> page 387 instead of 311
        //  Measured on the FX build before this constant existed: strip 381
        //  instead of 305, pedal cards 244 tall instead of 168, the page's
        //  bottom edge 76 below the dock's top edge, and the dock's first row of
        //  knobs painted over by the page. One number, three symptoms.
        #if ERRA_FX_ONLY
        constexpr int kKeyboardBandHeight = 0;
        #else
        constexpr int kKeyboardBandHeight = kKeyboardHeight;
        #endif

        constexpr int kPanelHeader   = 22;   // module title strip
        constexpr int kPanelGap      = 6;
        constexpr int kCellPad       = 4;

        // ---- the standing dock ----------------------------------------------
        //  The modulation sources used to be an 88px strip down the left, then a
        //  rail plus one family's tiles plus one source's detail band. Both
        //  shapes made the same mistake: they showed one family at a time, so
        //  "is an envelope or the LFO driving this?" was a question you answered
        //  by clicking rather than by looking.
        //
        //  Three bands, top to bottom:
        //    header   what this area is, and how to use it
        //    blocks   ENV | LFO | RND, side by side, always all three
        //    chips    MACRO and the performance sources, which have no curve
        //
        //  Each block is one family with its own member tab strip, so a block
        //  shows exactly one envelope, one LFO and one random source at a time -
        //  three curves and three sets of knobs on screen at once, and the other
        //  twenty-nine members one click away inside the block that owns them.
        //  That is the whole point: the three families are three different kinds
        //  of movement and they belong to be compared, not paged between.
        //
        //  Inside a block the knobs come in two tiers. The six a hand reaches
        //  for are full knob cells; the rest are drawn in the dim band below
        //  them at half the height and half the contrast. They are dimmed, not
        //  disabled - a shape that needs its attack curve still has it - but the
        //  band says which half of a source is the half you work in.
        //
        //  Money is the only reason these numbers are these numbers. Every pixel
        //  the dock takes comes off the pages, and a page needs ~350px under its
        //  view row before the densest module has to scroll.
        //  No kDockHeaderH here. The dock used to carry a 14px header row with
        //  its own name on it ("MOD SOURCES") and a line of drag instructions;
        //  both were read once and never again, and the 14px came off the blocks
        //  on every frame. The header is gone, so the constant is gone with it -
        //  leaving it behind as an unused 14 would be a number the next reader
        //  has to prove is dead. The money argument above still governs what is
        //  left: kDockHeight is smaller than it was by everything that has been
        //  taken out of it, and every one of those pixels went back to the pages
        //  (kPageHeight above). The header row's 15 came off the same way.
        constexpr int kDockPad         = 6;

        constexpr int kDockBlocks      = 3;    // ENV | LFO | RND
        constexpr int kDockBlockPad    = 4;
        constexpr int kDockBlockGap    = 4;    // between the blocks and the chips
        //  One header row, not two. It used to be a 15px title over an 18px tab
        //  strip, with the selected member's full name repeated a third time at
        //  the right - three statements of "which LFO" for one 344px card, and
        //  36px of the block's 218. The name and the tabs share the row now, and
        //  the member is whichever tab is lit.
        constexpr int kDockBlockHeaderH = 18;  // family name + its member tabs
        constexpr int kDockNameW        = 50;  // the name column, same in all three
        constexpr int kDockBlockTabGap  = 3;
        //  78 -> 93, and the 15 came from the page.
        //
        //  When the dock's header became one row the dock lost 15px, and the
        //  page took them so that kHeight could stay where it was. Measured on
        //  the OSC page afterwards, those 15 bought nothing: a train column
        //  stacks from the top with its picture capped, so every pixel the page
        //  has over its content lands *under* the last knob row - a band of
        //  nothing that reads as a page which stopped early, while the columns
        //  beside it on other tabs end at their own heights. A curve is looked
        //  at every time a source is shaped; a margin under a knob row is looked
        //  at once. So the 15 is here, and the page is back to the 311 its
        //  arithmetic was written for.
        constexpr int kDockBlockCurveH = 93;   // the visible curve
        constexpr int kDockBlockMainH  = 56;   // six full knob cells
        constexpr int kDockDimGap      = 2;
        constexpr int kDockBlockDimH   = 34;   // six dim knob cells, caption included

        constexpr int kDockBlockH  = kDockBlockPad + kDockBlockHeaderH
                                   + kDockBlockTabGap + kDockBlockCurveH + kDockBlockGap
                                   + kDockBlockMainH + kDockDimGap + kDockBlockDimH
                                   + kDockBlockPad;

        constexpr int kDockChipH       = 26;   // the MACRO / PERF strip
        constexpr int kDockChipGap     = 3;

        constexpr int kDockHeight  = kDockBlockPad + kDockBlockH
                                   + kDockBlockGap + kDockChipH + kDockBlockPad;

        // ---- a module page with a pinned view row ---------------------------
        //  The waveform page keeps all four pictures - three wavetables and
        //  the sample - on screen at once and switches which one's parameters
        //  are below with a small tab strip. This is the shortest a wavetable
        //  can be drawn and still read as a shape rather than a band.
        //
        //  84 is the full round trip of a wavetable view: the selector bar 17,
        //  the gap 2, the caption line 11, then 54 of picture. 54 is the floor,
        //  not a preference - the three-dimensional and spectrum pictures need
        //  most of it to show their rows and bins, and the 2D waveform needs
        //  the least of the three. Cutting here was tried and is what made the
        //  picture read as a band; the height came out of the OSC page instead.
        constexpr int kModuleViewH   = 84;
        constexpr int kSubTabHeight  = 22;
        constexpr int kSubTabGap     = 5;

        // Engine views (waveform, envelope, LFO shape) in a panel header. A
        // wavetable you cannot see is a wavetable you cannot edit, so these are
        // sized to read rather than to save a row of knobs - 42px was a thumbnail.
        // ParamPanel clamps whatever is asked for to the space left over once the
        // controls have 48px, so a short panel degrades instead of overflowing.
        constexpr int kWaveView      = 64;   // oscillator wavetable
        constexpr int kSampleView    = 58;   // noise/sample waveform
        // How wide the sample page puts its picture. That page is the one place
        // the waveform gets a column of its own instead of a strip above the
        // controls (see ParamPanel::HeaderSide), and the width is the page's
        // decision: the three groups beside it need about 390 to keep PLAYBACK's
        // four switches on one line, so the rest of the content's 1017 goes to
        // the picture.
        constexpr int kSamplePictureW = 620;
        constexpr int kShapeView     = 46;   // LFO / envelope shape

        // Preferred knob diameter. This is not a free parameter: it is what the
        // dial gets, so it sets how tall a knob cell has to be, and the pages
        // are read at 100% on a 150%-scaled panel where 44px of dial is the
        // same apparent size as 66px on a 100% display. 54 looked deliberate at
        // a glance and dragged every panel 15px taller than it needed to be,
        // which is 15px times the five to seven groups a panel holds.
        constexpr int kKnobSize      = 44;
        // Fixed cost of a knob cell. Every pixel here is a pixel the knob itself
        // does not get. Both were cut by one when the dial was cut by ten, so the
        // cell shrank by twelve and the ratio of dial to furniture improved
        // rather than just shrinking together.
        constexpr int kKnobLabel     = 11;   // caption under a knob
        constexpr int kKnobValue     = 12;   // editable value field

        // ---- vertical budget ------------------------------------------------
        //  A page is no longer a fixed box divided between its panels, so these
        //  are what a panel asks for instead of what it happens to be given.
        //  The number that matters is kGoodCellH: a knob cell spends 11 on its
        //  caption, 12 on its readout, and what is left is the dial, so below
        //  roughly this the control is a label with a number under it and no
        //  dial at all - which is exactly what the OSC and MOD pages used to
        //  look like. A dropdown and a switch have no dial to lose, so they are
        //  happy in half the space and are costed separately.
        constexpr int kGroupCaption  = 12;   // a group's own title line
        constexpr int kGoodCellH     = kKnobLabel + kKnobValue + kKnobSize;
        constexpr int kShortCellH    = 32;   // a caption plus a dropdown or a switch
        //  What a dial cell is worth on the SETTINGS overlay, where the page is
        //  a fixed-height plate rather than a strip that may grow.
        //
        //  kGoodCellH is what a cell *asks* for; this is what the overlay can
        //  pay and still fit its three-across grid without a scrollbar. The
        //  arithmetic that named the number: the overlay's page ceiling is 322,
        //  the OSC ADV grid asked 346 (4 dial rows at 67 plus three group
        //  captions), so the page clipped its last row's captions and grew a
        //  scrollbar over the ~24px it was short. Eight off a dial row is 32 for
        //  four of them, which fits with room, and it is the only dimension here
        //  that is allowed to give: the captions are already at their 11px face
        //  and a cell under kShortCellH is a label with a number under it.
        constexpr int kOverlayCellH  = kGoodCellH - 8;   // 59
        //  The dock's dim band, which is the same idea applied to a knob: a dial
        //  with no caption and no readout. It is a real, draggable, modulatable
        //  control and not a picture of one, so it is not free either - 30 is
        //  about the smallest a dial can be and still be aimed at.
        constexpr int kCompactCellH  = 30;
        constexpr int kMinCellH      = 48;   // never go below this, even if it overflows
        constexpr int kViewGap       = 3;    // between a header view and the controls

        // ---- the edge of a page ---------------------------------------------
        //  The distance between a surface's own border and the content inside
        //  it. This is the spacing a user reads as "how much room does this
        //  interface give me", and it was the one thing nine surfaces each
        //  decided for themselves: the horizontal inset ran from 2 (the train's
        //  column) to 16 (the import report's card) - a factor of eight between
        //  two things doing the same job, and the narrow end of it is what the
        //  user called "the padding is too tight".
        //
        //  Why the two directions are not one number: width is spare here and
        //  height is not. A page is 1060 wide whatever the dock and the keyboard
        //  take, so its horizontal inset can be set by eye. Its height is
        //  kPageHeight, and the densest page already asks for more than it gets
        //  (see the train arithmetic above kPageHeight) - so a pixel of vertical
        //  inset is a pixel off a row of knobs. 8 and 6 are two decisions.
        //
        //  The test for whether a `reduced()` is this constant: is it the edge
        //  between a container and its contents? A `reduced(1)` that keeps a
        //  stroke from being painted over, or the `reduced(14, 12)` inside a
        //  card that indents a card's own body, is not - those stay as they are.
        constexpr int kPageEdgeX     = 8;
        constexpr int kPageEdgeY     = 6;

        // ---- the space between things ----------------------------------------
        //  What is left of the spacing vocabulary once the page edges are out of
        //  it: the gap between two elements that sit in the same container. It
        //  was 82 naked numbers spread over nine different values, decided one
        //  site at a time - which is how two controls of the same rank ended up
        //  6px apart in one file and 7px apart in another.
        //
        //  ★ These nine are a *scale*, not nine roles. The names say how far
        //  apart, because that is the only thing that is actually true of them:
        //  the same value does different jobs in different files (6 is "between
        //  two buttons" in AiPage and "between two fields" in SkinDesigner).
        //  Inventing a role name per value would read as more meaning than there
        //  is.
        //
        //  ⚠ **The values are the ones the literals already had - not one has
        //  moved.** This step buys exactly two things: nothing in Source/ decides
        //  a gap inline any more, and "make the scale coarser" becomes "change a
        //  few of these nine" instead of "change 130 sites". It buys no visual
        //  change at all, so its acceptance is a pixel-for-pixel zero diff.
        //
        //  ⚠ **The test for whether a `removeFromXxx` is one of these**: is the
        //  return value thrown away? `X.removeFromLeft (6);` on its own line is a
        //  gap. `setBounds (X.removeFromLeft (80))` is that element's **width**,
        //  and calling it a gap would make the next person change a constant and
        //  silently re-flow a column. 98 of those exist and none is touched here.
        constexpr int kGapHair       = 2;    // a glyph and the text it labels
        constexpr int kGapChip       = 3;    // side-by-side chips / tabs
        constexpr int kGap           = 4;    // two adjacent small controls
        constexpr int kGapRow        = 6;    // the commonest: two controls, one row
        constexpr int kGapRowWide    = 7;
        constexpr int kGapGroup      = 8;    // between two groups

        // Share integer rounding between the upper modules and the source dock.
        inline juce::Rectangle<int> moduleColumn (juce::Rectangle<int> area, int i, int count)
        {
            const int available = juce::jmax (0, area.getWidth() - (count - 1) * kGapGroup);
            const int left = i * available / count;
            return { area.getX() + left + i * kGapGroup, area.getY(),
                     (i + 1) * available / count - left, area.getHeight() };
        }
        constexpr int kGapField      = 10;   // across a field boundary
        constexpr int kGapSection    = 12;   // section to section
        constexpr int kGapBand       = 14;   // two groups that far apart

        // ---- the height a page is built for ---------------------------------
        //  A page used to be whatever the window had left over: bar, tabs, dock
        //  and keyboard came off the top and bottom and the remainder *was* the
        //  page. So the page's height was really the window's height, and the
        //  window was set by nothing in particular - 800, which is 800 because
        //  it was round.
        //
        //  That number is where the OSC train's empty bottom came from. The
        //  train is a row of columns whose contents are all fixed height - a
        //  wavetable capped at 16:9 over a chip row and two knob rows - so the
        //  columns stop when their contents stop, and every pixel the page has
        //  over that is a hole under the last row of knob. At 396 the hole was
        //  measured at 159px, half a column of nothing.
        //
        //  So the page now states the height it wants and the window is derived
        //  from it. This is the number to change when a page should be taller or
        //  shorter, and kHeight below is arithmetic on it rather than a separate
        //  decision - the two cannot drift apart.
        //
        //  Where 310.5 comes from, for the densest things that have to fit:
        //
        //    OSC train   name 26 + gap 3+4 + pad 2+2 + picture 123 + gap 3
        //                + chips 24 + gap 3
        //                + secondary row 38 + gap 3 + primary row 46   = 314
        //                (picture 123 = 3 + 17+2+11 + 2%2.0 -3 rounding + 89 plot
        //                 + 1+12+1 of frame bar + 3 margin; the plot grew from 70
        //                 to 89 when the filter's private 16px routing row went
        //                 back into the strip band every column shares, and the
        //                 cap is what a column can reach at the widest column)
        //    FX page     header 22 + row of 2 view cells 140 + gap 6
        //                + panel header 22 + MIX header 12 + knobs 67   = 269
        //    MATRIX page header 20 + 7 real rows of 34 + padding 4       = 262
        //    dock tile   header 22 + view 46 + scaled panel 183          = 251
        //
        //  310.5 is the first number of the shape y = 34 + 24 + y + 270 + 76,
        //  rounded down to the 0.5 the window scale already makes meaningless:
        //  310.5 -> 714.5 -> 714. The three pages' own natural heights are the
        //  second line of defence - they scroll inside what they are given, and
        //  a page that asks for less than this simply has margin at its bottom.
        constexpr int kPageHeight    = 311;

        //  311 rather than 326, for the reason written at kDockBlockCurveH: the
        //  15 the dock gave up was parked here for a while and did nothing on
        //  this side of the line - on the OSC page it is a band of nothing under
        //  the last knob row, and the pages that end higher just end 15 lower.
        //  It is in the dock's curves now, and this is back to the number the
        //  arithmetic above was written for.

        // Total editor size. The width is set by the wavetable row: four pictures
        // across it plus the panel margins is what makes a waveform read as a
        // shape. The height is bar + tabs + page + dock + keyboard.
        //
        // Arithmetic, so a change here can be checked rather than tried:
        //   height = bar 34 + tabs 24 + page 311 + dock 256 + keyboard 76 = 701
        //            (the FX build has no keyboard band - kKeyboardBandHeight is
        //             0 there - so its window is 34+24+311+256 = 625)
        //   page   = kPageHeight (see above)
        //   dock   = pad 4 + block 218 + gap 4 + chips 26 + pad 4
        //   block  = pad 4 + header 18 + gap 3 + curve 93 + gap 4
        //            + main 56 + gap 2 + dim 34 + pad 4 = 218
        //
        //  The dock's header is one row (see kDockBlockHeaderH), which freed 15px
        //  inside the dock. Those 15 were tried on the page first and came back:
        //  they are in the curves. The two bands still add up to the same 701, so
        //  nothing outside them moves - and the wavetable editor's timeline is a
        //  remainder of kHeight rather than of the page, so it is untouched by
        //  the trade in either direction.
        //
        // The page is a Viewport on every tab, so a page that has outgrown its
        // height scrolls rather than clipping - the cost of the dock's third band
        // is scrolling, and the dock's whole reason for existing is that it
        // cannot scroll. 800 was 414 of page and the OSC train wanted 277 of it;
        // 311 is 34 more than the train needs and 49 more than the FX page does,
        // which is the slack that keeps a fifth group on the oscillator from
        // meaning a scrollbar.
        //
        // The block's 56 and 34 are the two tiers of a modulation source's
        // parameters, and they are sized by what the cells inside them need
        // rather than picked: 56 is the least a six-knob row of the block's
        // 340px inside needs to keep a 29px dial with its caption and readout,
        // and 34 is a caption plus a 19px dial with the readout gone.
        constexpr int kWidth         = 1060;
        constexpr int kHeight        = kBarHeight + kTabHeight + kPageHeight
                                     + kDockHeight + kKeyboardBandHeight;

        // ---- one type scale ---------------------------------------------------
        //  Fifteen sizes were in use (8.0 through 16.0, most of them half a pixel
        //  apart) which is not a scale, it is fifteen separate decisions - and it
        //  is why two controls of the same rank could read as different ranks.
        //  These six are the layers those fifteen actually fell into, judged by
        //  what each size is *used for* rather than by rounding:
        //      7.0   micro - the second line inside a chip (its name, its unit)
        //      9.0   tiny / small print - card names, bracket captions, view captions
        //     10.0   labels - every cell caption, chip names, group headings
        //     11.5   titles and readouts - panel titles, strip titles, value bubbles
        //     13.0   emphasis - AI cards, preset readout, designer titles
        //     16.0   display - the AI input, FX module names
        //  snapFontSize() below folds every old size onto these, so the ~150 call
        //  sites keep working unchanged while the scale is what the eye sees.
        //  10.0 is deliberately one of the six: it is the cell caption's own size
        //  and moving it re-fits every caption (see _notes/docs/UI_GAP_BACKLOG.md).
        //
        //  7.0 was added 2026-11-22 and is the only layer that came from a
        //  measurement rather than from the eye. A chip is 50px of inner width
        //  carrying a 3-character name and a 4-character value side by side, and
        //  that pair was fitted at 7pt and 8.5pt (ControlCells.h, "measured, not
        //  guessed"). Without this layer the fold sent 6.0-7.5 to 9.0 - up to 50%
        //  larger than the size the two halves were fitted to - so the name was
        //  squeezed by minimumHorizontalScale and the unit came out the same size
        //  as the number it is supposed to sit behind. A scale that cannot say
        //  7pt cannot hold a chip.
        constexpr float kFontMicro     = 7.0f;
        constexpr float kFontTiny      = 9.0f;
        constexpr float kFontCaption   = 10.0f;
        constexpr float kFontTitle     = 11.5f;
        constexpr float kFontEmphasis  = 13.0f;
        constexpr float kFontDisplay   = 16.0f;
    }

    // ---- folding the old sizes onto the six ---------------------------------
    //  The bands are drawn around the *semantic* layer, not by distance: 12.0 is
    //  nearer 11.5 than 13.0 but belongs with the emphasis layer, so it goes up.
    //  Every size the interface actually uses lands in exactly one band.
    inline float snapFontSize (float size)
    {
        if (size <  7.75f) return metrics::kFontMicro;      // 6.0 6.5 7.0 7.5
        if (size <  9.75f) return metrics::kFontTiny;       // 8.0 8.5 9.0 9.5
        if (size < 10.75f) return metrics::kFontCaption;    // 10.0 10.5
        if (size < 11.75f) return metrics::kFontTitle;      // 11.0 11.5
        if (size < 14.25f) return metrics::kFontEmphasis;   // 12.0 12.5 13.0 13.5
        return metrics::kFontDisplay;                       // 15.0 15.5 16.0
    }

    //  Both return a Font rather than FontOptions now: the family comes from
    //  osui::uifont (UiFont.h), and that only offers faces as Typeface::Ptr.
    //  Every call site keeps working unchanged - Font is what they hand to
    //  setFont() and what ValueBubble asks getStringWidthFloat() of.
    inline juce::Font labelFont (float size = metrics::kFontCaption)
    {
        return uifont::font (snapFontSize (size), false);   // plain, for captions
    }

    inline juce::Font valueFont (float size = metrics::kFontTitle)
    {
        return uifont::font (snapFontSize (size), true);    // numbers, in the bold face
    }
}
