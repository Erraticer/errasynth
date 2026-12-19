#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "ControlWidgets.h"
#include "ModDrag.h"
#include "ErraSynthTheme.h"
#include "NeuStyle.h"
#include "ValueBubble.h"
#include "ValueEntry.h"               // the typed-value plate a double-click opens
#include "synth_constants.h"          // vital::constants::kFormant - one of the dead rules

// ============================================================================
//  Control cells.
//
//  A cell is one labelled control - a knob, a dropdown or a switch - plus a
//  short caption and, for the knob, an editable readout. Panels stack cells;
//  cells know nothing about panel layout.
// ============================================================================
namespace osui
{
    // ---- shared interface ---------------------------------------------------
    //  Lets a panel refresh every control it owns without knowing which kind
    //  each one happens to be.
    class SyncCell
    {
    public:
        virtual ~SyncCell() = default;
        virtual void syncFromEngine() = 0;
    };

    // ---- readable short captions -------------------------------------------
    //  Parameter names are descriptive ("osc_1_distortion_spread") while a
    //  control cell is only about 60px wide. Drop the module prefix and shorten
    //  the words that would otherwise be ellipsised away.
    inline juce::String abbreviateWord (const juce::String& word)
    {
        static const std::pair<const char*, const char*> table[] = {
            { "amount",        "amt"    },
            { "frequency",     "freq"   },
            { "resonance",     "reso"   },
            { "destination",   "dest"   },
            { "distortion",    "dist"   },
            { "interpolation", "interp" },
            { "transpose",     "trans"  },
            { "spectral",      "spec"   },
            { "position",      "pos"    },
            { "power",         "pwr"    },
            { "keytrack",      "keytrk" },
            { "quantize",      "quant"  },
            { "sustain",       "sus"    },
            { "voices",        "vc"     },
            { "range",         "rng"    },
        };

        const auto lower = word.toLowerCase();
        for (const auto& e : table)
            if (lower == e.first)
                return juce::String (e.second);
        return word;
    }

    inline juce::String shortParamName (const std::string& name)
    {
        // Keep adjacent controls distinct before applying the generic suffix rules.
        if (name == "pitch_bend_range") return "BEND";
        if (name == "mpe_bend_range")   return "MPE BEND";
        if (name == "pitch_wheel")      return "PITCH";
        if (name == "mod_wheel")        return "MOD";
        if (name == "eq_band_mode") return "MID MODE";
        if (name == "eq_band_cutoff") return "MID CUTOFF";
        if (name == "eq_band_resonance") return "MID RESO";
        if (name == "eq_band_gain") return "MID GAIN";
        juce::String full (name);

        // Ten captions were still wider than the cell the word table above
        // leaves them in. The fit trace (moddrag::traceFit) reports that as
        // need > 1.0, and these are the only captions that do - OVERSAMPLING is
        // worst at 1.67, i.e. it is drawn squeezed to 60% of its natural width.
        // The words they are built from (random, phase, frame, spread, order,
        // minute, smooth) each appear in a dozen other captions that fit fine
        // today, so shortening those words in the shared table would reach
        // captions well outside this list. Each of the ten is pinned here
        // instead. A plain endsWith test picks up the per-oscillator and
        // per-LFO copies as well (osc_1/2/3_frame_spread, lfo_1..8_smooth_time).
        // Returned upper-cased because these bypass the toUpperCase() at the end.
        static const std::pair<const char*, const char*> kFitOverrides[] = {
            { "oversampling",       "OVSMPL"     },
            { "spectrogram",        "SPECTR"     },
            { "chain_order",        "CHAIN"      },
            { "beats_per_minute",   "PER MIN"    },
            { "random_phase",       "RND PHS"    },
            { "frame_blend",        "FRAME BLEND"      },
            { "frame_spread",       "SPREAD"     },
            { "wave_frame",         "FRAME"      },
            { "keytrack_transpose", "KTRK TRANS" },
            { "keytrack_tune",      "KTRK TUNE"  },
            { "smooth_time",        "SMTH TIME"  },
            // The formant filter's five, in the FILTER column's FORMANT row. The
            // chip above them already says FORMANT, so the word is spent twice:
            // "FORMANT TRANSPOSE" needs 92px in a 50px cell and came out as
            // "FORMANT TR..". X and Y are the two the group is named after and
            // abbreviate to themselves.
            { "formant_x",          "X"          },
            { "formant_y",          "Y"          },
            { "formant_transpose",  "TRANS"      },
            //  PEAK, not RESO. The column already has a RESO - the filter's own
            //  resonance - and the two are different parameters: this one is the
            //  formant peaks' resonance (FormantFilter::kResonance), and under
            //  the formant model the other one is not wired to anything at all
            //  (FilterModule::init never plugs `resonance` into
            //  FormantModule). Two dials captioned RESO, one of them dead, is
            //  exactly the reading this avoids.
            { "formant_resonance",  "PEAK"       },
            { "formant_spread",     "SPREAD"     },
        };

        //  Captions shortened to the word for the thing itself. Three reasons,
        //  one table, because they are one mechanism:
        //
        //  (a) vital draws this exact word on its own panel. Its effects
        //      sections label themselves with `drawLabelForComponent(g,
        //      TRANS("..."), x_)`, so these are that string, not a guess:
        //        MOD DEPTH -> DEPTH     the row is already the modulation; "MOD"
        //                               made it read like a modulation *amount*
        //        VC        -> VOICES    "VC" read as a version number
        //        LOW GAIN  -> LOW       the group header already says GAIN
        //        HIGH GAIN -> HIGH      (same - three cells, one word each)
        //        BAND GAIN -> BAND      (same)
        //        PRE ... CUTOFF -> PRE ... CUT   two characters on the widest
        //                               caption on the page
        //        PHASE OFFSET -> OFFSET the row is SHAPE; "PHASE" was the
        //                               second statement of it
        //        DIST's FILTER x4 -> CUTOFF / RESONANCE / BLEND
        //                               the band has one filter in it, and
        //                               "FILTER" was spent four times over four
        //                               peers (vital: CUTOFF/RESONANCE/BLEND)
        //        DELAY's FILTER CUTOFF / FILTER SPREAD -> CUTOFF / SPREAD
        //                               same: one filter on the pedal
        //
        //  (b) A reading the LFO page already settled, on a page vital has no
        //      panel for. `sync` on chorus / flanger / phaser / delay (and the
        //      delay's aux copy) is the *source* of the rate - Seconds / Tempo /
        //      Tempo Dotted / Tempo Triplets - not a sync switch, and it sits in
        //      a group called RATE beside TEMPO and FREQ. The LFO's own `sync`
        //      reads SOURCE for exactly this reason (see the rule below), so the
        //      two pages now agree.
        //
        //  (c) A caption that was simply wrong or too long:
        //        ENABLED BANDS -> BANDS   eleven characters in a column that
        //                                 draws its group header (the one pedal
        //                                 that does), and the parameter is the
        //                                 three band switches
        //        RNG -> RANGE             "RNG" is what the reader takes for
        //                                 random; this is the shifter's range
        //
        //  Deliberately NOT aligned: vital calls both reverb shelf cutoffs
        //  "CUTOFF" and both shelf gains "GAIN", and calls decay time plain
        //  "TIME". That works there because its panel is two columns under
        //  LOW/HIGH headers with the delay in its own section; our grid is four
        //  to six cells of peers, where a duplicated caption cannot be told
        //  apart. The prefix stays. Likewise the equalizer, whose three bands
        //  are on screen at once here and one at a time in vital.
        //
        //  Matched by full suffix, not by the trailing word, so a parameter that
        //  merely ends the same way is not caught: `chorus_voices` is here while
        //  `unison_voices` keeps its own rule below, and `frequency_shifter_range`
        //  is here while `pitch_bend_range` keeps its RNG.
        static const std::pair<const char*, const char*> kVitalAligned[] = {
            //  (a) vital's own label
            { "chorus_mod_depth",          "DEPTH"        },
            { "flanger_mod_depth",         "DEPTH"        },
            { "phaser_mod_depth",          "DEPTH"        },
            { "chorus_voices",             "VOICES"       },
            { "compressor_low_gain",       "LOW"          },
            { "compressor_high_gain",      "HIGH"         },
            { "compressor_band_gain",      "BAND"         },
            { "reverb_pre_low_cutoff",     "PRE LOW CUT"  },
            { "reverb_pre_high_cutoff",    "PRE HIGH CUT" },
            { "flanger_phase_offset",      "OFFSET"       },
            { "phaser_phase_offset",       "OFFSET"       },
            { "distortion_filter_cutoff",  "CUTOFF"       },
            { "distortion_filter_resonance", "RESONANCE"  },
            { "distortion_filter_blend",   "BLEND"        },
            { "delay_filter_cutoff",       "CUTOFF"       },
            { "delay_filter_spread",       "SPREAD"       },

            //  (b) the rate's source, named as the LFO page names it
            { "chorus_sync",               "SOURCE"       },
            { "flanger_sync",              "SOURCE"       },
            { "phaser_sync",               "SOURCE"       },
            { "delay_sync",                "SOURCE"       },
            { "delay_aux_sync",            "AUX SOURCE"   },

            //  (c) wrong or too long
            { "compressor_enabled_bands",  "BANDS"        },
            { "frequency_shifter_range",   "RANGE"        },
        };
        //  The LFO's three rate controls carry Vital's internal names, and two of
        //  them say "sync" for things that are not sync at all:
        //    sync_type = WHEN the shape restarts (Trigger / Sync / Envelope /
        //                Sustain Envelope / Loop Point / Loop Hold) - six trigger
        //                modes, nothing to do with the rate;
        //    sync      = WHERE the rate comes from (Seconds / Tempo / Tempo
        //                Dotted / Tempo Triplets / Keytrack) - this is the rate
        //                source, and it is the one that was captioned "SYNC";
        //    tempo     = the division that source is read in (1/2, 1/4 ...).
        //  Three cells in one 34px band, two of them captioned with the same
        //  word, so the row read as three restatements of "rate". It is a trigger
        //  mode, a source and a division; TRIGGER / SOURCE / DIV says that.
        //
        //  Prefix-limited because the same suffixes mean something else
        //  elsewhere: `delay_sync` / `phaser_sync` / `chorus_sync` are a
        //  tempo-sync state. The random LFO has the same two rate controls -
        //  its `sync` is the same five sources and its `tempo` the same
        //  divisions - so it takes the same two names; its `sync_type` is an
        //  off/on rather than one of the six trigger modes, so that one stays.
        //  And the rate cell itself: whichever of the three parameters is in it,
        //  it is the rate, so it says RATE rather than naming which of the three
        //  happens to be behind it this second (see withLiveRate). The keytrack
        //  tune beside it is the fine half, and only appears under Keytrack.
        if (full.startsWith ("lfo_") || full.startsWith ("random_"))
        {
            if (full.endsWith ("sync"))      return "SOURCE";
            if (full.endsWith ("tempo"))     return "RATE";
            if (full.endsWith ("frequency")) return "RATE";
            if (full.endsWith ("keytrack_transpose")) return "RATE";
            if (full.endsWith ("keytrack_tune"))      return "FINE";
        }

        if (full.startsWith ("lfo_") && full.endsWith ("sync_type"))
            return "TRIGGER";

        //  The flanger's free-running rate, and only that one: the cell is drawn
        //  while the source is Seconds and taken away under Tempo / Dotted /
        //  Triplets, where the engine reads the division instead and the
        //  division is a chip in the picture's head row. So the caption can
        //  name the thing rather than the parameter behind it - "RATE" is what
        //  the LFO dock's rate cell says for the same reason.
        if (full.endsWith ("flanger_frequency"))
            return "RATE";

        for (const auto& e : kFitOverrides)
            if (full.endsWith (e.first))
                return juce::String (e.second);

        //  The vital-aligned nine (see kVitalAligned). After kFitOverrides so
        //  that a caption which is both too wide and misnamed still gets the
        //  width fix; none of the two lists overlaps today.
        for (const auto& e : kVitalAligned)
            if (full.endsWith (e.first))
                return juce::String (e.second);

        // "transpose_quantize" is a *switch* that snaps TRANSPOSE to semitones,
        // not a pitch control of its own. Abbreviating it by the usual rule
        // gives "TRANS QUANT" -> "TRANS ...", and the oscillator's primary row
        // already shows a "PITCH" bracket for the real transpose; two cells both
        // reading as some kind of transpose is the confusion this avoids. The
        // quantiser is the half that distinguishes it, so that half leads.
        if (full.endsWith ("transpose_quantize"))
            return "QUANT";

        // "VC" was an abbreviation of an abbreviation, and it read as a version
        // number rather than as a control. Two rules collide on this one name:
        // the word table below shortens "voices" to "vc", and the unison rule
        // further down drops the leading "unison" because the group chip
        // usually already says it - so "unison_voices", the dial that sets how
        // many voices the stack has, arrived on screen as "VC".
        //
        // The chip does not say it here: this cell sits in the oscillator's
        // TONE row beside DETUNE and DETUNE PWR, which are the other two unison
        // dials, and nothing on that panel is captioned "unison". So the word
        // earns its place - it is what tells the reader which of the three
        // this dial is.
        //
        // Prefix-limited, not a bare "voices" test: `chorus_voices` is a
        // different parameter on the CHORUS page and has nothing to do with a
        // unison stack.
        if (full.endsWith ("unison_voices"))
            return "UNISON";

        // The module's own name comes off the front of a caption, so a cell in
        // the CHORUS panel reads "RATE" rather than "CHORUS RATE". The rule
        // below drops one leading token, which is right for every module whose
        // name is a single word. A module whose name is two words has to be
        // taken off here as a whole, because the generic rule would drop only
        // the first word and leave the second glued to the parameter:
        //   frequency_shifter_feedback -> "SHIFTER FEEDBACK" (should be FEEDBACK)
        //   filter_fx_style            -> "FX STYLE"         (should be STYLE)
        // Both were ellipsised or run together in a narrow cell. The list is a
        // plain prefix test rather than a lookup so adding a module costs one
        // string, not a branch.
        static constexpr const char* kTwoWordModulePrefixes[] = {
            "frequency_shifter_",
            "filter_fx_",
        };

        const juce::String twoWordPrefix ([] (const juce::String& s)
        {
            for (const char* p : kTwoWordModulePrefixes)
                if (s.startsWith (p))
                    return juce::String (p);
            return juce::String();
        } (full));
        const bool prefixStripped = twoWordPrefix.isNotEmpty();
        if (prefixStripped)
            full = full.substring (twoWordPrefix.length());

        juce::StringArray parts;
        parts.addTokens (full, "_", "");

        // "osc_2_level" drops "osc" and "2"; a bare name like "volume" keeps all
        int first = 0;
        if (prefixStripped)
            first = 0;
        else if (parts.size() > 1 && parts[1].containsOnly ("0123456789"))
            first = 2;
        else if (parts.size() > 1)
            first = 1;

        juce::StringArray rest;
        for (int i = first; i < parts.size(); ++i)
            rest.add (abbreviateWord (parts[i]));

        // Three oscillator parameters share the word "UNISON" as their first
        // token: unison_voices, unison_detune and unison_detune_*. A cell is
        // narrow enough that all three used to read "UNISON ..." - the same
        // caption for three different controls, which is worse than a short one.
        // "UNISON" is the group name and the chip above already says it, so it
        // is dropped and the distinguishing word leads instead:
        //   UNISON VOICES        -> VOICES
        //   UNISON DETUNE        -> DETUNE
        //   UNISON DETUNE POWER  -> DETUNE PWR
        // Tokens are compared as they come out of abbreviateWord, which lower-
        // cases nothing (the table is matched case-insensitively but its own
        // replacements are already lower case) - so the comparison is against
        // "unison", not "UNISON"; the upper-casing happens at the end.
        if (rest.size() > 1 && rest[0].equalsIgnoreCase ("unison"))
            rest.remove (0);

        auto text = rest.joinIntoString (" ");
        if (text.isEmpty())
            text = juce::String (name);
        return text.toUpperCase();
    }

