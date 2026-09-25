#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <string>
#include "ErraSynthLookAndFeel.h"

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

    inline const juce::Colour kPageBg    { 0xff202427 };  // behind the module panels
    inline const juce::Colour kOffText   { 0xff7b8083 };  // label of a disabled module
    inline const juce::Colour kDanger    { 0xffff6e6e };

    // ---- per-module accents -------------------------------------------------
    //  Keyed by parameter prefix so a control can ask "who do I belong to" and
    //  inherit that module's colour without a second lookup table.
    struct Accent { juce::Colour base, tip; };

    inline const Accent kAccentOsc     { oslaf::kOsc,     oslaf::kOsc2     };
    inline const Accent kAccentEnv     { oslaf::kEnv,     oslaf::kEnv2     };
    inline const Accent kAccentFilter  { oslaf::kFilter,  oslaf::kFilter2  };
    //  juce::Colour's uint32 constructor is explicit, so the hex literals have
    //  to be wrapped - a brace list alone will not convert.
    inline const Accent kAccentLfo     { juce::Colour (0xff4dd0e1), juce::Colour (0xff26c6da) };
    inline const Accent kAccentRandom  { juce::Colour (0xff9ccc65), juce::Colour (0xff7cb342) };
    inline const Accent kAccentMatrix  { juce::Colour (0xffba68c8), juce::Colour (0xff8e24aa) };
    inline const Accent kAccentFx      { oslaf::kFlanger, oslaf::kFlanger2 };
    inline const Accent kAccentReverb  { oslaf::kReverb,  oslaf::kReverb2  };
    inline const Accent kAccentDelay   { oslaf::kDelay,   oslaf::kDelay2   };
    inline const Accent kAccentDistort { juce::Colour (0xffff8a65), juce::Colour (0xffe64a19) };
    inline const Accent kAccentEq      { juce::Colour (0xff80cbc4), juce::Colour (0xff00897b) };
    inline const Accent kAccentComp    { juce::Colour (0xffa1887f), juce::Colour (0xff6d4c41) };
    inline const Accent kAccentVoice   { oslaf::kMaster,  oslaf::kMaster2  };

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
            { "chorus_",     kAccentFx      },
            { "flanger_",    kAccentFx      },
            { "phaser_",     kAccentFx      },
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
        constexpr int kDockHeaderH     = 14;
        constexpr int kDockPad         = 6;
        constexpr int kDockGap         = 5;

        constexpr int kDockBlocks      = 3;    // ENV | LFO | RND
        constexpr int kDockBlockPad    = 4;
        constexpr int kDockBlockGap    = 4;    // between the blocks and the chips
        constexpr int kDockBlockTitleH = 15;   // "ENVELOPES" over the tab strip
        constexpr int kDockBlockTabH   = 18;   // one tab per member
        constexpr int kDockBlockTabGap = 3;
        constexpr int kDockBlockCurveH = 78;   // the visible curve
        constexpr int kDockBlockMainH  = 56;   // six full knob cells
        constexpr int kDockDimGap      = 2;
        constexpr int kDockBlockDimH   = 34;   // six dim knob cells, caption included

        constexpr int kDockBlockH  = kDockBlockPad + kDockBlockTitleH + kDockBlockTabH
                                   + kDockBlockTabGap + kDockBlockCurveH + kDockBlockGap
                                   + kDockBlockMainH + kDockDimGap + kDockBlockDimH
                                   + kDockBlockPad;

        constexpr int kDockChipH       = 26;   // the MACRO / PERF strip
        constexpr int kDockChipGap     = 3;

        constexpr int kDockHeight  = kDockBlockPad + kDockHeaderH + kDockBlockH
                                   + kDockBlockGap + kDockChipH + kDockBlockPad;

        // ---- a module page with a pinned view row ---------------------------
        //  The oscillator page keeps all four pictures - three wavetables and
        //  the sample - on screen at once and switches which one's parameters
        //  are below with a small tab strip. This is the shortest a wavetable
        //  can be drawn and still read as a shape rather than a band.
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
        //  The dock's dim band, which is the same idea applied to a knob: a dial
        //  with no caption and no readout. It is a real, draggable, modulatable
        //  control and not a picture of one, so it is not free either - 30 is
        //  about the smallest a dial can be and still be aimed at.
        constexpr int kCompactCellH  = 30;
        constexpr int kMinCellH      = 48;   // never go below this, even if it overflows
        constexpr int kViewGap       = 3;    // between a header view and the controls

        // Total editor size. The width is set by the wavetable row: four pictures
        // across it plus the panel margins is what makes a waveform read as a
        // shape. The height is bar + tabs + page + dock + keyboard.
        //
        // Arithmetic, so a change here can be checked rather than tried:
        //   height = bar 34 + tabs 24 + page 396 + dock 270 + keyboard 76 = 800
        //   page   = view row 84 + gap 5 + sub tabs 22 + panels 285
        //   dock   = pad 4 + header 14 + block 218 + gap 4 + chips 26 + pad 4
        //   block  = pad 4 + title 15 + tabs 18 + gap 3 + curve 78 + gap 4
        //            + main 56 + gap 2 + dim 34 + pad 4 = 218
        // 279 under the view row is the number to defend: the densest module is
        // the oscillator (five groups) and it needs 5 captions plus 5 rows of
        // kGoodCellH = 5 * 12 + 5 * 67 = 395, so it scrolls by most of a row.
        // That is what "compact" buys - the alternative was 79px cells and a
        // panel 60px taller, which scrolled by a row and a half. The page is a
        // Viewport on every tab, so a page that has outgrown its 279 scrolls
        // rather than clipping - the cost of the dock's third band is scrolling,
        // and the dock's whole reason for existing is that it cannot scroll.
        //
        // The block's 56 and 34 are the two tiers of a modulation source's
        // parameters, and they are sized by what the cells inside them need
        // rather than picked: 56 is the least a six-knob row of the block's
        // 340px inside needs to keep a 29px dial with its caption and readout,
        // and 34 is a caption plus a 19px dial with the readout gone.
        constexpr int kWidth         = 1060;
        constexpr int kHeight        = 800;
    }

    inline juce::Font labelFont (float size = 10.5f)
    {
        return juce::FontOptions (size);                    // plain, for captions
    }

    inline juce::Font valueFont (float size = 11.0f)
    {
        return juce::FontOptions (size, juce::Font::bold);  // for numbers
    }
}
