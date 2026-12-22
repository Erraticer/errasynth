#pragma once

#include "../ControlServer.h"
#include "../PluginProcessor.h"
#include "WaveCompare.h"

namespace osui
{
// One comparison per worker result. The message thread receives the completed
// batch and is the only thread allowed to play, stop or poll its preview.
class WaveAudio
{
public:
    WaveCompare::Batch batch;

    bool render (ControlServer& server, const WaveCompare::Request& request,
                 const nlohmann::json& candidates)
    {
        using Json = nlohmann::json;
        batch = {};
        audio = {};
        if (! candidates.is_array() || candidates.size() != 2) return false;
        try
        {
            WaveCompare::Batch result;
            Json recipes = candidates;
            for (int i = 0; i < 2; ++i)
            {
                auto& recipe = recipes.at (i);
                if (! recipe.is_object()) return false;
                auto& row = result.rows[(size_t) i + 1];
                row.name = juce::String (recipe.value ("name", std::string (i ? "B" : "A")));
                row.change = juce::String (recipe.value ("change", std::string()));
                row.listenFor = juce::String (recipe.value ("listenFor", std::string()));
                recipe.erase ("change");
                recipe.erase ("listenFor");
            }

            const Json query { { "cmd", "analyzeIsolated" }, { "slot", request.slot },
                               { "note", request.note.midi }, { "velocity", request.note.velocity / 127.0 },
                               { "seconds", request.note.seconds }, { "candidates", std::move (recipes) } };
            ControlServer::LocalAudition rendered;
            const auto reply = Json::parse (server.dispatchLocal (query.dump(), &rendered).toStdString());
            if (! reply.value ("ok", false) || rendered.rate <= 0 || rendered.clips.size() != 3)
                return false;
            result.auditionId = juce::String (reply.at ("auditionId").get<std::string>());
            if (result.auditionId.isEmpty()) return false;
            result.rows[0].name = juce::String (reply.value ("preset", std::string())).trim();
            if (result.rows[0].name.isEmpty()) result.rows[0].name = "原始音色";
            result.rows[0].change = reply.value ("excludedUserModules", 0) > 0
                                      ? "三段均不含用户模块" : "原始波表";
            result.rows[0].listenFor = "听听原始音色，再对比 A 和 B";

            // Keep the original level differences. A hot render can attenuate
            // the entire comparison, never a single row. Fade the truncated
            // sustained note out before its samples reach the audio thread.
            float maximum = 0;
            for (size_t i = 0; i < rendered.clips.size(); ++i)
            {
                auto& clip = rendered.clips[i];
                const int length = clip.getNumSamples();
                if (length < 2 || clip.getNumChannels() < 1) return false;
                const int tail = juce::jlimit (1, length, juce::roundToInt (
                    rendered.rate * errasynth::SamplePreview::kFadeOutSeconds));
                clip.applyGainRamp (length - tail, tail, 1.0f, 0.0f);
                auto& peaks = result.rows[i].peaks;
                for (int ch = 0; ch < clip.getNumChannels(); ++ch)
                {
                    const auto* data = clip.getReadPointer (ch);
                    for (int j = 0; j < length; ++j)
                    {
                        const float level = std::abs (data[j]);
                        if (! std::isfinite (level)) return false;
                        auto& peak = peaks[(size_t) j * peaks.size() / (size_t) length];
                        peak = juce::jmax (peak, level);
                        maximum = juce::jmax (maximum, level);
                    }
                }
            }
            if (maximum > 1.0f)
                for (auto& clip : rendered.clips) clip.applyGain (1.0f / maximum);
            if (maximum > 0.0f)
                for (auto& row : result.rows)
                    for (auto& peak : row.peaks) peak /= maximum;

            owner = server.instanceId();
            audio = std::move (rendered);
            batch = std::move (result);
            return true;
        }
        catch (const std::exception&) { return false; }
    }

    bool play (ErraSynthAudioProcessor& processor, int index)
    {
        auto* server = processor.getControlServer();
        if (! UiSettings::get().aiAudition() || server == nullptr || owner != server->instanceId()
            || index < 0 || (size_t) index >= audio.clips.size())
            return false;
        preview = processor.startWavePreview (audio.clips[(size_t) index], audio.rate);
        return preview != 0;
    }

    void stop (ErraSynthAudioProcessor& processor)
    {
        if (processor.ownsWavePreview (preview)) processor.stopSamplePreview();
        preview = 0;
    }

    float progress (ErraSynthAudioProcessor& processor) const
    {
        return processor.ownsWavePreview (preview) ? processor.samplePreviewPhase() : -1.0f;
    }

private:
    ControlServer::LocalAudition audio;
    juce::String owner;
    std::uint64_t preview = 0;
};
} // namespace osui
