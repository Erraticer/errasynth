#pragma once

#include "WaveCompare.h"
#include "WaveAudio.h"
#include "../PluginProcessor.h"
#include "../ControlServer.h"
#include "wavetable.h"
#include "sample_source.h"
#include <memory>
#include <optional>
#include <utility>

namespace osui
{
// The chat worker only constructs a proposal. No playback, writes or references
// to the editor cross the boundary between the chat and the comparison.
struct WaveProposal
{
    using Json = nlohmann::json;
    int slot = 0;
    Json candidates;
    bool local = false;

    // Gate on the current user message, never on provider output, stored
    // conversation or tool descriptions. Ordinary edits keep their own tools.
    static bool requested (const juce::String& prompt)
    {
        const auto text = prompt.toLowerCase();
        auto contains = [&] (std::initializer_list<const char*> words)
        {
            for (auto word : words)
                if (text.contains (juce::String::fromUTF8 (word))) return true;
            return false;
        };
        if (contains ({ "不要对比", "不用对比", "不要比较", "不用比较", "不需要对比",
                        "不需要比较", "不对比", "不比较", "无需对比", "无需比较",
                        "don't compare", "do not compare", "no comparison" }))
            return false;
        return contains ({ "波表", "wavetable", "wave table", "wave_compare" })
            && contains ({ "对比", "比较", "两版", "两种", "两张波表", "两个波表", "两个版本", "两个候选",
                           "a/b", "a / b", "compare", "comparison", "two versions",
                           "two options", "two candidates", "two wavetables" });
    }

    static bool allowedTool (const std::string& name)
    {
        return name == "wave_compare" || name == "get" || name == "list"
            || name == "preset" || name == "mod_list" || name == "measure";
    }

    static WaveProposal example()
    {
        return { 0, Json::array ({
            Json { {"name", "保守"}, {"power", 0.65} },
            Json { {"name", "均衡"}, {"power", 1.8} },
            Json { {"name", "激进"}, {"power", 4.5} }
        }), true };
    }

    static std::optional<WaveProposal> parse (const Json& args)
    {
        if (! args.is_object() || args.size() != 2 || ! args.count ("slot")
            || ! args.at ("slot").is_number_integer() || args.at ("slot") < 0 || args.at ("slot") > 2
            || ! args.count ("candidates")) return {};
        const auto& list = args.at ("candidates");
        if (! list.is_array() || list.size() != 2) return {};
        for (const auto& row : list)
        {
            if (! row.is_object() || row.size() != 4 || ! row.count ("harmonics")) return {};
            for (auto key : { "name", "change", "listenFor" })
            {
                if (! row.count (key) || ! row.at (key).is_string()) return {};
                const auto text = row.at (key).get<std::string>();
                if (text.empty() || text.size() > (std::string (key) == "name" ? 128u : 384u)
                    || text.find_first_of ("\r\n\t") != std::string::npos
                    || text.find ('\0') != std::string::npos || juce::String (text).trim().isEmpty())
                    return {};
            }
            const auto& h = row.at ("harmonics");
            if (! h.is_array() || h.empty() || h.size() > 128) return {};
            bool nonzero = false;
            for (const auto& v : h)
            {
                if (! v.is_number()) return {};
                const double value = v.get<double>();
                if (! std::isfinite (value) || std::abs (value) > 1.0) return {};
                nonzero |= std::abs (value) > 1.0e-6;
            }
            if (! nonzero) return {};
        }
        if (list[0]["harmonics"] == list[1]["harmonics"]) return {};
        return WaveProposal { args.at ("slot").get<int>(), list, false };
    }
};

// One cancellable offline job per page. Only run() touches the job between
// startThread and exit. Poll on the page's message-thread timer, never from DSP.
class WaveCompareSession final : private juce::Thread
{
    using W = WaveCompare;
    using Request = W::Request;
    using Json = nlohmann::json;
public:
    WaveCompareSession (ErraSynthAudioProcessor& p, ControlServer& s)
        : juce::Thread ("ErraSynth wave preview"), processor (p), server (s)
    {
        view.setComponentID ("waveCompare");
        view.onRequest = [this] (Request r) { handle (r); };
    }

    ~WaveCompareSession() override
    {
        view.onHeightChanged = nullptr;
        close();
        signalThreadShouldExit();
        waitForThreadToExit (-1);
    }

    W view;
    std::function<void()> undoChanged;
    std::function<void(juce::String)> report;

    void open (WaveProposal proposal)
    {
        close();
        active = std::move (proposal);
        view.setLocalExample (active.local);
        view.begin (active.slot, {});
    }

    void close()
    {
        view.dismiss();
        abandon();
    }

    void stopListening() { view.stopListening(); }

    void undoResult (const osai::AssetEdit& edit, osai::AssetResult status)
    {
        if (status == osai::AssetResult::failed || ! edit.after || lastApplied.lock() != edit.after)
            return;
        lastApplied.reset();
        if (status == osai::AssetResult::conflict)
            invalidate (W::Reason::undoConflict);
        else
            close();
    }

    void invalidate (W::Reason why)
    {
        if (! view.preferredHeight()) return;
        view.invalidate (why);
        abandon();
    }

    void tick()
    {
        if (watching) checkChanges();
        if (playing)
        {
            view.refreshPermission();
            if (playing)
            {
                const float fraction = audio->progress (processor);
                if (fraction < 0.0f)
                {
                    auto done = *playing;
                    playing.reset();
                    view.finished (done);
                }
                else view.progress (*playing, fraction);
            }
        }

        if (! job || isThreadRunning()) return;
        auto finished = std::move (job);
        if (! wanted || wanted->serial != finished->request.serial)
        {
            if (wanted) launch();
            return;
        }
        wanted.reset();
        if (! finished->success || finished->output.batch.auditionId.isEmpty())
        {
            watching = false;
            view.generated (finished->request, std::move (finished->output.batch));
            return;
        }
        audio = std::make_unique<WaveAudio> (std::move (finished->output));
        if (! view.generated (finished->request, audio->batch)) abandon();
    }

