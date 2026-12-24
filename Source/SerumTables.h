// Transplanted from the serum2vital tables (GPLv3, Ben Tesser) -- serum_params.py
// / serum1.py / mapping.py / serum_tables.py.  Maintained by hand from here on.
//
// This file is NOT generated from this repository, whatever the upstream
// banner it was copied from used to say: the gen_serum_tables.py that produced
// the Python tables lives in serum2vital/tools, writes serum_tables.py, and has
// never heard of this header.  So everything the ErraSynth fork adds - the
// frequency shifter's parameters, its slot in the effect order, the mappings for
// Serum 2's Bode module - is written here by hand and has to be kept in step
// with Source/FxpVitalFx.h and Source/FxpVitalFx2.h by whoever changes them.
#pragma once
#include <cstring>
#include <string>
#include <vector>

namespace serum_tables
{
    constexpr int kNumParams = 299;
    inline const char* const kParamNames[] = {
        "MasterVol",
        "A Vol",
        "A Pan",
        "A Octave",
        "A Semi",
        "A Fine",
        "A Unison",
        "A UniDet",
        "A UniBlend",
        "A Warp",
        "A CoarsePit",
        "A WTPos",
        "A RandPhase",
        "A Phase",
        "B Vol",
        "B Pan",
        "B Octave",
        "B Semi",
        "B Fine",
        "B Unison",
        "B UniDet",
        "B UniBlend",
        "B Warp",
        "B CoarsePit",
        "B WTPos",
        "B RandPhase",
        "B Phase",
        "Noise Level",
        "Noise Pitch",
        "Noise Fine",
        "Noise Pan",
        "Noise RandPhase",
        "Noise Phase",
        "Sub Osc Level",
        "Sub Osc Pan",
        "Env1 Atk",
        "Env1 Hold",
        "Env1 Dec",
        "Env1 Sus",
        "Env1 Rel",
        "OscA>Fil",
        "OscB>Fil",
        "OscN>Fil",
        "OscS>Fil",
        "Fil Type",
        "Fil Cutoff",
        "Fil Reso",
        "Fil Driv",
        "Fil Var",
        "Fil Mix",
        "Fil Stereo",
        "Env2 Atk",
        "Env2 Hld",
        "Env2 Dec",
        "Env2 Sus",
        "Env2 Rel",
        "Env3 Atk",
        "Env3 Hld",
        "Env3 Dec",
        "Env3 Sus",
        "Env3 Rel",
        "LFO1Rate",
        "LFO2Rate",
        "LFO3Rate",
        "LFO4Rate",
        "PortTime",
        "PortCurve",
        "Chaos1 BPM",
        "Chaos2 BPM",
        "Chaos1 Rate",
        "Chaos2 Rate",
        "A curve1",
        "D curve1",
        "R curve1",
        "A curve2",
        "D curve2",
        "R curve2",
        "A curve3",
        "D curve3",
        "R curve3",
        "Mast.Tun",
        "Verb Wet",
        "VerbSize",
        "VerbDecay",
        "VerbLoCt",
        "VerbSpinRate",
        "VerbHiCt",
        "VerbSpinDepth",
        "EQ FrqL",
        "EQ FrqH",
        "EQ Q L",
        "EQ Q H",
        "EQ VolL",
        "EQ VolH",
        "EQ TypL",
        "EQ TypH",
        "Dist_Wet",
        "Dist_Drv",
        "Dist_L/B/H",
        "Dist_Mode",
        "Dist_Freq",
        "Dist_BW",
        "Dist_PrePost",
        "Flg_Wet",
        "Flg_BPM_Sync",
        "Flg_Rate",
        "Flg_Dep",
        "Flg_Feed",
        "Flg_Stereo",
        "Phs_Wet",
        "Phs_BPM_Sync",
        "Phs_Rate",
        "Phs_Dpth",
        "Phs_Frq",
        "Phs_Feed",
        "Phs_Stereo",
        "Cho_Wet",
        "Cho_BPM_Sync",
        "Cho_Rate",
        "Cho_Dly",
        "Cho_Dly2",
        "Cho_Dep",
        "Cho_Feed",
        "Cho_Filt",
        "Dly_Wet",
        "Dly_Freq",
        "Dly_BW",
        "Dly_BPM_Sync",
        "Dly_Link",
        "Dly_TimL",
        "Dly_TimR",
        "Dly_Mode",
        "Dly_Feed",
        "Dly_Off L",
        "Dly_Off R",
        "Cmp_Thr",
        "Cmp_Rat",
        "Cmp_Att",
        "Cmp_Rel",
        "CmpGain",
        "CmpMBnd",
        "FX Fil Wet",
        "FX Fil Type",
        "FX Fil Freq",
        "FX Fil Reso",
        "FX Fil Drive",
        "FX Fil Var",
        "Hyp_Wet",
        "Hyp_Rate",
        "Hyp_Detune",
        "Hyp_Unison",
        "Hyp_Retrig",
        "HypDim_Size",
        "HypDim_Mix",
        "Dist Enable",
        "Flg Enable",
        "Phs Enable",
        "Cho Enable",
        "Dly Enable",
        "Comp Enable",
        "Rev Enable",
        "EQ Enable",
        "FX Fil Enable",
        "Hyp Enable",
        "OscAPitchTrack",
        "OscBPitchTrack",
        "Bend U",
        "Bend D",
        "WarpOscA",
        "WarpOscB",
        "SubOscShape",
        "SubOscOctave",
        "A Uni LR",
        "B Uni LR",
        "A Uni Warp",
        "B Uni Warp",
        "A Uni WTPos",
        "B Uni WTPos",
        "A Uni Stack",
        "B Uni Stack",
        "Mod 1 amt",
        "Mod 1 out",
        "Mod 2 amt",
        "Mod 2 out",
        "Mod 3 amt",
        "Mod 3 out",
        "Mod 4 amt",
        "Mod 4 out",
        "Mod 5 amt",
        "Mod 5 out",
        "Mod 6 amt",
        "Mod 6 out",
        "Mod 7 amt",
        "Mod 7 out",
        "Mod 8 amt",
        "Mod 8 out",
        "Mod 9 amt",
        "Mod 9 out",
        "Mod10 amt",
        "Mod10 out",
        "Mod11 amt",
        "Mod11 out",
        "Mod12 amt",
        "Mod12 out",
        "Mod13 amt",
        "Mod13 out",
        "Mod14 amt",
        "Mod14 out",
        "Mod15 amt",
        "Mod15 out",
        "Mod16 amt",
        "Mod16 out",
        "Osc A On",
        "Osc B On",
        "Osc N On",
        "Osc S On",
        "Filter On",
        "Mod Wheel",
        "Macro 1",
        "Macro 2",
        "Macro 3",
        "Macro 4",
        "Amp.",
        "LFO1 smooth",
        "LFO2 smooth",
        "LFO3 smooth",
        "LFO4 smooth",
        "Pitch Bend",
        "Mod17 amt",
        "Mod17 out",
        "Mod18 amt",
        "Mod18 out",
        "Mod19 amt",
        "Mod19 out",
        "Mod20 amt",
        "Mod20 out",
        "Mod21 amt",
        "Mod21 out",
        "Mod22 amt",
        "Mod22 out",
        "Mod23 amt",
        "Mod23 out",
        "Mod24 amt",
        "Mod24 out",
        "Mod25 amt",
        "Mod25 out",
        "Mod26 amt",
        "Mod26 out",
        "Mod27 amt",
        "Mod27 out",
        "Mod28 amt",
        "Mod28 out",
        "Mod29 amt",
        "Mod29 out",
        "Mod30 amt",
        "Mod30 out",
        "Mod31 amt",
        "Mod31 out",
        "Mod32 amt",
        "Mod32 out",
        "LFO5Rate",
        "LFO6Rate",
        "LFO7Rate",
        "LFO8Rate",
        "LFO5 smooth",
        "LFO6 smooth",
        "LFO7 smooth",
        "LFO8 smooth",
        "FXFil Pan",
        "Comp_Wet",
        "CompMB L",
        "CompMB M",
        "CompMB H",
        "LFO1 Rise",
        "LFO2 Rise",
        "LFO3 Rise",
        "LFO4 Rise",
        "LFO5 Rise",
        "LFO6 Rise",
        "LFO7 Rise",
        "LFO8 Rise",
        "LFO1 Delay",
        "LFO2 Delay",
        "LFO3 Delay",
        "LFO4 Delay",
        "LFO5 Delay",
        "LFO6 Delay",
        "LFO7 Delay",
        "LFO8 Delay",
        "FX Dist Level",
        "FX Flg Level",
        "FX Phaser Level",
        "FX Chorus Level",
        "FX Delay Level",
        "FX Comp Level",
        "FX Reverb Level",
        "FX DimExp Level",
        "FX Filter Level",
        "FX Hyper Level",
    };

    // display range + factory default, for normalised -> display conversion
    struct ParamRange { float lo, hi, def; };
    inline const ParamRange kParamRanges[] = {
        { 0.0f, 100.0f, 70.0f },   // MasterVol
        { 0.0f, 100.0f, 75.0f },   // A Vol
        { -50.0f, 50.0f, 0.0f },   // A Pan
        { -4.0f, 4.0f, 0.0f },   // A Octave
        { -12.0f, 12.0f, 0.0f },   // A Semi
        { -100.0f, 100.0f, 0.0f },   // A Fine
        { 0.0f, 16.0f, 0.0f },   // A Unison
        { 0.0f, 1.0f, 0.5f },   // A UniDet
        { 0.0f, 100.0f, 75.0f },   // A UniBlend
        { 0.0f, 1.0f, 0.0f },   // A Warp
        { 0.0f, 1.0f, 0.5f },   // A CoarsePit
        { 1.0f, 256.0f, 1.0f },   // A WTPos
        { 0.0f, 100.0f, 100.0f },   // A RandPhase
        { 0.0f, 1.0f, 0.5f },   // A Phase
        { 0.0f, 100.0f, 75.0f },   // B Vol
        { -50.0f, 50.0f, 0.0f },   // B Pan
        { -4.0f, 4.0f, 0.0f },   // B Octave
        { -12.0f, 12.0f, 0.0f },   // B Semi
        { -100.0f, 100.0f, 0.0f },   // B Fine
        { 0.0f, 16.0f, 0.0f },   // B Unison
        { 0.0f, 1.0f, 0.5f },   // B UniDet
        { 0.0f, 100.0f, 75.0f },   // B UniBlend
        { 0.0f, 1.0f, 0.0f },   // B Warp
        { 0.0f, 1.0f, 0.5f },   // B CoarsePit
        { 1.0f, 256.0f, 1.0f },   // B WTPos
        { 0.0f, 100.0f, 100.0f },   // B RandPhase
        { 0.0f, 1.0f, 0.5f },   // B Phase
        { 0.0f, 100.0f, 25.0f },   // Noise Level
        { 0.0f, 100.0f, 50.0f },   // Noise Pitch
        { -1.0f, 1.0f, 0.0f },   // Noise Fine
        { -50.0f, 50.0f, 0.0f },   // Noise Pan
        { 0.0f, 100.0f, 0.0f },   // Noise RandPhase
        { 0.0f, 100.0f, 0.0f },   // Noise Phase
        { 0.0f, 100.0f, 75.0f },   // Sub Osc Level
        { -50.0f, 50.0f, 0.0f },   // Sub Osc Pan
        { 0.0f, 1.0f, 0.11f },   // Env1 Atk
        { 0.0f, 1.0f, 0.0f },   // Env1 Hold
        { 0.0f, 1.0f, 0.5f },   // Env1 Dec
        { 0.0f, 1.0f, 1.0f },   // Env1 Sus
        { 0.0f, 1.0f, 0.215f },   // Env1 Rel
        { 0.0f, 1.0f, 1.0f },   // OscA>Fil
        { 0.0f, 1.0f, 0.0f },   // OscB>Fil
        { 0.0f, 1.0f, 0.0f },   // OscN>Fil
        { 0.0f, 1.0f, 0.0f },   // OscS>Fil
        { 0.0f, 1.0f, 0.0113636f },   // Fil Type
        { 0.0f, 1.0f, 0.5f },   // Fil Cutoff
        { 0.0f, 100.0f, 10.0f },   // Fil Reso
        { 0.0f, 100.0f, 0.0f },   // Fil Driv
        { 0.0f, 100.0f, 0.0f },   // Fil Var
        { 0.0f, 100.0f, 100.0f },   // Fil Mix
        { 0.0f, 100.0f, 50.0f },   // Fil Stereo
        { 0.0f, 1.0f, 0.11f },   // Env2 Atk
        { 0.0f, 1.0f, 0.0f },   // Env2 Hld
        { 0.0f, 1.0f, 0.5f },   // Env2 Dec
        { 0.0f, 100.0f, 100.0f },   // Env2 Sus
        { 0.0f, 1.0f, 0.215f },   // Env2 Rel
        { 0.0f, 1.0f, 0.11f },   // Env3 Atk
        { 0.0f, 1.0f, 0.0f },   // Env3 Hld
        { 0.0f, 1.0f, 0.5f },   // Env3 Dec
        { 0.0f, 100.0f, 100.0f },   // Env3 Sus
        { 0.0f, 1.0f, 0.215f },   // Env3 Rel
        { 0.0f, 1.0f, 0.5f },   // LFO1Rate
        { 0.0f, 1.0f, 0.5f },   // LFO2Rate
        { 0.0f, 1.0f, 0.5f },   // LFO3Rate
        { 0.0f, 1.0f, 0.5f },   // LFO4Rate
        { 0.0f, 1.0f, 0.0f },   // PortTime
        { -100.0f, 100.0f, 0.0f },   // PortCurve
        { 0.0f, 1.0f, 0.0f },   // Chaos1 BPM
        { 0.0f, 1.0f, 0.0f },   // Chaos2 BPM
        { 0.0f, 1.0f, 0.251189f },   // Chaos1 Rate
        { 0.0f, 1.0f, 0.251189f },   // Chaos2 Rate
        { 0.0f, 100.0f, 50.0f },   // A curve1
        { 0.0f, 100.0f, 67.0f },   // D curve1
        { 0.0f, 100.0f, 67.0f },   // R curve1
        { 0.0f, 100.0f, 50.0f },   // A curve2
        { 0.0f, 100.0f, 67.0f },   // D curve2
        { 0.0f, 100.0f, 67.0f },   // R curve2
        { 0.0f, 100.0f, 50.0f },   // A curve3
        { 0.0f, 100.0f, 67.0f },   // D curve3
        { 0.0f, 100.0f, 67.0f },   // R curve3
        { 0.0f, 0.0f, 0.0f },   // Mast.Tun
        { 0.0f, 100.0f, 33.0f },   // Verb Wet
        { 0.0f, 100.0f, 33.0f },   // VerbSize
        { 0.8f, 12.0f, 2.144f },   // VerbDecay
        { 0.0f, 100.0f, 0.0f },   // VerbLoCt
        { 0.0f, 100.0f, 25.0f },   // VerbSpinRate
        { 0.0f, 100.0f, 50.0f },   // VerbHiCt
        { 0.0f, 100.0f, 20.0f },   // VerbSpinDepth
        { 0.0f, 1.0f, 0.333f },   // EQ FrqL
        { 0.0f, 1.0f, 0.666f },   // EQ FrqH
        { 0.0f, 100.0f, 60.0f },   // EQ Q L
        { 0.0f, 100.0f, 60.0f },   // EQ Q H
        { -24.0f, 24.0f, 0.0f },   // EQ VolL
        { -24.0f, 24.0f, 0.0f },   // EQ VolH
        { 0.0f, 1.0f, 0.0f },   // EQ TypL
        { 0.0f, 1.0f, 0.0f },   // EQ TypH
        { 0.0f, 100.0f, 100.0f },   // Dist_Wet
        { 0.0f, 100.0f, 25.0f },   // Dist_Drv
        { 0.0f, 100.0f, 0.0f },   // Dist_L/B/H
        { 0.0f, 1.0f, 0.0f },   // Dist_Mode
        { 0.0f, 1.0f, 0.5f },   // Dist_Freq
        { 0.0f, 1.0f, 0.5f },   // Dist_BW
        { 0.0f, 1.0f, 0.0f },   // Dist_PrePost
        { 0.0f, 100.0f, 100.0f },   // Flg_Wet
        { 0.0f, 1.0f, 0.0f },   // Flg_BPM_Sync
        { 0.0f, 1.0f, 0.25f },   // Flg_Rate
        { 0.0f, 100.0f, 100.0f },   // Flg_Dep
        { 0.0f, 100.0f, 50.0f },   // Flg_Feed
        { 0.0f, 360.0f, 180.0f },   // Flg_Stereo
        { 0.0f, 100.0f, 100.0f },   // Phs_Wet
        { 0.0f, 1.0f, 0.0f },   // Phs_BPM_Sync
        { 0.0f, 1.0f, 0.25f },   // Phs_Rate
        { 0.0f, 100.0f, 50.0f },   // Phs_Dpth
        { 0.0f, 1.0f, 0.5f },   // Phs_Frq
        { 0.0f, 100.0f, 80.0f },   // Phs_Feed
        { 0.0f, 360.0f, 180.0f },   // Phs_Stereo
        { 0.0f, 100.0f, 50.0f },   // Cho_Wet
        { 0.0f, 1.0f, 0.0f },   // Cho_BPM_Sync
        { 0.0f, 1.0f, 0.25f },   // Cho_Rate
        { 0.0f, 1.0f, 0.5f },   // Cho_Dly
        { 0.0f, 1.0f, 0.0f },   // Cho_Dly2
        { 0.0f, 1.0f, 1.0f },   // Cho_Dep
        { 0.0f, 1.0f, 0.1f },   // Cho_Feed
        { 0.0f, 1.0f, 0.5f },   // Cho_Filt
        { 0.0f, 100.0f, 30.0f },   // Dly_Wet
        { 0.0f, 1.0f, 0.5f },   // Dly_Freq
        { 0.8f, 8.2f, 6.8f },   // Dly_BW
        { 0.0f, 1.0f, 1.0f },   // Dly_BPM_Sync
        { 0.0f, 1.0f, 0.0f },   // Dly_Link
        { 0.0f, 1.0f, 0.625f },   // Dly_TimL
        { 0.0f, 1.0f, 0.625f },   // Dly_TimR
        { 0.0f, 1.0f, 0.0f },   // Dly_Mode
        { 0.0f, 100.0f, 40.0f },   // Dly_Feed
        { 0.0f, 1.0f, 0.5f },   // Dly_Off L
        { 0.0f, 1.0f, 0.5f },   // Dly_Off R
        { 0.0f, 1.0f, 0.5f },   // Cmp_Thr
        { 0.0f, 1.0f, 0.75f },   // Cmp_Rat
        { 0.0f, 1.0f, 0.3f },   // Cmp_Att
        { 0.0f, 1.0f, 0.3f },   // Cmp_Rel
        { 0.0f, 1.0f, 0.0f },   // CmpGain
        { 0.0f, 1.0f, 0.0f },   // CmpMBnd
        { 0.0f, 100.0f, 100.0f },   // FX Fil Wet
        { 0.0f, 1.0f, 0.0f },   // FX Fil Type
        { 0.0f, 1.0f, 0.5f },   // FX Fil Freq
        { 0.0f, 100.0f, 0.0f },   // FX Fil Reso
        { 0.0f, 100.0f, 0.0f },   // FX Fil Drive
        { 0.0f, 100.0f, 0.0f },   // FX Fil Var
        { 0.0f, 100.0f, 50.0f },   // Hyp_Wet
        { 0.0f, 1.0f, 0.4f },   // Hyp_Rate
        { 0.0f, 100.0f, 25.0f },   // Hyp_Detune
        { 0.0f, 1.0f, 0.571429f },   // Hyp_Unison
        { 0.0f, 1.0f, 0.0f },   // Hyp_Retrig
        { 0.0f, 100.0f, 50.0f },   // HypDim_Size
        { 0.0f, 100.0f, 0.0f },   // HypDim_Mix
        { 0.0f, 1.0f, 0.0f },   // Dist Enable
        { 0.0f, 1.0f, 0.0f },   // Flg Enable
        { 0.0f, 1.0f, 0.0f },   // Phs Enable
        { 0.0f, 1.0f, 0.0f },   // Cho Enable
        { 0.0f, 1.0f, 0.0f },   // Dly Enable
        { 0.0f, 1.0f, 0.0f },   // Comp Enable
        { 0.0f, 1.0f, 0.0f },   // Rev Enable
        { 0.0f, 1.0f, 0.0f },   // EQ Enable
        { 0.0f, 1.0f, 0.0f },   // FX Fil Enable
        { 0.0f, 1.0f, 0.0f },   // Hyp Enable
        { 0.0f, 1.0f, 1.0f },   // OscAPitchTrack
        { 0.0f, 1.0f, 1.0f },   // OscBPitchTrack
        { -24.0f, 24.0f, 2.0f },   // Bend U
        { -24.0f, 24.0f, -2.0f },   // Bend D
        { 0.0f, 1.0f, 0.0f },   // WarpOscA
        { 0.0f, 1.0f, 0.0f },   // WarpOscB
        { 0.0f, 1.0f, 0.0f },   // SubOscShape
        { -4.0f, 4.0f, 0.0f },   // SubOscOctave
        { 0.0f, 100.0f, 100.0f },   // A Uni LR
        { 0.0f, 100.0f, 100.0f },   // B Uni LR
        { -100.0f, 100.0f, 0.0f },   // A Uni Warp
        { -100.0f, 100.0f, 0.0f },   // B Uni Warp
        { -100.0f, 100.0f, 0.0f },   // A Uni WTPos
        { -100.0f, 100.0f, 0.0f },   // B Uni WTPos
        { 0.0f, 1.0f, 0.0f },   // A Uni Stack
        { 0.0f, 1.0f, 0.0f },   // B Uni Stack
        { -100.0f, 100.0f, 0.0f },   // Mod 1 amt
        { 0.0f, 100.0f, 100.0f },   // Mod 1 out
        { -100.0f, 100.0f, 0.0f },   // Mod 2 amt
        { 0.0f, 100.0f, 100.0f },   // Mod 2 out
        { -100.0f, 100.0f, 0.0f },   // Mod 3 amt
        { 0.0f, 100.0f, 100.0f },   // Mod 3 out
        { -100.0f, 100.0f, 0.0f },   // Mod 4 amt
        { 0.0f, 100.0f, 100.0f },   // Mod 4 out
        { -100.0f, 100.0f, 0.0f },   // Mod 5 amt
        { 0.0f, 100.0f, 100.0f },   // Mod 5 out
        { -100.0f, 100.0f, 0.0f },   // Mod 6 amt
        { 0.0f, 100.0f, 100.0f },   // Mod 6 out
        { -100.0f, 100.0f, 0.0f },   // Mod 7 amt
        { 0.0f, 100.0f, 100.0f },   // Mod 7 out
        { -100.0f, 100.0f, 0.0f },   // Mod 8 amt
        { 0.0f, 100.0f, 100.0f },   // Mod 8 out
        { -100.0f, 100.0f, 0.0f },   // Mod 9 amt
        { 0.0f, 100.0f, 100.0f },   // Mod 9 out
        { -100.0f, 100.0f, 0.0f },   // Mod10 amt
        { 0.0f, 100.0f, 100.0f },   // Mod10 out
        { -100.0f, 100.0f, 0.0f },   // Mod11 amt
        { 0.0f, 100.0f, 100.0f },   // Mod11 out
        { -100.0f, 100.0f, 0.0f },   // Mod12 amt
        { 0.0f, 100.0f, 100.0f },   // Mod12 out
        { -100.0f, 100.0f, 0.0f },   // Mod13 amt
        { 0.0f, 100.0f, 100.0f },   // Mod13 out
        { -100.0f, 100.0f, 0.0f },   // Mod14 amt
        { 0.0f, 100.0f, 100.0f },   // Mod14 out
        { -100.0f, 100.0f, 0.0f },   // Mod15 amt
        { 0.0f, 100.0f, 100.0f },   // Mod15 out
        { -100.0f, 100.0f, 0.0f },   // Mod16 amt
        { 0.0f, 100.0f, 100.0f },   // Mod16 out
        { 0.0f, 1.0f, 1.0f },   // Osc A On
        { 0.0f, 1.0f, 0.0f },   // Osc B On
        { 0.0f, 1.0f, 0.0f },   // Osc N On
        { 0.0f, 1.0f, 0.0f },   // Osc S On
        { 0.0f, 1.0f, 0.0f },   // Filter On
        { 0.0f, 100.0f, 0.0f },   // Mod Wheel
        { 0.0f, 100.0f, 0.0f },   // Macro 1
        { 0.0f, 100.0f, 0.0f },   // Macro 2
        { 0.0f, 100.0f, 0.0f },   // Macro 3
        { 0.0f, 100.0f, 0.0f },   // Macro 4
        { 0.0f, 0.0f, 0.0f },   // Amp.
        { 0.0f, 100.0f, 0.0f },   // LFO1 smooth
        { 0.0f, 100.0f, 0.0f },   // LFO2 smooth
        { 0.0f, 100.0f, 0.0f },   // LFO3 smooth
        { 0.0f, 100.0f, 0.0f },   // LFO4 smooth
        { 0.0f, 1.0f, 0.5f },   // Pitch Bend
        { -100.0f, 100.0f, 0.0f },   // Mod17 amt
        { 0.0f, 100.0f, 100.0f },   // Mod17 out
        { -100.0f, 100.0f, 0.0f },   // Mod18 amt
        { 0.0f, 100.0f, 100.0f },   // Mod18 out
        { -100.0f, 100.0f, 0.0f },   // Mod19 amt
        { 0.0f, 100.0f, 100.0f },   // Mod19 out
        { -100.0f, 100.0f, 0.0f },   // Mod20 amt
        { 0.0f, 100.0f, 100.0f },   // Mod20 out
        { -100.0f, 100.0f, 0.0f },   // Mod21 amt
        { 0.0f, 100.0f, 100.0f },   // Mod21 out
        { -100.0f, 100.0f, 0.0f },   // Mod22 amt
        { 0.0f, 100.0f, 100.0f },   // Mod22 out
        { -100.0f, 100.0f, 0.0f },   // Mod23 amt
        { 0.0f, 100.0f, 100.0f },   // Mod23 out
        { -100.0f, 100.0f, 0.0f },   // Mod24 amt
        { 0.0f, 100.0f, 100.0f },   // Mod24 out
        { -100.0f, 100.0f, 0.0f },   // Mod25 amt
        { 0.0f, 100.0f, 100.0f },   // Mod25 out
        { -100.0f, 100.0f, 0.0f },   // Mod26 amt
        { 0.0f, 100.0f, 100.0f },   // Mod26 out
        { -100.0f, 100.0f, 0.0f },   // Mod27 amt
        { 0.0f, 100.0f, 100.0f },   // Mod27 out
        { -100.0f, 100.0f, 0.0f },   // Mod28 amt
        { 0.0f, 100.0f, 100.0f },   // Mod28 out
        { -100.0f, 100.0f, 0.0f },   // Mod29 amt
        { 0.0f, 100.0f, 100.0f },   // Mod29 out
        { -100.0f, 100.0f, 0.0f },   // Mod30 amt
        { 0.0f, 100.0f, 100.0f },   // Mod30 out
        { -100.0f, 100.0f, 0.0f },   // Mod31 amt
        { 0.0f, 100.0f, 100.0f },   // Mod31 out
        { -100.0f, 100.0f, 0.0f },   // Mod32 amt
        { 0.0f, 100.0f, 100.0f },   // Mod32 out
        { 0.0f, 1.0f, 0.5f },   // LFO5Rate
        { 0.0f, 1.0f, 0.5f },   // LFO6Rate
        { 0.0f, 1.0f, 0.5f },   // LFO7Rate
        { 0.0f, 1.0f, 0.5f },   // LFO8Rate
        { 0.0f, 100.0f, 0.0f },   // LFO5 smooth
        { 0.0f, 100.0f, 0.0f },   // LFO6 smooth
        { 0.0f, 100.0f, 0.0f },   // LFO7 smooth
        { 0.0f, 100.0f, 0.0f },   // LFO8 smooth
        { 0.0f, 100.0f, 50.0f },   // FXFil Pan
        { 0.0f, 100.0f, 50.0f },   // Comp_Wet
        { 0.0f, 200.0f, 100.0f },   // CompMB L
        { 0.0f, 200.0f, 100.0f },   // CompMB M
        { 0.0f, 200.0f, 100.0f },   // CompMB H
        { 0.0f, 1.0f, 0.0f },   // LFO1 Rise
        { 0.0f, 1.0f, 0.0f },   // LFO2 Rise
        { 0.0f, 1.0f, 0.0f },   // LFO3 Rise
        { 0.0f, 1.0f, 0.0f },   // LFO4 Rise
        { 0.0f, 1.0f, 0.0f },   // LFO5 Rise
        { 0.0f, 1.0f, 0.0f },   // LFO6 Rise
        { 0.0f, 1.0f, 0.0f },   // LFO7 Rise
        { 0.0f, 1.0f, 0.0f },   // LFO8 Rise
        { 0.0f, 1.0f, 0.0f },   // LFO1 Delay
        { 0.0f, 1.0f, 0.0f },   // LFO2 Delay
        { 0.0f, 1.0f, 0.0f },   // LFO3 Delay
        { 0.0f, 1.0f, 0.0f },   // LFO4 Delay
        { 0.0f, 1.0f, 0.0f },   // LFO5 Delay
        { 0.0f, 1.0f, 0.0f },   // LFO6 Delay
        { 0.0f, 1.0f, 0.0f },   // LFO7 Delay
        { 0.0f, 1.0f, 0.0f },   // LFO8 Delay
        { 0.0f, 1.0f, 0.5f },   // FX Dist Level
        { 0.0f, 1.0f, 0.5f },   // FX Flg Level
        { 0.0f, 1.0f, 0.5f },   // FX Phaser Level
        { 0.0f, 1.0f, 0.5f },   // FX Chorus Level
        { 0.0f, 1.0f, 0.5f },   // FX Delay Level
        { 0.0f, 1.0f, 0.5f },   // FX Comp Level
        { 0.0f, 1.0f, 0.5f },   // FX Reverb Level
        { 0.0f, 1.0f, 0.5f },   // FX DimExp Level
        { 0.0f, 1.0f, 0.5f },   // FX Filter Level
        { 0.0f, 1.0f, 0.5f },   // FX Hyper Level
    };