    // ---- tooltips for the controls whose number does not mean what it looks like
    //  These are the knobs where the caption, the range and the direction can be
    //  read two ways, and reading them wrong is silent - the ear hears "less" and
    //  concludes the control is broken. Found by reading the engine, not the UI.
    //  Three families:
    //
    //    Opposite directions. Both reverb cuts read "CUT + bigger = more", but
    //    they run against each other: pre LOW cut is a high-pass (higher removes
    //    more bass, tail thins), pre HIGH cut is a low-pass (higher keeps more
    //    treble, tail brightens). One goes "thinner up", its neighbour "brighter
    //    up" - and the pair sits side by side.
    //
    //    Negative means inverted, not smaller. delay / flanger / chorus feedback
    //    are signed (-100..100%). Below zero the repeats come back in opposite
    //    polarity, which rewrites the comb instead of fading it; the audible
    //    difference is timbre, not level. (phaser_feedback is 0..100 and has no
    //    such half, so it is not here.)
    //
    //    The number is a position, not an amount. distortion_filter_blend is the
    //    filter's pass-blend (distortion_module.cpp:51 DigitalSvf::kPassBlend):
    //    a scan across low-pass / band-pass / high-pass. It shows as a bare
    //    0.00 / 1.00 / 2.00 - no unit, because the engine gives it none - so
    //    "1.00" on its own states nothing.
    //
    //    phaser_blend feeds PhaserFilter::kPassBlend too (phaser.cpp:34), but
    //    the phaser reads that number as a *stage count*, not as a filter type:
    //    phaser_filter.cpp:64-67 sets peak1 = 1-blend and peak5 = blend-1, so
    //    0 / 1 / 2 are 4 / 8 / 12 all-pass stages - 2, 4 and 6 notches.
    //    Measured in _notes/docs/G1_PHAS_VORTEX.md §10.5: the count steps at blend
    //    0.22 and 1.33, and between those the notches only shuffle a few pixels. frequency_shifter_width is a ratio between the channels where
    //    50%, not 0%, is the neutral point. reverb_size is the spacing between
    //    echoes, not the length of the tail: turning it up spreads the echoes
    //    until they stop fusing, which reads as "less reverb", while the tail
    //    length (constant by design) is set by decay time.
    //
    //  Not an alignment with vital: vital has no tooltip mechanism at all
    //  (`setTooltip` appears zero times under vital-src/src/interface/), it leans
    //  on placement and its section graphics instead. Two of these it does not
    //  even draw - phaser_blend has no slider on its phaser panel, and there is no
    //  frequency shifter panel. So this table is our own statement, and it says
    //  only what the name and the number cannot.
    //
    //  Matched whole, not by suffix: `frequency_shifter_feedback` keeps the plain
    //  display name, and only the three signed feedbacks are listed here.
    inline juce::String paramNote (const std::string& name)
    {
        static const std::pair<const char*, const char*> table[] = {
            { "distortion_filter_blend",
              "Which response the filter is in: 0.00 low-pass, 1.00 band-pass, "
              "2.00 high-pass - a position between three types, not an amount" },
            { "chorus_feedback",
              "Negative values flip the polarity of the feedback instead of "
              "reducing it, which changes the tone rather than the amount" },
            { "flanger_feedback",
              "Negative values flip the comb's polarity instead of weakening it, "
              "which moves the notches rather than lowering them" },
            { "phaser_blend",
              "How many all-pass stages the notches come from: 0 = 4 stages "
              "(2 notches), 1 = 8 (4 notches), 2 = 12 (6 notches) - a count, "
              "not a low/band/high sweep" },
            { "delay_feedback",
              "Negative values flip the polarity of the repeats instead of making "
              "them quieter, which changes the comb rather than the decay" },
            { "frequency_shifter_width",
              "The right channel's shift against the left's: 0% moves both the "
              "same way, 50% leaves the right unshifted, 100% mirrors it" },
            { "reverb_size",
              "Echo spacing inside the network, not tail length: higher pushes the "
              "echoes apart until they stop fusing, so the reverb reads drier. "
              "The tail length is DECAY TIME" },
            { "reverb_pre_low_cutoff",
              "High-pass into the reverb: higher removes more low end, so the tail "
              "thins out as this goes up" },
            { "reverb_pre_high_cutoff",
              "Low-pass into the reverb: higher keeps more high end, so the tail "
              "darkens as this goes down" },
        };
        for (const auto& e : table)
            if (name == e.first)
                return juce::String (e.second);
        return {};
    }

    // ---- controls that another control switches off -------------------------
    //  Some parameters are only read while a *sibling* parameter says so, and
    //  the engine has no way to say that in the parameter table. Two families in
    //  this editor are like that, and both were found by reading the engine
    //  rather than the UI:
    //
    //    LFO rate. TempoChooser::process (vital-src/src/synthesis/framework/
    //    operators.cpp:316-344) reads ONE of `frequency`, `tempo` and the
    //    keytrack pair, selected by the value of `sync`; the other two outputs
    //    are computed and then discarded. The random LFO and the four tempo-
    //    synced FX (chorus / delay / flanger / phaser) build the same chooser
    //    from createTempoSyncSwitch, so they carry the same rule.
    //
    //    Filter under the formant model. FilterModule::init plugs the formant
    //    filter the audio, `blend` and `filter_style` and nothing else
    //    (filter_module.cpp:60-125), so cutoff / resonance / drive / keytrack
    //    are unread in that model - while the dials above them still turn.
    //
    //  A dial nobody reads is not a broken control: it still turns, still takes
    //  a modulation drop, still writes its parameter, and the mode above it may
    //  switch it back on in a click. What is wrong is the panel saying "this
    //  does something now". So they are dimmed rather than hidden or disabled -
    //  use the same levels across panels. Apply just one level so that a
    //  dormant parameter in a switched-off module remains readable.
    inline constexpr float kModuleOffAlpha = 0.68f;
    inline constexpr float kDormantAlpha = 0.57f;

    //  `deadWhen` is a bit per driver value, so a set of values costs one word
    //  and the rule stays readable: 0b10001 is "dead at 0 and at 4".
    struct DeadRule
    {
        const char* cellSuffix;     // the control this is about
        const char* driverSuffix;   // the sibling that decides it
        unsigned deadWhen;          // bit N set = dead while the driver reads N
    };

    inline const DeadRule* deadRuleFor (const std::string& param)
    {
        //  Rate sources in SynthLfo::kFrequencySyncNames order:
        //  0 Seconds, 1 Tempo, 2 Tempo Dotted, 3 Tempo Triplets, 4 Keytrack.
        static const DeadRule rules[] = {
            { "frequency",          "sync",  0b11110u },   // live only on Seconds
            { "tempo",              "sync",  0b10001u },   // live on 1..3
            { "keytrack_transpose", "sync",  0b01111u },   // live only on Keytrack
            { "keytrack_tune",      "sync",  0b01111u },
            { "smooth_time",        "smooth_mode", 0b1u },  // live while SMOOTH MODE is on
            { "cutoff",             "model", 1u << vital::constants::kFormant },
            { "resonance",          "model", 1u << vital::constants::kFormant },
            { "drive",              "model", 1u << vital::constants::kFormant },
            { "keytrack",           "model", 1u << vital::constants::kFormant },
            { "_low_gain",          "_low_mode",  0b10u },
            { "_band_gain",         "_band_mode", 0b10u },
            { "_high_gain",         "_high_mode", 0b10u },
        };

        for (const auto& rule : rules)
            if (juce::String (param).endsWith (rule.cellSuffix))
                return &rule;

        return nullptr;
    }

    //  Is the engine reading this control right now? When the rule's driver does
    //  not exist for this parameter there is nothing to ask - `filter_1_model`
    //  is a filter's, `filter_1_formant_resonance` is not covered by a rule just
    //  because its name happens to end in "resonance".
    inline bool controlIsDead (ErraSynthAudioProcessor& proc, const std::string& param)
    {
        const DeadRule* rule = deadRuleFor (param);
        if (rule == nullptr)
            return false;

        const std::string suffix (rule->cellSuffix);
        if (param.size() <= suffix.size())
            return false;

        //  The driver is the same parameter name with the cell's last word
        //  swapped: lfo_3_frequency -> lfo_3_sync, filter_1_cutoff ->
        //  filter_1_model. Derived rather than tabulated, so nothing has to be
        //  written per module or per member.
        const std::string driver = param.substr (0, param.size() - suffix.size())
                                 + rule->driverSuffix;
        if (proc.engine().getControls().count (driver) == 0)
            return false;

        const auto value = juce::roundToInt (engineRawValue (proc, driver));
        if (value < 0 || value > 31)
            return false;

        return (rule->deadWhen & (1u << value)) != 0;
    }

