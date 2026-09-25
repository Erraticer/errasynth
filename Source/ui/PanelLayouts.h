#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <initializer_list>
#include <string>
#include <vector>

// ============================================================================
//  Panel layouts.
//
//  Every control in this editor is generated from the engine's parameter table,
//  but that table is alphabetical and has no idea which controls belong
//  together: it lists "destination" next to "detune power" and puts "phase"
//  between "pan" and "random phase". This file supplies the missing half - for
//  each module, which parameters form a functional group and in what order they
//  should be read.
//
//  The grouping follows vital's own panels, and vital's panels follow signal
//  flow: pitch and level first, the waveform in the middle, unison and morphing
//  after it, routing at the end. A parameter that is not named here still gets a
//  control - it lands in the panel's trailing "MORE" group - so a layout change
//  can never lose one.
// ============================================================================
namespace osui
{
    struct GroupSpec
    {
        juce::String title;                 // caption above the row; may be empty
        std::vector<std::string> params;
        int columns = 0;                    // 0 = let the panel pick
    };

    using Layout = std::vector<GroupSpec>;

    inline std::vector<std::string> withPrefix (const std::string& prefix,
                                                std::initializer_list<const char*> tails)
    {
        std::vector<std::string> out;
        out.reserve (tails.size());
        for (const char* tail : tails)
            out.push_back (prefix + tail);
        return out;
    }

    // ---- sound sources ------------------------------------------------------

    inline Layout oscLayout (int index)
    {
        const std::string p = "osc_" + std::to_string (index) + "_";
        return {
            { "PITCH / LEVEL",
              withPrefix (p, { "transpose", "tune", "transpose_quantize", "midi_track",
                               "level", "pan" }), 6 },
            { "WAVETABLE",
              withPrefix (p, { "wave_frame", "frame_spread" }), 2 },
            { "UNISON",
              withPrefix (p, { "unison_voices", "unison_detune", "detune_power", "detune_range",
                               "stack_style", "unison_blend", "stereo_spread",
                               "spectral_unison" }), 8 },
            { "MORPH",
              withPrefix (p, { "spectral_morph_amount", "spectral_morph_type", "spectral_morph_spread",
                               "distortion_amount", "distortion_type", "distortion_spread",
                               "distortion_phase" }), 7 },
            { "PHASE / ROUTING",
              withPrefix (p, { "phase", "random_phase", "destination" }), 3 },
        };
    }

    // The wavetable view options change what the editor draws, not what the
    // engine plays, so they live on the global page instead of taking a row on
    // every oscillator panel - three panels' worth of room for two switches.
    inline Layout displayLayout()
    {
        Layout out;
        for (int i = 1; i <= 3; ++i)
        {
            const std::string p = "osc_" + std::to_string (i) + "_";
            out.push_back ({ "OSC " + std::to_string (i),
                             withPrefix (p, { "view_2d", "smooth_interpolation" }), 2 });
        }
        return out;
    }

    inline Layout sampleLayout()
    {
        const std::string p = "sample_";
        return {
            { "PITCH / LEVEL",
              withPrefix (p, { "transpose", "tune", "transpose_quantize", "level", "pan" }), 5 },
            { "PLAYBACK",
              withPrefix (p, { "keytrack", "loop", "bounce", "random_phase" }), 4 },
            { "ROUTING", withPrefix (p, { "destination" }), 1 },
        };
    }

    // ---- filters ------------------------------------------------------------

    inline Layout filterLayout (const std::string& prefix, bool hasSerialInput = true)
    {
        Layout out {
            // The model and style pair is what vital puts on the two < > browser
            // buttons in its own filter panel; as dropdowns they need room.
            { "TYPE",    withPrefix (prefix, { "style", "model" }), 2 },
            { "CUTOFF",  withPrefix (prefix, { "cutoff", "resonance" }), 2 },
            { "MIX",     withPrefix (prefix, { "mix", "blend", "blend_transpose" }), 3 },
            { "DRIVE / KEYTRACK", withPrefix (prefix, { "drive", "keytrack" }), 2 },
            { "FORMANT", withPrefix (prefix, { "formant_x", "formant_y", "formant_transpose",
                                               "formant_resonance", "formant_spread" }), 5 },
        };

        // The "route the other filter into this one" button - vital's FIL2/FIL3.
        //
        // Only filters 1 and 2 have it. Nothing here is a typo: the engine's
        // parameter *table* lists 807 names but only 785 of them are created as
        // controls, and a module the engine does not instantiate is exactly what
        // the difference is. Three of the twenty-two are filter routing:
        // `filter_fx_filter_input`, and the twelve legacy `filter_N_oscM_input` /
        // `filter_N_sample_input` pairs that only `load_save.cpp` still reads when
        // migrating an old file. Naming one of those in a layout is silent - the
        // group comes up empty and the panel just looks poor - so the twelve are
        // deliberately not named anywhere, and this one is asked for only where
        // it exists. `tools/param_coverage.py --live` is the check that catches
        // a layout naming a table-only parameter; the offline report cannot,
        // because it parses the table.
        if (hasSerialInput)
            out.push_back ({ "SERIAL", withPrefix (prefix, { "filter_input" }), 1 });

        return out;
    }