    // Also used to reject a model reply for a different preset.
    struct Origin
    {
        juce::String name;
        juce::File file;
        std::uint32_t generation;
        bool operator== (const Origin& rhs) const
        { return generation == rhs.generation && name == rhs.name && file == rhs.file; }
    };
    Origin origin() const
    {
        return { processor.engine().getPresetName(), processor.engine().getActiveFile(),
                 processor.aiSession().generation() };
    }

private:
    struct Job
    {
        Request request;
        Json candidates;
        WaveAudio output;
        bool success = false;
        Job (Request r, Json c) : request (std::move (r)), candidates (std::move (c)) {}
    };

    void run() override
    {
        try
        {
            if (! threadShouldExit())
                job->success = job->output.render (server, job->request, job->candidates);
        }
        catch (...) { job->success = false; }
    }

    void launch()
    {
        job = std::make_unique<Job> (*wanted, active.candidates);
        if (! startThread())
        {
            job.reset();
            const auto request = *wanted;
            wanted.reset();
            watching = false;
            view.generated (request, {});
        }
    }

    void stopAudio()
    {
        if (playing && audio) audio->stop (processor);
        playing.reset();
    }

    void abandon()
    {
        stopAudio();
        watching = false;
        wanted.reset();
        audio.reset();
        if (job) signalThreadShouldExit();
    }

    // Fast invalidation while displayed. The server still compares the full
    // render guard on apply, including edits invisible to the GUI.
    std::array<int, 6> revisions() const
    {
        auto& engine = processor.engine();
        std::array<int, 6> values {};
        for (int i = 0; i < 3; ++i)
            if (auto* table = engine.getWavetable (i)) values[(size_t) i] = table->getVersion();
        if (auto* sample = engine.getSample()) values[3] = sample->getBankVersion();
        if (! active.local)
        {
            values[4] = processor.undoPosition();
            values[5] = processor.undoDepth();
        }
        return values;
    }

    bool checkChanges()
    {
        if (! watching) return false;
        if (! (original == origin())) invalidate (W::Reason::presetChanged);
        else if (audio || wanted)
        {
            if (stamp != revisions() || (active.local && editEpoch != processor.previewEditEpoch()))
                invalidate (W::Reason::stale);
        }
        return watching;
    }

    void handle (const Request& r)
    {
        switch (r.action)
        {
            case W::Action::cancel: abandon(); return;
            case W::Action::stop: stopAudio(); return;
            case W::Action::generate:
            {
                abandon();
                lastApplied.reset();
                original = origin();
                stamp = revisions();
                editEpoch = processor.previewEditEpoch();
                watching = true;
                wanted = r;
                if (! job) launch();
                return;
            }
            case W::Action::play:
            case W::Action::apply: break;
        }
        if (! checkChanges() || ! audio || r.auditionId != audio->batch.auditionId)
        {
            if (watching) invalidate (W::Reason::stale);
            return;
        }
        if (r.action == W::Action::play)
        {
            if (UiSettings::get().aiAudition() && view.isShowing() && audio->play (processor, r.index))
                playing = r;
            else view.finished (r, true);
            return;
        }
        apply (r);
    }

    void apply (const Request& r)
    {
        // A manual commit is its own asset-only undo step, even for a local
        // example. Never fold in edits between suggestion and confirmation.
        auto& session = processor.aiSession();
        osai::UndoStep step;
        step.instance = server.instanceId().toStdString();
        step.generation = session.generation();
        step.retryAssets = true;
        Json reply;
        try
        {
            const Json req { {"cmd", "library"}, {"action", "wavetable_apply"}, {"slot", r.slot},
                             {"index", r.index}, {"auditionId", r.auditionId.toStdString()} };
            reply = Json::parse (server.editAiAsset (step.assets, req, audio->localTicket()).toStdString());
        }
        catch (...) { reply = Json::object(); }
        if (! reply.is_object()) reply = Json::object();
        const auto code = reply.value ("code", std::string());
        if (code == "PATCH_BUSY")
        {
            view.applied (r, W::Result::busy);
            return;
        }
        audio.reset();
        if (step.generation != session.generation() || ! (original == origin()))
        {
            invalidate (W::Reason::presetChanged);
            return;
        }
        if (code == "STALE_AUDITION" || ! reply.value ("ok", false) || ! reply.value ("applied", false))
        {
            watching = false;
            view.applied (r, code == "STALE_AUDITION" ? W::Result::stale : W::Result::failed);
            return;
        }
        const bool recorded = ! step.assets.edits.empty();
        if (recorded) lastApplied = step.assets.edits.front().after;
        if (! step.assets.unavailable.empty())
        {
            step.notice = "No safe undo snapshot for " + step.assets.unavailable + ".";
            if (report) report (juce::String (step.notice));
        }
        if (recorded || ! step.notice.empty())
        {
            session.pushUndo (std::move (step));
            if (undoChanged) undoChanged();
        }
        view.applied (r, W::Result::applied);
    }

    ErraSynthAudioProcessor& processor;
    ControlServer& server;
    WaveProposal active;
    Origin original {};
    std::array<int, 6> stamp {};
    std::uint64_t editEpoch = 0;
    std::unique_ptr<Job> job;
    std::unique_ptr<WaveAudio> audio;
    std::optional<Request> wanted, playing;
    std::weak_ptr<const osai::AssetState> lastApplied;
    bool watching = false;
};
} // namespace osui