    // ---- one knob with a caption underneath ---------------------------------
    //  SettableTooltipClient is what provides setTooltip(); a bare Component has
    //  no tooltip support of its own.
    class KnobCell : public juce::Component,
                     public SyncCell,
                     public moddrag::ModDropTarget,
                     public juce::SettableTooltipClient
    {
    public:
        KnobCell (ErraSynthAudioProcessor& proc, const std::string& name,
                  ostheme::ThemeColour accent, ostheme::ThemeColour accentTip)
            : moddrag::ModDropTarget (proc, *this, name, accent),
              knob_ (proc, name, accent, accentTip)
        {
            addAndMakeVisible (knob_);

            // Right-clicking the dial is how a connection is read back, retuned
            // and taken off; the whole cell answers, not just the knob, because
            // the padding around a dial is exactly where a hand lands when it is
            // aiming at the knob.
            knob_.addMouseListener (this, false);
            setChangeHandler ([this] { syncFromEngine(); repaint(); });

            // Double-clicking any part of the control - the dial, the readout
            // box, the padding - asks for the typed-value plate. The cell owns
            // that decision because the plate needs a cell to hang off, and
            // because a readout bar has no dial to click at all.
            knob_.setEntryRequestHandler ([this] { requestValueEntry(); });
            setValueEntryRequests ([this] { requestValueEntry(); },
                                   [this] { knob_.resetToDefault(); });

            // A dial knows where it is sitting, so a source dropped on it takes
            // the travel that is left rather than a fixed amount. See
            // moddrag::defaultAmount. The base position, not the live one: the
            // readout a modulator is swinging is no place to measure from.
            setAnchor ([this] { return basePosition(); });

            // The collar, i.e. the band a connection is drawn in, is also where
            // it is retuned. The knob asks the geometry question and this
            // answers the rest - see ControlKnob::setCollarHandlers for why the
            // split falls there.
            knob_.setCollarHandlers ([this] (float a) { return collarProbe (a); },
                                     [this] (int i) { setCollarHover (i); },
                                     [this] (int i, double v, bool commit) { setCollarAmount (i, v, commit); });

            caption_.setText (shortParamName (name), juce::dontSendNotification);
            caption_.setJustificationType (juce::Justification::centred);
            ostheme::skinColour (caption_, juce::Label::textColourId, osui::kBodyText);
            caption_.setFont (osui::labelFont (oscIndexFromParamName (name) >= 0 ? 11.0f : 10.0f));
            caption_.setMinimumHorizontalScale (0.5f);
            caption_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (caption_);

            if (const auto* d = detailsFor (name))
            {
                const juce::String title (d->display_name);
                auto note = paramNote (name);
                const juce::String local (d->local_description);
                if (note.isEmpty() && local.isNotEmpty() && ! title.endsWithIgnoreCase (local))
                    note = local;
                setTooltip (note.isEmpty() ? title : title + "\n" + note);
            }
        }

        void resized() override
        {
            auto r = getLocalBounds();

            //  Compact: a readout bar, not a dial. Same parameter, same drag,
            //  same modulation collar - only the drawing changes, and the label
            //  moves from under the dial into the bar's own left half. See
            //  setCompact for why the oscillator column wants a 24px cell.
            if (compact_)
            {
                caption_.setVisible (false);
                knob_.setBounds ({});       // nothing drawn, but still the value
                return;                     // holder and the mouse listener
            }

            caption_.setVisible (true);
            caption_.setBounds (r.removeFromBottom (osui::metrics::kKnobLabel));

            // The one place a dial is told not to fill its cell - see
            // setDialInset. Applied below the caption so it is the dial that
            // moves, not the caption: a caption that floats up into the dial is
            // a different bug from a dial that is too big.
            if (dialInset_ > 0 && r.getHeight() > 2 * dialInset_ + osui::metrics::kCompactCellH)
                r.reduce (0, dialInset_);

            knob_.setBounds (r);

            // How narrow this cell's caption turned out to be, on the trace -
            // the caption is the one thing here whose *fit* depends on the width
            // the layout handed over, which no reading of the source can settle.
            // See moddrag::traceFit.
            moddrag::traceFit (caption_, juce::String (destination()));
        }

        // ---- compact: the same parameter as a readout bar -------------------
        //  Serum puts an oscillator's pitch parameters on one line under the
        //  wavetable's name (OCT / SEM / FIN / CRS), and a 49px dial row cannot
        //  express that. Here the cell draws a bar - label left, value right -
        //  and the dial is never placed.
        //
        //  The parameter path is untouched: the same ControlKnob holds the
        //  value, answers the drag and the modulation collar, and the poll still
        //  writes it. Only geometry and drawing change, so a bar and a dial of
        //  one parameter cannot disagree.
        //
        //  The drag is this cell's own, because the dial that used to receive it
        //  is off screen: vertical, 140px for the whole range - the travel a
        //  dial's own drag uses.
        // ---- readout bar: the same parameter, drawn as a bar ----------------
        //  Serum puts an oscillator's pitch parameters on one line under the
        //  wavetable's name (OCT / SEM / FIN / CRS), and a 49px dial row cannot
        //  express that. Here the cell draws a bar - label left, value right -
        //  and the dial is never placed.
        //
        //  NOT called setCompact: ControlKnob already has a setCompact (a
        //  smaller dial for a smaller cell) which this cell forwards, and two
        //  overloads differing only by a defaulted string made every existing
        //  setCompact(true) call ambiguous (ParamPanel.h:113 was the first).
        //
        //  The parameter path is untouched: the same ControlKnob holds the value,
        //  answers the drag and the modulation collar, and the poll still writes
        //  it. Only geometry and drawing change.
        void setReadoutBar (bool on, juce::String label = {})
        {
            if (label.isNotEmpty())
                compactLabel_ = std::move (label);

            if (on != compact_)
            {
                compact_ = on;
                //  The cursor is the zone's on every move (zoneAt -> cursorFor):
                //  left-right across the bar and its band, up-down on the
                //  number. Nothing is parked here, so until the pointer moves
                //  the plain arrow stays, as before.
                setMouseCursor (juce::MouseCursor::NormalCursor);
                resized();

                //  The dial hides, not only stops painting. A visible child keeps
                //  its own hover bubble alive - that is where "PHS 272.6" came
                //  from while the bar under it already said 273 - and it would
                //  also keep swallowing clicks meant for the bar.
                knob_.setVisible (! on);
                knob_.setInterceptsMouseClicks (! on, false);
            }

            //  Whole numbers by default. Every parameter that gets a readout bar
            //  is counted in units the engine's display multiplier turns into a
            //  decimal for no reason - transpose prints 244.30, phase prints
            //  244.3 - and the bar has room for one number, not a comma. Set
            //  here rather than by the caller: a caller that forgot left the
            //  engine's own text on screen, which is exactly what happened.
            if (on)
                readoutDecimals_ = 0;

            repaint();
        }

        bool isReadoutBar() const { return compact_; }
        bool isOscReadout() const { return compact_ && oscIndexFromParamName (knob_.paramName()) >= 0; }

        //  The chip's second line: the name above the number instead of beside
        //  it. Independent of the bar itself, because the pair is a width
        //  question - the side-by-side layout needs about 96px of cell and the
        //  FX pilot's chip row gives its cells 57 on a 75% page.
        void setStackedReadout (bool on)
        {
            if (on == stacked_)
                return;
            stacked_ = on;
            repaint();
        }

        //  How many decimals the value prints with in bar mode; -1 keeps the
        //  engine's own text. 0 rounds to a whole number (phase prints 180 for
        //  0.5, not 180.0) without touching the parameter's range - which it
        //  must not, because phase is 0..1 and an interval of 1 would leave
        //  only 0 and 1.
        //  Unit shown after the value at 7pt ("°", "%", "st", "ct"). Empty by
        //  default: a parameter without one should not get a stray glyph.
        void setUnit (juce::String unit)
        {
            if (unit == unit_)
                return;
            unit_ = std::move (unit);
            repaint();
        }

        void setReadoutDecimals (int decimals)
        {
            if (decimals == readoutDecimals_)
                return;
            readoutDecimals_ = decimals;
            repaint();
        }

        //  The value as this cell prints it - the readout bar and the hover
        //  bubble both go through here, so the two cannot disagree. The engine
        //  prints transpose as 36.00 and phase as 180.0 (its display multiplier
        //  carries two and one decimals); semitones and degrees are whole
        //  numbers, so those decimals are noise.
        juce::String formattedReadout()
        {
            // One conversion and one rounding step. Parsing the fitted slider
            // string rounded 25.49% to 25.5 and then to 26.
            if (isOscReadout())
                if (const auto* details = detailsFor (knob_.paramName()))
                {
                    const double shown = toDisplayed (knob_.getValue(), *details);
                    return std::isfinite (shown) ? juce::String ((int) std::round (shown)) : juce::String ("-");
                }

            //  Budgeted against the bar, not against the (hidden, zero-width)
            //  dial: readoutText() asks the slider for its width.
            auto value = knob_.readoutTextFor (juce::jmax (12, getWidth() * 7 / 12));
            if (readoutDecimals_ < 0)
                return value;

            const auto numeric = value.retainCharacters ("0123456789.-");
            if (numeric.isEmpty())
                return value;

            const double number = numeric.getDoubleValue();

            //  Whole numbers go through roundToInt and String(int). The
            //  String(double, 0) form looked right and printed 188.4 anyway, so
            //  the integer path is used instead of trusting the formatter.
            if (readoutDecimals_ <= 0)
                return juce::String (juce::roundToInt (number));

            return juce::String (number, readoutDecimals_);
        }

        //  Whole numbers only. OCT and SEM are counted in semitones and cents;
        //  a dial that lands on 30.17 semitones is not a finer setting, it is a
        //  number nobody asked for and no readout can print. Setting the
        //  interval is the whole fix: the slider quantises every value it takes,
        //  clicks and drags alike, and keeps its range.
        void setIntegerStep (bool on)
        {
            if (! on)
                return;
            knob_.setRange (knob_.getMinimum(), knob_.getMaximum(), 1.0);
            knob_.setValue (std::round (knob_.getValue()), juce::dontSendNotification);
            repaint();
        }

        // How much height the dial *leaves* the cell, per side. Zero everywhere
        // except the FX detail band, and it is there for a reason that only
        // applies there.
        //
        //  A row of that band is 60px: 11 for the caption and 49 for the knob,
        //  because the readout box under the dial moved into the floating bubble
        //  (see setFloatingReadout) and the dial took the 12px the box held. A
        //  dial that fills its box entirely puts the value arc on the box's own
        //  edge - and the box's edge, on that band, is the panel's top border.
        //  Measured on the installed build: the top row's arcs sat on the
        //  border, 49px across a 60px row. Four pixels back per side is the
        //  difference between "the knob grew" and "the knob is bursting out of
        //  the frame", and it still leaves the band's dials larger than the 37
        //  they were before the readout moved.
        //
        //  Refused on a cell that cannot pay for it: the train's cells are 34px,
        //  where the same bite would take the dial under
        //  moddrag::kCollarMinDialSize and cost the modulation collar - which is
        //  the whole reason the guard is a size test rather than a flag.
        void setDialInset (int px)
        {
            if (px == dialInset_)
                return;

            dialInset_ = juce::jmax (0, px);
            resized();
        }

        // The dock's dim tier: the caption stays, because it is how you know
        // which parameter the small dial is, and the readout goes, because that
        // is what buys the height. See ControlKnob::setCompact.
        void setCompact (bool on)
        {
            knob_.setCompact (on);
        }

        //  The caption, said differently. Used by the FX detail band to drop a
        //  group's own word from every caption once the group has a header of
        //  its own: five cells reading "LOW ..." under a header that already
        //  says LOW is the same word six times in a 234px block, and it is the
        //  reason those captions were drawn at ~7px instead of 10.
        void setCaptionText (const juce::String& text)
        {
            if (text.isEmpty() || caption_.getText() == text)
                return;
            caption_.setText (text, juce::dontSendNotification);
            moddrag::traceFit (caption_, juce::String (destination()));
        }

        // Hides just the caption, keeping the dial and its readout. Used when
        // two cells are bracketed under one wider caption - the words "TRANS"
        // and "TUNE" would otherwise sit on top of the "PITCH" that replaced
        // them, which is worse than either label alone.
        void setCaptionHidden (bool on)
        {
            caption_.setVisible (! on);
            if (! on)
                bracketCaption_ = juce::String();
        }

        // Hides the caption and gives the readout the wider name that replaced
        // it, in one call, because they are one fact: the column brackets this
        // cell under a caption of its own, and from then on that caption is the
        // cell's name. Leaving them to two calls is how a cell ends up hidden
        // with no name, which reads as "TRANS" - a word that is now nowhere on
        // the panel.
        void setBracketedCaption (const juce::String& name)
        {
            setCaptionHidden (name.isNotEmpty());
            bracketCaption_ = name;
        }

        // The vital trick for the oscillator's distortion dial: the caption
        // names the live distortion type instead of the parameter - "FM 2" for
        // FM from oscillator 2 - because thirteen behaviours behind one "DIST"
        // caption is information the eye never gets. The full name, target
        // included, rides the tooltip. Pass -1 for a cell outside an
        // oscillator, where the FM/RM targets have no meaning.
        void setCaptionFollowsEnum (const std::string& enumParam, int oscIndex = -1)
        {
            enumParam_ = enumParam;
            oscIndex_ = oscIndex;
            syncEnumCaption();
        }

        // ---- the floating readout ----------------------------------------------
        //  A train cell is 34px: a 23px dial with its caption under it, and
        //  nothing between them. The number that used to sit there has not gone
        //  away - it comes back as a bubble under the caption while the control
        //  is hovered or held.
        //
        //  Hover as well as drag. A readout that only appears mid-drag cannot
        //  answer "what is this set to" on a control you are not changing, and
        //  with the standing box gone that question is the whole point.
        //
        //  The bubble is not a child of this cell. It is a child of the editor's
        //  body_, found by walking up (see findValueBubble): a cell is 34px tall
        //  and the bubble is 30, so a child could only draw it by covering the
        //  dial it describes. Hung off body_ it also inherits the UI-scale
        //  transform and the skin-tree walk for free, which is what makes it
        //  scale with the dials and follow a .erratheme.
        void setFloatingReadout (bool on)
        {
            if (on == floatingReadout_)
                return;

            floatingReadout_ = on;
            knob_.setReadoutHidden (on);
            updateReadoutBubble();
        }

        void syncFromEngine()
        {
            // Only the connections themselves are cached. Where each band
            // starts is worked out at paint time, from where the dial is at that
            // instant - a band that waited for this 20Hz tick would visibly trail
            // the knob through a drag, and the whole point of the band is that it
            // says what the modulation is doing to the value you can see.
            std::vector<Pending> pending;
            const auto links = processor().modulationLinks();
            for (const auto& link : links)
            {
                if (link.destination != destination())
                    continue;
                pending.push_back ({ link.slot, link.source,
                                     moddrag::colourForSource (link.source), link.amount,
                                     link.bipolar, link.bypassed });
            }

            // With no live route the host value is authoritative. In particular,
            // the phase output can still be slewing after automation has stopped.
            const bool baseOnly = isOscReadout() && ((pressed_ && amountSlot_ < 0) || knob_.isEditing()
                || std::none_of (pending.begin(), pending.end(), [] (const Pending& link) {
                    return ! link.bypassed && link.amount != 0.0f;
                }));
            const auto before = knob_.getValue();
            const auto base = knob_.baseValue();
            knob_.syncFromEngine (baseOnly);
            if (compact_ && (before != knob_.getValue() || base != knob_.baseValue()))
                repaint();
            syncEnumCaption();

            if (pending != pending_)
            {
                pending_ = std::move (pending);
                repaint();

                //  The band's drag comes and goes with this list, so the cursor
                //  that announces it does too - otherwise the arrow stayed away
                //  until the pointer happened to move again.
                refreshCursor();

                // Once, when the set of connections here actually changes - not
                // on every tick. A cell that is modulated is a small minority of
                // the screen, but "small minority of five hundred cells, twenty
                // times a second" is still a log nobody can read.
                publishCollar();
            }

            //  A macro sitting on this knob is read here, not pushed here: no
            //  parameter changes when it turns, so nothing tells this cell its
            //  band has moved. Folded into one number because most cells have no
            //  fixed source at all and this runs on every cell twenty times a
            //  second - the sum is only read when it differs from last time.
            float fixed = 0.0f;
            for (const auto& p : pending_)
                fixed = fixed * 37.0f + moddrag::staticSourceLevel (processor(), p.source);

            if (std::abs (fixed - lastFixedSource_) > 1.0e-4f)
            {
                lastFixedSource_ = fixed;
                repaint();
            }

            // The one cell whose number is on screen re-reads it, so a modulated
            // control's bubble follows the modulator the way its readout used
            // to. Guarded by the flag rather than by asking the bubble: this runs
            // twenty times a second on every cell in the editor, and the answer
            // is "no" for all but one of them.
            if (readoutUp_)
                updateReadoutBubble();
        }

        void paint (juce::Graphics& g) override
        {
            if (! compact_)
            {
                if (readoutUp_ && caption_.isVisible())
                {
                    g.setColour (knob_.accent().withAlpha (0.14f));
                    g.fillRoundedRectangle (caption_.getBounds().toFloat().reduced (1.0f, 0.0f), 3.0f);
                }
                return;
            }

            auto r = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (knob_.accent().withAlpha (isMouseOver() ? 0.60f : 0.34f));
            g.drawRoundedRectangle (r, 3.0f, 1.0f);

            //  The first live connection, if any. Read here because the tick's
            //  shape depends on it, and the band below needs the same number.
            //
            //  The band is taken from the same function the dial's collar is
            //  built from, because it is the same question: where can this
            //  source put the value. Asked separately, the two drifted - this
            //  bar multiplied every amount by 0.5, on the reasoning that "half
            //  is what this engine's modulation tops out at". Half is what a
            //  *bipolar* connection tops out at, and bipolar is off unless the
            //  user turns it on, so an ordinary connection was drawn at half its
            //  real reach while the collar beside it showed the whole of it.
            moddrag::ModRing band;
            bool modulated = false;
            juce::Colour bandColour = knob_.accent();

            for (const auto& p : pending_)
            {
                //  A connection pushing nothing cannot say how far the band
                //  goes, and taking it would spend the bar's one colour on a
                //  line that draws nothing.
                if (p.bypassed || std::abs (p.amount) <= 0.005)
                    continue;

                band = moddrag::makeModRing (p.colour, basePosition(), p.amount,
                                             p.bipolar, p.bypassed,
                                             moddrag::staticSourceLevel (processor(), p.source));
                bandColour = p.colour;
                modulated = true;
                break;
            }

            if (isOscReadout())
            {
                // Keep the same baseline when a route is added, muted or removed.
                auto line = getLocalBounds().reduced (4, 0);
                const auto label = osui::labelFont (9.0f);
                const auto number = osui::valueFont (10.0f);
                const int labelWidth = (int) std::ceil (label.getStringWidthFloat (compactLabel_)) + 1;
                g.setColour (osui::kBodyText);
                g.setFont (label);
                g.drawText (compactLabel_, line.removeFromLeft (labelWidth), juce::Justification::centredLeft, false);
                line.removeFromLeft (2);
                g.setColour (osui::kHeadingText);
                osui::drawTabular (g, formattedReadout() + unit_, line, number, juce::Justification::centredRight);
                if (modulated)
                {
                    const float y = (float) getHeight() - 3.0f;
                    const float span = (float) getWidth() - 8.0f;
                    const float left = 4.0f + span * juce::jmin (band.from, band.to);
                    g.setColour (bandColour);
                    g.fillRoundedRectangle (left, y, juce::jmax (1.0f, span * std::abs (band.to - band.from)),
                                            2.0f, 1.0f);
                    g.setColour (osui::kHeadingText);
                    g.fillRect (3.25f + span * (float) basePosition(), y - 0.5f, 1.5f, 2.75f);
                }
                return;
            }

            //  The value's mark, and only when there is a connection to be
            //  measured: a short stub at the foot, never a full-height line.
            //  On an unmodulated bar it is drawn not at all - the number is the
            //  reading, and a tick next to it is decoration.
            if (modulated)
            {
                const auto box = getLocalBounds().toFloat();
                const float lineX = box.getX() + 7.0f
                                  + (box.getWidth() - 14.0f) * (float) basePosition();

                g.setColour (knob_.accent().withAlpha (0.80f));
                g.fillRect (lineX - 1.0f, box.getBottom() - 9.0f, 2.0f, 6.0f);
            }

            auto inner = getLocalBounds().reduced (5, 0);

            //  The stacked form: the name above the number, both centred. It
            //  exists because a chip in a twelve-parameter row is 57px wide on a
            //  75% page and the five-twelfths the bar gives its label came out at
            //  19 - "LOW CUTOFF" was drawn as "L...". Two lines fit where the
            //  side-by-side pair cannot, and the number gets the full width to
            //  itself, which is the half that has to stay legible.
            if (stacked_)
            {
                auto box = getLocalBounds().reduced (4, 2);
                auto nameRow = box.removeFromTop (10);

                //  Full alpha on purpose. On this ground a mid grey at 0.80
                //  tops out near 3:1 whatever the token is - 0.80 of the
                //  darkest ink still composites to ~4.0 against #d9dfea - so
                //  the rank has to come from the slot (bodyText < headingText)
                //  rather than from transparency. See the note in
                //  NeuLight.erratheme.
                g.setColour (osui::kBodyText);
                g.setFont (osui::labelFont (7.0f));
                g.drawText (compactLabel_.isNotEmpty() ? compactLabel_ : caption_.getText(),
                            nameRow, juce::Justification::centred, false);

                g.setColour (osui::kHeadingText);
                g.setFont (osui::valueFont (9.5f));
                //  Centred and live: a chip being dragged redraws this every few
                //  pixels, so proportional figures read as the number wobbling.
                osui::drawTabular (g, formattedReadout(), box.withTrimmedBottom (4),
                                   osui::valueFont (9.5f), juce::Justification::centred);

                //  Where the value sits, as a bar along the chip's foot. A dial
                //  answers "how far" with its angle and a chip would answer only
                //  with a number - scanning twelve of them for "which one is
                //  nearly open" needs the position back. It is drawn on the same
                //  axis the modulation band uses, so a connection lands on it
                //  rather than beside it.
                const auto track = juce::Rectangle<float> (
                    5.0f, (float) getHeight() - 5.0f,
                    (float) getWidth() - 10.0f, 3.0f);
                g.setColour (osui::kArcUnselect);
                g.fillRoundedRectangle (track, 1.5f);
                g.setColour (knob_.accent().withAlpha (0.55f));
                g.fillRoundedRectangle (track.withWidth (track.getWidth() * (float) basePosition()),
                                        1.5f);
            }
            else
            {
                //  Five twelfths for the label, seven for the number. Measured,
                //  not guessed, with the faces the interface draws with and at
                //  the sizes the scale now gives these two halves (7pt and 9pt -
                //  kFontMicro and kFontTiny): "FREQ" is 16.1px, "-1.00" is
                //  19.3px, and `inner` is 50px - so 5/12 (20.8) and 7/12 (29.2)
                //  hold both. At 4/12 the label had 16.7px and "FREQ" was
                //  squeezed by minimumHorizontalScale.
                //
                //  Between the size fold and kFontMicro both halves ran at 9pt,
                //  which is where this arithmetic was wrong: the label measured
                //  20.6px against its 20.8, and the widest unit ("ms", 10.9px)
                //  took the number's share down to 18.3 - so "-1.00" with "ms"
                //  needed 31.2 in a 29.2 box. The split below was right all
                //  along; the scale could not express it.
                auto labelPart = inner.removeFromLeft (inner.getWidth() * 5 / 12);

                g.setColour (osui::kBodyText);
                g.setFont (osui::labelFont (7.0f));
                g.drawText (compactLabel_.isNotEmpty() ? compactLabel_ : caption_.getText(),
                            labelPart, juce::Justification::centredLeft, false);

                const auto value = formattedReadout();

                //  The unit rides at a smaller size and in body ink, so it reads as
                //  a suffix rather than part of the number. That sentence was not
                //  true between the fold and kFontMicro: both came out at 9pt, and
                //  a suffix the size of the number it follows is not a suffix.
                const int unitW = unit_.isNotEmpty()
                                ? (int) std::ceil (osui::labelFont (7.0f).getStringWidthFloat (unit_)) + 1
                                : 0;
                auto valuePart = inner;
                auto unitPart  = valuePart.removeFromRight (unitW);

                g.setColour (osui::kHeadingText);
                const auto numberFont = osui::labelFont (8.0f);
                g.setFont (numberFont);
                //  Right-aligned, so the jitter is at the left edge rather than
                //  in the middle - but twelve chips in a grid are read down the
                //  column, and a column of numbers that start at twelve different
                //  x positions is not a column. (PresetBrowserPage's date column
                //  made the same argument for the same reason.)
                osui::drawTabular (g, value, valuePart, numberFont,
                                   juce::Justification::centredRight);

                if (unitW > 0)
                {
                    g.setColour (osui::kBodyText);
                    g.setFont (osui::labelFont (7.0f));
                    g.drawText (unit_, unitPart, juce::Justification::centredRight, false);
                }
            }   // ! stacked_

            //  The modulation band is an interval on the bar's own axis: it runs
            //  from the lowest place the connection can put the value to the
            //  highest, and the tick at the base value is the reading.
            //
            //  Usually one-sided: a unipolar source only ever pushes up from
            //  where the knob is set. A bipolar connection really is two-sided -
            //  the engine maps its 0..1 source onto -0.5..+0.5 - and drawing only
            //  its upper arm would claim a reach half of what the sound has. So
            //  the band follows the connection's polarity instead of a house
            //  rule, which is also what keeps it agreeing with the collar on the
            //  dial form of the same parameter.
            if (modulated)
            {
                const auto box = getLocalBounds();
                const float ax = 5.0f;
                const float usable = (float) box.getWidth() - 2.0f * ax;
                //  Sits inside the rounded corner: 4px tall, bottom edge 1.5px
                //  above the cell's own edge so the fill does not spill.
                const float by = (float) box.getBottom() - 4.5f;

                const float base = (float) basePosition();
                //  Both ends come from makeModRing, already clamped to the
                //  travel: computing them here is what let this bar and the
                //  collar disagree in the first place.
                const float lo = juce::jmin (band.from, band.to);
                const float hi = juce::jmax (band.from, band.to);

                //  4px and solid. At 2.5px and 85% it was 1.9px on a 75% page
                //  and disappeared into the light track - the one thing on this
                //  bar that says "something is driving it" was the faintest
                //  mark on it.
                g.setColour (bandColour);
                g.fillRect (ax + usable * lo, by - 1.5f,
                            juce::jmax (2.0f, usable * (hi - lo)), 4.0f);

                //  The value end of the band, drawn harder than the far end so
                //  the direction reads at a glance.
                g.setColour (osui::kHeadingText.withAlpha (0.70f));
                g.fillRect (ax + usable * base - 1.0f, by - 2.0f, 2.0f, 6.5f);
            }
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            // The anchor is the *base* position, not where the dial is this
            // instant: once the live readout landed (see ControlKnob) the dial
            // itself moves with the modulator, and a band drawn from the moving
            // value would chase it around the collar.
            const double anchor = basePosition();

            // How far each band reaches is not always the same question. A
            // sweeping source is asked "where could you take this", and the
            // answer is an interval; a macro is asked "where are you taking it
            // right now", because it is never anywhere else. Both answers come
            // out of makeModRing - see the drive argument there.
            std::vector<moddrag::ModRing> rings;
            rings.reserve (pending_.size() + 1);

            for (int i = 0; i < (int) pending_.size(); ++i)
            {
                const auto& p = pending_[(size_t) i];
                auto ring = moddrag::makeModRing (p.colour, anchor, p.amount,
                                                  p.bipolar, p.bypassed,
                                                  moddrag::staticSourceLevel (processor(), p.source));
                ring.hot = (i == collarHover_);      // the band a press would take
                rings.push_back (ring);
            }

            // What a source still in the air would land as. There is no
            // connection to read yet, so the only place this can come from is the
            // drag itself - see ModDropTarget::incomingAmount.
            if (hasIncoming())
            {
                auto preview = moddrag::makeModRing (moddrag::colourForSource (incomingSource()),
                                                     anchor, incomingAmount(), false, false);
                preview.preview = true;
                rings.push_back (preview);
            }

            if (! rings.empty())
            {
                // The rectangle drawRotarySlider() was actually given, not the
                // dial component's own bounds. A slider reserves room for its
                // readout before painting, so the two differ by the height of
                // the text box - and computing the collar from the larger
                // rectangle put the bands at a radius intended for a dial that
                // was never drawn, which lands them outside the body. Same call
                // the slider makes, so the two can only agree.
                const auto dial = knob_.getLookAndFeel().getSliderLayout (knob_).sliderBounds
                                + knob_.getPosition();

                const auto sweep = knob_.getRotaryParameters();
                moddrag::paintModulationRing (g, dial,
                                              sweep.startAngleRadians, sweep.endAngleRadians,
                                              rings);
            }

            moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
        }

        // Component is already a MouseListener, so registering the cell on its
        // own dial (above) routes the dial's clicks straight here. The dial keeps
        // its own events - a left drag still turns it - and a menu takes the
        // mouse before any drag could reach the slider.
        void mouseDown (const juce::MouseEvent& e) override
        {
            // Left only, and set before the menu check: a right press is the
            // modulation menu and never drags the dial, so holding one down must
            // not put the reading up.
            if (e.mods.isLeftButtonDown())
            {
                //  A readout bar has no dial, so the vertical drag is this
                //  cell's own: remember where it started and what the value was.
                if (compact_)
                {
                    dragY_ = e.getPosition().y;
                    // The bar receives mouse events instead of the hidden knob.
                    // Never fold a live modulation offset into the base value.
                    if (isOscReadout() && zoneAt (e.getPosition()) != Zone::amount)
                    {
                        knob_.syncFromEngine (true);
                        repaint();
                    }

                    //  Only the first click of a burst records the value. The
                    //  second press of a double-click arrives here too, a pixel
                    //  or two away from the first, and a bar is short enough
                    //  that those pixels are several percent of the range - so
                    //  re-reading it here would record the drift instead of the
                    //  number the user was pointing at, and the plate would open
                    //  on the drift. mouseDoubleClick puts this back.
                    if (e.getNumberOfClicks() <= 1)
                        dragV_ = knob_.getValue();

                    //  The band along the bottom is the modulation's, not the
                    //  value's: a press there retunes the connection. This is the
                    //  bar's answer to the dial's collar - same job, the only
                    //  strip of the cell that is not already the reading.
                    amountSlot_ = -1;
                    zone_ = 0;

                    //  Two zones that answer different questions. The foot of
                    //  the bar belongs to the connection (drag across = amount);
                    //  the number's 30px belongs to the value (drag up/down);
                    //  everything else stays on the old across-the-bar value
                    //  drag. Which one this press got is zoneAt's answer, so the
                    //  hover cursor and the drag cannot disagree.
                    const auto zone = zoneAt (e.getPosition());
                    amountSlot_ = -1;
                    zone_ = 0;

                    if (zone == Zone::amount)
                    {
                        amountSlot_ = pending_.front().slot;
                        amountStart_ = pending_.front().amount;
                        amountNow_ = amountStart_;
                        zone_ = 2;
                    }
                    else if (zone == Zone::valueVertical)
                    {
                        zone_ = 1;
                    }
                }

                pressed_ = true;

                // The hold is claimed here, before the first move, so a drag that
                // wanders onto the cell below cannot be answered by that cell -
                // see ValueBubble::beginHold.
                if (floatingReadout_)
                    if (auto* bubble = findValueBubble (*this))
                        bubble->beginHold (caption_);

                updateReadoutBubble();
            }

            if (e.mods.isPopupMenu())
                showMenu (this);
        }

        //  Which part of the bar a point belongs to. One answer, asked by both
        //  the press and the hover: the two used to work it out separately, and a
        //  cell whose cursor promises a different drag from the one the press
        //  starts is worse than a cell with no cursor at all.
        enum class Zone { valueAcross, valueVertical, amount };

        Zone zoneAt (juce::Point<int> p) const
        {
            //  The foot of the bar belongs to the connection only when there is a
            //  connection: with nothing driving this parameter there is no amount
            //  to drag and the strip is all value.
            if (! pending_.empty() && p.y >= getHeight() - 9)
                return Zone::amount;

            //  The number's own 30px: up and down. Everything left of it is the
            //  old across-the-bar drag.
            return p.x >= getWidth() - 30 ? Zone::valueVertical : Zone::valueAcross;
        }

        //  Every zone wears the axis of the drag it actually starts: left-right
        //  across the bar (the value) and across its modulation band (the
        //  amount), up-down on the number. The band and the value share the
        //  horizontal arrow on purpose - for one release the arrow was kept for
        //  the band alone and the rest of the bar wore the plain arrow while a
        //  sideways drag there still changed the value, which is the same
        //  promise-versus-gesture mismatch UX-001 fixed on the two long bars.
        //  What separates the band from the value is the band being drawn and
        //  lit, not the arrow over it.
        static juce::MouseCursor cursorFor (Zone zone)
        {
            switch (zone)
            {
                case Zone::valueVertical: return juce::MouseCursor::UpDownResizeCursor;
                case Zone::amount:
                case Zone::valueAcross:   return juce::MouseCursor::LeftRightResizeCursor;
            }
            return juce::MouseCursor::LeftRightResizeCursor;
        }

        void refreshCursor()
        {
            if (compact_ && isMouseOver())
                setMouseCursor (cursorFor (zoneAt (getMouseXYRelative())));
        }

        // The bubble's whole trigger, from five places, because none of them is
        // enough on its own:
        //
        //   the cell gets enter/exit/move itself while the pointer is over its
        //   caption, and the dial's own events arrive through the listener
        //   registered in the constructor - so one set of handlers already
        //   covers both halves of a cell;
        //   a drag sends its moves to the dial wherever the pointer goes, and it
        //   can leave the cell entirely, so `pressed_` is carried here rather
        //   than asked of isMouseOver - which is false exactly when the number
        //   matters most.
        //  The hover is a change of paint, not only of state: paint() draws the
        //  border at accent 0.60 while the pointer is over the cell and 0.34
        //  while it is not, and nothing used to repaint on the way in or out -
        //  so the highlight only ever appeared when something else happened to
        //  redraw the cell (a modulator moving, the poll seeing a new value, a
        //  neighbour's frame). On a still parameter it was invisible, which read
        //  as "this cell does not light up" rather than "this cell is late".
        //  One line each, on the only two events that can change the answer.
        void mouseEnter (const juce::MouseEvent& e) override
        {
            updateReadoutBubble();
            if (compact_)
                repaint();
            juce::Component::mouseEnter (e);
        }
        void mouseMove (const juce::MouseEvent& e) override
        {
            //  The cursor answers "what will a drag here do", and it is the same
            //  answer the press gets - see zoneAt.
            if (compact_)
                setMouseCursor (cursorFor (zoneAt (e.getPosition())));

            updateReadoutBubble();
            juce::Component::mouseMove (e);
        }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            //  The readout bar's own drag: vertical, 140px for the whole range -
            //  the travel a dial's own drag uses, so the two feel alike.
            if (amountSlot_ >= 0 && e.mods.isLeftButtonDown())
            {
                //  One full unit of amount per 100px, the same sensitivity the
                //  dial's collar uses, so the hand does not learn two speeds.
                amountNow_ = juce::jlimit (-1.0, 1.0,
                                           amountStart_ + e.getDistanceFromDragStartX() / 100.0);
                setAmount (amountSlot_, amountNow_, false);
                repaint();
                return;
            }

            if (compact_ && e.mods.isLeftButtonDown())
            {
                const double span = knob_.getMaximum() - knob_.getMinimum();
                if (span > 0.0)
                {
                    //  Over the number: up and down. Anywhere else: across.
                    //
                    //  60px, not the dial's 140: this cell sits near the bottom
                    //  of the page, so a 140px vertical drag runs into the window
                    //  edge about a tenth of the way and the value can never
                    //  reach its own minimum - which is exactly the "-100 stops
                    //  at -10" report. The cell's 18px height would be the other
                    //  extreme (one pixel = a third of the range).
                    const bool vertical = zone_ == 1;
                    const float travel = vertical
                                       ? 60.0f
                                       : juce::jmax (1.0f, (float) getWidth() - 14.0f);
                    const float delta  = vertical
                                       ? -(float) e.getDistanceFromDragStartY()
                                       :  (float) e.getDistanceFromDragStartX();

                    knob_.setValue (juce::jlimit (knob_.getMinimum(), knob_.getMaximum(),
                                                  dragV_ + delta / travel * span),
                                    juce::sendNotificationSync);

                    //  The bar has no dial to repaint itself, and syncFromEngine
                    //  only fires when the value it reads *changes* - after this
                    //  write the engine already holds it, so without this line
                    //  the number stayed on the previous frame for the whole drag.
                    repaint();
                }
            }

            updateReadoutBubble();
            juce::Component::mouseDrag (e);
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            traceEntry ("cell-dbl", compact_ ? 1 : 0, e.eventComponent == &knob_ ? 1 : 0);

            //  The dial answered this already and asked for the plate on the way;
            //  this cell is its mouse listener and would otherwise ask twice.
            if (e.eventComponent == &knob_)
                return;

            //  A bar drifts under the two presses of a double-click exactly as a
            //  dial does, and its travel is short enough for a pixel to be worth
            //  several percent of the range. Put back the value recorded by the
            //  first press, so the plate opens on the number the user aimed at.
            //  Resetting or committing from the plate is what changes it.
            if (compact_ && dragV_ != knob_.getValue())
            {
                knob_.setValue (dragV_, juce::sendNotificationSync);
                repaint();
            }

            //  Everything else the cell shows - a readout bar, the caption, the
            //  padding - is the same request. One gesture, dials and bars alike.
            requestValueEntry();
        }

