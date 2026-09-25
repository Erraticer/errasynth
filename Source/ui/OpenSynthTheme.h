#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <string>
#include "OpenSynthLookAndFeel.h"

// ============================================================================
//  Theme constants for the OpenSynth editor.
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
    // ---- palette, re-using the vital skin values from OpenSynthLookAndFeel ----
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
        constexpr int kTabHeight     = 30;
        constexpr int kKeyboardHeight = 76;
        constexpr int kPanelHeader   = 22;   // module title strip
        constexpr int kPanelGap      = 6;
        constexpr int kCellPad       = 4;

        // ---- the standing dock ----------------------------------------------
        //  The modulation sources used to be an 88px strip down the left. They
        //  are a dock along the bottom now, because a source is a thing you
        //  look at (its curve) and turn (its knobs) far more often than you
        //  read its name, and a column of eighty-eight pixels can show neither.
        //
        //  Three bands, top to bottom:
        //    header  what this area is, and how to use it
        //    tiles   one card per source in the selected family, as a preview
        //    detail  the selected source: its curve, then its own knobs
        //
        //  The tiles are previews and nothing more. A card wide enough to hold
        //  nine of them is about 110px of usable width, and a curve you cannot
        //  put a handle in is a thumbnail - so the editable copy is in the
        //  detail band, where all of a family's cards together have been
        //  replaced by the one source you are actually working on.
        //
        //  Money is the only reason these numbers are these numbers. Every pixel
        //  the dock takes comes off the pages, and a page needs ~350px under its
        //  view row before the densest module has to scroll.
        constexpr int kDockHeaderH   = 14;
        constexpr int kDockRailW     = 48;   // family buttons down the left
        constexpr int kDockTileH     = 58;
        constexpr int kDockDetailH   = 118;
        constexpr int kDockPad       = 6;
        constexpr int kDockGap       = 5;
        constexpr int kDockEditorW   = 268;  // the curve band in the detail row
        constexpr int kDockHeight    = kDockPad + kDockHeaderH + kDockTileH
                                       + kDockGap + kDockDetailH + kDockPad;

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
        constexpr int kMinCellH      = 48;   // never go below this, even if it overflows
        constexpr int kViewGap       = 3;    // between a header view and the controls

        // Total editor size. The width is set by the wavetable row: four pictures
        // across it plus the panel margins is what makes a waveform read as a
        // shape. The height is bar + tabs + page + dock + keyboard, and it went
        // *down* while the page went *up* when the dock was tightened - the dock
        // gave back 49px and the window gave back 20, so the page gained 29 and
        // the editor got shorter. A dock that scrolls was the alternative and it
        // would hide the one thing that has to be reachable from every page.
        //
        // Arithmetic, so a change here can be checked rather than tried:
        //   height = bar 34 + tabs 30 + page 453 + dock 207 + keyboard 76 = 800
        //   page   = view row 84 + gap 5 + sub tabs 22 + panels 342
        //   dock   = pad 6 + header 14 + tiles 58 + gap 5 + detail 118 + pad 6
        // 342 under the view row is the number to defend: the densest module is
        // the oscillator (five groups) and it needs 5 captions plus 5 rows of
        // kGoodCellH = 5 * 12 + 5 * 67 = 395, so it scrolls by most of a row.
        // That is what "compact" buys - the alternative was 79px cells and a
        // panel 60px taller, which scrolled by a row and a half.
        //
        // The dock's 118 is the one asymmetric number here: a group of dropdowns
        // in a third of the width has to wrap to be readable, and two rows of
        // short cells plus a knob is 111px. At the 96 it started as, "LFO RATE"
        // wrapped and then had its bottom row clipped.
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