    // ---- modulators ---------------------------------------------------------

    inline Layout envLayout (int index)
    {
        const std::string p = "env_" + std::to_string (index) + "_";
        return {
            // Same six knobs vital draws along the bottom of its envelope panel,
            // then the three curve powers that shape them.
            { "SHAPE",
              withPrefix (p, { "delay", "attack", "hold", "decay", "sustain", "release" }), 6 },
            { "CURVE",
              withPrefix (p, { "attack_power", "decay_power", "release_power" }), 3 },
        };
    }

    inline Layout lfoLayout (int index)
    {
        const std::string p = "lfo_" + std::to_string (index) + "_";
        // Three groups, not four: a panel is only ~300px tall once its tab has
        // two rows of them, and every extra group costs a caption row that the
        // knobs then have to give up. Grouping is still by function.
        return {
            { "RATE",  withPrefix (p, { "sync_type", "sync", "tempo", "frequency" }), 4 },
            { "SHAPE", withPrefix (p, { "phase", "smooth_mode", "smooth_time", "stereo" }), 4 },
            { "FADE / KEYTRACK", withPrefix (p, { "delay_time", "fade_time",
                                                  "keytrack_transpose", "keytrack_tune" }), 4 },
        };
    }

    inline Layout randomLayout (int index)
    {
        const std::string p = "random_" + std::to_string (index) + "_";
        return {
            { "RATE",     withPrefix (p, { "sync_type", "sync", "tempo", "frequency" }), 4 },
            { "STYLE",    withPrefix (p, { "style", "stereo" }), 2 },
            { "KEYTRACK", withPrefix (p, { "keytrack_transpose", "keytrack_tune" }), 2 },
        };
    }

    // ---- effects ------------------------------------------------------------
    //  Each effect is grouped the way its own panel reads: rate first, then the
    //  thing it modulates, then the filter and the dry/wet.

    inline Layout chorusLayout()
    {
        const std::string p = "chorus_";
        return {
            { "RATE",     withPrefix (p, { "sync", "tempo", "frequency" }), 3 },
            { "DELAY",    withPrefix (p, { "delay_1", "delay_2" }), 2 },
            { "FEEDBACK", withPrefix (p, { "feedback", "cutoff" }), 2 },
            { "VOICES",   withPrefix (p, { "voices", "mod_depth", "spread" }), 3 },
            { "MIX",      withPrefix (p, { "dry_wet" }), 1 },
        };
    }

    inline Layout delayLayout()
    {
        const std::string p = "delay_";
        return {
            { "TIME",     withPrefix (p, { "sync", "tempo", "frequency", "feedback" }), 4 },
            { "AUX",      withPrefix (p, { "aux_sync", "aux_tempo", "aux_frequency" }), 3 },
            { "FILTER",   withPrefix (p, { "filter_cutoff", "filter_spread" }), 2 },
            { "STYLE / MIX", withPrefix (p, { "style", "dry_wet" }), 2 },
        };
    }

    inline Layout reverbLayout()
    {
        const std::string p = "reverb_";
        return {
            { "SIZE",     withPrefix (p, { "size", "decay_time", "delay", "stereo_width" }), 4 },
            { "CHORUS",   withPrefix (p, { "chorus_amount", "chorus_frequency" }), 2 },
            { "PRE FILTER", withPrefix (p, { "pre_low_cutoff", "pre_high_cutoff" }), 2 },
            { "LOW SHELF",  withPrefix (p, { "low_shelf_cutoff", "low_shelf_gain" }), 2 },
            { "HIGH SHELF", withPrefix (p, { "high_shelf_cutoff", "high_shelf_gain" }), 2 },
            { "MIX",      withPrefix (p, { "dry_wet" }), 1 },
        };
    }