        //  The typed-value plate, asked for from a dial, a readout bar, or the
        //  modulation menu's "Set value...". One path, so the three cannot
        //  disagree about which value the field starts from.
        void requestValueEntry()
        {
            auto* entry = findValueEntry (*this);
            traceEntry ("req", (long long) (entry != nullptr), 0);
            if (entry == nullptr)
                return;

            //  The hover reading sits exactly where the plate would open.
            if (auto* bubble = findValueBubble (*this))
                bubble->hideFor (caption_);

            ValueEntry::Spec spec;
            if (isOscReadout()) knob_.syncFromEngine (true);
            spec.name     = knob_.entryName();
            spec.units    = knob_.entryUnits();
            spec.text     = knob_.entryText();
            spec.range    = knob_.entryRange();
            spec.fallback = knob_.entryDefault();
            spec.accent   = knob_.entryAccent();

            auto* knob = &knob_;
            knob->setEditing (true);

            //  A step keeps the plate open (the next arrow key is the usual next
            //  thing); closing is what clears the flag, and resetting or
            //  committing closes the plate.
            entry->openFor (*this, spec,
                            [this, knob] (const juce::String& text)
                            {
                                knob->commitEntryText (text);
                                knob->setEditing (false);
                                //  A readout bar draws its own number and has no
                                //  dial to repaint itself; syncFromEngine only
                                //  repaints when the value it *reads* changes,
                                //  and this write has already put the value in
                                //  the knob - same defect the drag and the wheel
                                //  document above.
                                repaint();
                            },
                            [knob] (double shown, int notches)
                            {
                                return knob->stepEntry (shown, notches);
                            },
                            [this, knob]
                            {
                                knob->resetToDefault();
                                knob->setEditing (false);
                                repaint();
                            },
                            [knob] { knob->setEditing (false); });
        }

        void mouseExit (const juce::MouseEvent& e) override
        {
            updateReadoutBubble();
            if (compact_)
                repaint();      // the other half of mouseEnter's border change
            juce::Component::mouseExit (e);
        }

        //  The whole cell claims the wheel, not only the dial.
        //
        //  A compact cell is a readout bar with its dial parked at a zero
        //  rectangle (see resized), so a wheel over one used to fall through to
        //  Component::mouseWheelMove - which hands the event to the parent
        //  (juce_Component.cpp:2513) - and the page's Viewport scrolled, while a
        //  dial in the cell beside it was turning. Two cells, one gesture, two
        //  different answers.
        //
        //  Not calling the base class is the whole of the blocking: that is what
        //  stops the event reaching the Viewport.
        void mouseWheelMove (const juce::MouseEvent& e,
                             const juce::MouseWheelDetails& wheel) override
        {
            // This cell is also a listener on the dial (see the constructor), so
            // a wheel *over the dial* arrives here a second time, after the dial
            // has already moved its own value. Only the cell's own area needs
            // forwarding.
            if (e.eventComponent == &knob_)
                return;

            if (isOscReadout()) knob_.syncFromEngine (true);
            knob_.applyWheel (wheel, e.mods);

            updateReadoutBubble();

            //  The bar draws its own number and the dial's write went straight
            //  into the engine, so the next poll sees no change to repaint from -
            //  the same defect mouseDoubleClick documents above.
            if (compact_)
                repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            //  The band's drag settles here, on the way out, the same way the
            //  dial's collar does - see ModDropTarget::setAmount.
            if (amountSlot_ >= 0)
            {
                setAmount (amountSlot_, amountNow_, true);
                amountSlot_ = -1;
            }

            if (pressed_)
            {
                pressed_ = false;

                // Released before the update, so the cell can decide from what
                // is under the pointer again rather than from the hold.
                if (floatingReadout_)
                    if (auto* bubble = findValueBubble (*this))
                        bubble->endHold();
            }

            updateReadoutBubble();
            juce::Component::mouseUp (e);
        }

        ControlKnob& knob() { return knob_; }

    private:
        void setReadoutVisible (bool visible)
        {
            if (readoutUp_ == visible)
                return;
            readoutUp_ = visible;
            repaint (caption_.getBounds());
        }