    // index of a serum parameter by name, or -1
    inline int paramIndex(const char* name)
    {
        for (int i = 0; i < kNumParams; ++i)
            if (std::strcmp(kParamNames[i], name) == 0) return i;
        return -1;
    }

    constexpr int kNumModSources = 34;
    // index -> serum source name ("" = none)
    inline const char* const kModSourceNames[] = {
        "",
        "mod_wheel",
        "env_1",
        "env_2",
        "env_3",
        "lfo_1",
        "lfo_2",
        "lfo_3",
        "lfo_4",
        "lfo_5",
        "lfo_6",
        "lfo_7",
        "lfo_8",
        "velocity",
        "note",
        "aftertouch",
        "poly_aftertouch",
        "chaos_1",
        "chaos_2",
        "noise_osc",
        "note_random_1",
        "note_random_2",
        "note_alt_1",
        "note_alt_2",
        "macro_1",
        "macro_2",
        "macro_3",
        "macro_4",
        "pitch_bend",
        "mpe_x",
        "mpe_y",
        "mpe_z",
        "release_velocity",
        "fixed",
    };

    // serum source -> vital source (absent = no counterpart)
    inline const char* const kSourceToVital[][2] = {
        { "env_1", "env_1" },
        { "env_2", "env_2" },
        { "env_3", "env_3" },
        { "env_4", "env_4" },
        { "lfo_1", "lfo_1" },
        { "lfo_2", "lfo_2" },
        { "lfo_3", "lfo_3" },
        { "lfo_4", "lfo_4" },
        { "lfo_5", "lfo_5" },
        { "lfo_6", "lfo_6" },
        { "lfo_7", "lfo_7" },
        { "lfo_8", "lfo_8" },
        { "macro_1", "macro_control_1" },
        { "macro_2", "macro_control_2" },
        { "macro_3", "macro_control_3" },
        { "macro_4", "macro_control_4" },
        { "mod_wheel", "mod_wheel" },
        { "velocity", "velocity" },
        { "note", "note" },
        { "aftertouch", "aftertouch" },
        { "poly_aftertouch", "aftertouch" },
        { "pitch_bend", "pitch_wheel" },
        { "chaos_1", "random_1" },
        { "chaos_2", "random_2" },
        { "note_random_1", "random" },
        { "note_random_2", "random" },
        { "release_velocity", "lift" },
        { "mpe_y", "slide" },
        { "mpe_z", "aftertouch" },
        { "mpe_x", "pitch_wheel" },
    };

    // serum destination param name -> vital control
    inline const char* const kDestToVital[][2] = {
        { "MasterVol", "volume" },
        { "A Vol", "osc_1_level" },
        { "A Pan", "osc_1_pan" },
        { "A Fine", "osc_1_tune" },
        { "A Octave", "osc_1_transpose" },
        { "A Semi", "osc_1_transpose" },
        { "A CoarsePit", "osc_1_transpose" },
        { "A UniDet", "osc_1_unison_detune" },
        { "A UniBlend", "osc_1_unison_blend" },
        { "A Warp", "osc_1_distortion_amount" },
        { "A WTPos", "osc_1_wave_frame" },
        { "A Phase", "osc_1_phase" },
        { "B Vol", "osc_2_level" },
        { "B Pan", "osc_2_pan" },
        { "B Fine", "osc_2_tune" },
        { "B Octave", "osc_2_transpose" },
        { "B Semi", "osc_2_transpose" },
        { "B CoarsePit", "osc_2_transpose" },
        { "B UniDet", "osc_2_unison_detune" },
        { "B UniBlend", "osc_2_unison_blend" },
        { "B Warp", "osc_2_distortion_amount" },
        { "B WTPos", "osc_2_wave_frame" },
        { "B Phase", "osc_2_phase" },
        { "Noise Level", "sample_level" },
        { "Noise Pan", "sample_pan" },
        { "Noise Pitch", "sample_transpose" },
        { "Noise Fine", "sample_tune" },
        { "Sub Osc Level", "osc_3_level" },
        { "Sub Osc Pan", "osc_3_pan" },
        { "Fil Cutoff", "filter_1_cutoff" },
        { "Fil Reso", "filter_1_resonance" },
        { "Fil Driv", "filter_1_drive" },
        { "Fil Mix", "filter_1_mix" },
        { "Fil Var", "filter_1_blend" },
        { "Env1 Atk", "env_1_attack" },
        { "Env1 Dec", "env_1_decay" },
        { "Env1 Sus", "env_1_sustain" },
        { "Env1 Rel", "env_1_release" },
        { "Env2 Atk", "env_2_attack" },
        { "Env2 Dec", "env_2_decay" },
        { "Env2 Sus", "env_2_sustain" },
        { "Env2 Rel", "env_2_release" },
        { "Env3 Atk", "env_3_attack" },
        { "Env3 Dec", "env_3_decay" },
        { "Env3 Sus", "env_3_sustain" },
        { "Env3 Rel", "env_3_release" },
        { "LFO1Rate", "<dynamic>" },
        { "LFO2Rate", "<dynamic>" },
        { "LFO3Rate", "<dynamic>" },
        { "LFO4Rate", "<dynamic>" },
        { "LFO5Rate", "<dynamic>" },
        { "LFO6Rate", "<dynamic>" },
        { "LFO7Rate", "<dynamic>" },
        { "LFO8Rate", "<dynamic>" },
        { "Verb Wet", "reverb_dry_wet" },
        { "VerbSize", "reverb_size" },
        { "Dly_Wet", "delay_dry_wet" },
        { "Dly_Feed", "delay_feedback" },
        { "Cho_Wet", "chorus_dry_wet" },
        { "Cho_Dep", "chorus_mod_depth" },
        { "Dist_Drv", "distortion_drive" },
        { "Dist_Wet", "distortion_mix" },
        { "Phs_Wet", "phaser_dry_wet" },
        { "Phs_Frq", "phaser_center" },
        { "Flg_Wet", "flanger_dry_wet" },
        { "FX Fil Freq", "filter_fx_cutoff" },
        { "FX Fil Reso", "filter_fx_resonance" },
        { "Macro 1", "macro_control_1" },
        { "Macro 2", "macro_control_2" },
        { "Macro 3", "macro_control_3" },
        { "Macro 4", "macro_control_4" },
        { "PortTime", "portamento_time" },
        { "Mast.Tun", "voice_tune" },
        { "A Uni Warp", "osc_1_distortion_spread" },
        { "B Uni Warp", "osc_2_distortion_spread" },
        { "A Uni WTPos", "osc_1_frame_spread" },
        { "B Uni WTPos", "osc_2_frame_spread" },
        { "FX Fil Var", "filter_fx_blend" },
        { "FX Fil Wet", "filter_fx_mix" },
        { "FX Fil Drive", "filter_fx_drive" },
        { "Dist_Freq", "distortion_filter_cutoff" },
        { "Cmp_Thr", "compressor_band_upper_threshold" },
        { "EQ FrqL", "eq_low_cutoff" },
        { "EQ FrqH", "eq_high_cutoff" },
        { "EQ VolL", "eq_low_gain" },
        { "EQ VolH", "eq_high_gain" },
        { "EQ Q L", "eq_low_resonance" },
        { "EQ Q H", "eq_high_resonance" },
        { "VerbDecay", "reverb_decay_time" },
        { "VerbSpinDepth", "reverb_chorus_amount" },
        { "Cmp_Rat", "compressor_band_upper_ratio" },
        { "Dly_TimL", "delay_tempo" },
        { "Dly_TimR", "delay_aux_tempo" },
        { "Cho_Rate", "chorus_frequency" },
        { "Cho_Feed", "chorus_feedback" },
        { "Phs_Dpth", "phaser_mod_depth" },
        { "Phs_Feed", "phaser_feedback" },
        { "Flg_Feed", "flanger_feedback" },
        { "Flg_Dep", "flanger_mod_depth" },
        { "VerbLoCt", "reverb_pre_low_cutoff" },
        { "VerbHiCt", "reverb_high_shelf_cutoff" },
        { "Amp.", "volume" },
        { "Hyp_Wet", "chorus_dry_wet" },
        { "Hyp_Detune", "chorus_mod_depth" },
        { "Hyp_Rate", "chorus_frequency" },
        { "HypDim_Mix", "chorus_dry_wet" },
        { "HypDim_Size", "chorus_delay_1" },
        { "Comp_Wet", "compressor_mix" },
        { "A Uni LR", "osc_1_stereo_spread" },
        { "B Uni LR", "osc_2_stereo_spread" },
        { "A RandPhase", "osc_1_random_phase" },
        { "B RandPhase", "osc_2_random_phase" },
        { "Noise RandPhase", "sample_random_phase" },
    };

    // destination-specific amount rescale
    inline const char* const kDestAmountScale[][2] = {
        { "A Semi", "0.25" },
        { "B Semi", "0.25" },
        { "A CoarsePit", "1.3333333333333333" },
        { "B CoarsePit", "1.3333333333333333" },
    };

    // sources that route bipolar by default in vital
    inline const char* const kBipolarSources[] = {
        "pitch_wheel",
        "random_1",
        "random_2",
    };

    struct Run { int lo, hi; const char* text; };
    inline const Run kLfoBpmRuns[] = {
        { 0, 13, "32 bar" },
        { 14, 29, "16 bar" },
        { 30, 46, "8 bar" },
        { 47, 62, "4 bar" },
        { 63, 78, "2 bar" },
        { 79, 94, "bar" },
        { 95, 111, "1/2" },
        { 112, 127, "1/4" },
        { 128, 143, "1/8" },
        { 144, 160, "1/16" },
        { 161, 176, "1/32" },
        { 177, 192, "1/64" },
        { 193, 208, "1/128" },
        { 209, 225, "1/256" },
        { 226, 228, "fast" },
    };

    // division text -> vital tempo index
    inline const char* const kVitalTempo[][2] = {
        { "32 bar", "1" },
        { "16 bar", "2" },
        { "8 bar", "3" },
        { "4 bar", "4" },
        { "2 bar", "5" },
        { "bar", "6" },
        { "1/2", "7" },
        { "1/4", "8" },
        { "1/8", "9" },
        { "1/16", "10" },
        { "1/32", "11" },
        { "1/64", "12" },
        { "1/128", "12" },
        { "1/256", "12" },
        { "fast", "12" },
    };

    constexpr float kLfoPowerScale = 12.0;

    // ---- effect chain ----------------------------------------------------
    // Must stay in the same order as vital's strings::kEffectOrder / constants::Effect,
    // because encodeEffectOrder() turns a position in this array into a Lehmer code.
    inline const char* const kVitalEffects[] = {
        "chorus",
        "compressor",
        "delay",
        "distortion",
        "eq",
        "filter_fx",
        "flanger",
        "phaser",
        "reverb",
        "frequency_shifter",
    };
    constexpr int kNumVitalEffects = 10;

    inline const char* const kSerumToVitalEffect[][2] = {
        { "distortion", "distortion" },
        { "flanger", "flanger" },
        { "phaser", "phaser" },
        { "chorus", "chorus" },
        { "delay", "delay" },
        { "compressor", "compressor" },
        { "reverb", "reverb" },
        { "eq", "eq" },
        { "filter", "filter_fx" },
        { "hyper", "chorus" },
    };

    inline const char* const kVitalTempoNames[] = {
        "Freeze",
        "32/1",
        "16/1",
        "8/1",
        "4/1",
        "2/1",
        "1/1",
        "1/2",
        "1/4",
        "1/8",
        "1/16",
        "1/32",
        "1/64",
    };  // 13 entries

    // Serum's synced modulation-effect rate ladder (into vital tempo names)
    inline const char* const kRateSyncDivisions[] = {
        "8/1",
        "4/1",
        "2/1",
        "1/1",
        "1/2",
        "1/4",
        "1/8",
        "1/16",
        "1/32",
    };

    // (first knob step, vital tempo index, sync mode)
    struct FxRateRun { int first, index, mode; };
    inline const FxRateRun kFxRateRuns[] = {
        { 0, 0, 1 },
        { 4, 2, 2 },
        { 12, 1, 3 },
        { 19, 2, 1 },
        { 27, 3, 2 },
        { 35, 2, 3 },
        { 42, 3, 1 },
        { 50, 4, 2 },
        { 57, 3, 3 },
        { 65, 4, 1 },
        { 73, 5, 2 },
        { 80, 4, 3 },
        { 88, 5, 1 },
        { 95, 6, 2 },
        { 103, 5, 3 },
        { 111, 6, 1 },
        { 118, 7, 2 },
        { 126, 6, 3 },
        { 133, 7, 1 },
        { 141, 8, 2 },
        { 149, 7, 3 },
        { 156, 8, 1 },
        { 164, 9, 2 },
        { 171, 8, 3 },
        { 179, 9, 1 },
        { 187, 10, 2 },
        { 194, 9, 3 },
        { 202, 10, 1 },
        { 209, 11, 2 },
        { 217, 10, 3 },
        { 225, 11, 1 },
    };

    // ---- distortion ------------------------------------------------------
    struct DistMode { const char* name; int type; int exact; };
    inline const DistMode kDistModes[] = {
        { "tube", 0, 0 },
        { "softclip", 0, 1 },
        { "softsat", 0, 0 },
        { "overdrive", 0, 0 },
        { "hardclip", 1, 1 },
        { "diode1", 0, 0 },
        { "diode2", 0, 0 },
        { "linfold", 2, 1 },
        { "linearfold", 2, 1 },
        { "sinfold", 3, 1 },
        { "sinefold", 3, 1 },
        { "zerosquare", 1, 0 },
        { "downsample", 5, 1 },
        { "bitcrush", 4, 1 },
        { "asym", 0, 0 },
        { "rectify", 0, 0 },
        { "xshaper", 0, 0 },
        { "xshaperasym", 0, 0 },
        { "sineshaper", 3, 0 },
        { "stompbox", 0, 0 },
        { "tapesat", 0, 0 },
    };

