#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "json/json.h"     // the nlohmann json vendored with vital

// ============================================================================
//  Write a MATCH result as the .vital file the native Syntheon engine writes.
//
//  Why this exists at all
//  ----------------------
//  The plugin can already serialise itself - `ErraSynthAudioProcessor::savePreset`
//  hands the live state to `VitalEngine::stateToString()`. That writer is the
//  wrong tool here, and not by a small margin. Measured against the native
//  output (D:/synth-eval/as-presets/syntheon_*.vital) it differs in every place
//  that matters:
//
//      ours                          native
//      856 settings keys             776  (the template's own set)
//      synth_version "99999.9.9"     "1.0.7"
//      wavetables "pluck16/Init/Init" "Litmus WT 1/2/3"
//      components "Audio File Source" "Wave Source"
//      wave data  int16 x 51721       float32 x 2048
//      env_1_decay_power -2.0         0.0
//
//  Patching that writer field by field never converges, because the defaults it
//  starts from are ours, not the template's. So this file takes the other road -
//  the one upstream takes: start from `init.vital`, overwrite the seven values
//  that are the *result*, leave the other 769 keys alone.
//
//      settings.env_1_attack   = pow(attackSec, 0.25)   // kQuartic module input
//      settings.env_1_decay    = pow(decaySec , 0.25)
//      settings.env_1_sustain  = sustain
//      settings.osc_1_level    = attention              // 1.0 for a one-table model
//      settings.osc_2_on       = 0
//      settings.osc_3_on       = 0
//      settings.wavetables[0].groups = one Wave Source holding the cycle
//
//  Everything else - the other two table slots, `preset_name` ("test_power_2",
//  upstream's own leftover), `synth_version`, the wavetable's name/author/
//  version/normalise flags - stays exactly as the template has it, because the
//  native output keeps it that way too.
//
//  Consequence, stated plainly: this file carries one wavetable and one
//  envelope, not the synth's filter/FX/modulation state. That is Syntheon's
//  format, and .errasynth remains the place for a full patch.
// ============================================================================
namespace ossm
{

struct PresetPatch
{
    /** 2048 points in [-1, 1] - one cycle, already normalised by pickWavetable. */
    std::vector<float> wave;

    /** Seconds, and a 0..1 level: the units the model speaks. */
    double attackSec = 0.0;
    double decaySec  = 0.0;
    double sustain   = 0.0;

    /** Oscillator level for the single table. The model's attention, 1.0 here. */
    double attention = 1.0;
};

/**
    Reads `templateData` (the bytes of init.vital), overwrites the seven values
    above and writes the result to `out`.

    Returns false with `error` set when the template is not the document this was
    written against - a missing `settings` object, a `wavetables` array that is
    not there, wrong table size. Those are programming errors rather than user
    errors, so they are reported instead of patched around.
*/
inline bool writeMatchedVital (const void* templateData, size_t templateSize,
                               const PresetPatch& patch, const juce::File& out,
                               juce::String& error)
{
    error.clear();

    if (templateData == nullptr || templateSize == 0)
    {
        error = "the preset template is not built in";
        return false;
    }

    if ((int) patch.wave.size() != 2048)
    {
        error = "the table is not 2048 points";
        return false;
    }

    json doc;

    try
    {
        doc = json::parse (std::string (static_cast<const char*> (templateData), templateSize));
    }
    catch (const std::exception& e)
    {
        error = juce::String ("the preset template is not json: ") + e.what();
        return false;
    }

    //  `count`, not `contains`: the nlohmann vendored with vital predates 3.6,
    //  and `.contains()` does not compile against it (measured - C2039).
    if (doc.count ("settings") == 0 || ! doc["settings"].is_object())
    {
        error = "the preset template has no settings";
        return false;
    }

    auto& settings = doc["settings"];

    //  Syntheon's own mapping, model.py: `sqrt(sqrt(x))`. The module graph
    //  inserts a Quart() (x^4) between the control and the envelope, so a
    //  quarter-power input is what makes the stored number mean seconds.
    //
    //  The clamp is the model's own range (max_attack_secs = 2.0 in model.py).
    //  It also keeps a NaN or an extrapolated head from being written as a
    //  number nobody chose - json cannot represent NaN at all.
    const auto quarterPower = [] (double seconds)
    {
        const double s = std::isfinite (seconds) ? juce::jlimit (0.0, 2.0, seconds) : 0.0;
        return std::pow (s, 0.25);
    };

    settings["env_1_attack"]  = quarterPower (patch.attackSec);
    settings["env_1_decay"]   = quarterPower (patch.decaySec);
    settings["env_1_sustain"] = juce::jlimit (0.0, 1.0, std::isfinite (patch.sustain) ? patch.sustain : 0.0);
    settings["osc_1_level"]   = juce::jlimit (0.0, 1.0, std::isfinite (patch.attention) ? patch.attention : 1.0);
    settings["osc_2_on"]      = 0.0;
    settings["osc_3_on"]      = 0.0;

    if (settings.count ("wavetables") == 0 || ! settings["wavetables"].is_array()
        || settings["wavetables"].empty())
    {
        error = "the preset template has no wavetable slots";
        return false;
    }

    //  Only slot 0's groups are replaced. Name "Litmus WT 1", full_normalize,
    //  remove_all_dc and version all survive from the template - the native
    //  file keeps them too, and a renamed slot would show up as a difference
    //  that changes nothing about the sound.
    auto& slot = settings["wavetables"][0];

    json keyframe;
    keyframe["position"]  = 0;
    keyframe["wave_data"] = juce::Base64::toBase64 (patch.wave.data(),
                                                    patch.wave.size() * sizeof (float))
                                .toStdString();

    //  The four keys a WaveSource writes (wave_source.cpp:44 / :193): type,
    //  interpolation, interpolation_style, keyframes. 1 is kFrequency on both
    //  enums - what the native files carry.
    json component;
    component["keyframes"]           = json::array ({ keyframe });
    component["type"]                = "Wave Source";
    component["interpolation"]       = 1;
    component["interpolation_style"] = 1;

    json group;
    group["components"] = json::array ({ component });

    slot["groups"] = json::array ({ group });

    out.getParentDirectory().createDirectory();

    if (! out.replaceWithText (juce::String (doc.dump (2))))
    {
        error = "cannot write " + out.getFullPathName();
        return false;
    }

    return true;
}

} // namespace ossm