        // Puts the reading up, or takes it down, from the state the hand is in
        // rather than from which event arrived. Asked as a question rather than
        // tracked as a flag because the events overlap: moving from a dial to
        // its own caption is an exit from the dial and an enter on the cell,
        // both inside one dispatch, and a handler per event would hide and show
        // the same bubble twice on the way past.
        void updateReadoutBubble()
        {
            //  A readout bar already prints its number, and the bubble that
            //  repeats it hangs directly over the modulation band - the only
            //  thing on that stripe worth reading. No bubble in bar mode.
            if (! floatingReadout_ || compact_)
            {
                if (auto* bubble = findValueBubble (*this))
                    bubble->hideFor (caption_);
                setReadoutVisible (false);
                return;
            }

            auto* bubble = findValueBubble (*this);
            if (bubble == nullptr)
                return;

            // Held down, or under the pointer - including under the caption, and
            // including the dial, which is a child of this cell.
            const bool want = pressed_ || isMouseOver (true);

            if (want)
            {
                // Called on every event while it is up and not only on the way
                // in, because the number is the thing that changes: a drag says
                // a new value every few pixels, and a modulated control says one
                // every tick (see syncFromEngine).
                //  The name the bar shows, not the engine's own: a readout bar
                //  calls this parameter OCT, and a bubble saying TRANS under it
                //  is the same contradiction the PITCH bracket used to cause.
                const auto bubbleName = compactLabel_.isNotEmpty() ? compactLabel_
                                                                   : readoutName();
                const auto* link = collarHover_ >= 0 && collarHover_ < (int) pending_.size()
                                 ? &pending_[(size_t) collarHover_] : nullptr;
                const bool taken = bubble->showFor (caption_,
                    link ? moddrag::sourceLabel (link->source) : bubbleName,
                    link ? moddrag::depthText (link->amount) : formattedReadout(), knob_.accent());

                // `taken`, not `want`: during a drag on another dial this cell
                // can be under the pointer and still not get the bubble, and a
                // cell that believed otherwise would spend its tick refreshing
                // someone else's reading.
                if (taken && ! readoutUp_)
                    traceReadout ("readout     ", *bubble);

                setReadoutVisible (taken);
                return;
            }

            if (readoutUp_)
                traceReadout ("readout off ", *bubble);

            bubble->hideFor (caption_);
            setReadoutVisible (false);
        }

        // The name the readout goes out under - which is not always the
        // caption's. A cell whose caption is hidden still has a name on screen:
        // the column draws a wider one across it and its neighbour (the
        // oscillator's TRANSPOSE + TUNE pair under a single "PITCH"), and that
        // word is the only one the user can see. The hidden Label still holds
        // "TRANS", so reading the Label straight put a bubble saying TRANS under
        // a strip saying PITCH - the readout contradicting the panel it sits on.
        // The hover probe found it on its first run, by landing on that cell.
        juce::String readoutName() const
        {
            return bracketCaption_.isNotEmpty() ? bracketCaption_ : caption_.getText();
        }

        // One line per hover, not per event: what was up, what it said, and
        // where it landed. Text rather than pixels because the two questions
        // worth asking of this feature - "does a hover put a number up" and
        // "does the number track the dial while it turns" - are both answered by
        // comparing the first line with the last, and a screenshot answers
        // neither without being read by eye.
        void traceReadout (const char* what, osui::ValueBubble& bubble)
        {
            if (! moddrag::traceEnabled())
                return;

            moddrag::trace (juce::String (what) + readoutName()
                            + "  value " + knob_.readoutText()
                            + "  screen " + bubble.getScreenBounds().toString());
        }

        // One connection on this knob, minus the part that only the paint can
        // know.
        //
        // The slot and the source are carried because the collar needs to write
        // the amount back, and a connection is addressed by its slot and named
        // by its source - not by the index it happens to sit at in this list.
        struct Pending
        {
            int slot = 0;
            std::string source;
            juce::Colour colour;
            double amount = 0.0;
            bool bipolar = false;
            bool bypassed = false;

            bool operator== (const Pending& o) const
            {
                return slot == o.slot && source == o.source && colour == o.colour
                    && amount == o.amount
                    && bipolar == o.bipolar && bypassed == o.bypassed;
            }
            bool operator!= (const Pending& o) const { return ! (*this == o); }
        };

        // 0..1 where the dial's *base* value sits - the same measure
        // defaultAmount() takes, and the one the band is drawn against.
        //
        // Not Slider::getPositionOfValue(): that one is about a linear track and
        // asserts and returns zero on a rotary slider, which reads here as a knob
        // pinned at the bottom - and produces an amount of exactly 1.0 on every
        // drop. Every range in this plugin is linear (setRange with an interval
        // and no skew), so the plain proportion is both correct and honest.
        //
        // The base value, not the live one: once the readout follows the
        // modulators (see ControlKnob) the swinging value is no place to
        // measure a drop or a band from.
        double basePosition() const
        {
            const double lo = knob_.getMinimum();
            const double hi = knob_.getMaximum();
            return hi > lo ? juce::jlimit (0.0, 1.0, (knob_.baseValue() - lo) / (hi - lo)) : 0.0;
        }

        // ---- A: the collar, i.e. the band a connection is drawn in, as a
        //         control in its own right -------------------------------------
        //  Which connection a press at this point along the sweep would take
        //  hold of. Picked by angle rather than by radius, because three lanes
        //  live inside two pixels and a press cannot be aimed at one of them -
        //  but it can be aimed at a place on the sweep, which is what the hand
        //  has to go on anyway. Nearest wins, ties going to the one drawn
        //  outermost, which the iteration order already gives us.
        //
        //  The whole ring claims the grab, not just the arcs a connection
        //  happens to draw: a press on the empty stretch takes the nearest
        //  connection instead of falling through to the dial. That trade was
        //  a deliberate call - with a connection on the knob the ring means
        //  "amount" and the hub disc means "value", one gesture surface each -
        //  and it makes the flat case trivial: a connection at amount zero
        //  draws nothing, so under the old aim-tolerance rule it was only
        //  reachable where its band would have been, while now any point on
        //  the ring finds it. The collar is still the only way back up from
        //  zero without a trip to the matrix.
        //
        //  A knob with no connection at all returns "nothing here" and the
        //  dial keeps the press, exactly as before.
        moddrag::CollarHit collarProbe (float angle01)
        {
            moddrag::CollarHit hit;
            if (pending_.empty())
                return hit;

            const auto sweep = knob_.getRotaryParameters();
            const float span = sweep.endAngleRadians - sweep.startAngleRadians;
            const float press = sweep.startAngleRadians + angle01 * span;
            const double anchor = basePosition();

            float best = 0.0f;
            float laneDistance = 2.0f;
            bool have = false;
            for (int i = 0; i < (int) pending_.size(); ++i)
            {
                const auto& p = pending_[(size_t) i];
                const auto ring = moddrag::makeModRing (p.colour, anchor, p.amount,
                                                        p.bipolar, p.bypassed);
                const float lo = sweep.startAngleRadians
                               + juce::jmin (ring.from, ring.to) * span;
                const float hi = sweep.startAngleRadians
                               + juce::jmax (ring.from, ring.to) * span;
                const float d = press < lo ? lo - press : (press > hi ? press - hi : 0.0f);

                if (p.bypassed) continue;
                const float lane = (i + 0.5f) / (float) pending_.size();
                const float radial = std::abs (knob_.collarLanePosition() - lane);
                if (! have || d < best || (d == best && radial < laneDistance))
                {
                    laneDistance = radial;
                    have = true;
                    best = d;
                    hit.index = i;
                    hit.amount = p.amount;
                }
            }

            return hit;
        }

        // The drag that follows the grab. Written to the engine, and to the local
        // copy as well, because the band has to follow the hand: a write through
        // the normal change handler would rebuild this list from the engine's
        // last poll and pull the band back out from under the finger. The 20Hz
        // tick settles the two afterwards.
        //
        // `commit` is the release. Only then is the change handler allowed to
        // run, which is what tells the host the state moved and lets this cell
        // re-read the engine - by which time the engine already holds this value,
        // so the band does not move.
        void setCollarAmount (int index, double amount, bool commit)
        {
            if (index < 0 || index >= (int) pending_.size())
                return;

            auto& p = pending_[(size_t) index];
            p.amount = juce::jlimit (-1.0, 1.0, amount);
            setAmount (p.slot, p.amount, commit);
            updateReadoutBubble();
            repaint();
        }

        void setCollarHover (int index)
        {
            if (index == collarHover_)
                return;
            collarHover_ = index;
            updateReadoutBubble();
            repaint();

            // Refreshed on the way in, because a dial that has scrolled or been
            // re-laid out since the connection was made has moved, and the
            // coordinates published back then no longer point at its collar.
            if (index >= 0)
                publishCollar();
        }

        // Where a test should press to take hold of each band, and how big the
        // dial resolved. Published because the collar is a couple of pixels wide
        // and its position depends on where the dial is sitting, which nothing
        // outside this cell can work out. Same contract as the curve editor's
        // handle dump: only while a trace is on.
        //
        // The dial's own rectangle and the band the grab covers are in the line
        // too, so that "how much of this knob does the collar take away" is a
        // measurement a test can make rather than a claim in a comment.
        void publishCollar()
        {
            if (! moddrag::traceEnabled() || pending_.empty())
                return;

            const auto localDial = knob_.getLookAndFeel().getSliderLayout (knob_).sliderBounds
                                 + knob_.getPosition();
            const auto geo = moddrag::collarOf (localDial);
            if (! geo.valid)
                return;

            const auto dial = knob_.localPointToGlobal (localDial.getTopLeft());
            const auto sweep = knob_.getRotaryParameters();
            const float span = sweep.endAngleRadians - sweep.startAngleRadians;
            const float grabInner = moddrag::collarGrabInner (geo);

            // Midway through what a press can actually take hold of, not midway
            // through the band that is drawn. The two are not the same - the grab
            // is biased outward and is wider than the ink - and aiming at the
            // drawn band's centre put the published point half a pixel inside the
            // grab, which is enough to miss when it is rounded to whole pixels.
            const float outer = moddrag::collarGrabOuter (geo);

            juce::String line ("collar     " + juce::String (destination())
                               + "  size " + juce::String (geo.size, 1)
                               + "  draggable "
                               + juce::String (geo.size >= moddrag::kCollarMinDialSize ? 1 : 0)
                               + "  dial " + juce::String (dial.x) + " " + juce::String (dial.y)
                               + " " + juce::String (localDial.getWidth())
                               + " " + juce::String (localDial.getHeight())
                               + "  grab " + juce::String (grabInner, 2)
                               + " " + juce::String (outer, 2)
                               + "  rings " + juce::String ((int) pending_.size()));

            for (int i = 0; i < (int) pending_.size(); ++i)
            {
                const auto& p = pending_[(size_t) i];
                const auto ring = moddrag::makeModRing (p.colour, basePosition(), p.amount,
                                                        p.bipolar, p.bypassed);
                const float a = sweep.startAngleRadians
                              + (ring.from + ring.to) * 0.5f * span;

                // getPointOnCircumference, not cos/sin. JUCE's rotary angles are
                // measured from twelve o'clock and run clockwise - its own
                // getAngleToPoint is the inverse of this call and not of atan2 -
                // so placing the point with cos/sin puts it a quarter turn away
                // from the band it is supposed to be aiming at. It lands inside
                // the collar, which is why the press still looks plausible, and
                // then finds no band.
                const float r = outer - (outer - grabInner) * (i + 0.5f) / (float) pending_.size();
                const auto point = geo.centre.getPointOnCircumference (r, a);
                const auto screen = knob_.localPointToGlobal (point.roundToInt());

                line << "  grab" << i << " " << screen.x << " " << screen.y
                     << " amount " << juce::String (p.amount, 3);
            }

            moddrag::trace (line);
        }

        ControlKnob knob_;
        juce::Label caption_;

        //  Compact: the cell draws a readout bar instead of a dial (see
        //  setCompact). dragY_/dragV_ are the press point of the vertical drag
        //  this mode has to do itself, because the dial that used to do it is
        //  not on screen.
        bool compact_ = false;
        int dragY_ = 0;
        double dragV_ = 0.0;
        //  The bar's stacked form: name above, number below (see
        //  setStackedReadout). Only the FX pilot's chip row asks for it.
        bool stacked_ = false;
        //  What the bar calls this parameter. Serum's oscillator says OCT and
        //  SEM where the engine says transpose and tune, and a 60px bar has room
        //  for the shorter word only.
        juce::String compactLabel_;
        juce::String unit_;
        int readoutDecimals_ = -1;
        int zone_ = 0;                        // 0 rest, 1 number (vertical), 2 band (amount)
        int amountSlot_ = -1;                 // >= 0 while the band is being dragged
        double amountStart_ = 0.0;
        double amountNow_ = 0.0;
        std::vector<Pending> pending_;
        int collarHover_ = -1;       // the band a press would take hold of

        //  Last value of the fixed sources on this knob, folded into one number
        //  so the 20Hz tick can tell "a macro moved" from "nothing happened".
        //  A macro turn is a number changing, not an event this cell is told
        //  about, so without this the collar would only catch up when something
        //  else happened to redraw it. See syncFromEngine.
        float lastFixedSource_ = 0.0f;

        // The wider caption the column draws over this cell, when it draws one;
        // empty otherwise, and then the caption above is the name. See
        // readoutName().
        juce::String bracketCaption_;

        // The enum parameter the caption echoes, and its last shown value so
        // the 20 Hz poll only touches the label on a real change.
        std::string enumParam_;
        int oscIndex_ = -1;
        int enumValue_ = -1;

        // The readout that floats. `pressed_` is the drag, carried rather than
        // asked of isMouseOver because a drag outlives the cell's own bounds;
        // `readoutUp_` is this cell's copy of "the bubble is showing my
        // number", which is what keeps syncFromEngine's per-tick refresh to one
        // cell in the editor instead of two hundred.
        bool floatingReadout_ = false;
        int  dialInset_ = 0;
        bool pressed_ = false;
        bool readoutUp_ = false;

        void syncEnumCaption()
        {
            if (enumParam_.empty())
                return;

            const int value = juce::roundToInt (engineRawValue (processor(), enumParam_));
            if (value == enumValue_)
                return;
            enumValue_ = value;

            const auto* d = detailsFor (enumParam_);
            const int index = d == nullptr ? value : juce::roundToInt (value - d->min);
            const juce::String text = distortionShortName (index, oscIndex_);
            if (text.isNotEmpty())
                caption_.setText (text, juce::dontSendNotification);

            // The tooltip carries the full name so the short caption never has
            // to; "FM 2" alone says nothing about what the dial does.
            if (d != nullptr && d->string_lookup != nullptr
                && index >= 0 && index < labelCount (*d))
            {
                //  Resolved per oscillator: the shared table names the two FM/RM
                //  slots after the enum, so on this dial it would have said
                //  "FM<-OscA" for a source that is OSC2.
                const juce::String full = enumLabelText (*d, enumParam_, index)
                                              .replace ("Osc", "OSC")
                                              .replace ("Sample", "SAMPLE");
                setTooltip (juce::String (d->display_name) + "  " + full);
            }
        }

