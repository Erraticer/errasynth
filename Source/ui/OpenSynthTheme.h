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
        // The effect rack, under the toolbar and above the tabs. Reaching for
        // "turn the reverb down" should not cost a tab switch, so the nine
        // engine effects keep a permanent strip; the rest of each effect's
        // controls stay on the FX page, one button away.
        constexpr int kRackHeight    = 52;
        constexpr int kTabHeight     = 30;
        constexpr int kKeyboardHeight = 76;
        constexpr int kPanelHeader   = 22;   // module title strip
        constexpr int kPanelGap      = 6;
        constexpr int kCellPad       = 4;

        // Engine views (waveform, envelope, LFO shape) in a panel header. A
        // wavetable you cannot see is a wavetable you cannot edit, so these are
        // sized to read rather than to save a row of knobs - 42px was a thumbnail.
        // ParamPanel clamps whatever is asked for to the space left over once the
        // controls have 48px, so a short panel degrades instead of overflowing.
        constexpr int kWaveView      = 72;   // oscillator wavetable
        constexpr int kSampleView    = 64;   // noise/sample waveform
        constexpr int kShapeView     = 52;   // LFO / envelope shape

        constexpr int kKnobSize      = 54;   // preferred knob diameter
        // Fixed cost of a knob cell. Every pixel here is a pixel the knob itself
        // does not get, and the densest pages have only ~35px per row to share.
        constexpr int kKnobLabel     = 12;   // caption under a knob
        constexpr int kKnobValue     = 13;   // editable value field

        // ---- vertical budget ------------------------------------------------
        //  A page is no longer a fixed box divided between its panels, so these
        //  are what a panel asks for instead of what it happens to be given.
        //  The number that matters is kGoodCellH: a knob cell spends 12 on its
        //  caption, 13 on its readout, and what is left is the dial, so below
        //  roughly this the control is a label with a number under it and no
        //  dial at all - which is exactly what the OSC and MOD pages used to
        //  look like. A dropdown and a switch have no dial to lose, so they are
        //  happy in half the space and are costed separately.
        constexpr int kGroupCaption  = 14;   // a group's own title line
        constexpr int kGoodCellH     = 79;   // kKnobLabel + kKnobValue + kKnobSize
        constexpr int kShortCellH    = 40;   // a caption plus a dropdown or a switch
        constexpr int kMinCellH      = 60;   // never go below this, even if it overflows
        constexpr int kViewGap       = 3;    // between a header view and the controls

        // Total editor size. The height grew by the height of one engine view so
        // the wavetable/envelope/LFO pictures sit above the controls instead of
        // fighting them for room; a 150%-scaled 1402x882 desktop still has
        // margin left over.
        constexpr int kWidth         = 1060;
        constexpr int kHeight        = 762;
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