    // distortion mode -> [(drive knob, Serum output level dB)]
    inline const float kDistSerumLevel_tube[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, -4.3f },
        { 0.5f, -2.0f },
        { 0.66f, -0.1f },
        { 0.75f, 1.1f },
        { 1.0f, 7.3f },
    };
    inline const float kDistSerumLevel_softclip[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, -5.6f },
        { 0.5f, -3.3f },
        { 0.66f, -0.7f },
        { 0.75f, 0.8f },
        { 1.0f, 4.3f },
    };
    inline const float kDistSerumLevel_hardclip[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, -5.5f },
        { 0.5f, -2.5f },
        { 0.66f, 0.6f },
        { 0.75f, 2.5f },
        { 1.0f, 6.0f },
    };
    inline const float kDistSerumLevel_diode1[][2] = {
        { 0.0f, 5.0f },
        { 0.25f, 5.1f },
        { 0.5f, 5.9f },
        { 0.66f, 6.5f },
        { 0.75f, 6.7f },
        { 1.0f, 7.3f },
    };
    inline const float kDistSerumLevel_diode2[][2] = {
        { 0.0f, 5.6f },
        { 0.25f, 5.6f },
        { 0.5f, 5.4f },
        { 0.66f, 5.1f },
        { 0.75f, 5.0f },
        { 1.0f, 4.8f },
    };
    inline const float kDistSerumLevel_zerosquare[][2] = {
        { 0.0f, -6.1f },
        { 0.25f, 0.7f },
        { 0.5f, 4.6f },
        { 0.66f, 6.1f },
        { 0.75f, 6.8f },
        { 1.0f, 7.6f },
    };
    inline const float kDistSerumLevel_asym[][2] = {
        { 0.0f, -4.4f },
        { 0.25f, 1.1f },
        { 0.5f, 5.2f },
        { 0.66f, 6.2f },
        { 0.75f, 6.4f },
        { 1.0f, 6.7f },
    };
    inline const float kDistSerumLevel_rectify[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, 1.0f },
        { 0.5f, 6.4f },
        { 0.66f, 7.1f },
        { 0.75f, 7.4f },
        { 1.0f, 7.7f },
    };
    inline const float kDistSerumLevel_xshaper[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, -4.3f },
        { 0.5f, -2.0f },
        { 0.66f, -0.1f },
        { 0.75f, 1.1f },
        { 1.0f, 7.3f },
    };
    inline const float kDistSerumLevel_xshaperasym[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, -4.3f },
        { 0.5f, -2.0f },
        { 0.66f, -0.1f },
        { 0.75f, 1.1f },
        { 1.0f, 7.3f },
    };
    inline const float kDistSerumLevel_stompbox[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, 2.5f },
        { 0.5f, 4.5f },
        { 0.66f, 5.0f },
        { 0.75f, 5.1f },
        { 1.0f, 5.5f },
    };
    inline const float kDistSerumLevel_tapesat[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, -1.2f },
        { 0.5f, 1.6f },
        { 0.66f, 2.5f },
        { 0.75f, 2.8f },
        { 1.0f, 3.5f },
    };
    struct DistSerumLevelRow { const char* key; const float (*pts)[2]; int n; };
    inline const DistSerumLevelRow kDistSerumLevel[] = {
        { "tube", kDistSerumLevel_tube, 6 },
        { "softclip", kDistSerumLevel_softclip, 6 },
        { "hardclip", kDistSerumLevel_hardclip, 6 },
        { "diode1", kDistSerumLevel_diode1, 6 },
        { "diode2", kDistSerumLevel_diode2, 6 },
        { "zerosquare", kDistSerumLevel_zerosquare, 6 },
        { "asym", kDistSerumLevel_asym, 6 },
        { "rectify", kDistSerumLevel_rectify, 6 },
        { "xshaper", kDistSerumLevel_xshaper, 6 },
        { "xshaperasym", kDistSerumLevel_xshaperasym, 6 },
        { "stompbox", kDistSerumLevel_stompbox, 6 },
        { "tapesat", kDistSerumLevel_tapesat, 6 },
    };

    // fold modes -> [(knob, drive dB)]
    inline const float kDistFoldDrive_linfold[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, 21.0f },
        { 0.5f, 27.0f },
        { 0.66f, 28.0f },
        { 0.75f, 29.0f },
        { 1.0f, 30.0f },
    };
    inline const float kDistFoldDrive_linearfold[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, 21.0f },
        { 0.5f, 27.0f },
        { 0.66f, 28.0f },
        { 0.75f, 29.0f },
        { 1.0f, 30.0f },
    };
    inline const float kDistFoldDrive_sinfold[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, 18.0f },
        { 0.5f, 19.0f },
        { 0.66f, 21.0f },
        { 0.75f, 21.0f },
        { 1.0f, 22.0f },
    };
    inline const float kDistFoldDrive_sinefold[][2] = {
        { 0.0f, -6.0f },
        { 0.25f, 18.0f },
        { 0.5f, 19.0f },
        { 0.66f, 21.0f },
        { 0.75f, 21.0f },
        { 1.0f, 22.0f },
    };
    inline const float kDistFoldDrive_sineshaper[][2] = {
        { 0.0f, 0.0f },
        { 0.25f, 6.0f },
        { 0.5f, 9.0f },
        { 0.66f, 18.0f },
        { 0.75f, 21.0f },
        { 1.0f, 21.0f },
    };
    struct DistFoldDriveRow { const char* key; const float (*pts)[2]; int n; };
    inline const DistFoldDriveRow kDistFoldDrive[] = {
        { "linfold", kDistFoldDrive_linfold, 6 },
        { "linearfold", kDistFoldDrive_linearfold, 6 },
        { "sinfold", kDistFoldDrive_sinfold, 6 },
        { "sinefold", kDistFoldDrive_sinefold, 6 },
        { "sineshaper", kDistFoldDrive_sineshaper, 6 },
    };

    // vital distortion type -> [(drive dB, output level dB)]
    inline const float kVitalDriveLevel_0[][2] = {
        { -30.0f, -30.0f },
        { 0.0f, -0.5f },
        { 3.0f, 2.0f },
        { 6.0f, 4.2f },
        { 9.0f, 6.0f },
        { 12.0f, 7.3f },
        { 15.0f, 8.1f },
        { 18.0f, 8.7f },
        { 21.0f, 9.0f },
        { 24.0f, 9.3f },
        { 27.0f, 9.4f },
        { 30.0f, 9.5f },
    };
    inline const float kVitalDriveLevel_1[][2] = {
        { -30.0f, -30.0f },
        { 0.0f, 0.0f },
        { 3.0f, 3.0f },
        { 6.0f, 5.9f },
        { 9.0f, 7.4f },
        { 12.0f, 8.2f },
        { 15.0f, 8.7f },
        { 18.0f, 9.1f },
        { 21.0f, 9.3f },
        { 24.0f, 9.4f },
        { 27.0f, 9.5f },
        { 30.0f, 9.6f },
    };
    struct VitalDriveLevelRow { const char* key; const float (*pts)[2]; int n; };
    inline const VitalDriveLevelRow kVitalDriveLevel[] = {
        { "0", kVitalDriveLevel_0, 12 },
        { "1", kVitalDriveLevel_1, 12 },
    };

    // ---- compressor / EQ / reverb curves ---------------------------------
    inline const float kCompThresholdTable[][2] = {
        { 0.0f, 0.0f },
        { 0.048f, -1.3f },
        { 0.096f, -2.6f },
        { 0.145f, -4.1f },
        { 0.193f, -5.6f },
        { 0.241f, -7.2f },
        { 0.289f, -8.9f },
        { 0.338f, -10.7f },
        { 0.386f, -12.7f },
        { 0.434f, -14.8f },
        { 0.482f, -17.2f },
        { 0.531f, -19.7f },
        { 0.579f, -22.5f },
        { 0.627f, -25.7f },
        { 0.675f, -29.3f },
        { 0.724f, -33.5f },
        { 0.772f, -38.5f },
        { 0.82f, -44.7f },
        { 0.868f, -52.8f },
        { 0.917f, -64.7f },
        { 0.965f, -87.1f },
        { 1.0f, -120.0f },
    };  // 22 entries

    inline const float kEQ_PEAK_RESONANCE[][2] = {
        { 0.2f, 0.0f },
        { 0.6f, 0.8f },
        { 0.9f, 1.0f },
    };
    inline const float kEQ_PASS_RESONANCE[][2] = {
        { 0.2f, 0.0f },
        { 0.6f, 0.7f },
        { 0.9f, 0.93f },
        { 1.0f, 1.0f },
    };
    inline const float kSERUM1_REVERB_FLOOR[][2] = {
        { 0.1f, 0.7f },
        { 0.2f, 0.88f },
        { 0.35f, 1.14f },
        { 0.5f, 1.81f },
        { 0.65f, 3.2f },
        { 0.8f, 5.3f },
        { 1.0f, 7.0f },
    };
    inline const float kVITAL_REVERB_SIZE_FACTOR[][2] = {
        { 0.0f, 1.52f },
        { 0.25f, 1.16f },
        { 0.35f, 1.0f },
        { 0.5f, 0.9f },
        { 0.75f, 0.81f },
        { 1.0f, 0.76f },
    };

    // ---- scalar constants ------------------------------------------------
    constexpr float kCOMP_THRESHOLD_OFFSET_DB = 12.0f;
    constexpr float kEQ_SHELF_SHIFT_SEMITONES = -6.0f;
    constexpr float kREVERB_WET_SCALE = 1.0f;
    constexpr float kHYPER_WET_SCALE = 0.55f;
    constexpr float kDIMENSION_WET_SCALE = 0.42f;
    constexpr float kPHASER_OFFSET_PER_180 = 0.02f;
    constexpr float kFLANGER_OFFSET_PER_180 = 0.1f;
    constexpr float kFLANGER_CENTER_NOTE = 34.0f;
    constexpr float kMB_UPPER_OFFSET_DB = 3.0f;
    constexpr float kMB_LOWER_GAP_DB = 5.0f;
    constexpr float kMB_LOWER_RATIO = 0.8f;
    constexpr float kMB_UNITY_GAIN_DB = 1.9f;
    constexpr float kMB_REFERENCE_THRESHOLD_DB = -17.6f;
    constexpr float kMB_THRESHOLD_GAIN_SLOPE = 0.85f;
    constexpr float kREVERB_MAX_RT60 = 60.0f;
    constexpr float kS2_PLATE_WET_SCALE = 2.0f;
    // ---- serum_tables data used by the FX mapping ------------------------
    inline const char* const kDelayModeNames[] = {
        "Normal",
        "Ping-Pong",
        "Tap->Delay",
    };
    inline const char* const kDistModeNames[] = {
        "Tube",
        "SoftClip",
        "HardClip",
        "Diode 1",
        "Diode 2",
        "Lin.Fold",
        "Sin Fold",
        "Zero-Square",
        "Downsample",
        "Asym",
        "Rectify",
        "X-Shaper",
        "X-Shaper (Asym)",
        "Sine Shaper",
        "Stomp Box",
        "Tape Sat.",
    };
    inline const Run kDelaySyncRuns[] = {
        { 0, 10, "fast" },
        { 11, 31, "1/256" },
        { 32, 51, "1/128" },
        { 52, 72, "1/64" },
        { 73, 93, "1/32" },
        { 94, 114, "1/16" },
        { 115, 134, "1/8" },
        { 135, 155, "1/4" },
        { 156, 176, "1/2" },
        { 177, 196, "bar" },
        { 197, 217, "2 bar" },
        { 218, 228, "4 bar" },
    };

    // ---- vital parameter ranges ------------------------------------------
    // Every value written into a preset is clamped to the range Vital declares
    // for that parameter; a name Vital does not know is dropped.  This mirrors
    // serum2vital's Conversion.set() and keeps out-of-range writes from
    // producing presets Vital would sanitise differently.
    constexpr int kNumVitalParams = 791;
    struct VitalRange { const char* name; float lo, hi, def; };
    inline const VitalRange kVitalRanges[] = {
        { "beats_per_minute", 0.333333333f, 5.0f, 2.0f },
        { "bypass", 0.0f, 1.0f, 0.0f },
        { "chorus_cutoff", 8.0f, 136.0f, 60.0f },
        { "chorus_delay_1", -10.0f, -5.64386f, -9.0f },
        { "chorus_delay_2", -10.0f, -5.64386f, -7.0f },
        { "chorus_dry_wet", 0.0f, 1.0f, 0.5f },
        { "chorus_feedback", -0.95f, 0.95f, 0.4f },
        { "chorus_frequency", -6.0f, 3.0f, -3.0f },
        { "chorus_mod_depth", 0.0f, 1.0f, 0.5f },
        { "chorus_on", 0.0f, 1.0f, 0.0f },
        { "chorus_spread", 0.0f, 1.0f, 1.0f },
        { "chorus_sync", 0.0f, 3.0f, 1.0f },
        { "chorus_tempo", 0.0f, 10.0f, 4.0f },
        { "chorus_voices", 1.0f, 4.0f, 4.0f },
        { "compressor_attack", 0.0f, 1.0f, 0.5f },
        { "compressor_band_gain", -30.0f, 30.0f, 11.7f },
        { "compressor_band_lower_ratio", -1.0f, 1.0f, 0.8f },
        { "compressor_band_lower_threshold", -80.0f, 0.0f, -36.0f },
        { "compressor_band_upper_ratio", 0.0f, 1.0f, 0.857f },
        { "compressor_band_upper_threshold", -80.0f, 0.0f, -25.0f },
        { "compressor_enabled_bands", 0.0f, 3.0f, 0.0f },
        { "compressor_high_gain", -30.0f, 30.0f, 16.3f },
        { "compressor_high_lower_ratio", -1.0f, 1.0f, 0.8f },
        { "compressor_high_lower_threshold", -80.0f, 0.0f, -35.0f },
        { "compressor_high_upper_ratio", 0.0f, 1.0f, 1.0f },
        { "compressor_high_upper_threshold", -80.0f, 0.0f, -30.0f },
        { "compressor_low_gain", -30.0f, 30.0f, 16.3f },
        { "compressor_low_lower_ratio", -1.0f, 1.0f, 0.8f },
        { "compressor_low_lower_threshold", -80.0f, 0.0f, -35.0f },
        { "compressor_low_upper_ratio", 0.0f, 1.0f, 0.9f },
        { "compressor_low_upper_threshold", -80.0f, 0.0f, -28.0f },
        { "compressor_mix", 0.0f, 1.0f, 1.0f },
        { "compressor_on", 0.0f, 1.0f, 0.0f },
        { "compressor_release", 0.0f, 1.0f, 0.5f },
        { "delay_aux_frequency", -2.0f, 9.0f, 2.0f },
        { "delay_aux_sync", 0.0f, 3.0f, 1.0f },
        { "delay_aux_tempo", 4.0f, 12.0f, 9.0f },
        // OpenSynth fork patch: the delay's damping input was dead until the
        // fork wired it (see Delay::kDamping / DelayModule::init).
        { "delay_damping", 0.0f, 1.0f, 0.5f },
        { "delay_dry_wet", 0.0f, 1.0f, 0.3334f },
        { "delay_feedback", -1.0f, 1.0f, 0.5f },
        { "delay_filter_cutoff", 8.0f, 136.0f, 60.0f },
        { "delay_filter_spread", 0.0f, 1.0f, 1.0f },
        { "delay_frequency", -2.0f, 9.0f, 2.0f },
        { "delay_on", 0.0f, 1.0f, 0.0f },
        { "delay_style", 0.0f, 3.0f, 0.0f },
        { "delay_sync", 0.0f, 3.0f, 1.0f },
        { "delay_tempo", 4.0f, 12.0f, 9.0f },
        { "distortion_drive", -30.0f, 30.0f, 0.0f },
        { "distortion_filter_blend", 0.0f, 2.0f, 0.0f },
        { "distortion_filter_cutoff", 8.0f, 136.0f, 80.0f },
        { "distortion_filter_order", 0.0f, 2.0f, 0.0f },
        { "distortion_filter_resonance", 0.0f, 1.0f, 0.5f },
        { "distortion_mix", 0.0f, 1.0f, 1.0f },
        { "distortion_on", 0.0f, 1.0f, 0.0f },
        { "distortion_type", 0.0f, 5.0f, 0.0f },
        // 10! - 1.  effect_chain_order is a Lehmer code over kNumVitalEffects, and
        // this constant has to track that count: it was 362879 (9! - 1) while the
        // chain held nine effects.  Note the *value* is not just a bigger number,
        // it is a different encoding - see the 9 -> 10 migration in vital's
        // load_save.cpp.  Also note 10! fits a float's 24-bit mantissa exactly and
        // 11! does not, so an eleventh effect needs a new encoding, not a new bound.
        { "effect_chain_order", 0.0f, 3628799.0f, 0.0f },
        { "env_1_attack", 0.0f, 2.37842f, 0.1495f },
        { "env_1_attack_power", -20.0f, 20.0f, 0.0f },
        { "env_1_decay", 0.0f, 2.37842f, 1.0f },
        { "env_1_decay_power", -20.0f, 20.0f, -2.0f },
        { "env_1_delay", 0.0f, 1.4142135624f, 0.0f },
        { "env_1_hold", 0.0f, 1.4142135624f, 0.0f },
        { "env_1_release", 0.0f, 2.37842f, 0.5476f },
        { "env_1_release_power", -20.0f, 20.0f, -2.0f },
        { "env_1_sustain", 0.0f, 1.0f, 1.0f },
        { "env_2_attack", 0.0f, 2.37842f, 0.1495f },
        { "env_2_attack_power", -20.0f, 20.0f, 0.0f },
        { "env_2_decay", 0.0f, 2.37842f, 1.0f },
        { "env_2_decay_power", -20.0f, 20.0f, -2.0f },
        { "env_2_delay", 0.0f, 1.4142135624f, 0.0f },
        { "env_2_hold", 0.0f, 1.4142135624f, 0.0f },
        { "env_2_release", 0.0f, 2.37842f, 0.5476f },
        { "env_2_release_power", -20.0f, 20.0f, -2.0f },
        { "env_2_sustain", 0.0f, 1.0f, 1.0f },
        { "env_3_attack", 0.0f, 2.37842f, 0.1495f },
        { "env_3_attack_power", -20.0f, 20.0f, 0.0f },
        { "env_3_decay", 0.0f, 2.37842f, 1.0f },
        { "env_3_decay_power", -20.0f, 20.0f, -2.0f },
        { "env_3_delay", 0.0f, 1.4142135624f, 0.0f },
        { "env_3_hold", 0.0f, 1.4142135624f, 0.0f },
        { "env_3_release", 0.0f, 2.37842f, 0.5476f },
        { "env_3_release_power", -20.0f, 20.0f, -2.0f },
        { "env_3_sustain", 0.0f, 1.0f, 1.0f },
        { "env_4_attack", 0.0f, 2.37842f, 0.1495f },
        { "env_4_attack_power", -20.0f, 20.0f, 0.0f },
        { "env_4_decay", 0.0f, 2.37842f, 1.0f },
        { "env_4_decay_power", -20.0f, 20.0f, -2.0f },
        { "env_4_delay", 0.0f, 1.4142135624f, 0.0f },
        { "env_4_hold", 0.0f, 1.4142135624f, 0.0f },
        { "env_4_release", 0.0f, 2.37842f, 0.5476f },
        { "env_4_release_power", -20.0f, 20.0f, -2.0f },
        { "env_4_sustain", 0.0f, 1.0f, 1.0f },
        { "env_5_attack", 0.0f, 2.37842f, 0.1495f },
        { "env_5_attack_power", -20.0f, 20.0f, 0.0f },
        { "env_5_decay", 0.0f, 2.37842f, 1.0f },
        { "env_5_decay_power", -20.0f, 20.0f, -2.0f },
        { "env_5_delay", 0.0f, 1.4142135624f, 0.0f },
        { "env_5_hold", 0.0f, 1.4142135624f, 0.0f },
        { "env_5_release", 0.0f, 2.37842f, 0.5476f },
        { "env_5_release_power", -20.0f, 20.0f, -2.0f },
        { "env_5_sustain", 0.0f, 1.0f, 1.0f },
        { "env_6_attack", 0.0f, 2.37842f, 0.1495f },
        { "env_6_attack_power", -20.0f, 20.0f, 0.0f },
        { "env_6_decay", 0.0f, 2.37842f, 1.0f },
        { "env_6_decay_power", -20.0f, 20.0f, -2.0f },
        { "env_6_delay", 0.0f, 1.4142135624f, 0.0f },
        { "env_6_hold", 0.0f, 1.4142135624f, 0.0f },
        { "env_6_release", 0.0f, 2.37842f, 0.5476f },
        { "env_6_release_power", -20.0f, 20.0f, -2.0f },
        { "env_6_sustain", 0.0f, 1.0f, 1.0f },
        { "eq_band_cutoff", 8.0f, 136.0f, 80.0f },
        { "eq_band_gain", -15.0f, 15.0f, 0.0f },
        { "eq_band_mode", 0.0f, 1.0f, 0.0f },
        { "eq_band_resonance", 0.0f, 1.0f, 0.4473f },
        { "eq_high_cutoff", 8.0f, 136.0f, 100.0f },
        { "eq_high_gain", -15.0f, 15.0f, 0.0f },
        { "eq_high_mode", 0.0f, 1.0f, 0.0f },
        { "eq_high_resonance", 0.0f, 1.0f, 0.3163f },
        { "eq_low_cutoff", 8.0f, 136.0f, 40.0f },
        { "eq_low_gain", -15.0f, 15.0f, 0.0f },
        { "eq_low_mode", 0.0f, 1.0f, 0.0f },
        { "eq_low_resonance", 0.0f, 1.0f, 0.3163f },
        //  OpenSynth fork parameter: the equalizer's dry/wet, which vital
        //  upstream does not have. See patches/vital-errasynth.patch.
        { "eq_mix", 0.0f, 1.0f, 1.0f },
        { "eq_on", 0.0f, 1.0f, 0.0f },
        { "filter_1_blend", 0.0f, 2.0f, 0.0f },
        { "filter_1_blend_transpose", 0.0f, 84.0f, 42.0f },
        { "filter_1_cutoff", 8.0f, 136.0f, 60.0f },
        { "filter_1_drive", 0.0f, 20.0f, 0.0f },
        { "filter_1_filter_input", 0.0f, 1.0f, 0.0f },
        { "filter_1_formant_resonance", 0.3f, 1.0f, 0.85f },
        { "filter_1_formant_spread", -1.0f, 1.0f, 0.0f },
        { "filter_1_formant_transpose", -12.0f, 12.0f, 0.0f },
        { "filter_1_formant_x", 0.0f, 1.0f, 0.5f },
        { "filter_1_formant_y", 0.0f, 1.0f, 0.5f },
        { "filter_1_keytrack", -1.0f, 1.0f, 0.0f },
        { "filter_1_mix", 0.0f, 1.0f, 1.0f },
        { "filter_1_model", 0.0f, 7.0f, 0.0f },
        { "filter_1_on", 0.0f, 1.0f, 0.0f },
        { "filter_1_resonance", 0.0f, 1.0f, 0.5f },
        { "filter_1_style", 0.0f, 9.0f, 0.0f },
        { "filter_2_blend", 0.0f, 2.0f, 0.0f },
        { "filter_2_blend_transpose", 0.0f, 84.0f, 42.0f },
        { "filter_2_cutoff", 8.0f, 136.0f, 60.0f },
        { "filter_2_drive", 0.0f, 20.0f, 0.0f },
        { "filter_2_filter_input", 0.0f, 1.0f, 0.0f },
        { "filter_2_formant_resonance", 0.3f, 1.0f, 0.85f },
        { "filter_2_formant_spread", -1.0f, 1.0f, 0.0f },
        { "filter_2_formant_transpose", -12.0f, 12.0f, 0.0f },
        { "filter_2_formant_x", 0.0f, 1.0f, 0.5f },
        { "filter_2_formant_y", 0.0f, 1.0f, 0.5f },
        { "filter_2_keytrack", -1.0f, 1.0f, 0.0f },
        { "filter_2_mix", 0.0f, 1.0f, 1.0f },
        { "filter_2_model", 0.0f, 7.0f, 0.0f },
        { "filter_2_on", 0.0f, 1.0f, 0.0f },
        { "filter_2_resonance", 0.0f, 1.0f, 0.5f },
        { "filter_2_style", 0.0f, 9.0f, 0.0f },
        { "filter_fx_blend", 0.0f, 2.0f, 0.0f },
        { "filter_fx_blend_transpose", 0.0f, 84.0f, 42.0f },
        { "filter_fx_cutoff", 8.0f, 136.0f, 60.0f },
        { "filter_fx_drive", 0.0f, 20.0f, 0.0f },
        { "filter_fx_formant_resonance", 0.3f, 1.0f, 0.85f },
        { "filter_fx_formant_spread", -1.0f, 1.0f, 0.0f },
        { "filter_fx_formant_transpose", -12.0f, 12.0f, 0.0f },
        { "filter_fx_formant_x", 0.0f, 1.0f, 0.5f },
        { "filter_fx_formant_y", 0.0f, 1.0f, 0.5f },
        { "filter_fx_keytrack", -1.0f, 1.0f, 0.0f },
        { "filter_fx_mix", 0.0f, 1.0f, 1.0f },
        { "filter_fx_model", 0.0f, 7.0f, 0.0f },
        { "filter_fx_on", 0.0f, 1.0f, 0.0f },
        { "filter_fx_resonance", 0.0f, 1.0f, 0.5f },
        { "filter_fx_style", 0.0f, 9.0f, 0.0f },
        { "flanger_center", 8.0f, 136.0f, 64.0f },
        { "flanger_dry_wet", 0.0f, 0.5f, 0.5f },
        { "flanger_feedback", -1.0f, 1.0f, 0.5f },
        { "flanger_frequency", -5.0f, 2.0f, 2.0f },
        { "flanger_mod_depth", 0.0f, 1.0f, 0.5f },
        { "flanger_on", 0.0f, 1.0f, 0.0f },
        { "flanger_phase_offset", 0.0f, 1.0f, 0.33333333f },
        { "flanger_sync", 0.0f, 3.0f, 1.0f },
        { "flanger_tempo", 0.0f, 10.0f, 4.0f },
        { "frequency_shifter_blur", 0.0f, 1.0f, 0.0f },
        { "frequency_shifter_delay", 0.0f, 2.0f, 0.0f },
        { "frequency_shifter_delay_balance", 0.0f, 1.0f, 1.0f },
        { "frequency_shifter_direction", 0.0f, 1.0f, 0.0f },
        { "frequency_shifter_dry_wet", 0.0f, 1.0f, 1.0f },
        { "frequency_shifter_feedback", 0.0f, 1.0f, 0.0f },
        { "frequency_shifter_level", 0.0f, 1.0f, 1.0f },
        { "frequency_shifter_mono_input", 0.0f, 1.0f, 0.0f },
        { "frequency_shifter_on", 0.0f, 1.0f, 0.0f },
        // kExponential in vital means this control carries log2(Hz): the frequency
        // scale is ExponentialScale(0.1, 20000, 2), so the stored range is
        // log2(0.1) .. log2(20000) = -3.321928 .. 14.287712 and multiplying the
        // shift knob by the *displayed* value of this one gives Hz.
        { "frequency_shifter_range", -3.321928f, 14.287712f, 10.0f },
        { "frequency_shifter_shift", -1.0f, 1.0f, 0.0f },
        { "frequency_shifter_width", 0.0f, 1.0f, 0.0f },
        { "legato", 0.0f, 1.0f, 0.0f },
        { "lfo_1_delay_time", 0.0f, 4.0f, 0.0f },
        { "lfo_1_fade_time", 0.0f, 8.0f, 0.0f },
        { "lfo_1_frequency", -7.0f, 9.0f, 1.0f },
        { "lfo_1_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "lfo_1_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "lfo_1_phase", 0.0f, 1.0f, 0.0f },
        { "lfo_1_smooth_mode", 0.0f, 1.0f, 1.0f },
        { "lfo_1_smooth_time", -10.0f, 4.0f, -7.5f },
        { "lfo_1_stereo", -0.5f, 0.5f, 0.0f },
        { "lfo_1_sync", 0.0f, 4.0f, 1.0f },
        { "lfo_1_sync_type", 0.0f, 5.0f, 0.0f },
        { "lfo_1_tempo", 0.0f, 12.0f, 7.0f },
        { "lfo_2_delay_time", 0.0f, 4.0f, 0.0f },
        { "lfo_2_fade_time", 0.0f, 8.0f, 0.0f },
        { "lfo_2_frequency", -7.0f, 9.0f, 1.0f },
        { "lfo_2_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "lfo_2_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "lfo_2_phase", 0.0f, 1.0f, 0.0f },
        { "lfo_2_smooth_mode", 0.0f, 1.0f, 1.0f },
        { "lfo_2_smooth_time", -10.0f, 4.0f, -7.5f },
        { "lfo_2_stereo", -0.5f, 0.5f, 0.0f },
        { "lfo_2_sync", 0.0f, 4.0f, 1.0f },
        { "lfo_2_sync_type", 0.0f, 5.0f, 0.0f },
        { "lfo_2_tempo", 0.0f, 12.0f, 7.0f },
        { "lfo_3_delay_time", 0.0f, 4.0f, 0.0f },
        { "lfo_3_fade_time", 0.0f, 8.0f, 0.0f },
        { "lfo_3_frequency", -7.0f, 9.0f, 1.0f },
        { "lfo_3_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "lfo_3_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "lfo_3_phase", 0.0f, 1.0f, 0.0f },
        { "lfo_3_smooth_mode", 0.0f, 1.0f, 1.0f },
        { "lfo_3_smooth_time", -10.0f, 4.0f, -7.5f },
        { "lfo_3_stereo", -0.5f, 0.5f, 0.0f },
        { "lfo_3_sync", 0.0f, 4.0f, 1.0f },
        { "lfo_3_sync_type", 0.0f, 5.0f, 0.0f },
        { "lfo_3_tempo", 0.0f, 12.0f, 7.0f },
        { "lfo_4_delay_time", 0.0f, 4.0f, 0.0f },
        { "lfo_4_fade_time", 0.0f, 8.0f, 0.0f },
        { "lfo_4_frequency", -7.0f, 9.0f, 1.0f },
        { "lfo_4_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "lfo_4_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "lfo_4_phase", 0.0f, 1.0f, 0.0f },
        { "lfo_4_smooth_mode", 0.0f, 1.0f, 1.0f },
        { "lfo_4_smooth_time", -10.0f, 4.0f, -7.5f },
        { "lfo_4_stereo", -0.5f, 0.5f, 0.0f },
        { "lfo_4_sync", 0.0f, 4.0f, 1.0f },
        { "lfo_4_sync_type", 0.0f, 5.0f, 0.0f },
        { "lfo_4_tempo", 0.0f, 12.0f, 7.0f },
        { "lfo_5_delay_time", 0.0f, 4.0f, 0.0f },
        { "lfo_5_fade_time", 0.0f, 8.0f, 0.0f },
        { "lfo_5_frequency", -7.0f, 9.0f, 1.0f },
        { "lfo_5_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "lfo_5_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "lfo_5_phase", 0.0f, 1.0f, 0.0f },
        { "lfo_5_smooth_mode", 0.0f, 1.0f, 1.0f },
        { "lfo_5_smooth_time", -10.0f, 4.0f, -7.5f },
        { "lfo_5_stereo", -0.5f, 0.5f, 0.0f },
        { "lfo_5_sync", 0.0f, 4.0f, 1.0f },
        { "lfo_5_sync_type", 0.0f, 5.0f, 0.0f },
        { "lfo_5_tempo", 0.0f, 12.0f, 7.0f },
        { "lfo_6_delay_time", 0.0f, 4.0f, 0.0f },
        { "lfo_6_fade_time", 0.0f, 8.0f, 0.0f },
        { "lfo_6_frequency", -7.0f, 9.0f, 1.0f },
        { "lfo_6_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "lfo_6_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "lfo_6_phase", 0.0f, 1.0f, 0.0f },
        { "lfo_6_smooth_mode", 0.0f, 1.0f, 1.0f },
        { "lfo_6_smooth_time", -10.0f, 4.0f, -7.5f },
        { "lfo_6_stereo", -0.5f, 0.5f, 0.0f },
        { "lfo_6_sync", 0.0f, 4.0f, 1.0f },
        { "lfo_6_sync_type", 0.0f, 5.0f, 0.0f },
        { "lfo_6_tempo", 0.0f, 12.0f, 7.0f },
        { "lfo_7_delay_time", 0.0f, 4.0f, 0.0f },
        { "lfo_7_fade_time", 0.0f, 8.0f, 0.0f },
        { "lfo_7_frequency", -7.0f, 9.0f, 1.0f },
        { "lfo_7_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "lfo_7_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "lfo_7_phase", 0.0f, 1.0f, 0.0f },
        { "lfo_7_smooth_mode", 0.0f, 1.0f, 1.0f },
        { "lfo_7_smooth_time", -10.0f, 4.0f, -7.5f },
        { "lfo_7_stereo", -0.5f, 0.5f, 0.0f },
        { "lfo_7_sync", 0.0f, 4.0f, 1.0f },
        { "lfo_7_sync_type", 0.0f, 5.0f, 0.0f },
        { "lfo_7_tempo", 0.0f, 12.0f, 7.0f },
        { "lfo_8_delay_time", 0.0f, 4.0f, 0.0f },
        { "lfo_8_fade_time", 0.0f, 8.0f, 0.0f },
        { "lfo_8_frequency", -7.0f, 9.0f, 1.0f },
        { "lfo_8_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "lfo_8_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "lfo_8_phase", 0.0f, 1.0f, 0.0f },
        { "lfo_8_smooth_mode", 0.0f, 1.0f, 1.0f },
        { "lfo_8_smooth_time", -10.0f, 4.0f, -7.5f },
        { "lfo_8_stereo", -0.5f, 0.5f, 0.0f },
        { "lfo_8_sync", 0.0f, 4.0f, 1.0f },
        { "lfo_8_sync_type", 0.0f, 5.0f, 0.0f },
        { "lfo_8_tempo", 0.0f, 12.0f, 7.0f },
        { "macro_control_1", 0.0f, 1.0f, 0.0f },
        { "macro_control_2", 0.0f, 1.0f, 0.0f },
        { "macro_control_3", 0.0f, 1.0f, 0.0f },
        { "macro_control_4", 0.0f, 1.0f, 0.0f },
        { "mod_wheel", 0.0f, 1.0f, 0.0f },
        { "modulation_10_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_10_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_10_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_10_power", -10.0f, 10.0f, 0.0f },
        { "modulation_10_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_11_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_11_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_11_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_11_power", -10.0f, 10.0f, 0.0f },
        { "modulation_11_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_12_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_12_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_12_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_12_power", -10.0f, 10.0f, 0.0f },
        { "modulation_12_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_13_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_13_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_13_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_13_power", -10.0f, 10.0f, 0.0f },
        { "modulation_13_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_14_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_14_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_14_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_14_power", -10.0f, 10.0f, 0.0f },
        { "modulation_14_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_15_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_15_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_15_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_15_power", -10.0f, 10.0f, 0.0f },
        { "modulation_15_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_16_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_16_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_16_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_16_power", -10.0f, 10.0f, 0.0f },
        { "modulation_16_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_17_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_17_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_17_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_17_power", -10.0f, 10.0f, 0.0f },
        { "modulation_17_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_18_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_18_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_18_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_18_power", -10.0f, 10.0f, 0.0f },
        { "modulation_18_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_19_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_19_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_19_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_19_power", -10.0f, 10.0f, 0.0f },
        { "modulation_19_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_1_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_1_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_1_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_1_power", -10.0f, 10.0f, 0.0f },
        { "modulation_1_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_20_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_20_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_20_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_20_power", -10.0f, 10.0f, 0.0f },
        { "modulation_20_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_21_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_21_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_21_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_21_power", -10.0f, 10.0f, 0.0f },
        { "modulation_21_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_22_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_22_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_22_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_22_power", -10.0f, 10.0f, 0.0f },
        { "modulation_22_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_23_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_23_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_23_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_23_power", -10.0f, 10.0f, 0.0f },
        { "modulation_23_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_24_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_24_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_24_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_24_power", -10.0f, 10.0f, 0.0f },
        { "modulation_24_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_25_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_25_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_25_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_25_power", -10.0f, 10.0f, 0.0f },
        { "modulation_25_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_26_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_26_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_26_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_26_power", -10.0f, 10.0f, 0.0f },
        { "modulation_26_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_27_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_27_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_27_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_27_power", -10.0f, 10.0f, 0.0f },
        { "modulation_27_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_28_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_28_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_28_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_28_power", -10.0f, 10.0f, 0.0f },
        { "modulation_28_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_29_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_29_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_29_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_29_power", -10.0f, 10.0f, 0.0f },
        { "modulation_29_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_2_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_2_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_2_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_2_power", -10.0f, 10.0f, 0.0f },
        { "modulation_2_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_30_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_30_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_30_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_30_power", -10.0f, 10.0f, 0.0f },
        { "modulation_30_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_31_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_31_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_31_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_31_power", -10.0f, 10.0f, 0.0f },
        { "modulation_31_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_32_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_32_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_32_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_32_power", -10.0f, 10.0f, 0.0f },
        { "modulation_32_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_33_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_33_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_33_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_33_power", -10.0f, 10.0f, 0.0f },
        { "modulation_33_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_34_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_34_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_34_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_34_power", -10.0f, 10.0f, 0.0f },
        { "modulation_34_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_35_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_35_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_35_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_35_power", -10.0f, 10.0f, 0.0f },
        { "modulation_35_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_36_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_36_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_36_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_36_power", -10.0f, 10.0f, 0.0f },
        { "modulation_36_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_37_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_37_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_37_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_37_power", -10.0f, 10.0f, 0.0f },
        { "modulation_37_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_38_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_38_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_38_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_38_power", -10.0f, 10.0f, 0.0f },
        { "modulation_38_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_39_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_39_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_39_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_39_power", -10.0f, 10.0f, 0.0f },
        { "modulation_39_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_3_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_3_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_3_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_3_power", -10.0f, 10.0f, 0.0f },
        { "modulation_3_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_40_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_40_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_40_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_40_power", -10.0f, 10.0f, 0.0f },
        { "modulation_40_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_41_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_41_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_41_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_41_power", -10.0f, 10.0f, 0.0f },
        { "modulation_41_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_42_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_42_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_42_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_42_power", -10.0f, 10.0f, 0.0f },
        { "modulation_42_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_43_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_43_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_43_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_43_power", -10.0f, 10.0f, 0.0f },
        { "modulation_43_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_44_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_44_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_44_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_44_power", -10.0f, 10.0f, 0.0f },
        { "modulation_44_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_45_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_45_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_45_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_45_power", -10.0f, 10.0f, 0.0f },
        { "modulation_45_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_46_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_46_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_46_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_46_power", -10.0f, 10.0f, 0.0f },
        { "modulation_46_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_47_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_47_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_47_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_47_power", -10.0f, 10.0f, 0.0f },
        { "modulation_47_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_48_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_48_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_48_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_48_power", -10.0f, 10.0f, 0.0f },
        { "modulation_48_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_49_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_49_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_49_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_49_power", -10.0f, 10.0f, 0.0f },
        { "modulation_49_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_4_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_4_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_4_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_4_power", -10.0f, 10.0f, 0.0f },
        { "modulation_4_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_50_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_50_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_50_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_50_power", -10.0f, 10.0f, 0.0f },
        { "modulation_50_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_51_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_51_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_51_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_51_power", -10.0f, 10.0f, 0.0f },
        { "modulation_51_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_52_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_52_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_52_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_52_power", -10.0f, 10.0f, 0.0f },
        { "modulation_52_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_53_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_53_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_53_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_53_power", -10.0f, 10.0f, 0.0f },
        { "modulation_53_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_54_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_54_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_54_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_54_power", -10.0f, 10.0f, 0.0f },
        { "modulation_54_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_55_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_55_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_55_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_55_power", -10.0f, 10.0f, 0.0f },
        { "modulation_55_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_56_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_56_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_56_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_56_power", -10.0f, 10.0f, 0.0f },
        { "modulation_56_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_57_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_57_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_57_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_57_power", -10.0f, 10.0f, 0.0f },
        { "modulation_57_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_58_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_58_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_58_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_58_power", -10.0f, 10.0f, 0.0f },
        { "modulation_58_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_59_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_59_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_59_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_59_power", -10.0f, 10.0f, 0.0f },
        { "modulation_59_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_5_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_5_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_5_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_5_power", -10.0f, 10.0f, 0.0f },
        { "modulation_5_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_60_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_60_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_60_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_60_power", -10.0f, 10.0f, 0.0f },
        { "modulation_60_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_61_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_61_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_61_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_61_power", -10.0f, 10.0f, 0.0f },
        { "modulation_61_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_62_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_62_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_62_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_62_power", -10.0f, 10.0f, 0.0f },
        { "modulation_62_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_63_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_63_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_63_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_63_power", -10.0f, 10.0f, 0.0f },
        { "modulation_63_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_64_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_64_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_64_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_64_power", -10.0f, 10.0f, 0.0f },
        { "modulation_64_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_6_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_6_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_6_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_6_power", -10.0f, 10.0f, 0.0f },
        { "modulation_6_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_7_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_7_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_7_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_7_power", -10.0f, 10.0f, 0.0f },
        { "modulation_7_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_8_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_8_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_8_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_8_power", -10.0f, 10.0f, 0.0f },
        { "modulation_8_stereo", 0.0f, 1.0f, 0.0f },
        { "modulation_9_amount", -1.0f, 1.0f, 0.0f },
        { "modulation_9_bipolar", 0.0f, 1.0f, 0.0f },
        { "modulation_9_bypass", 0.0f, 1.0f, 0.0f },
        { "modulation_9_power", -10.0f, 10.0f, 0.0f },
        { "modulation_9_stereo", 0.0f, 1.0f, 0.0f },
        { "mpe_bend_range", 1.0f, 96.0f, 48.0f },
        { "mpe_enabled", 0.0f, 1.0f, 1.0f },
        { "osc_1_destination", 0.0f, 14.0f, 0.0f },
        { "osc_1_detune_power", -5.0f, 5.0f, 1.5f },
        { "osc_1_detune_range", 0.0f, 48.0f, 2.0f },
        { "osc_1_distortion_amount", 0.0f, 1.0f, 0.5f },
        { "osc_1_distortion_phase", 0.0f, 1.0f, 0.5f },
        { "osc_1_distortion_spread", -0.5f, 0.5f, 0.0f },
        { "osc_1_distortion_type", 0.0f, 12.0f, 0.0f },
        { "osc_1_frame_spread", -128.5f, 128.5f, 0.0f },
        { "osc_1_level", 0.0f, 1.0f, 0.70710678119f },
        { "osc_1_midi_track", 0.0f, 1.0f, 1.0f },
        { "osc_1_on", 0.0f, 1.0f, 1.0f },
        { "osc_1_pan", -1.0f, 1.0f, 0.0f },
        { "osc_1_phase", 0.0f, 1.0f, 0.5f },
        { "osc_1_random_phase", 0.0f, 1.0f, 1.0f },
        { "osc_1_smooth_interpolation", 0.0f, 1.0f, 0.0f },
        { "osc_1_spectral_morph_amount", 0.0f, 1.0f, 0.5f },
        { "osc_1_spectral_morph_phase", 0.0f, 1.0f, 0.5f },
        { "osc_1_spectral_morph_spread", -0.5f, 0.5f, 0.0f },
        { "osc_1_spectral_morph_type", 0.0f, 11.0f, 0.0f },
        { "osc_1_spectral_unison", 0.0f, 1.0f, 1.0f },
        { "osc_1_stack_style", 0.0f, 10.0f, 0.0f },
        { "osc_1_stereo_spread", 0.0f, 1.0f, 1.0f },
        { "osc_1_transpose", -48.0f, 48.0f, 0.0f },
        { "osc_1_transpose_quantize", 0.0f, 8191.0f, 0.0f },
        { "osc_1_tune", -1.0f, 1.0f, 0.0f },
        { "osc_1_unison_blend", 0.0f, 1.0f, 0.8f },
        { "osc_1_unison_detune", 0.0f, 10.0f, 4.472135955f },
        { "osc_1_unison_voices", 1.0f, 16.0f, 1.0f },
        { "osc_1_view_2d", 0.0f, 2.0f, 1.0f },
        { "osc_1_wave_frame", 0.0f, 256.0f, 0.0f },
        { "osc_2_destination", 0.0f, 14.0f, 1.0f },
        { "osc_2_detune_power", -5.0f, 5.0f, 1.5f },
        { "osc_2_detune_range", 0.0f, 48.0f, 2.0f },
        { "osc_2_distortion_amount", 0.0f, 1.0f, 0.5f },
        { "osc_2_distortion_phase", 0.0f, 1.0f, 0.5f },
        { "osc_2_distortion_spread", -0.5f, 0.5f, 0.0f },
        { "osc_2_distortion_type", 0.0f, 12.0f, 0.0f },
        { "osc_2_frame_spread", -128.5f, 128.5f, 0.0f },
        { "osc_2_level", 0.0f, 1.0f, 0.70710678119f },
        { "osc_2_midi_track", 0.0f, 1.0f, 1.0f },
        { "osc_2_on", 0.0f, 1.0f, 0.0f },
        { "osc_2_pan", -1.0f, 1.0f, 0.0f },
        { "osc_2_phase", 0.0f, 1.0f, 0.5f },
        { "osc_2_random_phase", 0.0f, 1.0f, 1.0f },
        { "osc_2_smooth_interpolation", 0.0f, 1.0f, 0.0f },
        { "osc_2_spectral_morph_amount", 0.0f, 1.0f, 0.5f },
        { "osc_2_spectral_morph_phase", 0.0f, 1.0f, 0.5f },
        { "osc_2_spectral_morph_spread", -0.5f, 0.5f, 0.0f },
        { "osc_2_spectral_morph_type", 0.0f, 11.0f, 0.0f },
        { "osc_2_spectral_unison", 0.0f, 1.0f, 1.0f },
        { "osc_2_stack_style", 0.0f, 10.0f, 0.0f },
        { "osc_2_stereo_spread", 0.0f, 1.0f, 1.0f },
        { "osc_2_transpose", -48.0f, 48.0f, 0.0f },
        { "osc_2_transpose_quantize", 0.0f, 8191.0f, 0.0f },
        { "osc_2_tune", -1.0f, 1.0f, 0.0f },
        { "osc_2_unison_blend", 0.0f, 1.0f, 0.8f },
        { "osc_2_unison_detune", 0.0f, 10.0f, 4.472135955f },
        { "osc_2_unison_voices", 1.0f, 16.0f, 1.0f },
        { "osc_2_view_2d", 0.0f, 2.0f, 1.0f },
        { "osc_2_wave_frame", 0.0f, 256.0f, 0.0f },
        { "osc_3_destination", 0.0f, 14.0f, 3.0f },
        { "osc_3_detune_power", -5.0f, 5.0f, 1.5f },
        { "osc_3_detune_range", 0.0f, 48.0f, 2.0f },
        { "osc_3_distortion_amount", 0.0f, 1.0f, 0.5f },
        { "osc_3_distortion_phase", 0.0f, 1.0f, 0.5f },
        { "osc_3_distortion_spread", -0.5f, 0.5f, 0.0f },
        { "osc_3_distortion_type", 0.0f, 12.0f, 0.0f },
        { "osc_3_frame_spread", -128.5f, 128.5f, 0.0f },
        { "osc_3_level", 0.0f, 1.0f, 0.70710678119f },
        { "osc_3_midi_track", 0.0f, 1.0f, 1.0f },
        { "osc_3_on", 0.0f, 1.0f, 0.0f },
        { "osc_3_pan", -1.0f, 1.0f, 0.0f },
        { "osc_3_phase", 0.0f, 1.0f, 0.5f },
        { "osc_3_random_phase", 0.0f, 1.0f, 1.0f },
        { "osc_3_smooth_interpolation", 0.0f, 1.0f, 0.0f },
        { "osc_3_spectral_morph_amount", 0.0f, 1.0f, 0.5f },
        { "osc_3_spectral_morph_phase", 0.0f, 1.0f, 0.5f },
        { "osc_3_spectral_morph_spread", -0.5f, 0.5f, 0.0f },
        { "osc_3_spectral_morph_type", 0.0f, 11.0f, 0.0f },
        { "osc_3_spectral_unison", 0.0f, 1.0f, 1.0f },
        { "osc_3_stack_style", 0.0f, 10.0f, 0.0f },
        { "osc_3_stereo_spread", 0.0f, 1.0f, 1.0f },
        { "osc_3_transpose", -48.0f, 48.0f, 0.0f },
        { "osc_3_transpose_quantize", 0.0f, 8191.0f, 0.0f },
        { "osc_3_tune", -1.0f, 1.0f, 0.0f },
        { "osc_3_unison_blend", 0.0f, 1.0f, 0.8f },
        { "osc_3_unison_detune", 0.0f, 10.0f, 4.472135955f },
        { "osc_3_unison_voices", 1.0f, 16.0f, 1.0f },
        { "osc_3_view_2d", 0.0f, 2.0f, 1.0f },
        { "osc_3_wave_frame", 0.0f, 256.0f, 0.0f },
        { "oversampling", 0.0f, 3.0f, 1.0f },
        { "phaser_blend", 0.0f, 2.0f, 1.0f },
        { "phaser_center", 8.0f, 136.0f, 80.0f },
        { "phaser_dry_wet", 0.0f, 1.0f, 1.0f },
        { "phaser_feedback", 0.0f, 1.0f, 0.5f },
        { "phaser_frequency", -5.0f, 2.0f, -3.0f },
        { "phaser_mod_depth", 0.0f, 48.0f, 24.0f },
        { "phaser_on", 0.0f, 1.0f, 0.0f },
        { "phaser_phase_offset", 0.0f, 1.0f, 0.33333333f },
        { "phaser_sync", 0.0f, 3.0f, 1.0f },
        { "phaser_tempo", 0.0f, 10.0f, 3.0f },
        { "pitch_bend_range", 0.0f, 48.0f, 2.0f },
        { "pitch_wheel", -1.0f, 1.0f, 0.0f },
        { "polyphony", 1.0f, 32.0f, 8.0f },
        { "portamento_force", 0.0f, 1.0f, 0.0f },
        { "portamento_scale", 0.0f, 1.0f, 0.0f },
        { "portamento_slope", -8.0f, 8.0f, 0.0f },
        { "portamento_time", -10.0f, 4.0f, -10.0f },
        { "random_1_frequency", -7.0f, 9.0f, 1.0f },
        { "random_1_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "random_1_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "random_1_stereo", 0.0f, 1.0f, 0.0f },
        { "random_1_style", 0.0f, 3.0f, 0.0f },
        { "random_1_sync", 0.0f, 4.0f, 1.0f },
        { "random_1_sync_type", 0.0f, 1.0f, 0.0f },
        { "random_1_tempo", 0.0f, 12.0f, 8.0f },
        { "random_2_frequency", -7.0f, 9.0f, 1.0f },
        { "random_2_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "random_2_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "random_2_stereo", 0.0f, 1.0f, 0.0f },
        { "random_2_style", 0.0f, 3.0f, 0.0f },
        { "random_2_sync", 0.0f, 4.0f, 1.0f },
        { "random_2_sync_type", 0.0f, 1.0f, 0.0f },
        { "random_2_tempo", 0.0f, 12.0f, 8.0f },
        { "random_3_frequency", -7.0f, 9.0f, 1.0f },
        { "random_3_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "random_3_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "random_3_stereo", 0.0f, 1.0f, 0.0f },
        { "random_3_style", 0.0f, 3.0f, 0.0f },
        { "random_3_sync", 0.0f, 4.0f, 1.0f },
        { "random_3_sync_type", 0.0f, 1.0f, 0.0f },
        { "random_3_tempo", 0.0f, 12.0f, 8.0f },
        { "random_4_frequency", -7.0f, 9.0f, 1.0f },
        { "random_4_keytrack_transpose", -60.0f, 36.0f, -12.0f },
        { "random_4_keytrack_tune", -1.0f, 1.0f, 0.0f },
        { "random_4_stereo", 0.0f, 1.0f, 0.0f },
        { "random_4_style", 0.0f, 3.0f, 0.0f },
        { "random_4_sync", 0.0f, 4.0f, 1.0f },
        { "random_4_sync_type", 0.0f, 1.0f, 0.0f },
        { "random_4_tempo", 0.0f, 12.0f, 8.0f },
        { "reverb_chorus_amount", 0.0f, 1.0f, 0.223607f },
        { "reverb_chorus_frequency", -8.0f, 3.0f, -2.0f },
        { "reverb_decay_time", -6.0f, 6.0f, 0.0f },
        { "reverb_delay", 0.0f, 0.3f, 0.0f },
        { "reverb_dry_wet", 0.0f, 1.0f, 0.25f },
        { "reverb_high_shelf_cutoff", 0.0f, 128.0f, 90.0f },
        { "reverb_high_shelf_gain", -6.0f, 0.0f, -1.0f },
        { "reverb_low_shelf_cutoff", 0.0f, 128.0f, 0.0f },
        { "reverb_low_shelf_gain", -6.0f, 0.0f, 0.0f },
        { "reverb_on", 0.0f, 1.0f, 0.0f },
        { "reverb_pre_high_cutoff", 0.0f, 128.0f, 110.0f },
        { "reverb_pre_low_cutoff", 0.0f, 128.0f, 0.0f },
        { "reverb_size", 0.0f, 1.0f, 0.5f },
        { "reverb_stereo_width", 0.0f, 2.0f, 1.0f },
        { "sample_bounce", 0.0f, 1.0f, 0.0f },
        { "sample_destination", 0.0f, 14.0f, 3.0f },
        { "sample_keytrack", 0.0f, 1.0f, 0.0f },
        { "sample_level", 0.0f, 1.0f, 0.70710678119f },
        { "sample_loop", 0.0f, 1.0f, 1.0f },
        { "sample_on", 0.0f, 1.0f, 0.0f },
        { "sample_pan", -1.0f, 1.0f, 0.0f },
        { "sample_random_phase", 0.0f, 1.0f, 0.0f },
        { "sample_transpose", -48.0f, 48.0f, 0.0f },
        { "sample_transpose_quantize", 0.0f, 8191.0f, 0.0f },
        { "sample_tune", -1.0f, 1.0f, 0.0f },
        { "stereo_mode", 0.0f, 1.0f, 0.0f },
        { "stereo_routing", 0.0f, 1.0f, 1.0f },
        { "velocity_track", -1.0f, 1.0f, 0.0f },
        { "view_spectrogram", 0.0f, 2.0f, 0.0f },
        { "voice_amplitude", 0.0f, 1.0f, 1.0f },
        { "voice_override", 0.0f, 1.0f, 0.0f },
        { "voice_priority", 0.0f, 4.0f, 4.0f },
        { "voice_transpose", -48.0f, 48.0f, 0.0f },
        { "voice_tune", -1.0f, 1.0f, 0.0f },
        { "volume", 0.0f, 7399.4404f, 5473.0404f },
    };

    // The count above is documentation unless something checks it, and a stale
    // count makes the tail of the table unreachable without a word - the name
    // simply looks unknown and the write is dropped. Tie the two together so
    // adding a row and forgetting the number is a build error.
    static_assert(sizeof(kVitalRanges) / sizeof(kVitalRanges[0]) == kNumVitalParams,
                  "kNumVitalParams must match the size of kVitalRanges");

    /// Declared range of a Vital parameter, or nullptr when the name is unknown.
    inline const VitalRange* vitalRange(const char* name)
    {
        for (size_t i = 0; i < sizeof(kVitalRanges) / sizeof(kVitalRanges[0]); ++i)
            if (std::strcmp(kVitalRanges[i].name, name) == 0) return &kVitalRanges[i];
        return nullptr;
    }

    /// Vital's bound for `name`; false when `name` is not a Vital parameter
    /// (the caller then skips the write, exactly like the reference does).
    inline bool clampVital(const char* name, float& value)
    {
        const VitalRange* r = vitalRange(name);
        if (r == nullptr) return false;
        if (value < r->lo) value = r->lo;
        else if (value > r->hi) value = r->hi;
        return true;
    }

    /// Vital's factory default for a parameter (0 when the name is unknown).
    inline float vitalDefault(const char* name)
    {
        const VitalRange* r = vitalRange(name);
        return r != nullptr ? r->def : 0.0f;
    }


    // ---- Serum 1 filter type catalog -------------------------------------
    // filter_N_model: 0 Analog 1 Dirty 2 Ladder 3 Digital 4 Diode 5 Formant 6 Comb 7 Phaser
    // filter_N_style / blend semantics: see filter_map.py's module docstring.
    constexpr float kFilterNoValue = -1.0e30f;   // "field not set" sentinel
    constexpr int kFilterModelAnalog = 0, kFilterModelDirty = 1, kFilterModelLadder = 2,
                    kFilterModelDigital = 3, kFilterModelDiode = 4, kFilterModelFormant = 5,
                    kFilterModelComb = 6, kFilterModelPhaser = 7;
    constexpr int kStyleNotchBlend = 2;
    constexpr int kStyleBpn = 4;
    constexpr int kCombBandComb = 3;
    constexpr int kCombLhComb = 0;
    constexpr float kBlendLow = 0.0f;
    constexpr float kBlendBand = 1.0f;
    constexpr float kBlendHigh = 2.0f;
    constexpr float kBlendNotch = 1.0f;
    constexpr float kBpnPeak = 1.0f;
    constexpr float kBlendTransposeMin = 0.0f;
    constexpr float kBlendTransposeMax = 84.0f;
    constexpr float kFormantTransposeRange = 12.0f;
    constexpr float kCutoffMinNote = 8.0f;
    constexpr float kCutoffMaxNote = 136.0f;
    constexpr float kSerumCutoffMaxNote = 135.0f;

    constexpr int kVarRole_none = 0;
    constexpr int kVarRole_second_cutoff = 1;
    constexpr int kVarRole_morph_blend = 2;
    constexpr int kVarRole_gain = 3;
    constexpr int kVarRole_formant = 4;
    constexpr int kVarRole_width = 5;
    constexpr int kVarRole_comb_freq = 6;
    constexpr int kVarRole_feedback_filter = 7;
    constexpr int kVarRole_scream = 8;
    constexpr int kVarRole_thru = 9;
    constexpr int kVarRole_damp = 10;
    constexpr int kVarRole_boeuf = 11;

    /// One Serum filter type's Vital target.
    struct FilterTarget
    {
        int   model, style;
        float blend;
        int   varRole;
        int   resonancePolarity;                       // +1 / -1 (comb feedback sign)
        float blendTranspose, mixHint, driveHintDb;     // kFilterNoValue when unset
        float formantX, formantY;                       // kFilterNoValue when unset
        int   secondModel, secondStyle;                 // -1 = no secondary stage
        float secondBlend;
    };

    // Serum's filter menu, in stored-index order (filter_map.SERUM1_FILTER_NAMES)
    inline const char* const kSerum1FilterNames[] = {
        "MG Low 6",
        "MG Low 12",
        "MG Low 18",
        "MG Low 24",
        "Low 6",
        "Low 12",
        "Low 18",
        "Low 24",
        "High 6",
        "High 12",
        "High 18",
        "High 24",
        "Band 12",
        "Band 24",
        "Peak 12",
        "Peak 24",
        "Notch 12",
        "Notch 24",
        "LH 6",
        "LH 12",
        "LB 12",
        "LP 12",
        "LN 12",
        "HB 12",
        "HP 12",
        "HN 12",
        "BP 12",
        "BN 12",
        "PP 12",
        "PN 12",
        "NN 12",
        "L/B/H 12",
        "L/B/H 24",
        "L/P/H 12",
        "L/P/H 24",
        "L/N/H 12",
        "L/N/H 24",
        "B/P/N 12",
        "B/P/N 24",
        "Cmb +",
        "Cmb -",
        "Cmb L6+",
        "Cmb L6-",
        "Cmb H6+",
        "Cmb H6-",
        "Cmb HL6+",
        "Cmb HL6-",
        "Flg +",
        "Flg -",
        "Flg L6+",
        "Flg L6-",
        "Flg H6+",
        "Flg H6-",
        "Flg HL6+",
        "Flg HL6-",
        "Phs 12+",
        "Phs 12-",
        "Phs 24+",
        "Phs 24-",
        "Phs 36+",
        "Phs 36-",
        "Phs 48+",
        "Phs 48-",
        "Phs 48L6+",
        "Phs 48L6-",
        "Phs 48H6+",
        "Phs 48H6-",
        "Phs 48HL6+",
        "Phs 48HL6-",
        "FPhs 12HL6+",
        "FPhs 12HL6-",
        "Low EQ 6",
        "Low EQ 12",
        "Band EQ 12",
        "High EQ 6",
        "High EQ 12",
        "Ring Mod",
        "Ring Modx2",
        "SampHold",
        "SampHold-",
        "Combs",
        "Allpasses",
        "Reverb",
        "French LP",
        "German LP",
        "Add Bass",
        "Formant-I",
        "Formant-II",
        "Formant-III",
        "Bandreject",
        "Dist.Comb 1 LP",
        "Dist.Comb 1 BP",
        "Dist.Comb 2 LP",
        "Dist.Comb 2 BP",
        "Scream LP",
        "Scream BP",
    };
    constexpr int kNumSerum1Filters = 96;

    inline const FilterTarget kSerum1FilterTargets[] = {
        { 2, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 0: MG Low 6
        { 2, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 1: MG Low 12
        { 2, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 2: MG Low 18
        { 2, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 3: MG Low 24
        { 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 4: Low 6
        { 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 5: Low 12
        { 0, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 6: Low 18
        { 0, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 7: Low 24
        { 0, 0, 2.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 8: High 6
        { 0, 0, 2.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 9: High 12
        { 0, 1, 2.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 10: High 18
        { 0, 1, 2.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 11: High 24
        { 0, 0, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 12: Band 12
        { 0, 1, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 13: Band 24
        { 0, 4, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 14: Peak 12
        { 0, 4, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 15: Peak 24
        { 0, 2, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 16: Notch 12
        { 0, 2, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 17: Notch 24
        { 0, 0, 0.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 0, 2.0f },   // 18: LH 6
        { 0, 0, 0.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 0, 2.0f },   // 19: LH 12
        { 0, 0, 0.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 0, 1.0f },   // 20: LB 12
        { 0, 0, 0.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 4, 1.0f },   // 21: LP 12
        { 0, 0, 0.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 2, 1.0f },   // 22: LN 12
        { 0, 0, 2.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 0, 1.0f },   // 23: HB 12
        { 0, 0, 2.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 4, 1.0f },   // 24: HP 12
        { 0, 0, 2.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 2, 1.0f },   // 25: HN 12
        { 0, 0, 1.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 4, 1.0f },   // 26: BP 12
        { 0, 0, 1.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 2, 1.0f },   // 27: BN 12
        { 0, 4, 1.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 4, 1.0f },   // 28: PP 12
        { 0, 4, 1.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 2, 1.0f },   // 29: PN 12
        { 0, 2, 1.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 2, 1.0f },   // 30: NN 12
        { 0, 0, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 31: L/B/H 12
        { 0, 1, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 32: L/B/H 24
        { 0, 0, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 33: L/P/H 12
        { 0, 1, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 34: L/P/H 24
        { 0, 2, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 35: L/N/H 12
        { 0, 2, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 36: L/N/H 24
        { 0, 4, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 37: B/P/N 12
        { 0, 4, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 38: B/P/N 24
        { 6, 0, 0.0f, kVarRole_none, 1, 84.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 39: Cmb +
        { 6, 0, 0.0f, kVarRole_none, -1, 84.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 40: Cmb -
        { 6, 0, 0.0f, kVarRole_feedback_filter, 1, 42.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 41: Cmb L6+
        { 6, 0, 0.0f, kVarRole_feedback_filter, -1, 42.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 42: Cmb L6-
        { 6, 0, 2.0f, kVarRole_feedback_filter, 1, 42.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 43: Cmb H6+
        { 6, 0, 2.0f, kVarRole_feedback_filter, -1, 42.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 44: Cmb H6-
        { 6, 3, 0.5f, kVarRole_feedback_filter, 1, 0.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 45: Cmb HL6+
        { 6, 3, 0.5f, kVarRole_feedback_filter, -1, 0.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 46: Cmb HL6-
        { 6, 1, 0.0f, kVarRole_none, 1, 84.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 47: Flg +
        { 6, 2, 0.0f, kVarRole_none, -1, 84.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 48: Flg -
        { 6, 1, 0.0f, kVarRole_feedback_filter, 1, 42.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 49: Flg L6+
        { 6, 2, 0.0f, kVarRole_feedback_filter, -1, 42.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 50: Flg L6-
        { 6, 1, 2.0f, kVarRole_feedback_filter, 1, 42.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 51: Flg H6+
        { 6, 2, 2.0f, kVarRole_feedback_filter, -1, 42.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 52: Flg H6-
        { 6, 4, 0.5f, kVarRole_feedback_filter, 1, 0.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 53: Flg HL6+
        { 6, 5, 0.5f, kVarRole_feedback_filter, -1, 0.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 54: Flg HL6-
        { 7, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 55: Phs 12+
        { 7, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 56: Phs 12-
        { 7, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 57: Phs 24+
        { 7, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 58: Phs 24-
        { 7, 0, 0.5f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 59: Phs 36+
        { 7, 1, 0.5f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 60: Phs 36-
        { 7, 0, 1.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 61: Phs 48+
        { 7, 1, 1.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 62: Phs 48-
        { 7, 0, 1.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 63: Phs 48L6+
        { 7, 1, 1.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 64: Phs 48L6-
        { 7, 0, 1.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 65: Phs 48H6+
        { 7, 1, 1.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 66: Phs 48H6-
        { 7, 0, 1.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 67: Phs 48HL6+
        { 7, 1, 1.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 68: Phs 48HL6-
        { 7, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 69: FPhs 12HL6+
        { 7, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 70: FPhs 12HL6-
        { 0, 0, 0.0f, kVarRole_gain, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 71: Low EQ 6
        { 0, 0, 0.0f, kVarRole_gain, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 72: Low EQ 12
        { 0, 0, 1.0f, kVarRole_gain, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 73: Band EQ 12
        { 0, 0, 2.0f, kVarRole_gain, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 74: High EQ 6
        { 0, 0, 2.0f, kVarRole_gain, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 75: High EQ 12
        { 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, 0.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 76: Ring Mod
        { 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, 0.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 77: Ring Modx2
        { 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, 0.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 78: SampHold
        { 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, 0.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 79: SampHold-
        { 6, 0, 0.0f, kVarRole_damp, 1, 84.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 80: Combs
        { 6, 0, 0.0f, kVarRole_damp, 1, 84.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 81: Allpasses
        { 6, 0, 0.0f, kVarRole_damp, 1, 84.0f, 0.5f, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 82: Reverb
        { 4, 1, 0.0f, kVarRole_boeuf, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 83: French LP
        { 2, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 84: German LP
        { 0, 0, 0.0f, kVarRole_thru, 1, kFilterNoValue, kFilterNoValue, 4.0f, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 85: Add Bass
        { 5, 0, 0.0f, kVarRole_formant, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, 0.5f, -1, -1, 0.0f },   // 86: Formant-I
        { 5, 1, 0.0f, kVarRole_formant, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, 0.5f, -1, -1, 0.0f },   // 87: Formant-II
        { 5, 0, 0.0f, kVarRole_formant, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, 0.5f, -1, -1, 0.0f },   // 88: Formant-III
        { 0, 2, 1.0f, kVarRole_width, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 89: Bandreject
        { 6, 0, 0.0f, kVarRole_comb_freq, 1, 42.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 90: Dist.Comb 1 LP
        { 6, 3, 0.5f, kVarRole_comb_freq, 1, 42.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 91: Dist.Comb 1 BP
        { 6, 0, 0.0f, kVarRole_comb_freq, -1, 42.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 92: Dist.Comb 2 LP
        { 6, 3, 0.5f, kVarRole_comb_freq, -1, 42.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 93: Dist.Comb 2 BP
        { 1, 1, 0.0f, kVarRole_scream, 1, kFilterNoValue, kFilterNoValue, 14.0f, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 94: Scream LP
        { 1, 1, 1.0f, kVarRole_scream, 1, kFilterNoValue, kFilterNoValue, 14.0f, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f },   // 95: Scream BP
    };

    // ---- Serum 2 (.SerumPreset) tables ------------------------------------
    // modulation sources, indexed by Serum 2's source id ("" = none)
    inline const char* const kS2SourceNames[] = {
        "",   // 0
        "mod_wheel",   // 1
        "env_1",   // 2
        "env_2",   // 3
        "env_3",   // 4
        "env_4",   // 5
        "lfo_1",   // 6
        "lfo_2",   // 7
        "lfo_3",   // 8
        "lfo_4",   // 9
        "lfo_5",   // 10
        "lfo_6",   // 11
        "lfo_7",   // 12
        "lfo_8",   // 13
        "",   // 14
        "",   // 15
        "velocity",   // 16
        "note",   // 17
        "aftertouch",   // 18
        "poly_aftertouch",   // 19
        "noise_osc",   // 20
        "note_random_1",   // 21
        "note_random_2",   // 22
        "note_alt_1",   // 23
        "note_alt_2",   // 24
        "macro_1",   // 25
        "macro_2",   // 26
        "macro_3",   // 27
        "macro_4",   // 28
        "",   // 29
        "",   // 30
        "",   // 31
        "",   // 32
        "pitch_bend",   // 33
        "mpe_x",   // 34
        "mpe_y",   // 35
        "mpe_z",   // 36
        "release_velocity",   // 37
        "fixed",   // 38
    };
    constexpr int kNumS2Sources = 39;
    inline const char* s2SourceName(int id)
    {
        return (id >= 0 && id < kNumS2Sources) ? kS2SourceNames[id] : "";
    }

    // sources with no Vital counterpart, by id (label used in the report)
    struct S2Unsupported { int id; const char* name; };
    inline const S2Unsupported kS2UnsupportedSources[] = {
        { 14, "LFO 9" },
        { 15, "LFO 10" },
        { 29, "Macro 5" },
        { 30, "Macro 6" },
        { 31, "Macro 7" },
        { 32, "Macro 8" },
        { 49, "OSC A audio" },
        { 50, "OSC B audio" },
        { 51, "OSC C audio" },
        { 52, "Sub OSC audio" },
        { 53, "Filter 1 audio" },
        { 54, "Filter 2 audio" },
        { 55, "Active Voices" },
        { 56, "Voice Mod 1" },
        { 57, "Voice Mod 2" },
        { 58, "Voice Index" },
        { 59, "NoteOn Rand (Discrete)" },
    };
    inline const char* s2UnsupportedSource(int id)
    {
        for (const auto& e : kS2UnsupportedSources)
            if (e.id == id) return e.name;
        return nullptr;
    }

    // modulation destination (module type, parameter name) -> vital template;
    // "{n}" is filled with the 1-based module index where present.
    struct S2Dest { const char* moduleType; const char* paramName; const char* vital; };
    inline const S2Dest kS2DestTargets[] = {
        { "Env", "kParamAttack", "env_{n}_attack" },
        { "Env", "kParamDecay", "env_{n}_decay" },
        { "Env", "kParamRelease", "env_{n}_release" },
        { "Env", "kParamSustain", "env_{n}_sustain" },
        // Serum 2's three envelope CURVE knobs land on Vital's three *_power
        // knobs (see Serum2Converter.h envPower).  Negative scale, see the
        // kS2AmountScales comment: the converter's slope is -kEnvCurveScale
        // units of power per unit of curve.
        { "Env", "kParamCurve1", "env_{n}_attack_power" },
        { "Env", "kParamCurve2", "env_{n}_decay_power" },
        { "Env", "kParamCurve3", "env_{n}_release_power" },
        // FXBode exists in neither the upstream Python tables nor the upstream
        // converter - it is an ErraSynth addition, and these entries were added
        // by hand alongside it.  84 of the factory presets route a modulation at
        // the Bode, 75 of them at kParamWet, so without these the shifter would
        // import silent in exactly the presets that were using it: they store
        // MIX at 0 and let the modulation be what brings it in.
        //
        // DIR appears twice over on purpose.  Its base value is folded onto the
        // shifter's width/direction pair (see FxpVitalFx2.h bode()), and a
        // modulation can only land on one of the two, so it lands on the
        // continuous one - direction is an indexed off/on control.
        //
        // The amounts need no rescale entry: the table applies the default 1.0,
        // which reads a Serum amount as a percentage of the knob's travel, and
        // that is what these knobs are - the same reading the chorus, delay,
        // distortion, filter and reverb wet amounts already rely on.  The two
        // that are not percentage knobs (DELAY, which is seconds, and LEVEL,
        // which is dB) will therefore come out weaker than Serum intended rather
        // than stronger, which is the direction to be wrong in.
        { "FXBode", "kParamBlur", "frequency_shifter_blur" },
        { "FXBode", "kParamDelayBalance", "frequency_shifter_delay_balance" },
        { "FXBode", "kParamDelayTime", "frequency_shifter_delay" },
        { "FXBode", "kParamFeedback", "frequency_shifter_feedback" },
        { "FXBode", "kParamLevelOut", "frequency_shifter_level" },
        { "FXBode", "kParamMonoInput", "frequency_shifter_mono_input" },
        { "FXBode", "kParamOutputMix", "frequency_shifter_width" },
        { "FXBode", "kParamOutputWidth", "frequency_shifter_width" },
        { "FXBode", "kParamRange", "frequency_shifter_range" },
        { "FXBode", "kParamShift", "frequency_shifter_shift" },
        { "FXBode", "kParamWet", "frequency_shifter_dry_wet" },
        // ---- Serum 2 FX modulation destinations ----------------------------
        // A row is only added here when all three hold, so that landing a
        // modulation on the target cannot fight the base value:
        //
        //   1. the converter writes that Vital parameter unconditionally for
        //      this module (not only for some filter types or some reverb
        //      kinds, and not into a slot picked at run time);
        //   2. the transform from the Serum knob to it is monotonic, so the
        //      direction of the modulation is preserved; the one that inverts
        //      (BW -> resonance) is listed here too and carries a negative
        //      amount scale, as do the envelope curves further up.
        //   3. the target exists in kVitalRanges, which convertModulations()
        //      checks anyway - a bad name would turn a silent drop into a
        //      different complaint rather than into sound.
        //
        // Deliberately absent, each for a reason that a table cannot express:
        //   EQ (all six / gain / freq / reso) and HyperD (wet, DimE wet) -
        //     the Vital slot depends on which module claimed it first, so the
        //     destination is run-time state, not a constant string;
        //   Comp thresh / ratio / RatioBelow - the parameters exist, but Vital
        //     builds them as static controls, so no modulation can reach them
        //     (kS2StaticOnly below carries the evidence);
        //   Comp thresh / ratio / makeup / ThreshUD - one Serum knob feeds the
        //     low, band and high bands at once, which needs a fan-out row;
        //   Utility WIDTH / PAN, VoiceFilter LEVEL, second warp slot, the two
        //     FX buses and every non-wavetable oscillator engine - Vital has
        //     no parameter for them at all.
        //
        // Amounts keep the default 1.0 reading (a Serum percentage spans the
        // same travel as the Vital knob) because every target below is a
        // percentage knob on the Serum side; the exceptions are the *_power
        // targets, distortion BW and flanger feedback, which are scaled.
        { "FXChorus", "kParamDelay", "chorus_delay_1" },
        { "FXChorus", "kParamDelay2", "chorus_delay_2" },
        { "FXChorus", "kParamDepth", "chorus_mod_depth" },
        { "FXChorus", "kParamFeedback", "chorus_feedback" },
        { "FXChorus", "kParamWet", "chorus_dry_wet" },
        { "FXComp", "kParamRelease", "compressor_release" },
        { "FXComp", "kParamWet", "compressor_mix" },
        // The per-band ratio knobs.  Serum's multiband compressor has an above
        // and a below ratio per band; Vital calls them upper and lower.  These
        // only became routable once the twelve band controls stopped being
        // createBaseControl - see the retired-table note further down.
        { "FXComp", "kParamRatio0", "compressor_low_upper_ratio" },
        { "FXComp", "kParamRatio1", "compressor_band_upper_ratio" },
        { "FXComp", "kParamRatio2", "compressor_high_upper_ratio" },
        { "FXComp", "kParamRatioBelow0", "compressor_low_lower_ratio" },
        { "FXComp", "kParamRatioBelow1", "compressor_band_lower_ratio" },
        { "FXComp", "kParamRatioBelow2", "compressor_high_lower_ratio" },
        // Convolve has no module of its own in Vital: the converter renders it
        // with the algorithmic reverb, so its knobs land on the reverb's.
        { "FXConv", "kParamDecay", "reverb_decay_time" },
        { "FXConv", "kParamPredelay", "reverb_delay" },
        { "FXConv", "kParamSize", "reverb_size" },
        { "FXConv", "kParamWet", "reverb_dry_wet" },
        { "FXDelay", "kParamBW", "delay_filter_spread" },
        { "FXDelay", "kParamFeedback", "delay_feedback" },
        { "FXDelay", "kParamFreq", "delay_filter_cutoff" },
        { "FXDelay", "kParamWet", "delay_dry_wet" },
        // BW -> resonance is the one genuinely inverted mapping in the FX set
        // (FxpVitalFx2.h distortion(): 1 - clamp01((bw - 0.075) / 7.5)), hence
        // the -1.0 scale below.  LPHP -> filter_blend is monotonic and folds
        // onto the 0..2 blend, so it keeps the default.
        { "FXDistortion", "kParamBW", "distortion_filter_resonance" },
        { "FXDistortion", "kParamDrive", "distortion_drive" },
        { "FXDistortion", "kParamFreq", "distortion_filter_cutoff" },
        { "FXDistortion", "kParamLPHP", "distortion_filter_blend" },
        { "FXDistortion", "kParamWet", "distortion_mix" },
        // VAR only reaches filter_fx_blend for filter types with a morph axis;
        // for the others the converter writes a fixed blend and says so, so a
        // modulation here would move a value that was not derived from VAR.
        { "FXFilter", "kParamDrive", "filter_fx_drive" },
        { "FXFilter", "kParamFreq", "filter_fx_cutoff" },
        { "FXFilter", "kParamReso", "filter_fx_resonance" },
        { "FXFilter", "kParamWet", "filter_fx_mix" },
        { "FXFlanger", "kParamDepth", "flanger_mod_depth" },
        { "FXFlanger", "kParamFeedback", "flanger_feedback" },
        { "FXFlanger", "kParamWet", "flanger_dry_wet" },
        { "FXFlanger", "kParamWidth", "flanger_phase_offset" },
        { "FXPhaser", "kParamDepth", "phaser_mod_depth" },
        { "FXPhaser", "kParamFeedback", "phaser_feedback" },
        { "FXPhaser", "kParamFreq", "phaser_center" },
        { "FXPhaser", "kParamWet", "phaser_dry_wet" },
        // Serum's reverb DELAY knob is not the pre-delay: the converter feeds
        // it to reverbRt60() and lands on decay_time, while reverb_delay comes
        // from kParamPreDelay.
        { "FXReverb", "kParamDelay", "reverb_decay_time" },
        { "FXReverb", "kParamSize", "reverb_size" },
        { "FXReverb", "kParamWet", "reverb_dry_wet" },
        { "FXReverb", "kParamWidth", "reverb_stereo_width" },
        { "Global", "kParamMasterTuning", "voice_tune" },
        { "Global", "kParamMasterVolume", "volume" },
        // "lfo_{n}_rate" is special-cased in convertModulations(): it expands to
        // lfo_N_tempo or lfo_N_frequency depending on whether that LFO is in Hz
        // mode.  These three are plain expansions - Serum calls the fade-in
        // RISE, and Vital's smooth_time has no Serum counterpart at all (the
        // converter never writes it), so SMOOTH stays unmapped on purpose.
        { "LFO", "kParamDelay", "lfo_{n}_delay_time" },
        { "LFO", "kParamPhase", "lfo_{n}_phase" },
        { "LFO", "kParamRise", "lfo_{n}_fade_time" },
        { "LFO", "kParamRate", "lfo_{n}_rate" },
        { "Macro", "kParamValue", "macro_control_{n}" },
        { "Oscillator", "kParamCoarsePit", "osc_{n}_transpose" },
        { "Oscillator", "kParamDetune", "osc_{n}_unison_detune" },
        // Serum's unison WIDTH knob is Vital's stereo spread, not its detune
        // width - Serum2Converter.h writes kParamDetuneWid straight onto
        // osc_N_stereo_spread.  (kParamUnisonStereo is a separate knob and the
        // converter ignores it, so it must not be mapped here.)
        { "Oscillator", "kParamDetuneWid", "osc_{n}_stereo_spread" },
        { "Oscillator", "kParamFine", "osc_{n}_tune" },
        { "Oscillator", "kParamOctave", "osc_{n}_transpose" },
        { "Oscillator", "kParamPan", "osc_{n}_pan" },
        { "Oscillator", "kParamPitch", "osc_{n}_transpose" },
        { "Oscillator", "kParamVolume", "osc_{n}_level" },
        { "VoiceFilter", "kParamDrive", "filter_{n}_drive" },
        { "VoiceFilter", "kParamFreq", "filter_{n}_cutoff" },
        { "VoiceFilter", "kParamReso", "filter_{n}_resonance" },
        { "VoiceFilter", "kParamVar", "filter_{n}_blend" },
        { "VoiceFilter", "kParamWet", "filter_{n}_mix" },
        { "WTOsc", "kParamTablePos", "osc_{n}_wave_frame" },
        { "WTOsc", "kParamWarp", "osc_{n}_distortion_amount" },
    };
    inline const char* s2DestVital(const char* moduleType, const char* paramName)
    {
        if (moduleType == nullptr || paramName == nullptr) return nullptr;
        for (const auto& e : kS2DestTargets)
            if (std::strcmp(e.moduleType, moduleType) == 0
                && std::strcmp(e.paramName, paramName) == 0)
                return e.vital;
        return nullptr;
    }

    // key for the per-preset landing table in Ctx::destOverrides
    //
    // Serum addresses a modulation's target by module instance, not just by
    // type and knob: `destModuleID` is rack * 100 + slot (checked against all
    // 626 factory presets - 665 of 665 FX destinations resolve, 0 misses), so
    // a preset with two EQ modules is unambiguous once the id is in the key.
    inline std::string s2DestKey(const char* moduleType, int moduleId, const char* paramName)
    {
        return std::string(moduleType == nullptr ? "" : moduleType) + "@"
             + std::to_string(moduleId) + "."
             + (paramName == nullptr ? "" : paramName);
    }

    // One Serum knob that moves several Vital parameters at once.
    //
    // Vital's modulation entry is one source to one destination, so these can
    // only be expressed by a fan-out (several entries sharing a source and an
    // amount), and a fan-out needs each branch rescaled on its own: Serum's
    // makeup is a linear gain against Vital's dB-per-band trim.  Listed here so
    // the import report says what is actually missing instead of "no
    // equivalent", which reads as if Vital had no makeup at all.
    //
    // The prerequisite is that every branch is a modulation destination, which
    // is what the 2026-10 engine patch established: the twelve band ratios and
    // thresholds are createMonoModControl now, so a fan-out onto them survives
    // the load.  Before that patch this list could only hold makeup, because a
    // routing to any of the others came back with a blank destination.
    struct S2FanOut
    {
        const char* moduleType;
        const char* paramName;
        const char* const* vital;      // null terminated
        const char* why;
    };
    // Serum's makeup is added to every band's gain in dB, so all three band
    // gains move by the same amount - one fan-out, one scale, no per-branch
    // conversion.  That is what makes this one worth having even though the
    // knob is a linear gain on the Serum side: the branch it lands on
    // (compressor_*_gain) is a mono-mod control, so the routing survives.
    inline const char* const kFanCompMakeup[] = {
        "compressor_low_gain", "compressor_band_gain", "compressor_high_gain", nullptr
    };
    // Thresh, Ratio and RatioBelow are single knobs in single-band mode and the
    // shared base for the per-band knobs in multiband mode; compressor() writes
    // all three bands from them either way, so all three move together.
    inline const char* const kFanCompUpperThreshold[] = {
        "compressor_low_upper_threshold", "compressor_band_upper_threshold",
        "compressor_high_upper_threshold", nullptr
    };
    inline const char* const kFanCompUpperRatio[] = {
        "compressor_low_upper_ratio", "compressor_band_upper_ratio",
        "compressor_high_upper_ratio", nullptr
    };
    inline const char* const kFanCompLowerRatio[] = {
        "compressor_low_lower_ratio", "compressor_band_lower_ratio",
        "compressor_high_lower_ratio", nullptr
    };
    inline const S2FanOut kS2FanOuts[] = {
        { "FXComp", "kParamMakeup", kFanCompMakeup, "a linear gain into Vital's per-band dB trim" },
        { "FXComp", "kParamThresh", kFanCompUpperThreshold, "one knob driving all three band thresholds" },
        { "FXComp", "kParamRatio", kFanCompUpperRatio, "one knob driving all three band ratios" },
        { "FXComp", "kParamRatioBelow", kFanCompLowerRatio, "one knob driving all three lower ratios" },
    };
    inline const S2FanOut* s2FanOutEntry(const char* moduleType, const char* paramName)
    {
        if (moduleType == nullptr || paramName == nullptr) return nullptr;
        for (const auto& e : kS2FanOuts)
            if (std::strcmp(e.moduleType, moduleType) == 0
                && std::strcmp(e.paramName, paramName) == 0)
                return &e;
        return nullptr;
    }
    inline const char* s2FanOut(const char* moduleType, const char* paramName)
    {
        const S2FanOut* e = s2FanOutEntry(moduleType, paramName);
        return e == nullptr ? nullptr : e->why;
    }

    // Retired: kS2StaticOnly.
    //
    // Until 2026-10 this table listed the nine FXComp knobs (kParamRatio,
    // kParamRatio0-2, kParamRatioBelow, kParamRatioBelow0-2, kParamThresh)
    // whose modulations had nowhere to go, because Vital built the band ratios
    // and thresholds with createBaseControl.  A routing aimed at one of them
    // was not refused at import - it was dropped while the preset loaded, and
    // what it left behind was an amount with a blank source and destination.
    // Measured on the built binary rather than assumed: BA - INST Palm Mute
    // Pluck's 100 % kParamRatioBelow2 became modulation_5 amount 0.5 with both
    // names blanked, while FX - Creepy CB Radio Chatter's kParamGain2 landed on
    // compressor_high_gain as -0.2489 and stayed.
    //
    // D:/vital/src/synthesis/modules/compressor_module.cpp now creates all
    // twelve of them as createMonoModControl, so the whole list resolved into
    // ordinary mappings: the six per-band knobs got direct rows further up, and
    // the three single knobs got fan-outs (kS2FanOuts).  Nothing is left to
    // report here, which is why the table is gone instead of emptied - an empty
    // table reads like an oversight, a comment reads like a decision.

    // per-destination amount rescale (Serum 2 counts pitch in semitones)
    //
    // The default is 1.0, which reads a Serum amount as a percentage of the
    // knob's travel - correct whenever both sides are percentage knobs on the
    // same normalised scale.  A row is needed when that is not the case, and
    // the sign matters: a negative value is how an inverted converter
    // transform is undone, so the modulation still moves the way the preset
    // intends instead of against the base value.
    struct S2Scale { const char* moduleType; const char* paramName; float scale; };
    inline const S2Scale kS2AmountScales[] = {
        // envPower() is -kEnvCurveScale * (curve - 0.5), i.e. 17.5 units of
        // *_power against the curve's travel, and the power knobs span 40
        // (-20..20): 17.5 / 40, with the converter's minus sign kept.
        { "Env", "kParamCurve1", -0.4375f },
        { "Env", "kParamCurve2", -0.4375f },
        { "Env", "kParamCurve3", -0.4375f },
        // Serum's EQ gain runs -24..+24 dB and Vital's -15..+15, so a given
        // percentage of the Serum knob is 15/24 of Vital's - without this a hot
        // modulation clamps against the end of Vital's range and stops moving.
        // Measured over the library: 855 EQ gain values, min -24, max +24.
        { "FXEQ", "kParamGain1", 0.625f },
        { "FXEQ", "kParamGain2", 0.625f },
        // Freq is 21.5 Hz .. 20 kHz on Serum, which is 118.3 semitones from
        // hzToNote()'s 69 + 12*log2(hz/440); Vital's cutoff is 8..136, i.e. 128.
        { "FXEQ", "kParamFreq1", 0.924f },
        { "FXEQ", "kParamFreq2", 0.924f },
        // distortion() computes resonance = 1 - clamp01((bw - 0.075) / 7.5),
        // so a full turn of BW is a full opposite turn of resonance.
        { "FXDistortion", "kParamBW", -1.0f },
        // Serum's flanger feedback is unipolar 0..100 and the converter writes
        // clamp01(feedback / 100), which spans one half of flanger_feedback's
        // -1..1 range - so the same percentage must not span the whole of it.
        { "FXFlanger", "kParamFeedback", 0.5f },
        // Makeup is a linear gain (unity 1.0; the library runs 1.001 .. 31, i.e.
        // 0 .. +30 dB), so a full turn of the knob is about +30 dB of gain, and
        // Vital's per-band trim spans -30..+30.  The conversion is a log, so no
        // single number is exact at every base - this one is exact at unity and
        // reads ~2 dB high at the top of the range, which is the direction that
        // keeps a pumping modulation audible.
        { "FXComp", "kParamMakeup", 0.5f },
        // RatioBelow is unipolar 0..100 on the Serum side and the converter
        // writes clamp01(below / 100), which spans half of Vital's
        // compressor_*_lower_ratio range of -1..1 - the same case as flanger
        // feedback above, so the same 0.5.  The upper ratios need no row:
        // compressor_*_upper_ratio is 0..1, one full travel either side.
        { "FXComp", "kParamRatioBelow", 0.5f },
        { "FXComp", "kParamRatioBelow0", 0.5f },
        { "FXComp", "kParamRatioBelow1", 0.5f },
        { "FXComp", "kParamRatioBelow2", 0.5f },
        { "Oscillator", "kParamCoarsePit", 1.3333333333333333f },
        { "Oscillator", "kParamOctave", 1.0f },
        { "Oscillator", "kParamPitch", 0.25f },
    };
    inline float s2AmountScale(const char* moduleType, const char* paramName)
    {
        if (moduleType == nullptr || paramName == nullptr) return 1.0f;
        for (const auto& e : kS2AmountScales)
            if (std::strcmp(e.moduleType, moduleType) == 0
                && std::strcmp(e.paramName, paramName) == 0)
                return e.scale;
        return 1.0f;
    }

    // wavetable warp menu -> (vital distortion type, exact?)
    struct S2Warp { const char* name; int vitalType; int exact; };
    inline const S2Warp kS2Warps[] = {
        { "kAM_NOISE", 12, 0 },
        { "kAM_OSC", 10, 0 },
        { "kAM_OSC2", 11, 0 },
        { "kAM_SUB", 11, 0 },
        { "kASYMNeg", 4, 0 },
        { "kASYMPos", 4, 0 },
        { "kBendNeg", 5, 0 },
        { "kBendPos", 5, 0 },
        { "kBendPosNeg", 5, 0 },
        { "kFMP_NOISE", 9, 0 },
        { "kFMP_OSC", 7, 0 },
        { "kFMX_OSC", 7, 0 },
        { "kFMX_OSC2", 8, 0 },
        { "kFM_NOISE", 9, 1 },
        { "kFM_OSC", 7, 1 },
        { "kFM_OSC2", 8, 1 },
        { "kFM_SUB", 8, 1 },
        { "kPD_NOISE", 9, 0 },
        { "kPD_OSC", 7, 0 },
        { "kPD_OSC2", 8, 0 },
        { "kPD_SUB", 8, 0 },
        { "kPWM", 6, 1 },
        { "kQuantize", 3, 1 },
        { "kRM_NOISE", 12, 1 },
        { "kRM_OSC", 10, 1 },
        { "kRM_OSC2", 11, 1 },
        { "kRM_SUB", 11, 1 },
        { "kSync", 1, 1 },
    };
    inline bool s2Warp(const char* name, int& vitalType, bool& exact)
    {
        if (name == nullptr) return false;
        for (const auto& e : kS2Warps)
            if (std::strcmp(e.name, name) == 0)
            {
                vitalType = e.vitalType;
                exact = e.exact != 0;
                return true;
            }
        return false;
    }

    // unison stack name -> vital stack style
    inline const char* const kS2StackNames[] = {
        "kCenter12",
        "kCenter24",
        "kOctave1",
        "kOctave2",
        "kOctave3",
        "kOctaveFifth1",
        "kOctaveFifth2",
        "kOctaveFifth3",
    };
    inline const int kS2StackStyles[] = {
        1,
        2,
        3,
        4,
        4,
        5,
        6,
        6,
    };
    inline int s2StackStyle(const char* name)
    {
        if (name == nullptr) return 0;
        for (int i = 0; i < 8; ++i)
            if (std::strcmp(kS2StackNames[i], name) == 0) return kS2StackStyles[i];
        return 0;
    }

    // sub oscillator shape name -> vital wavetable file
    inline const char* const kS2SubShapeNames[] = {
        "kPulse",
        "kRoundRect",
        "kSaw",
        "kSine",
        "kSquare",
        "kTriangle",
    };
    inline const char* const kS2SubShapeFiles[] = {
        "pulse.wav",
        "roundrect.wav",
        "saw.wav",
        "sin.wav",
        "square.wav",
        "triangle.wav",
    };
    inline const char* s2SubShapeFile(const char* name)
    {
        if (name == nullptr) return "sin.wav";
        for (int i = 0; i < 6; ++i)
            if (std::strcmp(kS2SubShapeNames[i], name) == 0) return kS2SubShapeFiles[i];
        return "sin.wav";
    }

    // Serum 2 module defaults: plainParams stores only the differences, so
    // any parameter it omits has to fall back to the value below.
    struct S2Default { const char* moduleType; const char* key; float value; };
    inline const S2Default kS2Defaults[] = {
        { "Env", "kParamAttack", 0.005f },
        { "Env", "kParamCurve1", 50.0f },
        { "Env", "kParamCurve2", 66.6f },
        { "Env", "kParamCurve3", 66.6f },
        { "Env", "kParamDecay", 2.0f },
        { "Env", "kParamHold", 0.0f },
        { "Env", "kParamRelease", 0.075f },
        { "Env", "kParamSustain", 1.0f },
        // Serum 2.0.16 omits this field at 50% on the master knob.
        // The serialized value is the squared position.
        { "Global", "kParamMasterVolume", 0.25f },
        { "LFO", "kParamRate", 6.25f },
        { "Macro", "kParamValue", 0.0f },
        { "Oscillator", "kParamDetune", 0.2f },
        { "Oscillator", "kParamDetuneWid", 100.0f },
        { "Oscillator", "kParamFine", 0.0f },
        { "Oscillator", "kParamOctave", 0.0f },
        { "Oscillator", "kParamPan", 0.0f },
        { "Oscillator", "kParamSemi", 0.0f },
        { "Oscillator", "kParamUnison", 1.0f },
        { "Oscillator", "kParamVolume", 0.5625f },
        { "VoiceFilter", "kParamDrive", 0.0f },
        { "VoiceFilter", "kParamFreq", 1.0f },
        { "VoiceFilter", "kParamLevelOut", 1.0f },
        { "VoiceFilter", "kParamReso", 10.0f },
        { "VoiceFilter", "kParamWet", 100.0f },
    };
    inline float s2Default(const char* moduleType, const char* key, float fallback = 0.0f)
    {
        if (moduleType == nullptr || key == nullptr) return fallback;
        for (const auto& e : kS2Defaults)
            if (std::strcmp(e.moduleType, moduleType) == 0
                && std::strcmp(e.key, key) == 0)
                return e.value;
        return fallback;
    }

    // oscillator routing destination name -> vital destination value
    struct S2Routing { const char* name; float destination; };
    inline const S2Routing kS2RoutingDests[] = {
        { "kRoutingDestDirect", 3.0f },
        { "kRoutingDestFilter", 0.0f },
        { "kRoutingDestMaster", 4.0f },
        { "kRoutingDestNone", 3.0f },
    };
    inline float s2RoutingDest(const char* name, float fallback)
    {
        if (name == nullptr) return fallback;
        for (const auto& e : kS2RoutingDests)
            if (std::strcmp(e.name, name) == 0) return e.destination;
        return fallback;
    }

    /// Superseded: the reference applied this as "Serum 2 renders 3 dB below
    /// Serum 1 at equal settings", on top of a master reference of 0.7 that is
    /// Serum 1's Init, not Serum 2's.  Measured end to end that combination put
    /// the factory library 17.5 dB below the Serum 1 / native-Vital band, so the
    /// Serum 2 path now centres the master knob on the library's own median
    /// instead and this offset is not applied.  Kept for the record.
    constexpr float kS2LevelOffsetDb = 3.0f;

    constexpr float kEnvCurveScale = 17.5f;
    constexpr float kEnvHoldMax = 1.4142135624f;   // Vital hold tops out at 4 s

    /// LFO rate knob (0..1) in free-running mode: 0..100 Hz on a quartic curve.
    inline float lfoHz(float n) { return 100.0f * n * n * n * n; }

    // Serum 2 voice filter types, already resolved to Vital targets.
    // (filter_map derives these from the type name with regexes; the corpus
    //  names are dumped here so the C++ side needs no second implementation.)
    struct S2FilterTarget
    {
        const char* name;
        int   model, style;
        float blend;
        int   varRole;
        int   resonancePolarity;
        float blendTranspose, formantX, formantY, mixHint, driveHintDb;  // kFilterNoValue when unset
        int   secondModel, secondStyle;
        float secondBlend;
        const char* fidelity;
        const char* note;
    };
    inline const S2FilterTarget kS2FilterTargets[] = {
        { "ADD_BASS", 0, 0, 0.0f, kVarRole_thru, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 4.0f, -1, -1, 0.0f, "character", "Add Bass: phase-rotated low-pass with drive rendered as Analog 12 dB low-pass; THRU -> filter mix" },
        { "Allpasses", 6, 0, 0.0f, kVarRole_damp, 1, 84.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Allpasses: Serum's delay/all-pass phase smearing network approximated by a single Vital comb with a low-pass in the feedback; DAMP -> blend_transpose" },
        { "B12", 0, 0, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "exact", "" },
        { "B24", 0, 1, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "exact", "" },
        { "BN12", 0, 0, 1.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 2, 1.0f, "exact", "" },
        { "BP12", 0, 0, 1.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 4, 1.0f, "exact", "" },
        { "BPN12", 0, 4, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "B/P/N style morphs band -> peak -> notch like B/P/N; morph curve may differ" },
        { "BPN24", 0, 4, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "B/P/N style morphs band -> peak -> notch like B/P/N; 12 dB only" },
        { "BandReject", 0, 2, 1.0f, kVarRole_width, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "Bandreject: Notch Blend at the notch position; WIDTH -> resonance (wider = lower)" },
        { "Comb2", 6, 0, 0.0f, kVarRole_none, -1, 84.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 2 Comb2: Serum comb -> Vital Comb (negative feedback folded into resonance, see map_resonance); feedback path is a wide-open low-pass (blend_transpose 84)" },
        { "CombH6N", 6, 0, 2.0f, kVarRole_feedback_filter, -1, 42.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum comb with H6 feedback filter -> Vital Comb (negative feedback folded into resonance, see map_resonance)" },
        { "CombH6P", 6, 0, 2.0f, kVarRole_feedback_filter, 1, 42.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum comb with H6 feedback filter -> Vital Comb (polarity folded into resonance, see map_resonance)" },
        { "CombHL6N", 6, 3, 0.5f, kVarRole_feedback_filter, -1, 0.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum comb with HL6 feedback filter -> Vital Comb (negative feedback folded into resonance, see map_resonance)" },
        { "CombHL6P", 6, 3, 0.5f, kVarRole_feedback_filter, 1, 0.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum comb with HL6 feedback filter -> Vital Comb (polarity folded into resonance, see map_resonance)" },
        { "CombL6N", 6, 0, 0.0f, kVarRole_feedback_filter, -1, 42.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum comb with L6 feedback filter -> Vital Comb (negative feedback folded into resonance, see map_resonance)" },
        { "CombN", 6, 0, 0.0f, kVarRole_none, -1, 84.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum comb -> Vital Comb (negative feedback folded into resonance, see map_resonance); feedback path is a wide-open low-pass (blend_transpose 84)" },
        { "CombP", 6, 0, 0.0f, kVarRole_none, 1, 84.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum comb -> Vital Comb (polarity folded into resonance, see map_resonance); feedback path is a wide-open low-pass (blend_transpose 84)" },
        { "Combs", 6, 0, 0.0f, kVarRole_damp, 1, 84.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Combs: Serum's delay/all-pass phase smearing network approximated by a single Vital comb with a low-pass in the feedback; DAMP -> blend_transpose" },
        { "DJMixer", 0, 2, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "character", "Serum 2 DJMixer: DJ-mixer filter (low-pass below centre, high-pass above) has no single Vital counterpart; Notch Blend at the notch position as a placeholder, sweep blend 0..2 for the low-pass -> high-pass motion" },
        { "Diffuser", 6, 0, 0.0f, kVarRole_damp, 1, 84.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 2 Diffuser: Allpasses: Serum's delay/all-pass phase smearing network approximated by a single Vital comb with a low-pass in the feedback; DAMP -> blend_transpose" },
        { "DirtyMg", 1, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "character", "Serum 2 DirtyMg: saturating Moog-style low-pass rendered by Vital's Dirty 24 dB" },
        { "DistComb1BP", 6, 3, 0.5f, kVarRole_comb_freq, 1, 42.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "Dist.Comb 1 BP: Serum puts a positive comb in the feedback of a pass filter; Vital's Comb puts the pass filter in the comb's feedback. Comb frequency (VAR) -> cutoff, Serum cutoff -> blend_transpose" },
        { "DistComb1LP", 6, 0, 0.0f, kVarRole_comb_freq, 1, 42.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "Dist.Comb 1 LP: Serum puts a positive comb in the feedback of a pass filter; Vital's Comb puts the pass filter in the comb's feedback. Comb frequency (VAR) -> cutoff, Serum cutoff -> blend_transpose" },
        { "DistComb2BP", 6, 3, 0.5f, kVarRole_comb_freq, -1, 42.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "Dist.Comb 2 BP: Serum puts a negative comb in the feedback of a pass filter; Vital's Comb puts the pass filter in the comb's feedback. Comb frequency (VAR) -> cutoff, Serum cutoff -> blend_transpose" },
        { "DistComb2LP", 6, 0, 0.0f, kVarRole_comb_freq, -1, 42.0f, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "Dist.Comb 2 LP: Serum puts a negative comb in the feedback of a pass filter; Vital's Comb puts the pass filter in the comb's feedback. Comb frequency (VAR) -> cutoff, Serum cutoff -> blend_transpose" },
        { "Exp", 0, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "character", "Serum 2 Exp: expressive low-pass rendered by Vital's Analog 24 dB low-pass" },
        { "ExpBPF", 0, 1, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "character", "Serum 2 ExpBPF: expressive band-pass rendered by Vital's Analog 24 dB band-pass" },
        { "FlangeH6P", 6, 1, 2.0f, kVarRole_feedback_filter, 1, 42.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum flanger with H6 feedback filter -> Vital Comb Low High Flange+ style" },
        { "FlangeHL6N", 6, 5, 0.5f, kVarRole_feedback_filter, -1, 0.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum flanger with HL6 feedback filter -> Vital Comb Band Spread Flange- style" },
        { "FlangeHL6P", 6, 4, 0.5f, kVarRole_feedback_filter, 1, 0.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum flanger with HL6 feedback filter -> Vital Comb Band Spread Flange+ style" },
        { "FlangeL6P", 6, 1, 0.0f, kVarRole_feedback_filter, 1, 42.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum flanger with L6 feedback filter -> Vital Comb Low High Flange+ style" },
        { "FlangeN", 6, 2, 0.0f, kVarRole_none, -1, 84.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum flanger -> Vital Comb Low High Flange- style; feedback path is a wide-open low-pass (blend_transpose 84)" },
        { "FlangeP", 6, 1, 0.0f, kVarRole_none, 1, 84.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum flanger -> Vital Comb Low High Flange+ style; feedback path is a wide-open low-pass (blend_transpose 84)" },
        { "FlangePhase12HL6P", 7, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 12-pole phaser -> Vital Phaser (4 all-pass stages); Vital's minimum is 4 stages (2 notches vs Serum's 1); HL6 feedback filter has no counterpart in Vital's phaser (VAR dropped); Serum flanger-phaser hybrid rendered as a plain phaser" },
        { "FormantONE", 5, 0, 0.0f, kVarRole_formant, 1, kFilterNoValue, 0.5f, 0.5f, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "character", "Formant-I: Serum's cutoff morphs between vowels; mapped onto a path across Vital's AOIE vowel square (see formant_xy_from_cutoff); VAR (formant shift) -> formant_transpose" },
        { "FormantTWB", 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.0f, kFilterNoValue, -1, -1, 0.0f, "unsupported", "Serum 2 filter 'FormantTWB' has no Vital filter counterpart; analog 12 dB low-pass placeholder (mix hint 0 keeps the sound dry)" },
        { "FormantTWO", 5, 1, 0.0f, kVarRole_formant, 1, kFilterNoValue, 0.5f, 0.5f, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "character", "Formant-II: Serum's cutoff morphs between vowels; mapped onto a path across Vital's AIUO vowel square (see formant_xy_from_cutoff); VAR (formant shift) -> formant_transpose" },
        { "H12", 0, 0, 2.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "exact", "" },
        { "H18", 0, 1, 2.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "18 dB/oct slope rendered with Vital's 24 dB style" },
        { "H24", 0, 1, 2.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "exact", "" },
        { "H6", 0, 0, 2.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "6 dB/oct slope rendered with Vital's 12 dB style" },
        { "HB12", 0, 0, 2.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 0, 1.0f, "exact", "" },
        { "HEQ12", 0, 0, 2.0f, kVarRole_gain, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "High EQ 12: Vital voice filters have no shelf gain; approximated by mixing dry with the pass band (boost) or its complement (cut). Consider Vital's EQ effect for a true shelf" },
        { "HN12", 0, 0, 2.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 2, 1.0f, "exact", "" },
        { "HP12", 0, 0, 2.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 4, 1.0f, "exact", "" },
        { "L12", 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "exact", "" },
        { "L18", 0, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "18 dB/oct slope rendered with Vital's 24 dB style" },
        { "L24", 0, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "exact", "" },
        { "L6", 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "6 dB/oct slope rendered with Vital's 12 dB style" },
        { "LB12", 0, 0, 0.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 0, 1.0f, "exact", "" },
        { "LBH12", 0, 0, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "exact", "" },
        { "LBH24", 0, 1, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "exact", "" },
        { "LH12", 0, 0, 0.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 0, 2.0f, "exact", "" },
        { "LN12", 0, 0, 0.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 2, 1.0f, "exact", "" },
        { "LNH12", 0, 2, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "Notch Blend style morphs low -> notch -> high like L/N/H; morph curve may differ" },
        { "LNH24", 0, 2, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "Notch Blend style morphs low -> notch -> high like L/N/H; 12 dB only" },
        { "LPH24", 0, 1, 0.0f, kVarRole_morph_blend, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "no low -> peak -> high style in Vital; 12/24 dB blend used (band-pass instead of peak at the middle VAR position)" },
        { "LadderAcid", 2, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "character", "Serum 2 LadderAcid: acid (TB-303-style) ladder low-pass rendered by Vital's Ladder 24 dB" },
        { "LadderEMS", 2, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "character", "Serum 2 LadderEMS: EMS-style ladder low-pass rendered by Vital's Ladder 24 dB" },
        { "LadderMg", 2, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "character", "Serum 2 LadderMg: Moog-style ladder low-pass rendered by Vital's Ladder 24 dB" },
        { "MgL12", 2, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "exact", "" },
        { "MgL18", 2, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "ladder 18 dB/oct slope rendered with Vital's 24 dB style" },
        { "MgL24", 2, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "exact", "" },
        { "MgL6", 2, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "ladder 6 dB/oct slope rendered with Vital's 12 dB style" },
        { "N12", 0, 2, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "exact", "" },
        { "N24", 0, 2, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "approximation", "Vital's Notch Blend style is 12 dB only; 24 dB slope not available" },
        { "NN12", 0, 2, 1.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 2, 1.0f, "exact", "" },
        { "PP12", 0, 4, 1.0f, kVarRole_second_cutoff, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0, 4, 1.0f, "exact", "" },
        { "PZ_SVF", 3, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, -1, -1, 0.0f, "character", "Serum 2 PZ_SVF: pole-zero SVF rendered by Vital's Digital 12 dB low-pass" },
        { "Phase24N", 7, 1, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 24-pole phaser -> Vital Phaser (4 all-pass stages)" },
        { "Phase24P", 7, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 24-pole phaser -> Vital Phaser (4 all-pass stages)" },
        { "Phase36N", 7, 1, 0.5f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 36-pole phaser -> Vital Phaser (4-8 all-pass stages)" },
        { "Phase36P", 7, 0, 0.5f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 36-pole phaser -> Vital Phaser (4-8 all-pass stages)" },
        { "Phase48H6P", 7, 0, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 48-pole phaser -> Vital Phaser (8 all-pass stages); H6 feedback filter has no counterpart in Vital's phaser (VAR dropped)" },
        { "Phase48HL6P", 7, 0, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 48-pole phaser -> Vital Phaser (8 all-pass stages); HL6 feedback filter has no counterpart in Vital's phaser (VAR dropped)" },
        { "Phase48N", 7, 1, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 48-pole phaser -> Vital Phaser (8 all-pass stages)" },
        { "Phase48P", 7, 0, 1.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 48-pole phaser -> Vital Phaser (8 all-pass stages)" },
        { "RM", 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.0f, kFilterNoValue, -1, -1, 0.0f, "unsupported", "Ring Mod (ring modulation at the cutoff frequency) has no Vital filter counterpart; analog 12 dB low-pass placeholder (mix hint 0 keeps the sound dry); use oscillator RM warp for a similar effect" },
        { "RMT", 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.0f, kFilterNoValue, -1, -1, 0.0f, "unsupported", "Serum 2 filter 'RMT' has no Vital filter counterpart; analog 12 dB low-pass placeholder (mix hint 0 keeps the sound dry)" },
        { "Reverb1", 6, 0, 0.0f, kVarRole_damp, 1, 84.0f, kFilterNoValue, kFilterNoValue, 0.5f, kFilterNoValue, -1, -1, 0.0f, "approximation", "Serum 2 Reverb1: Reverb: Serum's delay/all-pass phase smearing network approximated by a single Vital comb with a low-pass in the feedback; DAMP -> blend_transpose" },
        { "Scream", 1, 1, 0.0f, kVarRole_scream, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 14.0f, -1, -1, 0.0f, "character", "Scream LP: high-feedback screaming filter approximated by Vital's Dirty 24 dB with drive; SCREAM (feedback cutoff) has no counterpart" },
        { "Scream3LP", 1, 1, 0.0f, kVarRole_scream, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 14.0f, -1, -1, 0.0f, "character", "Serum 2 Scream3LP: Scream LP: high-feedback screaming filter approximated by Vital's Dirty 24 dB with drive; SCREAM (feedback cutoff) has no counterpart" },
        { "Wsp", 1, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, kFilterNoValue, 6.0f, -1, -1, 0.0f, "character", "Serum 2 Wsp: Wasp-style dirty low-pass rendered by Vital's Dirty 12 dB" },
        { "ZDF_A", 0, 0, 0.0f, kVarRole_none, 1, kFilterNoValue, kFilterNoValue, kFilterNoValue, 0.0f, kFilterNoValue, -1, -1, 0.0f, "unsupported", "Serum 2 filter 'ZDF_A' has no Vital filter counterpart; analog 12 dB low-pass placeholder (mix hint 0 keeps the sound dry)" },
    };
    constexpr int kNumS2FilterTargets = 84;
    inline const S2FilterTarget* s2FilterTarget(const char* name)
    {
        if (name == nullptr) return nullptr;
        for (const auto& e : kS2FilterTargets)
            if (std::strcmp(e.name, name) == 0) return &e;
        return nullptr;
    }

}  // namespace serum_tables

namespace serum_tables
{
    // ---- Serum 2 FX module defaults ----
    // plainParams holds only the differences, so a missing key means this value.
    struct S2FxDefaultNum { const char* module; const char* key; float value; };
    inline const S2FxDefaultNum kS2FxDefaultsNum[] = {
        { "FXBode", "kParamEnable", 1.0f },
        { "FXChorus", "kParamBeatSync", 0.0f },
        { "FXChorus", "kParamDelay", 5.0f },
        { "FXChorus", "kParamDelay2", 10.0f },
        { "FXChorus", "kParamDepth", 4.0f },
        { "FXChorus", "kParamEnable", 1.0f },
        { "FXChorus", "kParamFeedback", 0.0f },
        { "FXChorus", "kParamFilt", 20000.0f },
        { "FXChorus", "kParamFiltMode", 0.0f },
        { "FXChorus", "kParamRate", 0.25f },
        { "FXChorus", "kParamWet", 50.0f },
        { "FXComp", "kParamAttack", 10.0f },
        { "FXComp", "kParamEnable", 1.0f },
        { "FXComp", "kParamGain0", 0.0f },
        { "FXComp", "kParamGain1", 0.0f },
        { "FXComp", "kParamGain2", 0.0f },
        { "FXComp", "kParamMakeup", 1.0f },
        { "FXComp", "kParamMultiband", 0.0f },
        // Default gain reduction matches an explicit 4:1 in both modes.
        { "FXComp", "kParamRatio", 4.0f },
        { "FXComp", "kParamLevelOut", 0.5f },
        { "FXComp", "kParamRatioBelow", 0.0f },
        { "FXComp", "kParamRelease", 100.0f },
        // Both single and multiband serialize 0.25 explicitly and omit 0.5.
        { "FXComp", "kParamThresh", 0.5f },
        { "FXComp", "kParamThreshUD0", 100.0f },
        { "FXComp", "kParamThreshUD1", 100.0f },
        { "FXComp", "kParamThreshUD2", 100.0f },
        { "FXComp", "kParamWet", 100.0f },
        { "FXConv", "kParamEnable", 1.0f },
        { "FXConv", "kParamSize", 100.0f },
        { "FXConv", "kParamTone", 0.0f },
        { "FXConv", "kParamWet", 50.0f },
        { "FXDelay", "kParamBW", 3.0f },
        { "FXDelay", "kParamBeatSync", 1.0f },
        { "FXDelay", "kParamEnable", 1.0f },
        { "FXDelay", "kParamFeedback", 50.0f },
        { "FXDelay", "kParamFreq", 1000.0f },
        { "FXDelay", "kParamLink", 0.0f },
        { "FXDelay", "kParamMode", 0.0f },
        { "FXDelay", "kParamOffsetL", 1.0f },
        { "FXDelay", "kParamOffsetR", 1.0f },
        { "FXDelay", "kParamTimeL", 0.08316586760018929f },
        { "FXDelay", "kParamTimeR", 0.08316586760018929f },
        { "FXDelay", "kParamWet", 30.0f },
        { "FXDistortion", "kParamBW", 1.0f },
        { "FXDistortion", "kParamDrive", 0.0f },
        { "FXDistortion", "kParamEnable", 1.0f },
        { "FXDistortion", "kParamFreq", 0.5f },
        { "FXDistortion", "kParamLPHP", 0.0f },
        { "FXDistortion", "kParamPrePost", 0.0f },
        { "FXDistortion", "kParamWet", 100.0f },
        { "FXEQ", "kParamEnable", 1.0f },
        { "FXEQ", "kParamFreq1", 200.0f },
        { "FXEQ", "kParamFreq2", 2000.0f },
        { "FXEQ", "kParamGain1", 0.0f },
        { "FXEQ", "kParamGain2", 0.0f },
        { "FXEQ", "kParamReso1", 43.33f },
        { "FXEQ", "kParamReso2", 43.33f },
        { "FXEQ", "kParamType1", 0.0f },
        { "FXEQ", "kParamType2", 0.0f },
        { "FXFilter", "kParamDrive", 0.0f },
        { "FXFilter", "kParamEnable", 1.0f },
        { "FXFilter", "kParamFreq", 1.0f },
        { "FXFilter", "kParamReso", 10.0f },
        { "FXFilter", "kParamVar", 50.0f },
        { "FXFilter", "kParamWet", 100.0f },
        { "FXFlanger", "kParamBeatSync", 0.0f },
        { "FXFlanger", "kParamDepth", 50.0f },
        { "FXFlanger", "kParamEnable", 1.0f },
        { "FXFlanger", "kParamFeedback", 50.0f },
        { "FXFlanger", "kParamRate", 0.5f },
        { "FXFlanger", "kParamWet", 50.0f },
        { "FXFlanger", "kParamWidth", 90.0f },
        { "FXHyperD", "kParamDetune", 25.0f },
        { "FXHyperD", "kParamDimESize", 0.0f },
        { "FXHyperD", "kParamDimEWet", 0.0f },
        { "FXHyperD", "kParamEnable", 1.0f },
        { "FXHyperD", "kParamRate", 40.0f },
        { "FXHyperD", "kParamRetrig", 0.0f },
        { "FXHyperD", "kParamUnison", 4.0f },
        { "FXHyperD", "kParamWet", 50.0f },
        { "FXPhaser", "kParamBeatSync", 0.0f },
        { "FXPhaser", "kParamDepth", 50.0f },
        { "FXPhaser", "kParamDepth2", 0.5f },
        { "FXPhaser", "kParamEnable", 1.0f },
        { "FXPhaser", "kParamFeedback", 50.0f },
        { "FXPhaser", "kParamFreq", 400.0f },
        { "FXPhaser", "kParamNumPoles", 6.0f },
        { "FXPhaser", "kParamRate", 0.5f },
        { "FXPhaser", "kParamWet", 50.0f },
        { "FXPhaser", "kParamWidth", 90.0f },
        { "FXReverb", "kParamEnable", 1.0f },
        { "FXReverb", "kParamFeedback", 0.0f },
        { "FXReverb", "kParamFreq", 0.0f },
        { "FXReverb", "kParamFreqB", 0.0f },
        { "FXReverb", "kParamFreqC", 0.0f },
        { "FXReverb", "kParamPreDelay", 0.0f },
        { "FXReverb", "kParamSize", 50.0f },
        { "FXReverb", "kParamWet", 30.0f },
        { "FXReverb", "kParamWidth", 100.0f },
        { "FXUtils", "kParamBalance", 0.0f },
        { "FXUtils", "kParamEnable", 1.0f },
        { "FXUtils", "kParamHPF", 0.0f },
        { "FXUtils", "kParamLPF", 20000.0f },
        { "FXUtils", "kParamWidth", 100.0f },
    };
    constexpr int kNumS2FxDefaultsNum = 103;
    inline bool s2FxDefaultNum(const char* module, const char* key, float& out)
    {
        if (module == nullptr || key == nullptr) return false;
        for (const auto& e : kS2FxDefaultsNum)
            if (std::strcmp(e.module, module) == 0 && std::strcmp(e.key, key) == 0)
            {
                out = e.value;
                return true;
            }
        return false;
    }

    // the three string defaults (distortion mode, reverb type, filter type)
    struct S2FxDefaultText { const char* module; const char* key; const char* value; };
    inline const S2FxDefaultText kS2FxDefaultsText[] = {
        { "FXDistortion", "kParamMode", "kTube" },
        { "FXFilter", "kParamType", "MgL6" },
        { "FXReverb", "kParamType", "kPlate" },
    };
    inline const char* s2FxDefaultText(const char* module, const char* key)
    {
        if (module == nullptr || key == nullptr) return "";
        for (const auto& e : kS2FxDefaultsText)
            if (std::strcmp(e.module, module) == 0 && std::strcmp(e.key, key) == 0)
                return e.value;
        return "";
    }

    // Serum 2 FX filter types, already resolved (upstream matches these by regex).
    struct S2FxFilter { const char* name; int model, style; float blend;
                        int morph, exact, supported; const char* label; };
    inline const S2FxFilter kS2FxFilters[] = {
        { "ADD_BASS", 4, 1, 0.0f, 0, 0, 1, "ADDBASS" },
        { "Allpasses", 0, 0, 0.0f, 0, 0, 0, "Allpasses" },
        { "B12", 0, 0, 1.0f, 0, 1, 1, "Band 12" },
        { "B24", 0, 1, 1.0f, 0, 1, 1, "Band 24" },
        { "BN12", 0, 0, 1.0f, 0, 0, 1, "BN12 (first stage only)" },
        { "BandReject", 0, 0, 0.0f, 0, 0, 0, "BandReject" },
        { "Comb2", 6, 0, 0.0f, 0, 0, 1, "Comb2" },
        { "CombHL6N", 6, 0, 0.0f, 0, 0, 1, "CombHL6N" },
        { "CombL6N", 6, 0, 0.0f, 0, 0, 1, "CombL6N" },
        { "CombN", 6, 0, 0.0f, 0, 0, 1, "CombN" },
        { "CombP", 6, 0, 0.0f, 0, 0, 1, "CombP" },
        { "Combs", 0, 0, 0.0f, 0, 0, 0, "Combs" },
        { "DJMixer", 0, 0, 0.0f, 0, 0, 0, "DJMixer" },
        { "Diffuser", 0, 0, 0.0f, 0, 0, 0, "Diffuser" },
        { "DirtyMg", 1, 1, 0.0f, 0, 0, 1, "Dirty MG" },
        { "Exp", 0, 0, 0.0f, 0, 0, 0, "Exp" },
        { "ExpBPF", 0, 0, 0.0f, 0, 0, 0, "ExpBPF" },
        { "FlangeHL6N", 6, 1, 0.0f, 0, 0, 1, "FlangeHL6N" },
        { "FlangeL6N", 6, 1, 0.0f, 0, 0, 1, "FlangeL6N" },
        { "FlangeL6P", 6, 1, 0.0f, 0, 0, 1, "FlangeL6P" },
        { "FlangeN", 6, 1, 0.0f, 0, 0, 1, "FlangeN" },
        { "FormantONE", 5, 0, 0.0f, 0, 0, 1, "FormantONE" },
        { "FormantTWB", 5, 0, 0.0f, 0, 0, 1, "FormantTWB" },
        { "FormantTWO", 5, 0, 0.0f, 0, 0, 1, "FormantTWO" },
        { "H12", 0, 0, 2.0f, 0, 1, 1, "High 12" },
        { "H18", 0, 1, 2.0f, 0, 1, 1, "High 18" },
        { "H24", 0, 1, 2.0f, 0, 1, 1, "High 24" },
        { "H6", 0, 0, 2.0f, 0, 1, 1, "High 6" },
        { "HEQ12", 0, 0, 2.0f, 0, 0, 1, "HEQ12 as H 12" },
        { "HEQ6", 0, 0, 2.0f, 0, 0, 1, "HEQ6 as H 12" },
        { "HP12", 0, 0, 2.0f, 0, 0, 1, "HP12 (first stage only)" },
        { "L12", 0, 0, 0.0f, 0, 1, 1, "Low 12" },
        { "L18", 0, 1, 0.0f, 0, 1, 1, "Low 18" },
        { "L24", 0, 1, 0.0f, 0, 1, 1, "Low 24" },
        { "L6", 0, 0, 0.0f, 0, 1, 1, "Low 6" },
        { "LB12", 0, 0, 0.0f, 0, 0, 1, "LB12 (first stage only)" },
        { "LBH24", 0, 1, 0.0f, 1, 0, 1, "LBH24 morph" },
        { "LH12", 0, 0, 0.0f, 0, 0, 1, "LH12 (first stage only)" },
        { "LN12", 0, 0, 0.0f, 0, 0, 1, "LN12 (first stage only)" },
        { "LNH24", 0, 3, 0.0f, 1, 0, 1, "LNH24 morph" },
        { "LPH12", 0, 4, 0.0f, 1, 0, 1, "LPH12 morph" },
        { "LPH24", 0, 4, 0.0f, 1, 0, 1, "LPH24 morph" },
        { "LadderAcid", 2, 1, 0.0f, 0, 0, 1, "LadderAcid" },
        { "LadderEMS", 2, 1, 0.0f, 0, 0, 1, "LadderEMS" },
        { "LadderMg", 2, 1, 0.0f, 0, 0, 1, "LadderMg" },
        { "MgL12", 2, 0, 0.0f, 0, 1, 1, "MG Low 12" },
        { "MgL18", 2, 1, 0.0f, 0, 1, 1, "MG Low 18" },
        { "MgL24", 2, 1, 0.0f, 0, 1, 1, "MG Low 24" },
        { "MgL6", 2, 0, 0.0f, 0, 1, 1, "MG Low 6" },
        { "N12", 0, 2, 1.0f, 0, 1, 1, "Notch 12" },
        { "N24", 0, 3, 1.0f, 0, 1, 1, "Notch 24" },
        { "NN12", 0, 2, 1.0f, 0, 0, 1, "NN12 (first stage only)" },
        { "P12", 0, 4, 1.0f, 0, 0, 1, "Peak 12" },
        { "PN12", 0, 4, 1.0f, 0, 0, 1, "PN12 (first stage only)" },
        { "PP12", 0, 4, 1.0f, 0, 0, 1, "PP12 (first stage only)" },
        { "PZ_SVF", 0, 0, 0.0f, 0, 0, 0, "PZ_SVF" },
        { "Phase12N", 7, 0, 0.0f, 0, 0, 1, "Phase12N" },
        { "Phase12P", 7, 0, 0.0f, 0, 0, 1, "Phase12P" },
        { "Phase24P", 7, 0, 0.0f, 0, 0, 1, "Phase24P" },
        { "Phase36P", 7, 0, 0.0f, 0, 0, 1, "Phase36P" },
        { "Phase48HL6N", 7, 0, 0.0f, 0, 0, 1, "Phase48HL6N" },
        { "Phase48P", 7, 0, 0.0f, 0, 0, 1, "Phase48P" },
        { "RM", 0, 0, 0.0f, 0, 0, 0, "RM" },
        { "Reverb1", 0, 0, 0.0f, 0, 0, 0, "Reverb1" },
        { "SNH1", 0, 0, 0.0f, 0, 0, 0, "SNH1" },
        { "Scream", 6, 0, 0.0f, 0, 0, 1, "Scream" },
        { "Scream3BP", 6, 0, 0.0f, 0, 0, 1, "Scream3BP" },
        { "Scream3LP", 6, 0, 0.0f, 0, 0, 1, "Scream3LP" },
        { "Wsp", 0, 0, 0.0f, 0, 0, 0, "Wsp" },
        { "ZDF_A", 0, 0, 0.0f, 0, 0, 0, "ZDF_A" },
    };
    constexpr int kNumS2FxFilters = 70;
    inline const S2FxFilter* s2FxFilter(const char* name)
    {
        if (name == nullptr) return nullptr;
        for (const auto& e : kS2FxFilters)
            if (std::strcmp(e.name, name) == 0) return &e;
        return nullptr;
    }

    // ---- Serum 2 reverb RT60 curves (measured from crafted fixtures) ----
    inline const float kS2PlateRt60[][2] = {
        { 0.0f, 0.2f },
        { 10.0f, 0.4f },
        { 20.0f, 0.94f },
        { 35.0f, 3.05f },
        { 50.0f, 7.9f },
        { 65.0f, 11.9f },
        { 100.0f, 11.9f },
    };  // 7 entries
    inline const float kS2HallFloor[][2] = {
        { 0.0f, 3.0f },
        { 50.0f, 3.2f },
        { 80.0f, 5.5f },
        { 100.0f, 7.0f },
    };  // 4 entries
    inline const float kS2VintageRt60[][2] = {
        { 0.0f, 0.5f },
        { 20.0f, 0.9f },
        { 45.0f, 1.8f },
        { 80.0f, 6.3f },
        { 100.0f, 9.0f },
    };  // 5 entries
    // Abyss: one RT60 curve per SIZE row, picked by SIZE then read at DECAY
    struct S2AbyssRow { float size; const float (*pts)[2]; int n; };
    inline const float kS2Abyss_0_0[][2] = {
        { 0.0f, 0.1f },
        { 30.0f, 1.2f },
        { 100.0f, 2.5f },
    };
    inline const float kS2Abyss_15_0[][2] = {
        { 0.0f, 0.23f },
        { 30.0f, 2.5f },
        { 100.0f, 5.1f },
    };
    inline const float kS2Abyss_34_0[][2] = {
        { 0.0f, 1.66f },
        { 30.0f, 5.7f },
        { 100.0f, 7.4f },
    };
    inline const float kS2Abyss_65_0[][2] = {
        { 0.0f, 5.0f },
        { 30.0f, 8.4f },
        { 100.0f, 12.1f },
    };
    inline const float kS2Abyss_100_0[][2] = {
        { 0.0f, 7.0f },
        { 30.0f, 11.0f },
        { 100.0f, 15.0f },
    };
    inline const S2AbyssRow kS2AbyssGrid[] = {
        { 0.0f, kS2Abyss_0_0, 3 },
        { 15.0f, kS2Abyss_15_0, 3 },
        { 34.0f, kS2Abyss_34_0, 3 },
        { 65.0f, kS2Abyss_65_0, 3 },
        { 100.0f, kS2Abyss_100_0, 3 },
    };
    constexpr int kNumS2AbyssRows = 5;
    constexpr float kReverbMaxRt60 = 60.0f;

    // Serum 2 FX knob spans (measured)
    constexpr float kS2FilterCutoffMaxNote = 135.0f;
    constexpr float kS2DistCutoffMaxNote = 128.0f;
    constexpr float kS2ChorusDepthMaxMs = 26.0f;

    // distortion modes Serum has but Vital has no waveshaper for
    inline const char* const kDistModesWithoutCounterpart[] = {
        "rectify",
        "xshaper",
        "xshaperasym",
    };
    inline bool isDistModeWithoutCounterpart(const std::string& key)
    {
        for (const char* e : kDistModesWithoutCounterpart)
            if (key == e) return true;
        return false;
    }

    // Serum 2's synced-delay ladder: (upper bound in seconds, tempo index),
    // measured by rendering a sweep of crafted presets at 120 BPM.
    struct S2DelayBound { float bound; int index; };
    inline const S2DelayBound kS2DelayBounds[] = {
        { 0.007f, 12 },
        { 0.014f, 11 },
        { 0.0295f, 10 },
        { 0.065f, 9 },
        { 0.11f, 8 },
        { 0.1795f, 7 },
        { 0.27f, 6 },
        { 0.41f, 5 },
    };
    constexpr int kNumS2DelayBounds = 8;
}  // namespace serum_tables

namespace fxp2vital
{
    /// The single write path for preset settings: clamps to the parameter's
    /// declared range and drops names Vital does not know (reported when a
    /// collector is supplied).  Mirrors serum2vital's Conversion.set().
    template <typename Settings>
    inline void writeVitalSetting(Settings& settings, const std::string& name,
                                  float value, std::vector<std::string>* dropped = nullptr)
    {
        if (!serum_tables::clampVital(name.c_str(), value))
        {
            if (dropped != nullptr) dropped->push_back(name);
            return;
        }
        settings[name] = value;
    }
}  // namespace fxp2vital