        // Four characters is what a train cell's caption fits. The FM/RM slots
        // point at the target oscillator the way vital's own labels do: the A
        // slots take the "next" osc, the B slots the one after that, both
        // wrapping inside the three. The rule itself lives in
        // oscillatorModulationTarget (ControlWidgets.h) because the dropdown's
        // items need the same one - two copies of it is how the caption came to
        // say "FM 2" while the menu under it said "FM<-OscA".
        static juce::String distortionShortName (int type, int oscIndex)
        {
            static const char* kShort[13] = {
                "NONE", "SYNC", "FORM", "QNT", "BND", "SQZ", "PLS",
                "FM", "FM", "FMS", "RM", "RM", "RMS",
            };
            if (type < 0 || type > 12)
                return juce::String();

            juce::String text = kShort[type];
            if (oscIndex >= 0 && (type == 7 || type == 8 || type == 10 || type == 11))
            {
                const int slot = (type == 7 || type == 10) ? 0 : 1;
                return text + " " + juce::String (1 + oscillatorModulationTarget (slot, oscIndex));
            }
            return text;
        }
    };
    // ---- one dropdown with a caption ---------------------------------------
    class ChoiceCell : public juce::Component, public juce::TooltipClient, public SyncCell, public moddrag::ModDropTarget
    {
    public:
        ChoiceCell (ErraSynthAudioProcessor& proc, const std::string& name, ostheme::ThemeColour accent)
            : moddrag::ModDropTarget (proc, *this, name, accent),
              choice_ (proc, name, accent)
        {
            addAndMakeVisible (choice_);
            choice_.addMouseListener (this, false);
            setChangeHandler ([this] { syncFromEngine(); repaint(); });
            caption_.setText (shortParamName (name), juce::dontSendNotification);
            //  Centred, like every other caption on the page. KnobCell,
            //  SwitchCell and QuantizeCell all set centred (ControlCells.h:217,
            //  :2019, :1877); this one was the only left-aligned holdout, from
            //  the first pass that wrote every control at once, and it showed
            //  the moment the box itself became centred: in a 96px cell the box
            //  centres at 48 and a short caption like "SYNC" (28px) started at
            //  0, so the name sat 34px off its own control's axis. Long ones
            //  ("FILTER ORDER", ~85px) hid it - 3px - which is why this read as
            //  inconsistent rather than broken.
            caption_.setJustificationType (juce::Justification::centred);
            ostheme::skinColour (caption_, juce::Label::textColourId, osui::kBodyText);
            caption_.setFont (osui::labelFont (10.0f));
            caption_.setMinimumHorizontalScale (0.5f);
            caption_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (caption_);

            //  A dropdown opens a list when clicked: the hand says so on the
            //  cell and on the combo it hosts, and the hover state below lights
            //  the chip form the way the combo form lights itself.
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void resized() override
        {
            auto r = getLocalBounds();

            //  The chip: no caption line, the invisible combo takes the whole
            //  cell so a click anywhere on it opens the menu.
            if (chip_)
            {
                choice_.setBounds (r);
                return;
            }

            //  Captionless: the cell is the box. On SHAPE a dropdown sits
            //  directly under the dial it modifies, so the dial's own caption
            //  already names the pair - "SPEC MORPH TYPE" over a box that reads
            //  "Low Pass" was the third label for one control.
            if (captionless_)
            {
                caption_.setVisible (false);
                auto box = r.reduced (3, 0);
                choice_.setBounds (box.withSizeKeepingCentre (box.getWidth(),
                                                              juce::jmin (30, r.getHeight() - 8)));
                return;
            }

            caption_.setVisible (true);

            if (dockMain_)
            {
                caption_.setBounds (r.removeFromBottom (osui::metrics::kKnobLabel));
                choice_.setBounds (r.withSizeKeepingCentre (juce::jmin (r.getWidth(), r.getHeight()), r.getHeight()));
                moddrag::traceFit (caption_, juce::String (destination()));
                return;
            }

            // A caption sits under its control, the same as a knob's and a
            // switch's. On a page a choice's caption goes above it, where a tall
            // row reads the line as a header for the box beneath; in the dock's
            // dim band six cells share one 30px row, and a cell whose caption is
            // on the other side of its control from its neighbour's caption reads
            // as a mistake rather than as a header.
            if (compact_)
                caption_.setBounds (r.removeFromBottom (osui::metrics::kKnobLabel));
            else
                caption_.setBounds (r.removeFromTop (osui::metrics::kKnobLabel));

            // Capped rather than filled. A group of two dropdowns on a page
            // that is now a full width wide would otherwise give each one 500px
            // of box to hold the word "Analog", and the pair would read as two
            // empty bars instead of two choices.
            //
            // Inset rather than filled edge to edge. A 96px band cell used to
            // spend 92 of it on the box and leave 2 either side, while the dial
            // beside it is 49 with 23 either side - one cell touching its walls
            // on a row where everything else floats. Seven a side puts the box
            // on the same footing, and 82 still holds the longest value on the
            // FX page ("Notch Blend" measures ~58 at the 10pt face).
            constexpr int kChoiceMaxW = 240;
            // Leave space for Tempo Triplets in the narrower RND source row.
            const juce::String param (destination());
            const bool sourceMenu = compact_ && (param.startsWith ("lfo_") || param.startsWith ("random_"));
            const int inset = sourceMenu ? 1 : 7;
            const int boxW = juce::jmin (kChoiceMaxW,
                                         juce::jmax (60, r.getWidth() - 2 * inset));

            //  Sits on its caption, not centred in the space above it.
            //
            //  A knob's dial is 49 in a 49px well, so dial and caption touch:
            //  gap 0. The box is smaller than the well by design, and centred it
            //  split that shortfall top and bottom - 13.5 either side - which put
            //  27px of nothing between the value and the word that names it. A
            //  control and its label 4 apart read as one cell; 13.5 reads as two
            //  elements that happen to share a box.
            //
            //  The surplus goes above instead. That lowers the box's top edge by
            //  15 against the dial's, but the centred version already had it 13.5
            //  lower - the alignment was never the thing to protect here. The
            //  caption's own bounds are untouched, so its baseline still matches
            //  every knob's in the row.
            constexpr int kChoiceMaxH = 30;
            constexpr int kChoiceGap = 4;
            const int boxH = juce::jmax (16, juce::jmin (kChoiceMaxH, r.getHeight() - kChoiceGap));
            choice_.setBounds (juce::Rectangle<int> (boxW, boxH)
                                   .withCentre ({ r.getCentreX(),
                                                  r.getBottom() - kChoiceGap - boxH / 2 }));

            moddrag::traceFit (caption_, juce::String (destination()));
        }

        // Keep the original ComboBox for its menu, keyboard and parameter binding.
        void setDockMain()
        {
            if (dockMain_) return;
            dockMain_ = true;
            choice_.onChange = [this, apply = choice_.onChange]
            {
                apply();
                refreshDial();
            };
            styleDial_ = juce::String (destination()).endsWith ("_style");
            choice_.setAlpha (0.0f);
            choice_.setInterceptsMouseClicks (false, false);
            refreshDial();
            resized();
        }

        juce::String getTooltip() override
        {
            if (! dockMain_) return choice_.getTooltip();
            const auto name = juce::String (destination());
            const auto number = name.fromFirstOccurrenceOf ("_", false, false)
                                    .upToFirstOccurrenceOf ("_", false, false);
            return (name.startsWith ("lfo_") ? "LFO " : "RND ") + number
                + (styleDial_ ? " Style" : " Rate") + "\t" + choice_.getText()
                + "\nDrag or scroll to adjust. Click for options.";
        }

        // Secondary tier choices keep their ordinary dropdown.
        void setCompact (bool on)
        {
            if (on == compact_)
                return;

            compact_ = on;
            resized();
        }

        //  No caption at all, and the box takes the cell. For a dropdown whose
        //  neighbour already names it (see ModuleTrain's SHAPE page).
        void setCaptionless (bool on)
        {
            if (on == captionless_)
                return;

            captionless_ = on;
            resized();
            repaint();
        }

        //  The chip form, for the FX band's single-row layout. A 34px row gives
        //  a caption 11 and the box 23, and the box at that height is a slit: it
        //  came out as a small square with the caption hanging under it, on the
        //  cell's own edge. So the cell draws the chip itself - the name above
        //  the value, like the knob cells beside it - and the combo keeps only
        //  its hit area: alpha 0, still visible to JUCE, so the click that opens
        //  the menu is still the combo's own and nothing has to forward it.
        void setChipMode (bool on)
        {
            if (on == chip_)
                return;

            chip_ = on;
            caption_.setVisible (! on);
            choice_.setAlpha (on ? 0.0f : 1.0f);
            resized();
            repaint();
        }

        //  See KnobCell::setCaptionText - same reason, same caller.
        void setCaptionText (const juce::String& text)
        {
            if (text.isEmpty() || caption_.getText() == text)
                return;
            caption_.setText (text, juce::dontSendNotification);
            moddrag::traceFit (caption_, juce::String (destination()));
        }

        void syncFromEngine()
        {
            //  A chip has no combo box to redraw itself, so the cell has to when
            //  the chosen word moves - the same reason a readout bar repaints.
            const auto before = choice_.getText();
            choice_.syncFromEngine();
            if ((chip_ || dockMain_) && choice_.getText() != before)
                refreshDial();
        }

        void paint (juce::Graphics& g) override
        {
            if (dockMain_)
            {
                const auto area = choice_.getBounds().toFloat();
                const float size = area.getWidth();
                if (size < 14.0f) return;
                const auto centre = area.getCentre();
                const int index = juce::jmax (0, choice_.getSelectedItemIndex());
                const float value = (float) index / (float) juce::jmax (1, choice_.getNumItems() - 1);
                const auto pi = juce::MathConstants<float>::pi;
                const bool live = hover_ || choice_.isPopupActive() || choice_.hasKeyboardFocus (true);
                const auto accent = dropAccent();
                ErraSynthLookAndFeel::drawDial (g, area, value, pi * 1.2f, pi * 2.8f,
                                                 accent, accent, live, false);
                g.setColour (live ? accent : juce::Colour (osui::kHeadingText));
                if (styleDial_)
                {
                    juce::Path wave;
                    wave.startNewSubPath (0, 8);
                    switch (index)
                    {
                        case 0: wave.cubicTo (6, -10, 10, 22, 20, 2); break;
                        case 1: wave.lineTo (6, 8); wave.lineTo (6, 1); wave.lineTo (14, 1);
                                wave.lineTo (14, 6); wave.lineTo (20, 6); break;
                        case 2: wave.cubicTo (5, 8, 5, 1, 10, 1); wave.cubicTo (15, 1, 15, 8, 20, 8); break;
                        default: wave.cubicTo (8, -14, 18, 21, 20, 3);
                                 wave.cubicTo (12, 20, 5, -9, 0, 8); break;
                    }
                    wave.applyTransform (juce::AffineTransform::translation (-10, -4.5f)
                                            .scaled (size / 44).translated (centre));
                    g.strokePath (wave, juce::PathStrokeType (1.9f, juce::PathStrokeType::curved,
                                                             juce::PathStrokeType::rounded));
                }
                else
                {
                    g.setFont (osui::valueFont (11.5f));
                    g.drawFittedText (choice_.getText(), area.reduced (size * 0.16f, 0).toNearestInt(),
                                      juce::Justification::centred, 1, 0.65f);
                }
                return;
            }
            if (! chip_)
                return;

            auto r = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (dropAccent().withAlpha ((dropHot() || hover_) ? 0.60f : 0.34f));
            g.drawRoundedRectangle (r, 3.0f, 1.0f);

            auto box = getLocalBounds().reduced (4, 2);
            auto nameRow = box.removeFromTop (11);

            g.setColour (osui::kBodyText);
            g.setFont (osui::labelFont (7.0f));
            g.drawText (caption_.getText(), nameRow, juce::Justification::centred, false);

            g.setColour (osui::kHeadingText);
            g.setFont (osui::valueFont (9.5f));
            g.drawText (choice_.getText(), box, juce::Justification::centred, false);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                showMenu (this);
            else if (dockMain_ && e.mods.isLeftButtonDown())
                dragStart_ = choice_.getSelectedItemIndex();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragStart_ >= 0 && e.mouseWasDraggedSinceMouseDown())
                selectStep (dragStart_ - juce::roundToInt (e.getDistanceFromDragStartY() / 12.0f));
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (dragStart_ < 0) return;
            dragStart_ = -1;
            if (! e.mouseWasDraggedSinceMouseDown())
                choice_.showPopup();
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (! dockMain_ || wheel.deltaY == 0 || choice_.isPopupActive())
                return juce::Component::mouseWheelMove (e, wheel);
            selectStep (choice_.getSelectedItemIndex() + (wheel.deltaY > 0 ? 1 : -1));
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
        }

        //  Pointer hover, in the same currency as a modulation drag over the
        //  cell (dropHot): the chip's outline goes from 0.34 to 0.60 and the
        //  menu box gets its own face from drawComboBox. mouseEnter/Exit also
        //  arrive through the listener registered on choice_, so the flag is
        //  set whether the pointer lands on the cell or on the combo.
        void mouseEnter (const juce::MouseEvent& e) override
        {
            if (! hover_)
            {
                hover_ = true;
                repaint();
            }
            juce::Component::mouseEnter (e);
        }

        void mouseExit (const juce::MouseEvent& e) override
        {
            if (hover_)
            {
                hover_ = false;
                repaint();
            }
            juce::Component::mouseExit (e);
        }

    private:
        void selectStep (int index)
        {
            if (choice_.getNumItems() == 0) return;
            index = juce::jlimit (0, choice_.getNumItems() - 1, index);
            if (index == choice_.getSelectedItemIndex()) return;
            choice_.setSelectedItemIndex (index, juce::sendNotificationSync);
        }

        void refreshDial()
        {
            if (styleDial_)
                caption_.setText (choice_.getText(), juce::dontSendNotification);
            repaint();
        }

        bool styleDial_ = false;
        int dragStart_ = -1;
        ControlChoice choice_;
        juce::Label caption_;
        bool compact_ = false;
        bool dockMain_ = false;
        bool captionless_ = false;
        bool chip_ = false;     // see setChipMode
        bool hover_ = false;    // pointer is over the cell (see mouseEnter)
    };

    // ---- the transpose snap keyboard ---------------------------------------
    //
    //  `transpose_quantize` - and the sample module's twin - is a 13-bit mask,
    //  not a number: bits 0..11 are the semitones TRANSPOSE may land on, bit 12
    //  is "snap globally". Its ValueDetails has no label table
    //  (`string_lookup` is null, synth_parameters.cpp:519), so isSwitch() and
    //  isChoice() both decline it and it used to be drawn as a knob reading
    //  0..8191. A dial cannot express "snap to these four notes"; this can.
    //
    //  Both views use the same semitone indices. OSC shows one piano octave,
    //  while the sample editor retains the staggered dot layout.
    inline constexpr int kQuantizeKeys = 12;
    inline constexpr int kQuantizeGlobalBit = kQuantizeKeys;               // bit 12
    inline constexpr int kQuantizeMax = (1 << (kQuantizeKeys + 1)) - 1;    // 8191

    // Vital's key layout (transpose_quantize.cpp:24-59) transcribed: seven white
    // keys, five black, the octave's missing black key at pair 2 (between E and
    // F), the black row raised by 0.866 of a key and the white row hung below
    // it. `area` is the band the keys are centred in.
    //
    // The three ratios are named at file scope because the call-out's *size* is
    // derived from them: layoutQuantizeKeys turns a width into a key size, and a
    // panel that wants a given key size has to run the same arithmetic backwards.
    // Two copies of these numbers is how the panel and its contents drift apart.
    inline constexpr float kQuantizeKeyHeightMult = 0.86602540378f;
    inline constexpr float kQuantizeKeyPaddingRatio = 0.03f;
    inline constexpr float kQuantizeKeyOuterRatio = 0.11f;

    // The call-out's geometry, shared by the code that sizes the box and the
    // code that lays it out. Both used to hold their own copy of 3 / 16 / 24,
    // which is exactly the drift this file has been bitten by before.
    inline constexpr float kQuantizeCallOutKeySize  = 22.0f;
    inline constexpr float kQuantizeCallOutInset    = 3.0f;   // window edge to content
    inline constexpr float kQuantizeCallOutTitleH   = 16.0f;
    inline constexpr float kQuantizeCallOutPillH    = 20.0f;
    inline constexpr float kQuantizeCallOutPillGap  = 6.0f;   // keys to the pill
    inline constexpr float kQuantizeCallOutPad      = 8.0f;   // content edge to keys

    //  `outerPadding` defaults to vital's 0.11 of the area, which is right for
    //  the cell preview: there the keyboard is a strip inside a fixed cell and
    //  the margin is part of the look. A call-out is sized *to* its keys, so it
    //  passes 0 and lets `area` be the key band itself - otherwise the outer
    //  margin is paid for twice (once in the box's width, once inside it) and
    //  the keys float 28px off each edge with the pill spanning wider than them.
    inline void layoutQuantizeKeys (juce::Rectangle<float>* bounds, juce::Rectangle<float> area,
                                    float outerPadding = -1.0f)
    {
        constexpr int kWhiteKeys = 7;
        constexpr int kMissingBlackKey = 2;
        constexpr float kHeightDifferenceMult = kQuantizeKeyHeightMult;
        constexpr float kPaddingRatio = kQuantizeKeyPaddingRatio;

        const float width = area.getWidth();
        const float inner = width * kPaddingRatio;
        const float outer = outerPadding < 0.0f ? width * kQuantizeKeyOuterRatio
                                                : outerPadding;
        const float key = (width - (kWhiteKeys - 1) * inner - 2.0f * outer) / kWhiteKeys;
        const float yMid = area.getY() + (area.getHeight() - key) * 0.5f;
        const float offset = kHeightDifferenceMult * (key + inner);
        const float yBlack = yMid - offset * 0.5f;
        const float yWhite = yBlack + offset;

        for (int i = 0; i < kWhiteKeys; ++i)
        {
            int index = 2 * i;
            if (i > kMissingBlackKey)
                --index;
            bounds[index] = { area.getX() + outer + (key + inner) * (float) i,
                              yWhite, key, key };
        }

        const float blackOffset = (key + inner) * 0.5f;
        for (int i = 0; i < kWhiteKeys - 1; ++i)
        {
            if (i == kMissingBlackKey)
                continue;
            int index = 2 * i;
            if (i < kMissingBlackKey)
                ++index;
            bounds[index] = { area.getX() + outer + blackOffset + (key + inner) * (float) i,
                              yBlack, key, key };
        }
    }

    inline int quantizeMaskFromEngine (float raw)
    {
        return juce::jlimit (0, kQuantizeMax, juce::roundToInt (raw));
    }

    inline bool quantizeBit (int mask, int index)
    {
        return (mask & (1 << index)) != 0;
    }

    namespace quantPiano
    {
        // Natural keys run from C to B. Each accidental straddles a white-key boundary.
        inline constexpr int naturals[] = { 0, 2, 4, 5, 7, 9, 11 };
        inline constexpr int accidentals[] = { 1, 3, 6, 8, 10 };

        inline void layout (juce::Rectangle<float>* keys, juce::Rectangle<float> area)
        {
            const float w = area.getWidth() / 7.0f;
            for (int i = 0; i < 7; ++i)
                keys[naturals[i]] = { area.getX() + i * w, area.getY(), w, area.getHeight() };
            for (int i : accidentals)
                keys[i] = { keys[i - 1].getRight() - w * 0.31f, area.getY(),
                            w * 0.62f, area.getHeight() * 0.60f };
        }

        inline int hit (const juce::Rectangle<float>* keys, juce::Point<float> p)
        {
            for (int i : accidentals)
                if (keys[i].contains (p)) return i;
            for (int i : naturals)
                if (keys[i].contains (p)) return i;
            return -1;
        }

        inline void paint (juce::Graphics& g, const juce::Rectangle<float>* keys,
                           int mask, juce::Colour accent, int hover = -1)
        {
            const juce::Colour white = kKeyWhite, black = kKeyBlack;
            const auto body = keys[0].getUnion (keys[11]);
            const bool large = keys[0].getWidth() > 16.0f;
            g.setColour (kBodyText.withAlpha (0.32f));
            g.fillRoundedRectangle (body, 2.0f);

            auto draw = [&] (int i, bool sharp)
            {
                const auto key = sharp ? keys[i] : keys[i].reduced (0.5f, 0.8f);
                const bool selected = quantizeBit (mask, i);
                auto colour = sharp ? black : white;
                if (selected)
                    colour = sharp ? accent : white.interpolatedWith (accent, 0.48f);
                if (hover == i)
                    colour = colour.contrasting (0.16f);
                g.setColour (colour);
                g.fillRoundedRectangle (key, sharp ? 1.4f : 1.0f);
                // The transpose mask is relative until GLOBAL SNAP is enabled.
                // Keep labels in the popover, where a key is wide enough to read.
                if (large)
                {
                    static constexpr const char* notes[] = {
                        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
                    };
                    const auto label = quantizeBit (mask, kQuantizeGlobalBit)
                        ? juce::String (notes[i]) : juce::String (i);
                    g.setColour (colour.contrasting (0.88f));
                    g.setFont (osui::valueFont (sharp ? 10.0f : 11.0f));
                    g.drawText (label, key.withTop (key.getBottom() - (sharp ? 23.0f : 29.0f)),
                                juce::Justification::centred, false);
                }
            };
            for (int i : naturals) draw (i, false);
            for (int i : accidentals) draw (i, true);
        }
    }

    // The keyboard you actually edit on. A call-out because the cell cannot
    // offer the room: twelve keys that can be aimed at need far more than the
    // ~43px a train cell is given, which is why vital opens one too rather than
    // drawing the keyboard in place.
    class QuantizeCallOut : public juce::Component
    {
    public:
        QuantizeCallOut (ErraSynthAudioProcessor& proc, std::string name, ostheme::ThemeColour accent)
            : proc_ (proc), name_ (std::move (name)), accent_ (accent)
        {
            const int mask = quantizeMaskFromEngine (engineRawValue (proc_, name_));
            for (int i = 0; i < kQuantizeKeys; ++i)
                selected_[i] = quantizeBit (mask, i);
            global_ = quantizeBit (mask, kQuantizeGlobalBit);

            // The sample callout keeps the original dot geometry. Leave enough
            // space below the OSC black keys for the white-key labels.
            constexpr float keyArea = 7.0f * kQuantizeCallOutKeySize
                                    / (1.0f - 6.0f * kQuantizeKeyPaddingRatio);
            constexpr float dotBand = kQuantizeCallOutKeySize + kQuantizeKeyHeightMult
                                    * (kQuantizeCallOutKeySize + keyArea * kQuantizeKeyPaddingRatio);
            setSize (juce::roundToInt (keyArea + 2.0f * (kQuantizeCallOutPad + kQuantizeCallOutInset)),
                     juce::roundToInt (2.0f * kQuantizeCallOutInset + kQuantizeCallOutTitleH
                                       + (piano_ ? 76.0f : dotBand) + kQuantizeCallOutPillGap
                                       + kQuantizeCallOutPillH));
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setWantsKeyboardFocus (false);
        }

        // Fired after every write so the cell's preview follows along while the
        // keyboard is still open.
        std::function<void()> onChanged;

        void resized() override
        {
            //  The keys and the pill share one column: `column` is the content
            //  reduced by the same pad on both sides, so the two stack instead
            //  of reading as a narrow deck above a wider bar. The title keeps
            //  the full content width - it is centred text, nothing to align.
            auto outer = getLocalBounds().toFloat().reduced (kQuantizeCallOutInset);
            auto column = outer.reduced (kQuantizeCallOutPad, 0.0f);

            title_ = outer.removeFromTop (kQuantizeCallOutTitleH);
            column = column.withTrimmedTop (kQuantizeCallOutTitleH);

            globalPill_ = column.removeFromBottom (kQuantizeCallOutPillH);
            column.removeFromBottom (kQuantizeCallOutPillGap);

            if (piano_)
                quantPiano::layout (keys_, column);
            else
                layoutQuantizeKeys (keys_, column, 0.0f);
            publishPending_ = true;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            publishGeometry();

            //  The plate is the call-out box's, not this component's:
            //  CallOutBox draws a bubble path that is this component's bounds
            //  expanded by 4.5px, so drawing a rounded rectangle here as well
            //  produced a second, smaller plate inside the first with two rims
            //  4.5px apart. See ErraSynthLookAndFeel::drawCallOutBoxBackground.

            g.setColour (osui::kHeadingText);
            g.setFont (osui::labelFont (11.0f));
            const char* title = piano_ ? (global_ ? "SNAP TO NOTES" : "TRANSPOSE IN SEMITONES")
                                       : "TRANSPOSE SNAP";
            g.drawText (title, title_.toNearestInt(), juce::Justification::centred, false);

            const juce::Colour on = global_ ? accent_.brighter (0.35f) : accent_;
            if (piano_)
                quantPiano::paint (g, keys_, selectionMask(), on, hover_);
            else
            {
                for (int i = 0; i < kQuantizeKeys; ++i)
                {
                    g.setColour (selected_[i] ? on : osui::kArcUnselect);
                    g.fillEllipse (keys_[i]);
                }
                if (hover_ >= 0)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.4f));
                    g.fillEllipse (keys_[hover_]);
                }
            }

            const float corner = globalPill_.getHeight() * 0.5f;
            juce::Colour fill = global_ ? accent_ : osui::kArcUnselect;
            if (globalHot_)
                fill = fill.brighter (0.25f);

            g.setColour (fill.withAlpha (global_ ? 1.0f : 0.75f));
            g.fillRoundedRectangle (globalPill_, corner);
            g.setColour (global_ ? accent_.brighter (0.6f) : osui::kBody);
            g.drawRoundedRectangle (globalPill_, corner, 1.2f);

            g.setColour (piano_ ? fill.contrasting (0.9f)
                                : juce::Colour (global_ ? osui::kPageBg : osui::kBodyText));
            g.setFont (osui::labelFont (juce::jmin (11.0f, globalPill_.getHeight() * 0.62f)));
            g.drawText (global_ ? "GLOBAL SNAP ON" : "GLOBAL SNAP OFF",
                        globalPill_.toNearestInt(), juce::Justification::centred, false);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (globalPill_.contains (e.position))
            {
                global_ = ! global_;
                write();
                repaint();
                return;
            }

            const int key = keyAt (e.position);
            if (key < 0)
                return;

            // A press fixes the direction for the whole stroke, which is how
            // vital's keyboard behaves: dragging across the keys paints them all
            // the way the first one was set, instead of flipping each in turn.
            paintingOn_ = ! selected_[key];
            selected_[key] = paintingOn_;
            write();
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            const int key = keyAt (e.position);
            if (key < 0 || selected_[key] == paintingOn_)
                return;
            selected_[key] = paintingOn_;
            write();
            repaint();
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int key = keyAt (e.position);
            const bool hot = globalPill_.contains (e.position);
            if (key == hover_ && hot == globalHot_)
                return;
            hover_ = key;
            globalHot_ = hot;
            repaint();
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hover_ < 0 && ! globalHot_)
                return;
            hover_ = -1;
            globalHot_ = false;
            repaint();
        }

    private:
        // Where the keys actually landed, on screen. Published from paint()
        // rather than resized() because a call-out is its own top-level window
        // with a LookAndFeel border around this component: neither the window
        // rectangle nor the local geometry alone says where a key is, and the
        // keys are what a test has to aim at. resized() runs while the box is
        // still being placed, so the screen origin is not settled there yet.
        void publishGeometry()
        {
            if (! publishPending_)
                return;
            publishPending_ = false;

            if (! moddrag::traceEnabled())
                return;

            for (int i = 0; i < kQuantizeKeys; ++i)
                moddrag::trace ("quantkey  param " + juce::String (name_)
                                + "  index " + juce::String (i)
                                + "  centre "
                                + juce::String (keys_[i].getCentreX() + (float) getScreenX(), 1)
                                + " " + juce::String (keys_[i].getCentreY() + (float) getScreenY(), 1));
            moddrag::trace ("quantglobal  param " + juce::String (name_)
                            + "  centre "
                            + juce::String (globalPill_.getCentreX() + (float) getScreenX(), 1)
                            + " " + juce::String (globalPill_.getCentreY() + (float) getScreenY(), 1));
            moddrag::trace ("quantcallout  param " + juce::String (name_)
                            + "  screen " + getScreenBounds().toString());
        }

        int keyAt (juce::Point<float> p) const
        {
            if (piano_)
                return quantPiano::hit (keys_, p);
            const float r2 = keys_[0].getWidth() * keys_[0].getWidth() * 0.25f;
            for (int i = 0; i < kQuantizeKeys; ++i)
                if (p.getDistanceSquaredFrom (keys_[i].getCentre()) <= r2)
                    return i;
            return -1;
        }

        int selectionMask() const
        {
            int mask = 0;
            for (int i = 0; i < kQuantizeKeys; ++i)
                if (selected_[i])
                    mask |= 1 << i;
            if (global_)
                mask |= 1 << kQuantizeGlobalBit;
            return mask;
        }

        void write()
        {
            const int mask = selectionMask();
            proc_.setControlValue (name_, (vital::mono_float) mask);

            if (moddrag::traceEnabled())
                moddrag::trace ("quantmask  param " + juce::String (name_)
                                + "  value " + juce::String (mask)
                                + "  global " + juce::String (global_ ? 1 : 0));

            if (onChanged != nullptr)
                onChanged();
        }

        ErraSynthAudioProcessor& proc_;
        std::string name_;
        ostheme::ThemeColour accent_;
        const bool piano_ = oscIndexFromParamName (name_) >= 0;
        bool selected_[kQuantizeKeys] = {};
        bool global_ = false;
        bool paintingOn_ = true;
        int hover_ = -1;
        bool globalHot_ = false;
        bool publishPending_ = true;
        juce::Rectangle<float> keys_[kQuantizeKeys];
        juce::Rectangle<float> title_, globalPill_;
    };

    // ---- the distortion's phase, as a strip between the two dials ----------
    //
    //  Why a strip and not a third dial: distortion_phase only means anything
    //  once a distortion type is chosen (see ModuleColumn::cellShown), so its
    //  control is not a peer of the two dials - it is a modifier that hangs off
    //  the distortion side. It sits between MORPH and DIST so that the two dials
    //  keep their places, and it reads as a rail rather than a separator because
    //  it has a track, a fill and a grip on it.
    //
    //  It is always in the layout, never conditionally placed. Hiding it when
    //  there is no distortion type would shrink the MORPH column by its width
    //  every time the type changed - a whole row of dials jumping sideways
    //  because a dropdown three cells away was touched. Instead the strip stays
    //  and goes quiet: a faint rail with no grip, which is also the honest
    //  picture of "there is nothing here to adjust".
    //
    //  Up is more, the way a fader is: the grip sits high for 1.0 and on the
    //  floor for 0.0.
    class PhaseStrip : public juce::Component,
                       public SyncCell,
                       public juce::SettableTooltipClient
    {
    public:
        PhaseStrip (ErraSynthAudioProcessor& proc, const std::string& name,
                    ostheme::ThemeColour accent)
            : proc_ (proc), name_ (name), accent_ (accent)
        {
            setTooltip ("Distortion phase - up is more");
        }

        void syncFromEngine() override
        {
            const float v = engineRawValue (proc_, name_);
            if (std::abs (v - value_) > 1.0e-4f)
            {
                value_ = v;
                repaint();
            }
        }

        //  Driven by the column's poll: on when the distortion type is a real
        //  one, off when it is None. Off means gone - not dimmed - because a
        //  phase control next to a distortion that is switched off has nothing
        //  to say. Its rectangle stays where it is either way (the layout gives
        //  it a fixed 20px slot), so nothing jumps when the type changes.
        void setActive (bool on)
        {
            if (on != active_)
            {
                active_ = on;
                setMouseCursor (on ? juce::MouseCursor::UpDownResizeCursor
                                   : juce::MouseCursor::NormalCursor);
            }

            //  Always, not only on a change: the column's own visibility pass
            //  runs first and would otherwise put this back on screen.
            setVisible (on);
            repaint();
        }

        bool isActive() const { return active_; }

        void paint (juce::Graphics& g) override
        {
            if (! active_)
                return;

            auto r = getLocalBounds().toFloat();
            const float cx = r.getCentreX();
            const float top = r.getY() + 5.0f;
            const float bot = r.getBottom() - 5.0f;

            const juce::Rectangle<float> track =
                juce::Rectangle<float> (6.0f, bot - top)
                    .withCentre (juce::Point<float> (cx, (top + bot) * 0.5f));

            //  One colour the whole way. Phase is a cycle: 0 and 1 are the same
            //  place, so a track that fills up from the bottom draws a line
            //  between the two ends that does not exist and makes a half-turn
            //  look like "half done". The grip is the reading; the rail is only
            //  where it travels.
            g.setColour (accent_.withAlpha (0.34f));
            g.fillRoundedRectangle (track, 3.0f);

            const float y = bot - value_ * (bot - top);
            auto grip = juce::Rectangle<float> (17.0f, 8.0f)
                            .withCentre (juce::Point<float> (cx, y));
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (grip, 3.0f);
            g.setColour (accent_);
            g.drawRoundedRectangle (grip.reduced (0.5f), 3.0f, 1.2f);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! active_)
                return;
            dragV_ = value_;
            dragY_ = e.getPosition().y;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! active_ || ! e.mods.isLeftButtonDown())
                return;

            const float span = juce::jmax (1.0f, (float) getHeight() - 10.0f);
            value_ = juce::jlimit (0.0f, 1.0f,
                                   dragV_ - (float) (e.getPosition().y - dragY_) / span);
            proc_.setControlValue (name_, (vital::mono_float) value_);
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (! active_)
                return;
            value_ = 0.5f;
            proc_.setControlValue (name_, (vital::mono_float) value_);
            repaint();
        }

    private:
        ErraSynthAudioProcessor& proc_;
        std::string name_;
        ostheme::ThemeColour accent_;
        float value_ = 0.5f;
        float dragV_ = 0.5f;
        int dragY_ = 0;
        bool active_ = false;
    };

    // The cell in the row: the same twelve keys at whatever size the row gives
    // it. Small by construction - a train cell is ~43px wide - so it is a
    // readout of which notes are snapped, and the click that opens the keyboard
    // is where the editing happens.
    class QuantizeCell : public juce::Component,
                         public SyncCell,
                         public moddrag::ModDropTarget,
                         public juce::SettableTooltipClient
    {
    public:
        QuantizeCell (ErraSynthAudioProcessor& proc, const std::string& name, ostheme::ThemeColour accent)
            : moddrag::ModDropTarget (proc, *this, name, accent),
              proc_ (proc), name_ (name), accent_ (accent)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            caption_.setText (shortParamName (name), juce::dontSendNotification);
            caption_.setJustificationType (juce::Justification::centred);
            ostheme::skinColour (caption_, juce::Label::textColourId, osui::kBodyText);
            caption_.setFont (osui::labelFont (oscIndexFromParamName (name) >= 0 ? 11.0f : 10.0f));
            caption_.setMinimumHorizontalScale (0.5f);
            caption_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (caption_);

            if (oscIndexFromParamName (name) >= 0)
                setTooltip ("Click to choose transpose steps or notes. Drag across the keys to select several.");
            else if (const auto* d = detailsFor (name))
                setTooltip (juce::String (d->display_name) + ": snap TRANSPOSE to the "
                            "semitones you pick, and open the keyboard to choose them");
            else
                setTooltip ("Snap TRANSPOSE to the semitones you pick");

            syncFromEngine();
        }

        void resized() override
        {
            auto r = getLocalBounds();
            caption_.setBounds (r.removeFromBottom (osui::metrics::kKnobLabel));
            if (oscIndexFromParamName (name_) >= 0)
            {
                // Match the neighbouring dial arcs, with room above the caption.
                const float h = r.getHeight() * 0.93f;
                const float w = juce::jmin (r.getWidth() * 0.80f, h * 1.8f);
                quantPiano::layout (keys_, r.toFloat().withSizeKeepingCentre (w, h).withY (0.0f));
            }
            else
                layoutQuantizeKeys (keys_, r.toFloat().reduced (1.0f, 0.0f));

            moddrag::traceFit (caption_, juce::String (destination()));
        }

        void syncFromEngine() override
        {
            mask_ = quantizeMaskFromEngine (engineRawValue (proc_, name_));

            // Aiming source, not debugging: this cell is a child with no layout
            // entry of its own, so nothing else in the trace says where to click
            // it. Published from the poll rather than from resized(), because
            // only here is the screen rectangle settled - resized() runs while
            // the column is still being placed.
            if (moddrag::traceEnabled())
            {
                const juce::String rect = getScreenBounds().toString();
                if (rect != tracedRect_)
                {
                    tracedRect_ = rect;
                    moddrag::trace ("quantrect  param " + juce::String (name_)
                                    + "  screen " + rect
                                    + "  value " + juce::String (mask_));
                }
            }

            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                showMenu (this);
                return;
            }

            openKeyboard();
        }

        //  The snap keyboard, opened.
        //
        //  Named rather than inlined into mouseDown for the same reason
        //  ERRA_SYNTH_SKIN_DESIGNER exists: a callout is a top-level window, so a
        //  test cannot click it open and photograph it, and a UI check that
        //  cannot open the panel cannot measure whether it still fits its
        //  content. Everything below is unchanged from when it was the body of
        //  mouseDown.
        void openKeyboard()
        {
            auto* callout = new QuantizeCallOut (proc_, name_, accent_);
            juce::Component::SafePointer<QuantizeCell> safe (this);
            callout->onChanged = [safe] { if (safe != nullptr) safe->syncFromEngine(); };

            auto& box = juce::CallOutBox::launchAsynchronously (
                std::unique_ptr<juce::Component> (callout), getScreenBounds(), nullptr);

            //  The box draws its own background, through the look-and-feel it
            //  inherits - and a callout is parented to the desktop, so what it
            //  inherits is JUCE's default, not this window's. Measured on the
            //  running build: the plate came out rgb(31,42,47) at 0.94 alpha,
            //  i.e. V4's dark one, with V4's shadow. Nothing above could fix
            //  that from the content side, because QuantizeCallOut used to paint
            //  a plate of its own over the top and no longer does.
            //
            //  setLookAndFeel re-runs resized() (CallOutBox::lookAndFeelChanged),
            //  so the border and the bubble path are recomputed with our skin
            //  rather than only the colours.
            box.setLookAndFeel (&getLookAndFeel());
        }

        void paint (juce::Graphics& g) override
        {
            ostheme::SectionScope sectionScope (*this);   // this paint's region (Theme.h)
            const bool global = quantizeBit (mask_, kQuantizeGlobalBit);
            juce::Colour on = global ? accent_.brighter (0.35f) : accent_;
            if (dropHot())
                on = on.brighter (0.3f);

            if (oscIndexFromParamName (name_) >= 0)
            {
                quantPiano::paint (g, keys_, mask_, on);
                return;
            }

            for (int i = 0; i < kQuantizeKeys; ++i)
            {
                g.setColour (quantizeBit (mask_, i) ? on : osui::kArcUnselect);
                g.fillEllipse (keys_[i]);
            }
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
        }

    private:
        ErraSynthAudioProcessor& proc_;
        std::string name_;
        ostheme::ThemeColour accent_;
        int mask_ = 0;
        juce::String tracedRect_;
        juce::Rectangle<float> keys_[kQuantizeKeys];
        juce::Label caption_;
    };

    // ---- one switch with a caption -----------------------------------------
    //
    //  A switch has to *look* like a switch. Vital draws each of these as a
    //  rounded pill carrying "Off"/"On", which is the whole reason its
    //  PORTAMENTO box reads: the three grey controls there are plainly sentences
    //  ("SCALE Off") rather than dials. Drawing only a small LED over a caption
    //  left ours looking like a knob that had failed to load - the same grey
    //  disc as a control in a dim tier - so SCALE / FORCE / LEGATO were read as
    //  broken knobs instead of as switches that happened to be off.
    //
    //  The state is therefore drawn twice over: as the pill's fill (the LED it
    //  already had) and as the word in the middle of it. The caption keeps the
    //  parameter's name; the pill says what it is set to. Both are needed,
    //  because neither alone distinguishes the two bugs a reader could be
    //  looking at - "is this a switch?" and "is this switch on?".
    class SwitchCell : public juce::Component, public SyncCell, public moddrag::ModDropTarget
    {
    public:
        SwitchCell (ErraSynthAudioProcessor& proc, const std::string& name, ostheme::ThemeColour accent)
            : moddrag::ModDropTarget (proc, *this, name, accent),
              accent_ (accent),
              sw_ (proc, name, accent)
        {
            eqMode_ = name == "eq_low_mode" || name == "eq_band_mode" || name == "eq_high_mode";
            midMode_ = name == "eq_band_mode";
            addAndMakeVisible (sw_);
            // The pill is drawn by this cell (paintOverChildren) and so is the
            // click: a hidden child is skipped by JUCE's hit testing, so the
            // button could never receive one and the left button did nothing
            // at all. The button is kept as the state holder and as the single
            // place that writes the engine - its onClick - which mouseUp below
            // drives. See mouseUp for the whole story.
            sw_.setInterceptsMouseClicks (true, false);
            sw_.setVisible (false);
            setChangeHandler ([this] { syncFromEngine(); repaint(); });

            details_ = osui::detailsFor (name);
            caption_.setText (shortParamName (name), juce::dontSendNotification);
            caption_.setJustificationType (juce::Justification::centred);
            ostheme::skinColour (caption_, juce::Label::textColourId, osui::kBodyText);
            caption_.setFont (osui::labelFont (10.0f));
            caption_.setMinimumHorizontalScale (0.5f);
            caption_.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (caption_);

            //  A switch toggles on a click, so the pointer says so with the
            //  hand; paintOverChildren lights the mark on hover the way it
            //  already did for a modulation drag (see hover_).
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setDockOutline (bool enabled)
        {
            dockOutline_ = enabled;
            repaint();
        }

        void resized() override
        {
            auto r = getLocalBounds();

            //  The chip form: the cell draws the name and the state word, and
            //  the pill/square the dial-less form would draw is not there at all.
            if (chip_)
            {
                caption_.setBounds ({});
                sw_.setBounds ({});
                return;
            }

            caption_.setBounds (r.removeFromBottom (osui::metrics::kKnobLabel));
            // Match the knob's footprint so a row of knobs and switches shares
            // one baseline and one height. Vital's pill is a strip rather than a
            // circle, but the row still has to read as one row.
            sw_.setBounds (r);
        }

        void syncFromEngine()
        {
            // The button is hidden. Its repaint cannot refresh the visible tick
            // or chip when a preset or external parameter write changes it.
            const bool before = sw_.getToggleState();
            sw_.syncFromEngine();
            if (before != sw_.getToggleState())
                repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                showMenu (this);
        }

        // The left button toggles the switch.
        //
        // It has to be done here rather than by the button: the button is
        // hidden (see the constructor) and JUCE's hit testing skips hidden
        // children, so it can never receive the click that would toggle it.
        // setToggleState with sendNotification runs the button's own
        // notifyClick -> onClick, which is the *only* place the engine is
        // written - a second copy of that logic here would be one more thing
        // to keep in step with syncFromEngine.
        //
        // The two bail-outs are JUCE Button's own: a right click belongs to
        // the modulation menu opened in mouseDown, and a press that is
        // released off the cell (dragged away, or a drop gesture) is not a
        // click. Without the second one, dragging a modulator onto a switch
        // would flip it on the way out.
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() || e.mouseWasDraggedSinceMouseDown()
                || ! getLocalBounds().contains (e.getPosition()))
                return;

            sw_.setToggleState (! sw_.getToggleState(), juce::sendNotification);
            repaint();
        }

        //  The chip form, for the FX band's single-row layout. A switch is a
        //  square and a word under it; in a 34px row that square is 14px of
        //  nothing beside three chips that each say a name and a number. So the
        //  chip says the state in the parameter's own word instead - the same
        //  table stateWord() reads for the pill.
        void setChipMode (bool on)
        {
            if (on == chip_)
                return;

            chip_ = on;
            caption_.setVisible (! on);
            resized();
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            if (! chip_)
                return;

            auto r = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (osui::kWidgetBg);
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (accent_.withAlpha ((dropHot() || hover_) ? 0.60f : 0.34f));
            g.drawRoundedRectangle (r, 3.0f, 1.0f);

            auto box = getLocalBounds().reduced (4, 2);
            auto nameRow = box.removeFromTop (11);

            g.setColour (osui::kBodyText);
            g.setFont (osui::labelFont (7.0f));
            g.drawText (caption_.getText(), nameRow, juce::Justification::centred, false);

            const bool on = sw_.getToggleState();
            //  "OFF" is a reading, not a disabled label - at 0.55 of bodyText it
            //  was the least legible word on any page that has one (2.1:1 on
            //  kWidgetBg). kOffText is the slot that means exactly this.
            g.setColour (on ? accent_.brighter (0.10f) : osui::kOffText);
            g.setFont (osui::valueFont (9.5f));
            g.drawText (stateWord (on), box, juce::Justification::centred, false);
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            //  A chip says the state in words; the pill and the tick are the
            //  dial-less form's marks and have no room here.
            if (chip_)
                return;

            //  Pointer hover lights the mark the way a modulator hovering over
            //  the cell does (dropHot): the same brighter fill, so the two
            //  "something is here" answers are one drawing rather than two.
            const bool hot = dropHot() || hover_;

            const bool on = sw_.getToggleState();
            auto r = getLocalBounds();
            r.removeFromBottom (osui::metrics::kKnobLabel);

            // Same strip Vital uses: full cell width, inset so it does not touch
            // its neighbours, and rounded by half its height.
            auto pill = r.reduced (juce::jmax (2, r.getWidth() / 12),
                                   juce::jmax (2, r.getHeight() / 6)).toFloat();
            const float corner = pill.getHeight() * 0.5f;

            // ---- neumorphic path --------------------------------------------
            //  A switch is a small mark, not a slab of colour.
            //
            //  It used to be a full-cell rounded slab carrying the word On/Off,
            //  which made it the same drawing as the lit segment of a chooser:
            //  both are a filled rounded rectangle in the accent. That is the
            //  one thing on this page a switch must not look like - "which of
            //  these three" and "is this on" are different questions, and the
            //  eye was being asked to tell them apart by width alone. Measured
            //  on the OSC page, the On slab is 35x25 logical against the lit
            //  WAVETABLE segment's 82x33; side by side in one row (MIDI TRACK
            //  next to QUANT's key preview) they read as one family.
            //
            //  A square with a tick in it is the two things a chooser can never
            //  be, and the size is capped rather than derived from the cell, so
            //  a switch in a settled row, one in a group row and one in the
            //  dock all read as the same control at the same weight.
            if (neu::on() && ! eqMode_)
            {
                const float side = juce::jmin (r.getWidth(), r.getHeight());
                const float boxSide = juce::jlimit (14.0f, 26.0f, side * 0.62f);
                const auto box = juce::Rectangle<float> (boxSide, boxSide)
                                     .withCentre (r.toFloat().getCentre());
                const float boxCorner = boxSide * 0.30f;

                if (on)
                {
                    juce::Colour fill = accent_;
                    if (hot)
                        fill = fill.brighter (0.10f);

                    neu::raised (g, box, boxCorner, fill, 0.5f);

                    // The tick, stroked rather than set in a font: it has to
                    // scale with the box, and a glyph would need a font size
                    // that lands on a whole pixel at every one of them.
                    const float s = boxSide;
                    juce::Path tick;
                    tick.startNewSubPath (box.getX() + s * 0.27f, box.getY() + s * 0.52f);
                    tick.lineTo (box.getX() + s * 0.43f, box.getY() + s * 0.69f);
                    tick.lineTo (box.getX() + s * 0.75f, box.getY() + s * 0.31f);
                    // The tick sits on `fill`, which is the switch's accent and
                    // therefore a colour the skin owns: a pale accent needs a
                    // dark tick, not a white one that would vanish into it.
                    g.setColour (ostheme::inkOn (fill, juce::Colours::white));
                    g.strokePath (tick, juce::PathStrokeType (juce::jmax (1.6f, s * 0.115f),
                                                              juce::PathStrokeType::curved,
                                                              juce::PathStrokeType::rounded));
                }
                else
                {
                    // The empty socket, so an off switch still reads as a
                    // control rather than as a smudge - the same argument the
                    // LED sockets are drawn with (insetDisc is its round twin).
                    juce::Colour well = osui::kWidgetBg;
                    if (hot)
                        well = well.brighter (0.06f);

                    neu::inset (g, box, boxCorner, well, 0.45f);
                    if (dockOutline_)
                    {
                        g.setColour (hot ? accent_.withAlpha (0.72f) : osui::kBodyText.withAlpha (0.36f));
                        g.drawRoundedRectangle (box.reduced (0.5f), boxCorner, 1.0f);
                    }
                }

                moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
                return;
            }

            juce::Colour fill = on ? accent_ : osui::kArcUnselect;
            if (hot)
                fill = fill.brighter (0.25f);

            g.setColour (fill.withAlpha (on ? 1.0f : 0.75f));
            g.fillRoundedRectangle (pill, corner);

            g.setColour (on ? accent_.brighter (0.6f) : osui::kBody);
            g.drawRoundedRectangle (pill, corner, 1.2f);

            // The word. Vital's own wording, read off the parameter's label
            // table rather than assumed, so a two-state control with unusual
            // names (view_2d is Off/On, but "midi_track" and friends could
            // differ) still says the right thing.
            const juce::String word = stateWord (on);
            if (word.isNotEmpty())
            {
                g.setColour (on ? (eqMode_ ? ostheme::inkOn (fill, juce::Colours::white) : juce::Colour (osui::kPageBg)) : juce::Colour (osui::kBodyText));
                g.setFont (osui::labelFont (juce::jmin (11.0f, pill.getHeight() * 0.62f)));
                g.drawFittedText (word, pill.toNearestInt(), juce::Justification::centred, 1, 0.6f);
            }

            moddrag::paintDropMark (g, getLocalBounds(), dropHot(), dropHint(), dropAccent());
        }

        //  Pointer hover: the same event the chip and the pill light from, so
        //  both forms answer the pointer. The cell itself is the hit target
        //  (sw_ is hidden and the caption passes clicks through).
        void mouseEnter (const juce::MouseEvent& e) override
        {
            if (! hover_)
            {
                hover_ = true;
                repaint();
            }
            juce::Component::mouseEnter (e);
        }

        void mouseExit (const juce::MouseEvent& e) override
        {
            if (hover_)
            {
                hover_ = false;
                repaint();
            }
            juce::Component::mouseExit (e);
        }

    private:
        // "Off" / "On" from the parameter's own lookup table, falling back to
        // the numeric state when a table is missing.
        //
        // `string_lookup` is a bare `const std::string*` into a NULL-terminated
        // table rather than a container, so the index is bounds-checked against
        // the parameter's own range before it is dereferenced.
        juce::String stateWord (bool on) const
        {
            const int index = on ? 1 : 0;
            if (midMode_ && ! on)
                return "Bell";
            if (details_ != nullptr && details_->string_lookup != nullptr
                && index <= juce::roundToInt (details_->max - details_->min))
                return juce::String (details_->string_lookup[index]);

            return on ? "On" : "Off";
        }

        ostheme::ThemeColour accent_;
        bool eqMode_ = false, midMode_ = false;
        ControlSwitch sw_;
        juce::Label caption_;
        const vital::ValueDetails* details_ = nullptr;
        bool dockOutline_ = false;
        bool chip_ = false;     // see setChipMode
        bool hover_ = false;    // pointer is over the cell (see mouseEnter)
    };
}