    // The frequency shifter is the one effect Vital does not ship, added by the
    // OpenSynth fork (and reached from Serum 2's Bode module). It reads in the
    // same order as the hardware it is named after: how far to shift and over
    // what range, then how the two channels relate, then the delay that feeds
    // the shifted signal back into the network, then the output trim.
    //
    // Four groups rather than six. A panel's height is shared out over as many
    // grid rows as its groups need, so packing the eleven controls into four
    // single-row groups is what keeps the knobs at a readable size on a page
    // that now holds nine effects.
    inline Layout frequencyShifterLayout()
    {
        const std::string p = "frequency_shifter_";
        return {
            { "SHIFT",  withPrefix (p, { "shift", "range" }), 2 },
            { "STEREO", withPrefix (p, { "direction", "width", "mono_input" }), 3 },
            { "DELAY",  withPrefix (p, { "delay", "feedback", "delay_balance", "blur" }), 4 },
            { "OUTPUT", withPrefix (p, { "dry_wet", "level" }), 2 },
        };
    }

    inline Layout distortionLayout()
    {
        const std::string p = "distortion_";
        return {
            { "DRIVE",  withPrefix (p, { "type", "drive" }), 2 },
            { "FILTER", withPrefix (p, { "filter_cutoff", "filter_resonance",
                                         "filter_blend", "filter_order" }), 4 },
            { "MIX",    withPrefix (p, { "mix" }), 1 },
        };
    }

    inline Layout phaserLayout()
    {
        const std::string p = "phaser_";
        return {
            { "RATE",  withPrefix (p, { "sync", "tempo", "frequency" }), 3 },
            { "SHAPE", withPrefix (p, { "center", "mod_depth", "feedback",
                                        "phase_offset", "blend" }), 5 },
            { "MIX",   withPrefix (p, { "dry_wet" }), 1 },
        };
    }

    inline Layout flangerLayout()
    {
        const std::string p = "flanger_";
        return {
            { "RATE",  withPrefix (p, { "sync", "tempo", "frequency" }), 3 },
            { "SHAPE", withPrefix (p, { "center", "mod_depth", "feedback", "phase_offset" }), 4 },
            { "MIX",   withPrefix (p, { "dry_wet" }), 1 },
        };
    }

    inline Layout compressorLayout()
    {
        const std::string p = "compressor_";
        // A three-band compressor: every band carries the same five controls.
        return {
            { "GLOBAL", withPrefix (p, { "enabled_bands", "attack", "release", "mix" }), 4 },
            { "LOW",    withPrefix (p, { "low_lower_threshold", "low_lower_ratio",
                                         "low_upper_threshold", "low_upper_ratio",
                                         "low_gain" }), 5 },
            { "MID",    withPrefix (p, { "band_lower_threshold", "band_lower_ratio",
                                         "band_upper_threshold", "band_upper_ratio",
                                         "band_gain" }), 5 },
            { "HIGH",   withPrefix (p, { "high_lower_threshold", "high_lower_ratio",
                                         "high_upper_threshold", "high_upper_ratio",
                                         "high_gain" }), 5 },
        };
    }

    inline Layout equalizerLayout()
    {
        const std::string p = "eq_";
        return {
            { "LOW",  withPrefix (p, { "low_mode", "low_cutoff", "low_resonance", "low_gain" }), 4 },
            { "MID",  withPrefix (p, { "band_mode", "band_cutoff", "band_resonance", "band_gain" }), 4 },
            { "HIGH", withPrefix (p, { "high_mode", "high_cutoff", "high_resonance", "high_gain" }), 4 },
        };
    }

    // ---- voice / global -----------------------------------------------------

    inline Layout voiceLayout()
    {
        return {
            { "VOICES",   { "polyphony", "velocity_track", "voice_priority", "voice_override" }, 4 },
            { "TUNING",   { "voice_transpose", "voice_tune", "voice_amplitude", "pitch_bend_range" }, 4 },
            { "STEREO",   { "stereo_mode", "stereo_routing" }, 2 },
        };
    }

    inline Layout portamentoLayout()
    {
        return {
            { "GLIDE", { "portamento_time", "portamento_slope", "portamento_scale",
                         "portamento_force", "legato" }, 5 },
        };
    }

    inline Layout macroLayout()
    {
        return { { "MACROS", { "macro_control_1", "macro_control_2",
                               "macro_control_3", "macro_control_4" }, 4 } };
    }

    inline Layout wheelsLayout()
    {
        return { { "WHEELS", { "pitch_wheel", "mod_wheel" }, 2 } };
    }

    inline Layout globalLayout()
    {
        return {
            { "OUTPUT", { "volume", "bypass" }, 2 },
            { "SYSTEM", { "beats_per_minute", "oversampling", "mpe_enabled",
                          "effect_chain_order", "view_spectrogram" }, 5 },
        };
    }
}
