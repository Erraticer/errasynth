#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <algorithm>
#include <initializer_list>
#include <set>
#include <string>
#include <vector>
#include "synth_constants.h"          // vital::constants::kFormant - the FORMANT group's gate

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
    // ---- a cell that only exists under some other control's value ----------
    //  The group gate below takes out a whole group; this takes out one cell.
    //  Same rule, same shape of answer, one level down - and it exists for the
    //  same reason: a cell whose parameter the engine is not reading is a dead
    //  knob, and the drawer has no room to spend on a knob it can prove is dead.
    //
    //  The case it exists for is the flanger's RATE. That pedal has three rate
    //  parameters and reads exactly one of them, chosen by `flanger_sync`
    //  (TempoChooser::process, vital-src/src/synthesis/framework/operators.cpp
    //  :316-344): the Hz dial while the source is Seconds, the beat division
    //  while it is Tempo / Dotted / Triplets. Until 2026-11-21 the drawer
    //  offered the Hz dial unconditionally, so on the engine's *default*
    //  setting - sync is 1, Tempo - the RATE knob turned and nothing happened,
    //  and the division it was actually reading existed only in the picture's
    //  head row.
    //
    //  So the dial is gated on the source being Seconds. The division does not
    //  move into the drawer beside it: the head-row chip already opens all
    //  eleven, and a list of them a few hundred pixels from a chip saying the
    //  same word is the duplication this page spent 2026-11-20 undoing.
    //
    //  `param` is the cell's own tail, matched the way every other name in this
    //  file is (suffix, underscore-anchored); `gateParam` is a FULL control name,
    //  same as GroupSpec's.
    struct CellGate
    {
        std::string param;
        std::string gateParam;
        std::vector<int> gateValues;
    };

    struct GroupSpec
    {
        juce::String title;                 // caption above the row; may be empty
        std::vector<std::string> params;
        int columns = 0;                    // 0 = let the panel pick

        // ---- a group that only exists for some engine model ----------------
        //  Same rule as SecondarySpec's gate below, one level up: that one
        //  hides a row of knobs inside a column, this one hides a whole group
        //  of the FX band. `gateParam` is a FULL control name - the band has
        //  no prefix to stamp - and the group is drawn only while that
        //  control's value is one of `gateValues`. Empty means "always", which
        //  is every group but one.
        //
        //  The case it exists for is FILTER FX's FORMANT five. `filter_fx` is
        //  one FilterModule with eight models, and the engine enables the
        //  formant branch for exactly one of them (FilterModule::setModel:
        //  "formant_filter_->enable (new_model == kFormant)"). Under the other
        //  seven those five controls are read by nothing, so a band that always
        //  draws them is offering dead knobs - and paying for them out of the
        //  picture, one column at a time.
        std::string gateParam;
        std::vector<int> gateValues;

        //  Per-cell gates, applied on top of the group's - see CellGate above.
        //  A group gate answers "is this row of dials offered at all"; these
        //  answer "does the engine read this one parameter right now". Cells
        //  that leave are not replaced: the drawer reflows (FxDetail::
        //  applyGates), so four cells are two columns and five are three -
        //  both look deliberate, which is the whole reason not to leave a hole.
        std::vector<CellGate> cellGates;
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

    // The same re-prefixing for a list that was already built. A merged column
    // keeps its row specs index-free and stamps them per tab, so the specs
    // travel through here rather than through the initializer-list form.
    inline std::vector<std::string> withPrefix (const std::string& prefix,
                                                const std::vector<std::string>& names)
    {
        std::vector<std::string> out;
        out.reserve (names.size());
        for (const auto& name : names)
            out.push_back (prefix + name);
        return out;
    }

    // ---- sound sources ------------------------------------------------------

    // The interpolation switch changes what the engine plays, not how the
    // editor draws, so it lives on the global page instead of taking a row on
    // every oscillator panel - three panels' worth of room for one switch.
    //
    // view_2d is *not* here: the view badge on each WaveView owns it now (the
    // same place Vital puts its dimension button), and a second, always-visible
    // copy of a three-way view switch on the global page would be a duplicate
    // control for a per-oscillator choice. The editor's claimed-parameter
    // accounting is told about the badge separately, so dropping it here
    // cannot silently orphan it into the MORE catch-all.
    inline Layout displayLayout()
    {
        Layout out;
        for (int i = 1; i <= 3; ++i)
        {
            const std::string p = "osc_" + std::to_string (i) + "_";
            out.push_back ({ "OSC " + std::to_string (i),
                             withPrefix (p, { "smooth_interpolation" }), 2 });
        }
        return out;
    }

    // ---- the source train (page ①) ------------------------------------------
    //
    //  The OSC page is four vertical columns - OSC 1..3 and FILTER 1..2 - all
    //  visible at once, Serum-style. Two modules that used to ride here have
    //  moved out to pages of their own: the SAMPLE engine (see
    //  samplePageLayout) and FILTER FX, which is an effect and now lives on the
    //  FX page with the rest of the chain (see filterFxLayout). A column is not a
    //  ParamPanel: it is one fixed row of primary knobs, a chip-selected row of
    //  secondary knobs, and a picture above both. These specs describe that; the
    //  widget that consumes them lives in ModuleTrain.h.
    struct SecondarySpec
    {
        juce::String title;
        std::vector<std::string> params;
        // How many knobs sit side by side. Zero means "work it out from the
        // width", which is what every column wants when its group is a plain
        // list of same-sized dials. A group that has to fit more parameters
        // than the width can hold at that size names a number instead: eight
        // TONE parameters in a 132px FILTER FX column are unreadable at the
        // five-per-row the width rule picks, and three rows of three is both
        // legible and honest about the group being a small chain.
        int columns = 0;

        // ---- a group that only exists for some models ----------------------
        //  `gateParam` is a name WITHOUT the active prefix (the column stamps
        //  its own on, exactly as it does for `params`), and the group is
        //  offered only while that control's value is one of `gateValues`.
        //  Empty means "always offered", which is every group but one.
        //
        //  The case it exists for is the filter's FORMANT row. Vital hides those
        //  five knobs for every model that is not a formant filter, and it is
        //  right to: a chip you can select on a ladder filter offers five
        //  controls the engine does not read, and a reader who picks it has been
        //  told something untrue. Same reasoning as the module's own enable
        //  switch, one level down.
        std::string gateParam;
        std::vector<int> gateValues;
    };

    struct ColumnSpec
    {
        juce::String title;                 // the name-strip chip and the column
        std::string onParam;                // module enable switch; may be empty
        std::vector<std::string> primary;   // the fixed knob row under the picture
        // The secondary row is one group at a time; the column draws a chip per
        // entry and shows the selected group's knobs.
        std::vector<SecondarySpec> secondary;
        // Input toggles under the picture (vital's filter input chips): a label
        // plus the destination parameter the chip flips. The chip reads on when
        // that destination currently routes through this column's filter.
        std::vector<std::pair<juce::String, std::string>> inputToggles;
        // A column that edits two modules through one picture. Both filters of
        // the merged FILTER column share a response graph - comparing them is
        // the point - and a tab picks which one the picture, chips, selector
        // and knobs act on. Empty for every other column.
        //
        // Each entry is { tab label, module prefix }: the label names the tab,
        // and the prefix is what the row specs above are re-prefixed with when
        // that tab is active. `onParam` is likewise swapped for "<prefix>on".
        std::vector<std::pair<juce::String, std::string>> tabs;

        // Drop the name-row chip for this column.
        //
        // Every column normally spends kTrainNameH at the top on a chip naming
        // it ("OSC 1", "FILTER"). FILTER does not need one: its own tab strip
        // already says FILTER 1 / FILTER 2, so a chip reading "FILTER" above it
        // is a third label for the same thing. The row is still *reserved* (the
        // column's own header skip is unconditional) so the picture still lines
        // up with the oscillators' - only the chip is not drawn.
        bool hideName = false;
    };

    inline ColumnSpec oscColumn (int index)
    {
        const std::string p = "osc_" + std::to_string (index) + "_";
        // The names below are written WITHOUT the prefix: ModuleColumn::buildRows
        // stamps the active prefix on every name it is given, so a spec that
        // carries its own would be prefixed twice ("osc_1_osc_1_transpose"),
        // match nothing in the engine, and build an empty row - a column with a
        // picture, a chip strip and no knobs under either. Only a tab-driven
        // column's rows stay index-free for the same reason.
        //
        // ---- the common oscillator, and only the common one ----------------
        //  Nine parameters used to be here that Vital itself keeps behind its
        //  ADVANCED oscillator view (frame spread, midi track, detune range,
        //  stack style, unison blend, stereo spread, spectral unison and the two
        //  spectrum spreads). A column is 246px and was asking a reader to take
        //  in eleven dials at once, three columns of them, at 27px a cell -
        //  measured, not felt: 38 dials were on screen on this page. The split is
        //  Vital's own, so it is not a new invention to learn: those nine now
        //  live on the SETTINGS overlay's OSC N ADV panel (oscAdvancedLayout,
        //  below), where the same UI has always sent anyone who wanted them.
        //
        //  `wave_frame` is not here either, and it is not gone: the frame bar
        //  under each picture owns it (ModuleTrain builds a WaveFrameBar per
        //  oscillator, 239x14 across the column). It used to be in both places.
        return { "OSC " + juce::String (index), p + "on",
            //  The four readout bars under the name (see ModuleTrain's
            //  kCompactH): pitch in semitones, then the phase the wavetable is
            //  read from. Vital keeps exactly these four together in its
            //  oscillator's own panel, and they are the two things that decide
            //  what the oscillator *is* before any shape is chosen - how high it
            //  sounds and where in the cycle it starts.
            { "transpose", "tune", "phase", "random_phase" },
            {
                //  Six, not eight: phase moved up to the bars, and PAN and LEVEL
                //  moved in here from the old dial row - they are what this
                //  oscillator contributes to the mix, which is the same question
                //  as how it sounds. 6 / 3 columns = 3 + 3, nothing empty.
                //
                //  Order is by kind, not by name: the unison engine's three
                //  (voices / detune / detune power) are one thing and sit
                //  together on the bottom row, so a hand going for "the unison
                //  knobs" finds all three on one line. The top row is the
                //  oscillator's own output and quantize, which is what is left.
                { "TONE",  { "pan", "transpose_quantize", "level",
                             "unison_voices", "unison_detune", "detune_power" } },

                //  Shaping the wave: spectral morph and distortion, which Vital
                //  draws as two separate knobs and which used to share a tab
                //  called MORPH - a name that means something else entirely in
                //  Serum. Three dials then the two dropdowns: same kind next to
                //  same kind, because a 22px box beside a 52px dial reads as a
                //  mistake when they alternate.
                { "SHAPE", { "spectral_morph_amount", "distortion_amount",
                             "distortion_phase",
                             "spectral_morph_type", "distortion_type" } },
            } };
    }

    // ---- the oscillator's ADVANCED view ------------------------------------
    //  What Vital's own oscillator_advanced_section carries, which is where
    //  these names come from rather than from a taste of ours: the two UIs
    //  disagreeing about which of the oscillator's parameters are common would
    //  be a second opinion nobody asked for.
    //
    //  Nine of its ten, not ten. `smooth_interpolation` is in that view too, and
    //  it is deliberately NOT here: the DISPLAY panel already carries it, one
    //  row per oscillator (displayLayout above). Two panels naming the same
    //  parameter is a duplicate the claim ledger cannot see - `claimed` is a
    //  std::set, so a second claim is silently absorbed and the parameter simply
    //  gets drawn twice. It was caught by reading a screenshot of the overlay,
    //  which is the check this comment exists to save the next reader.
    //
    //  Every name is FULLY QUALIFIED. This is a ParamPanel layout, not a
    //  ModuleColumn spec: nothing stamps a prefix on for us here, and a bare
    //  "frame_spread" matches nothing in the engine - a row whose every name
    //  misses is dropped silently, which is how a panel ends up with a header
    //  and no controls (see samplePageLayout).
    //
    //  Grouped by family so that a reader who came for one thing finds it where
    //  it lives: the wavetable's own three, the unison engine's five, and the two
    //  spectrum spreads.
    inline Layout oscAdvancedLayout (int index)
    {
        const std::string p = "osc_" + std::to_string (index) + "_";
        return {
            { "WAVETABLE", { p + "frame_spread", p + "frame_blend", p + "midi_track" }, 3 },
            { "UNISON",    { p + "detune_range", p + "stack_style",
                             p + "unison_blend", p + "stereo_spread",
                             p + "spectral_unison" }, 3 },
            { "MORPH",     { p + "spectral_morph_spread",
                             p + "distortion_spread" }, 2 },
        };
    }

    // The sample engine no longer rides the OSC train. It is a page of its own
    // now: the train's SAMPLE column spent a whole 104px column on two dials
    // and a stub picture, while the module itself carries ten parameters - and
    // the next round of work on it (multi-sample slots, per-slot envelopes)
    // needs room the train cannot give. The column is gone; the parameters are
    // all here, grouped the way SampleSource reads them: how it is triggered,
    // how it is pitched, and where it sits in the mix.
    //
    // `sample_on` is NOT listed - it is handed to ParamPanel as the panel's
    // switch (see the addPanel call), which is where the old column kept it.
    // The routing control `sample_destination` is NOT here either: it belongs
    // with the other destinations on the SETTINGS overlay's ROUTING panel, and a
    // second copy of a routing switch is exactly the duplicate the claimed-
    // parameter accounting exists to prevent.
    //
    // Every name is FULLY QUALIFIED. This is a ParamPanel layout, not a
    // ModuleColumn spec: ModuleColumn::buildRows stamps the column's prefix on
    // the bare names it is given, but ParamPanel hands each name straight to
    // the engine's control table. Bare "loop" matches nothing there, and a row
    // whose every name misses is dropped silently - which is how the first cut
    // of this page came up with a header, a switch and no controls at all.
    inline Layout samplePageLayout()
    {
        return {
            { "PLAYBACK", { "sample_loop", "sample_bounce", "sample_keytrack",
                            "sample_random_phase" }, 4 },
            { "PITCH",    { "sample_transpose", "sample_tune",
                            "sample_transpose_quantize" }, 3 },
            { "OUTPUT",   { "sample_level", "sample_pan" }, 2 },
        };
    }

    // The two filters share one column. Serum and vital both put filter 1 and
    // filter 2 on their own pictures, but a merged column answers the question
    // the pair actually raises - "how do these two responses compare" - by
    // drawing both on one graph, with a tab choosing which one is editable.
    //
    // The rows below are written WITHOUT the filter index: each name gains the
    // active tab's prefix ("filter_1_"/"filter_2_") when the column builds it.
    // `onParam` is the tab-independent stem too, for the same reason.
    inline ColumnSpec filterPairColumn()
    {
        return { "FILTER", "filter_1_on",
            //  Six cells, and the order is the grid's reading order: slot 0 is
            //  the first, slot 1 the second, and so on across two rows of three
            //  (see ModuleColumn::layoutFlipGrid).
            //
            //  `filter_input` used to sit at the end of this row, and it does not
            //  belong there for two reasons. It is a switch (0..1 with a string
            //  lookup - vital draws it as a SynthButton), so a control row of
            //  dials drew it as a sixth grey disc that read as a knob which had
            //  failed to load. And a sixth cell in a 200px column is 33px, which
            //  is where "100...." came from: the row was one parameter too wide
            //  for its labels to be read.
            //
            //  CUTOFF keeps its bar on the strip band (ModuleColumn builds a
            //  ParamBarCell for it) AND a dial here, in slot 1. The bar is the
            //  sweep - a cutoff inside 8..136 is a range you move through, not a
            //  value you nudge, and the bar sits on the same line as the
            //  wavetable's frame axis one column over. The dial is the fine
            //  control and, more to the point, the thing that fills slot 1 on
            //  the models that have no formant branch: without it that cell is a
            //  hole in the middle of the grid. It steps aside when the FORMANT
            //  switch takes the slot.
            //
            //  KEYTRACK sits with DRIVE and MIX, as Vital keeps them
            //  (filter_section.cpp:354). It used to hang off a TYPE group of its
            //  own, which cost the column a strip and a click to reach one dial.
            { "resonance", "cutoff", "blend", "drive", "keytrack", "mix" },
            {
                //  One group, and it is not a group any more - it is the second
                //  page of the dial grid, reached through the FORMANT switch in
                //  slot 1 rather than through a chip strip. The column draws a
                //  one-entry strip as nothing at all (buildGroupStrip), so
                //  `secondary` here is how the gate and the row set are
                //  expressed, not a menu a reader ever sees.
                //
                //  Still gated on the model, and for the same reason as before:
                //  no other model reads any of these five, so a switch that
                //  could only lead to five dead dials is not offered at all
                //  (SecondarySpec's gate).
                //
                //  The two controls that left this column earlier, both of
                //  which looked like parameters and neither of which was one:
                //
                //  `filter_input` is not a user parameter at all. Vital builds it
                //  as `createBaseControl("filter_1_filter_input")` next to
                //  `filter_1_->plug(filter_1_input_.get(), FilterModule::kAudio)`
                //  (filters_module.cpp:29) - it is the filter's audio inlet, and
                //  filter_section.cpp never draws a widget for it. We drew one,
                //  and it came out as the empty grey square that read as a knob
                //  that had failed to load. The parameter stays (a preset may
                //  carry it, the matrix may modulate it); the square is gone.
                //
                //  `blend_transpose` is Vital's too, and Vital hides it
                //  unconditionally: filter_section.cpp:188 is a bare
                //  setVisible(false), not a model gate. Its real home is a
                //  transpose handle on the response curve -
                //  filter_response.cpp:156 registers its modulation outputs
                //  there, which is why the knob never needed to be on screen.
                //  We have no such handle yet, so hiding it loses the only way to
                //  reach the parameter; that is a known gap, and the right fix is
                //  the handle, not a permanent grey dial nobody can put a name to.
                { "FORMANT", { "formant_x", "formant_y", "formant_transpose",
                               "formant_resonance", "formant_spread" },
                  0, "model", { vital::constants::kFormant } },
            },
            // Which sources feed the active filter - vital's OSC1/OSC2/OSC3/SMP
            // chips. Each flips the filter's bit in a source's destination
            // (osc 1..3 and the sample), so the routing the MIX panel used to
            // own is readable and editable right on the train.
            { { "OSC1", "osc_1_destination" },
              { "OSC2", "osc_2_destination" },
              { "OSC3", "osc_3_destination" },
              { "SMP",  "sample_destination" } },
            // The tabs own the index: the first is filter 1, the second filter 2.
            { { "FILTER 1", "filter_1_" }, { "FILTER 2", "filter_2_" } },
            // No "FILTER" chip in the name row: the tab strip below it already
            // says which filter is which. See ColumnSpec::hideName.
            true };
    }

    // The FX filter lives on the FX page, with the rest of the effect chain.
    // It used to ride the source train as its sixth column, which made it the
    // one effect you could edit without leaving the OSC page and the one pedal
    // on the FX page you could not edit at all - a signpost pointing back. An
    // effect belongs with the effects, and the train it left is four columns
    // that can breathe.
    //
    // The band's grid is ceil (n / 2) columns per group (FxPedals' columnsFor),
    // so the group split is a width budget: every group costs a column it does
    // not fill, and a column of the band is 96px out of the picture.
    //
    // DRIVE therefore sits in TONE and not in a group of its own. A one-cell
    // OUTPUT group bought a whole column to draw a single knob, and vital keeps
    // keytrack, drive and mix in one row anyway (filter_section.cpp:354) - the
    // same reasoning that moved KEYTRACK out of the FORMANT row in the column.
    // The cost, stated: drive is an output stage, and TONE now reads as if it
    // were a shape control. The column keeps a truer split - its primary row is
    // cutoff / resonance / mix / blend / drive - but a column has one row of
    // five and this band has two of two, and a whole column of picture is worth
    // more than the word OUTPUT on a single knob.
    //
    // MODEL before STYLE, not after. The two are not peers: getNumStyles() in
    // filter_section.cpp keys the style list off the model (eight models, and
    // Formant has two styles while Comb has four), so the style's *labels* are
    // a consequence of the model. Reading them the other way round asks the
    // reader to pick a style for a filter they have not chosen yet.
    //
    // FORMANT sits between TYPE and TONE, not at the end. Two things point at
    // it: the five belong to the model, so they read next to MODEL; and TONE's
    // cutoff and resonance are exactly what the picture to the right draws
    // (FilterResponseView, viewSuffix "resonance"), so under the Formant model
    // a trailing FORMANT group would put three columns between the curve and
    // the two knobs it is a curve of.
    //
    // FORMANT is gated because it belongs to one of the eight filter models;
    // see GroupSpec's gate. Under the other seven the band is TYPE + TONE, four
    // columns of two, and the picture gets 586 of the band's 988 instead of
    // 286 - because the four knobs that left were the ones crowding it.
    inline Layout filterFxLayout()
    {
        //  The two lists are back in the drawer (erra, 2026-11-17).
        //
        //  They spent one afternoon on the curve's own title line, as the
        //  `< Analog : 24dB >` strip - which was itself the fix for them being
        //  in the grid while the picture's shape changed with them. erra's call
        //  is that the pedal should have no title line at all: the face of F.FX
        //  is a frequency response, and a row above it naming the model is a row
        //  the curve could be using. So the strip is gone (setVisible(false) in
        //  the solo constructor) and the two lists come back here.
        //
        //  A drawer is the better home regardless: it is closed until asked for,
        //  where the strip was always on screen - and the drawer's width is only
        //  paid while it is open.
        return {
            { "MODEL", { "filter_fx_model", "filter_fx_style" }, 2 },
            { "TYPE", { "filter_fx_blend", "filter_fx_blend_transpose" }, 2 },
            { "FORMANT", { "filter_fx_formant_x", "filter_fx_formant_y",
                           "filter_fx_formant_transpose",
                           "filter_fx_formant_resonance",
                           "filter_fx_formant_spread" },
              0, "filter_fx_model", { vital::constants::kFormant } },
            { "TONE", { "filter_fx_cutoff", "filter_fx_resonance",
                        "filter_fx_keytrack", "filter_fx_drive" }, 4 },
        };
    }

    // The source train used to be seven columns: OSC 1..3, SAMPLE, the merged
    // FILTER pair and FILTER FX. The SAMPLE column is gone - the sample engine
    // has a page of its own now (samplePageLayout, below) - and FILTER FX moved
    // to the FX page (filterFxLayout, above), so the train is the four columns
    // that are actually sources you layer: three oscillators and the two-in-one
    // filter.
    inline std::vector<ColumnSpec> sourceColumns()
    {
        return { oscColumn (1), oscColumn (2), oscColumn (3),
                 filterPairColumn() };
    }

    // The train is a fixed 1054px wide at the window's design size, and these
    // are the widths before the leftover is shared out, so the arithmetic that
    // matters is "sketch total + slack = 1054". The oscillators are the only
    // columns wideCount() counts, so they take every spare pixel; the filter
    // column keeps whatever it is given here.
    //
    // The filter's width is set by its header, not its knobs. Its strip packs
    // two module tabs (FILTER 1 / FILTER 2) and, inside the active one, the
    // TYPE | FORMANT group pills, so it needs about twice what an oscillator's
    // strip needs. Measured (2026-10-01, labelFont 10/11px): each tab asks
    // gmin + pad, where gmin = 2 * (widest group name + 2*4) = 98 for
    // TYPE/FORMANT, giving 130px per tab, so ("FILTER 1" + gap + "FILTER 2")
    // = 130 + 4 + 130 = 264. The column hands the strip w - 2, so the column
    // has to be 266 - at the old 214 the two tabs came to 268 and tabRects()
    // clipped the second one, which is the overlap this width exists to stop.
    //
    // 266 * 3 would leave nothing for the oscillators, so the three of them
    // share what is left: 246 * 3 + 266 + 3 gaps * 4 = 1016, leaving 38 to
    // split three ways, so each oscillator lands on 258 (down from 276). The
    // oscillators' own strips are single-row (WAVETABLE | UNISON | MORPH with
    // no group line), so they need far less header width than the filter does
    // and can afford the trade.
    inline std::vector<int> sourceColumnWidths()
    {
        return { 246, 246, 246, 266 };
    }

    // The MIX page is where the routing controls live once the train takes the
    // columns over: which output each oscillator and the sample feed. It is
    // deliberately NOT given `filter_fx_filter_input` - that name is in the
    // parameter table but the engine never creates the control (one of the
    // twenty-two, see the table-only note below), and naming it here would draw
    // a silent gap exactly like the one the old FILTER FX panel avoided.
    inline Layout mixLayout()
    {
        return {
            { "OSC ROUTING", { "osc_1_destination", "osc_2_destination",
                               "osc_3_destination" }, 3 },
            { "SAMPLE",      { "sample_destination" }, 1 },
        };
    }

    // ---- filters ------------------------------------------------------------

    // The two filters share one column (see filterPairColumn below), which is
    // where their TYPE/CUTOFF/MIX/DRIVE/FORMANT rows live now. The old
    // single-filter `filterLayout` went with the per-filter panel, but the note
    // it carried about the parameter table's table-only names still stands and
    // is kept here, because naming a table-only parameter in any layout is
    // silent in exactly the same way:
    //
    //   The engine's parameter *table* lists 807 names but only 785 of them are
    //   created as controls, and a module the engine does not instantiate is
    //   exactly what the difference is. Three of the twenty-two are filter
    //   routing: `filter_fx_filter_input`, and the twelve legacy
    //   `filter_N_oscM_input` / `filter_N_sample_input` pairs that only
    //   `load_save.cpp` still reads when migrating an old file. Naming one of
    //   those in a layout is silent - the group comes up empty and the panel
    //   just looks poor - so the twelve are deliberately not named anywhere,
    //   and `filter_fx_filter_input` only where it exists (`mixLayout` above
    //   names the four destinations that do exist and leaves it alone).
    //   `tools/param_coverage.py --live` is the check that catches a layout
    //   naming a table-only parameter; the offline report cannot, because it
    //   parses the table.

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

    // ---- how a modulation source is split between the two tiers -------------
    //  The dock shows one member of each of ENV, LFO and RND at a time, and each
    //  of those blocks has room for six full knob cells plus one shorter row
    //  under them. Six is about what a hand reaches across without looking, so
    //  which six is a question about the module rather than about the layout:
    //  "attack" is a full knob and "attack power" is the curve that shapes it -
    //  a thing you set once - so the powers go in the dim row beneath.
    //
    //  The choice lives here rather than in the dock because it is the same kind
    //  of knowledge as the grouping above it. That a source's parameters belong
    //  to groups, and that two of those groups are the ones you work in, are both
    //  facts about the source. The dock is only the thing that draws it.
    //
    //  Where the main tier has a choice to make it takes the one whose labels are
    //  short. A block's cell is 56px across, and a dropdown in it shows the first
    //  letter of whatever it contains - so "Tempo" in the main row would be
    //  "T...", while the beat division it selects is "1/4" and fits. The
    //  free-versus-synced toggle therefore sits in the dim band next to the other
    //  mode switches, which is where a mode belongs anyway: it decides what the
    //  rate knob beside it means, and the rate knob is the one you turn.
    // How many full knob cells a block has room for, and how many dim ones.
    // The block's two rows are built from these, so a family that grows a
    // seventh parameter gets a second dim row rather than a clipped one.
    constexpr int kDockMainColumns = 6;
    constexpr int kDockDimColumns  = 6;

    inline const std::vector<std::string>& primaryTails (const juce::String& family)
    {
        static const std::vector<std::string> env { "delay", "attack", "hold",
                                                    "decay", "sustain", "release" };
        //  The three rate parameters are mutually exclusive and only one of them
        //  survives withLiveRate() - which one is decided by `sync`, so all three
        //  are listed here and the filter drops the two the engine is not
        //  reading. keytrack_tune is deliberately absent: it is the fine half of
        //  the keytrack rate, it rides in the dim band, and putting it here would
        //  cost the main row a sixth cell on the one setting that has six.
        static const std::vector<std::string> lfo { "frequency", "tempo",
                                                    "keytrack_transpose", "phase",
                                                    "smooth_time", "delay_time",
                                                    "fade_time" };
        static const std::vector<std::string> rnd { "tempo", "frequency", "style",
                                                    "stereo", "keytrack_transpose",
                                                    "keytrack_tune" };
        static const std::vector<std::string> none;

        if (family == "ENV")  return env;
        if (family == "LFO")  return lfo;
        if (family == "RND")  return rnd;
        return none;
    }

    // ---- one rate cell, three meanings --------------------------------------
    //  LFO and random both own three mutually exclusive rate parameters, and
    //  SynthLfo reads exactly one of them, chosen by `sync`: `frequency` in Hz
    //  when the source is Seconds, `tempo` as a beat division when it is Tempo /
    //  Dotted / Triplets, and the keytrack pair when it is Keytrack
    //  (TempoChooser::process, vital-src/src/synthesis/framework/operators.cpp
    //  :316-344). Showing all three - which is what this dock used to do - made
    //  the row read as three restatements of "rate", and the one that *is* the
    //  rate source was the one captioned SYNC.
    //
    //  So the row carries one cell whose parameter, caption and unit follow
    //  `sync`. It is the same 56px in the same slot; what changes is what it is
    //  bound to. Vital does the same thing with the same three by hiding the
    //  sliders its mode does not use (tempo_selector.cpp:56).
    //
    //  `syncValue` is the value of `sync` in SynthLfo::kFrequencySyncNames
    //  order: 0 Seconds, 1 Tempo, 2 Tempo Dotted, 3 Tempo Triplets, 4 Keytrack.
    inline const char* liveRateTail (int syncValue)
    {
        if (syncValue == 0)  return "frequency";
        if (syncValue == 4)  return "keytrack_transpose";
        return "tempo";
    }

    //  Drops every rate parameter the current source is not reading, so the two
    //  bands never carry a control nothing reads - and the keytrack pair only
    //  appears while the source *is* Keytrack. keytrack_tune is dropped with its
    //  coarse half even though it is not the live rate cell: fine tune under any
    //  other source is a dead knob.
    inline Layout withLiveRate (const Layout& layout, int syncValue)
    {
        const juce::String keep (liveRateTail (syncValue));
        const bool keytrack = (syncValue == 4);

        Layout out;
        out.reserve (layout.size());

        for (const auto& group : layout)
        {
            GroupSpec filtered = group;
            filtered.params.clear();
            filtered.params.reserve (group.params.size());

            for (const auto& name : group.params)
            {
                const juce::String full (name);
                const bool isRate = full.endsWith ("_frequency") || full.endsWith ("_tempo")
                                 || full.endsWith ("_keytrack_transpose")
                                 || full.endsWith ("_keytrack_tune");

                //  Under Keytrack both halves stay: the coarse one is the rate
                //  cell, the fine one is what makes it usable.
                if (isRate && ! full.endsWith (juce::String ("_") + keep)
                    && ! (keytrack && full.endsWith ("_keytrack_tune")))
                    continue;

                filtered.params.push_back (name);
            }

            out.push_back (std::move (filtered));
        }
        return out;
    }

    //  How many full cells a family's main row uses. Five for the two rate
    //  families, because the rate merge left them five and one - and a fixed
    //  count rather than "however many there are" keeps the knobs the same size
    //  on the block beside them, even on the source where random has only three
    //  to show.
    inline int dockMainColumns (const juce::String& family)
    {
        //  LFO only. The merge is worth five cells there because it replaced two
        //  of six; random has one continuous parameter in total, and taking its
        //  two keytrack dials away leaves a row with a single knob in it - which
        //  is what this was measured to look like, not a guess.
        return family == "LFO" ? 5 : kDockMainColumns;
    }


    // One source's parameters, in the order its own layout reads, as the six
    // that get a full knob and the rest. Anything the layout names that is not
    // in the primary list lands in the second tier - there is no third tier, so
    // a parameter can be dim but it cannot be absent.
    //
    // `accepts` is the caller's veto and it is applied before the six are
    // counted, so a vetoed parameter does not use up a slot. The dock uses it to
    // keep the main row continuous: a dropdown in a 56px cell shows the first
    // letter of its own value and nothing else, so it belongs in the band where
    // the caption carries the meaning.
    //
    // A name the main row vetoes still belongs somewhere. Being on the primary
    // list means the layout expects it to be reachable, so when the main row
    // cannot take it the dim band is the only place left and the veto has to
    // fall through rather than drop it. Without that, a choice that is also on
    // the primary list is refused twice over - the main row will not have it
    // (it is not continuous) and the dim row skips it (it is on the list) - and
    // `lfo_N_tempo` and `random_N_style` / `_stereo` end up with no cell at all.
    // That is the one case the note above ("a parameter can be dim but it cannot
    // be absent") did not actually cover.
    inline Layout splitSourceTier (const std::string& source, const juce::String& family,
                                   const Layout& layout, bool primary,
                                   const std::function<bool (const std::string&)>& accepts = {},
                                   int mainCols = kDockMainColumns)
    {
        const auto& tails = primaryTails (family);
        const int limit = primary ? mainCols : (1 << 20);

        auto tailOf = [] (const std::string& param, const std::string& owner)
        {
            if (param.compare (0, owner.size(), owner) != 0
                || param.size() <= owner.size() + 1
                || param[owner.size()] != '_')
                return juce::String();
            return juce::String (param.substr (owner.size() + 1));
        };
        auto onTails = [&] (const juce::String& tail)
        {
            for (const auto& t : tails)
                if (juce::String (t) == tail)
                    return true;
            return false;
        };

        //  What the main pass takes, worked out again here so this pass can take
        //  the *rest* of the tails list instead of assuming the main row vetoed
        //  it. Without this a list longer than the row - which is now the normal
        //  case for the LFO's rate parameters - would see its overflow vanish
        //  from both tiers: refused by the main row for want of a slot, then
        //  refused here for being on the list.
        std::set<std::string> mainTook;
        if (! primary)
        {
            int n = 0;
            for (const auto& group : layout)
            {
                for (const auto& name : group.params)
                {
                    if (n >= mainCols)
                        break;
                    if (! onTails (tailOf (name, source)))
                        continue;
                    if (accepts != nullptr && ! accepts (name))
                        continue;
                    mainTook.insert (name);
                    ++n;
                }
                if (n >= mainCols)
                    break;
            }
        }

        std::vector<std::string> picked;
        auto wanted = [&] (const std::string& param)
        {
            const auto tail = tailOf (param, source);
            if (tail.isEmpty())
                return false;

            if (! onTails (tail))
                return ! primary;                 // not on the list: the dim band's

            if (primary)
                return true;

            return mainTook.count (param) == 0;   // on the list, but no room up there
        };

        for (const auto& group : layout)
            for (const auto& name : group.params)
                if ((int) picked.size() < limit
                    && wanted (name)
                    // The veto picks the row rather than removing the parameter:
                    // on the dim pass a name only got this far because the main
                    // row refused it, which is exactly the name the band wants.
                    && (! primary || accepts == nullptr || accepts (name)))
                    picked.push_back (name);

        if (picked.empty())
            return {};

        return { { juce::String(), picked, primary ? mainCols : kDockDimColumns } };
    }

    // ---- effects ------------------------------------------------------------
    //  Each effect is grouped the way its own panel reads: rate first, then the
    //  thing it modulates, then the filter.
    //
    //  The dry/wet is deliberately NOT named in any of them. Every pedal draws
    //  its mix as a bar on its own face, beside the picture, so the band would
    //  be a second control for one parameter - and the band is the narrow
    //  thing: a group of one costs a column of the grid that eight other
    //  controls could be sharing. The bar is a control like any other, and
    //  `fxpedals::claimedParams()` names it, which is what keeps the catch-all
    //  page from offering a third copy.
    //
    //  It is also why the layouts' group counts changed: nine of the ten lost a
    //  group, and the band's grid is `2 rows deep`, so a pedal whose only
    //  column was the mix now draws its remaining knobs wider.

    //  CHOR is the second pedal to move its lists onto the picture (DELAY was
    //  the first): `sync` and `tempo` are the two chips at the top-left of the
    //  ring now, because a picture that already moves at the LFO's speed can say
    //  "TEMPO 1/4" better than a 72px cell can - and the cell was costing a
    //  whole column of the drawer, which is width the ring does not get.
    //
    //  What is left is eight dials, and eight is 4x2 with nothing over. That is
    //  the other half of the change: as four groups (3/2/2/3) they needed six
    //  columns and left two holes - one under FREQ, one under SPREAD - because
    //  the drawer fills **down** each column, so a group of three costs two
    //  columns whether or not the last one is full. One group of eight packs
    //  into four full columns, and the drawer goes from 470 to 300px: 170 more
    //  for the ring, and no dial sits over a hole.
    //
    //  The order is the pairs. Three of the four columns are the pairs the
    //  engine actually has - (delay_1, delay_2) is one line's two arms,
    //  (voices, mod_depth) is how many voices and how far they travel, and
    //  (cutoff, spread) is the feedback filter's centre and its width, which
    //  is one band and is drawn as one curve on the picture. The fourth is
    //  `feedback` and `frequency`, the loop's amount and the rate it runs at.
    //  Written in this order because the packing is column-major: entries 2k
    //  and 2k+1 land one above the other, so this list *is* the two rows,
    //  interleaved.
    //
    //  ★ cutoff and frequency swapped places (erra, 2026-11-21: "cutoff 和
    //  spread 上面的旋钮换个位置，希望这俩在竖直方向挨着，因为这两个功能很
    //  相关"). The two red boxes in his screenshot were the band's centre and
    //  its width, and they stood a column apart with DELAY 2 between them;
    //  `frequency` is the one dial here with no partner at all, so it is the
    //  one that moves up to sit under `feedback`.
    inline Layout chorusLayout()
    {
        const std::string p = "chorus_";
        return {
            { "CHORUS", withPrefix (p, { "cutoff",    "spread",
                                         "delay_1",   "delay_2",
                                         "feedback",  "frequency",
                                         "voices",    "mod_depth" }), 8 },
        };
    }

    inline Layout delayLayout()
    {
        const std::string p = "delay_";
        //  Eleven cells became six. The five that left are the lists - both
        //  taps' sync and tempo, and the style - and they are the `< chip >`
        //  row on the picture now (FxDelayView, 16px off the top of the plot).
        //  This pedal was the widest drawer on the page: 552px of a 988px band,
        //  which left the picture 416. Removing five lists that a picture can
        //  show better than a grid can gave back 238 of them.
        //
        //  What stays has no place on an amplitude-over-time axis: the two free
        //  times (a number the taps already carry horizontally), the feedback,
        //  the filter's own cutoff/spread/damping, and the aux tap's free time.
        //
        //  ★ One group, not three (erra, 2026-11-21). Three groups of 2 / 1 / 3
        //  cells cost 1 + 1 + 2 = four columns for six cells, because the fill
        //  runs *down* each column two rows at a time: the group of one leaves
        //  its column's bottom empty and the group of three leaves the bottom of
        //  its second column empty. Those were the two holes erra boxed on the
        //  shipped build - (AUX FREQ, hole) and (DAMPING, hole) - 25% of the
        //  drawer's area earning nothing.
        //
        //  Six cells in one group is 3 columns x 2 rows and nothing left over,
        //  so every cell is a third of the width instead of a quarter and the
        //  drawer is one column narrower. The order below is the one erra asked
        //  for: the aux tap's free time rises over the main tap's, so the two
        //  times of the two taps are one column (AUX FREQ / FREQ); the filter
        //  keeps its pair (CUTOFF / SPREAD); and the feedback sits under the
        //  damping that decides how fast it dies (DAMPING / FEEDBACK).
        //
        //  ★ Both free times are gated on their own tap's sync (erra, 2026-11-21,
        //  same defect as the flanger's rate dial one screen up): the factory
        //  value of `delay_sync` and `delay_aux_sync` is 1, Tempo, and
        //  TempoChooser::process only reads the Hz when sync is 0. So on a fresh
        //  instance the drawer used to offer two dials that moved a number
        //  nothing was reading. Tempo gets four cells - the filter's pair and
        //  damping/feedback - which is two columns, a 148px drawer and a picture
        //  76px wider; Free gets all six back.
        //
        //  ⚠ The gates are suffix-matched (FxDetail::buildCell), and
        //  "delay_aux_frequency" *does* end in "_frequency". `aux_frequency`
        //  therefore has to come first: it is the only one of the two that
        //  matches the aux name, and the loop stops at the first match. Swapping
        //  the two lines gates the aux dial on the main tap's sync - invisible
        //  while both taps are Tempo, and wrong the moment one of them is Free.
        return {
            { "TIME", withPrefix (p, { "aux_frequency", "frequency",
                                       "filter_cutoff", "filter_spread",
                                       "damping",       "feedback" }), 6,
              {}, {},
              { { "aux_frequency", "delay_aux_sync", { 0 } },
                { "frequency",     "delay_sync",     { 0 } } } },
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
        };
    }

    // The frequency shifter is the one effect Vital does not ship, added by the
    // ErraSynth fork (and reached from Serum 2's Bode module). It reads in the
    // same order as the hardware it is named after: how far to shift and over
    // what range, then how the two channels relate, then the delay that feeds
    // the shifted signal back into the network, then the output trim.
    //
    //  One group, not four (erra, 2026-11-20).
    //
    //  It was SHIFT / STEREO / DELAY / OUTPUT, and the reason to keep them was
    //  that they name four different things. The reason to drop them is
    //  arithmetic: the drawer is two rows deep and fills **down each column**, so
    //  a group of n costs ceil(n/2) columns whether or not the last one is full.
    //  Four groups of 2/3/4/1 need 1+2+2+1 = six columns and hold ten cells:
    //  the group of three puts its third cell on the top row of a column whose
    //  bottom is empty, and the group of one is a column with nothing under it.
    //  Measured on the shipped build, `drawercells placed 10 of 10 drawer 564 0
    //  470 131` - the two holes were at (722,67) and (962,67), 72x63 each, so
    //  14.7% of the drawer's area went spare.
    //
    //  As one group the same ten cells pack into five full columns (10 = 5x2,
    //  nothing left over) and the drawer is 376 wide instead of 470. The 94px
    //  that buys is the picture's. Nothing readable is lost: the group *names*
    //  were never drawn in a drawer (only the seams between them were - the
    //  header row that spells titles out belongs to the four-plus-group band),
    //  and every cell still carries its own caption, so DELAY TIME / FEEDBACK /
    //  DLY BALANCE / BLUR still sit together and still say what they are.
    //
    //  The order stays the signal order it was, and the fill is still down each
    //  column, so the two rows read as the odd and the even members of it:
    //  SHIFT / DIRECTION / MONO IN / FEEDBACK / BLUR on top, RANGE / WIDTH /
    //  DELAY / DLY BALANCE / LEVEL under them.
    //
    //  phaserLayout() below is where this was learned: it went from RATE +
    //  SHAPE to one group of six for exactly this reason, and its note names the
    //  same two holes (728,67 and 962,67) that this one had. `columns` is the
    //  parameter count, as it is in every layout in this file - the drawer works
    //  its own column count out from the cells and never reads it.
    inline Layout frequencyShifterLayout()
    {
        const std::string p = "frequency_shifter_";
        return {
            { "SHIFT", withPrefix (p, { "shift", "range", "direction", "width",
                                       "mono_input", "delay", "feedback",
                                       "delay_balance", "blur", "level" }), 10 },
        };
    }

    inline Layout distortionLayout()
    {
        const std::string p = "distortion_";
        //  Six of this pedal's seven knobs are here as dials. All six are also
        //  on the picture: type and filter_order in the head row, drive on the
        //  rail, cutoff / resonance / blend in the magnitude strip below it.
        //
        //  Not because the picture needs help, but because a dial is a *thing*
        //  and the strip is a surface: a hand can grab the corner and drag it,
        //  but it cannot read "cutoff is at 78" off a curve, cannot see the
        //  number while it types one in, and cannot treat the corner as one of
        //  the eleven knobs it is already scanning when it sets up a sweep. The
        //  picture answers "what is happening"; the dial answers "what is it set
        //  to". Different questions, and the band is wide enough for both.
        //
        //  mix is the seventh and it is *not* here: it lives on the pedal card's
        //  own bar, which is the same parameter with a shape a hand can drop a
        //  modulator on. See the note above the table.
        //
        //  Layout: one group of four, which is two columns of two - a full 2x2
        //  block with nothing empty in it (erra, 2026-11-17).
        //
        //  It was three groups (FILTER 2, SHAPE 1, DRIVE 1) until MIX left: a
        //  group keeps its own columns, so 1 + 1 spent two columns on one cell
        //  each and the second column's lower half stood empty. Measured:
        //  `drawercells placed 4 of 4 drawer 798 0 236 131` with x 798 / 880 /
        //  962 and the hole at 880,67.
        //
        //  ★ A group boundary is a *seam* - it draws a rule and starts a new
        //  column - so grouping is a statement about which knobs belong
        //  together, and there is no seam here that is not a lie: cutoff and
        //  resonance are one pair, blend and drive are two singles that have
        //  nothing in common beyond "the rest". One group says exactly that,
        //  and the 2x2 it produces is the tightest this band can be.
        //
        //  What the seams divide: the strip's corner moves cutoff and resonance,
        //  blend is the one quantity it cannot draw, and drive is the number the
        //  curve above is *drawn from* rather than set by. (Group titles are not
        //  drawn in this band - 131px is two rows and nothing left over - so the
        //  seams are the whole of the structure, which is why each has to fall
        //  somewhere true.)
        //
        //  The old note here costed three columns of drawer against the strip's
        //  frequency axis. Dropping MIX pays that back: three columns to two,
        //  94px of the picture returned, and the curve resolves a semitone with
        //  room to spare.
        //  ★ No MIX cell (erra, 2026-11-17). Every pedal on the FX page has a
        //  mix bar along the top of its card - `distortion_mix`, the same
        //  parameter, drawn as a bar because that is the shape a mix has - and
        //  that bar is where a modulator is dropped and where the value is read.
        //  A second dial for the same number in the drawer is a control whose
        //  only effect is to make a hand wonder which of the two it is moving.
        //
        //  It also buys the picture width: the drawer drops from three columns
        //  to two, and the frequency axis gets those pixels back.
        return {
            { "", withPrefix (p, { "filter_cutoff", "filter_resonance",
                                   "filter_blend", "drive" }), 4 },
        };
    }

    inline Layout phaserLayout()
    {
        const std::string p = "phaser_";
        //  Eight cells became six. The two that left are the *lists* - `sync`
        //  and `tempo` - and they are the `< chip >` row on the picture now
        //  (FxPhaserView, 18px off the top of the plot). The rate itself stays a
        //  dial: it is continuous, and the head row reads it out while the tap
        //  is free. Same rule delayLayout() applies to its five (see there).
        //
        //  One group rather than two, because six cells on two rows is three
        //  columns and three columns is a full grid. As RATE + SHAPE it laid out
        //  as 2 + 3 columns with an empty slot at the foot of RATE's second
        //  column and another at the foot of SHAPE's third (measured: cells at
        //  652, 728, 810, 886, 962 with holes at 728,67 and 962,67) - a drawer
        //  that reads as something missing rather than as spacing. The group
        //  names were never drawn on this band anyway: bandShowsGroupHeaders is
        //  the compressor's alone.
        return {
            { "SHAPE", withPrefix (p, { "frequency", "center", "feedback", "mod_depth",
                                        "phase_offset", "blend" }), 6 },
        };
    }

    inline Layout flangerLayout()
    {
        const std::string p = "flanger_";
        //  Five cells, and on Tempo / Dotted / Triplets it is four.
        //
        //  `sync` and `tempo` both left the drawer for the comb picture's head
        //  row on 2026-11-20 (FxCombView, the strip the phase rail sits in), and
        //  both were read as read-outs only - which was half right. A head-row
        //  chip is a control: `openList()` gives it the engine's own label table
        //  and a click puts all eleven divisions under the pointer. So the
        //  division was never unreachable.
        //
        //  What *was* unreachable is the other half of the same parameter: the
        //  free-running Hz. `flanger_frequency` kept its dial, and that dial was
        //  dead on the engine's own default (sync = 1, Tempo) because
        //  TempoChooser::process only reads it when sync is 0. So the drawer
        //  showed a knob that did nothing, next to a chip that said why.
        //
        //  The fix is to hide it, not to swap a division list into its place:
        //  the drawer already had that fight once (2026-11-20, "the drawer said
        //  Tempo Dotted and 4/1 a few hundred pixels to the right of chips
        //  saying the same thing"). Free mode gets five cells and a live RATE
        //  dial; Tempo gets four and no rate cell at all, which is honest - the
        //  rate is the chip, and the chip is a menu.
        //
        //  One group rather than RATE + SHAPE, for the reason phaserLayout()
        //  gives: as 1 + 4 the rate sits alone at the head of a column with a
        //  hole under it - a drawer that reads as something missing rather than
        //  as spacing. The group names were never drawn on this band anyway:
        //  bandShowsGroupHeaders is the compressor's alone.
        return {
            { "SHAPE", withPrefix (p, { "frequency", "center", "mod_depth", "feedback",
                                        "phase_offset" }), 5,
              {}, {},
              { { "frequency", "flanger_sync", { 0 } } } },
        };
    }

    inline Layout compressorLayout()
    {
        const std::string p = "compressor_";
        //  vital's own split of this effect (compressor_section.cpp:26-63):
        //  the twelve numbers that have a *place* on the picture - a threshold
        //  is a height, a ratio is a slope - are edited on the picture and have
        //  no dial, and the grid keeps the six that have nowhere to be drawn.
        //  That is what makes this pedal's band six cells instead of eighteen,
        //  and the six are what pay for the 426px the picture needs.
        //
        //  The twelve are reached by dragging in FxCompressorView; they are not
        //  in this table on purpose, and a test that counts cells here should
        //  count six.
        return {
            { "GLOBAL", withPrefix (p, { "enabled_bands", "attack", "release" }), 3 },
            { "GAIN",   withPrefix (p, { "low_gain", "band_gain", "high_gain" }), 3 },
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
            //  MPE BEND sits next to BEND because the two are the same gesture
            //  split by mode, and the pair is the only place the 24x difference
            //  is visible: BEND scales the master channel / non-MPE path, MPE
            //  BEND scales a member channel's per-note bend.
            { "TUNING",   { "voice_transpose", "voice_tune", "voice_amplitude",
                            "pitch_bend_range", "mpe_bend_range" }, 5 },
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
            //  MPE is not in this card any more (2026-10-24): it is the lit
            //  button left of SKIN on the top bar. The reason is distance, not
            //  taste - "is this input an MPE controller" is a question asked
            //  while playing, and the answer here took a SETTINGS click and a tab
            //  click to reach. The parameter is still `mpe_enabled`; the bar
            //  claims it so it does not fall through to the MORE catch-all.
            { "SYSTEM", { "beats_per_minute", "oversampling",
                          "effect_chain_order", "view_spectrogram" }, 4 },
        };
    }

    // ---- per-oscillator options (vital's OSC n OPTIONS box) -----------------
    //
    //  NOTE TRACK lives on the oscillator column already - it is the last knob
    //  of the column's WAVETABLE chip group, which is the right place for it
    //  because tracking is part of how the wavetable is read. The switch did
    //  *not* need a second copy here.
    //
    //  HI-RES WAVETABLE (the engine's smooth_interpolation) does stay in the
    //  DISPLAY card, for the reason recorded there: one switch per oscillator
    //  is one row here, but three rows where it is now, and DISPLAY is the card
    //  a reader looks in for "how is this drawn".
    //
    //  So there is deliberately no oscOptionsLayout(): every parameter vital's
    //  OSC n OPTIONS box shows already has an owner, and inventing a second
    //  home for it would mean two controls on one parameter.

    // ---- unison, in full ----------------------------------------------------
    //
    //  Same story. The oscillator column's UNISON chip already carries all six
    //  of the controls vital spreads across its ADVANCED page - voices, detune,
    //  blend, detune power, detune range, stack style, stereo spread and the
    //  spectral-unison switch - and the MORPH chip carries the two remaining
    //  spreads. vital needs the extra page because its oscillator strips are
    //  only two rows tall; the column's chip row was chosen precisely so those
    //  six would not have to be.
    //
    //  Listed here as a comment rather than as a layout so the next reader does
    //  not re-derive the same "missing UNISON parameters" conclusion: the
    //  parameters are not missing, they are behind the UNISON chip.
}
