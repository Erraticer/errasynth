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
        const bool local = candidates.size() == 3 && candidates.is_array() && candidates[0].count ("power");
        if (! candidates.is_array() || (! local && candidates.size() != 2)) return false;
        try
        {
            WaveCompare::Batch result;
            Json recipes = candidates;
            for (int i = 0; i < (int) recipes.size(); ++i)
            {
                auto& recipe = recipes.at (i);
                if (! recipe.is_object()) return false;
                auto& row = result.rows[(size_t) i + 1];
                row.name = juce::String (recipe.value ("name", std::string (i ? "B" : "A")));
                row.change = juce::String (recipe.value ("change", std::string()));
                row.listenFor = juce::String (recipe.value ("listenFor", std::string()));
                if (local)
                {
                    row.change = "弯曲 +" + juce::String (recipe.at ("power").get<double>(), 2);
                    row.listenFor = "同一波表，逐步增加相位弯曲";
                }
                recipe.erase ("change");
                recipe.erase ("listenFor");
            }

            const Json query { { "cmd", "analyzeIsolated" }, { "slot", request.slot },
                               { "note", request.note.midi }, { "velocity", request.note.velocity / 127.0 },
                               { "seconds", request.note.seconds }, { "candidates", std::move (recipes) } };
            ControlServer::LocalAudition rendered;
            rendered.warp = local;
            const auto reply = Json::parse (server.dispatchLocal (query.dump(), &rendered).toStdString());
            if (! reply.value ("ok", false) || rendered.rate <= 0 || rendered.clips.size() != 1 + candidates.size())
            {
                const auto code = reply.value ("code", std::string());
                if (local && code == "OSC_OFF") batch.error = "请先开启 OSC 1";
                if (local && code == "OSC_MUTED") batch.error = "请先调高 OSC 1 音量";
                if (local && code == "WARP_SOURCE") batch.error = "波表过大，无法安全撤销";
                return false;
            }
            result.auditionId = juce::String (reply.at ("auditionId").get<std::string>());
            if (result.auditionId.isEmpty()) return false;
            result.rows[0].name = juce::String (reply.value ("preset", std::string())).trim();
            if (result.rows[0].name.isEmpty()) result.rows[0].name = "原始音色";
            result.rows[0].change = reply.value ("excludedUserModules", 0) > 0
                                      ? "三段均不含用户模块" : "原始波表";
            result.rows[0].listenFor = "听听原始音色，再对比 A 和 B";
            if (local)
            {
                result.rows[0].change = reply.value ("excludedUserModules", 0) > 0
                                          ? "均不含用户模块" : "未修改";
                result.rows[0].listenFor = "当前音色";
            }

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
            if (local)
            {
                for (size_t i = 0; i < rendered.clips.size(); ++i)
                {
                    const auto& clip = rendered.clips[i];
                    if (clip.getMagnitude (0, clip.getNumSamples()) < 0.0001f)
                    {
                        batch.error = "未检测到声音，请检查 OSC 1 和输出";
                        return false;
                    }
                    // Show the actual first frame, not a flat amplitude envelope.
                    result.rows[i].wave = rendered.frames[i];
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

    ControlServer::LocalAudition* localTicket() { return audio.warp ? &audio : nullptr; }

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
