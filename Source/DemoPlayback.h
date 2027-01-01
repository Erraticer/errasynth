#pragma once
// Implementation for PluginProcessor.cpp only.
#include "PresetDemo.h"
#include "Audio/AnalysisSnapshot.h"
#include "smooth_value.h"
#if ! ERRA_FX_ONLY
#include "LiveDemo.h"
#endif
#include <chrono>
#include <condition_variable>
#include <thread>

namespace errasynth::demo
{
using Data = std::shared_ptr<const PresetDemo>;

// The v1 subset is metrical SMF0/1 with notes, tempo and CC1. Never feed
// arbitrary controllers, SysEx, filenames or other messages into a synth.
// Bound file, track, event, time and display costs before creating a renderer.
struct Reader
{
    const unsigned char* p;
    const unsigned char* end;
    struct Invalid {};
    static void check (bool ok) { if (! ok) throw Invalid {}; }
    unsigned read (int n)
    {
        check (end - p >= n);
        unsigned v = 0;
        while (n--) v = (v << 8) | *p++;
        return v;
    }
    int vlq()
    {
        int v = 0;
        for (int i = 0; i < 4; ++i)
        {
            auto x = read (1);
            v = (v << 7) | (int) (x & 127);
            if (x < 128) return v;
        }
        throw Invalid {};
    }
    int track (PresetDemo& d, int& count)
    {
        int tick = 0, status = 0;
        for (;;)
        {
            check (++count <= 16384);
            tick += vlq();
            check (tick <= d.division * 256 && p < end);
            if (*p >= 128) status = *p++;
            check (status != 0);
            if (status == 255)
            {
                status = 0;
                const int type = (int) read (1);
                const int size = vlq();
                check (size <= end - p);
                if (type == 47) { check (size == 0 && p == end); return tick; }
                if (type == 81)
                {
                    check (size == 3);
                    int us = (int) read (3);
                    check (us >= 200000 && us <= 3000000);
                    d.events.push_back ({tick, 255, 0, us});
                }
                else p += size;
                continue;
            }
            const int kind = status >> 4;
            check (kind < 15);
            const int a = (int) read (1);
            const int b = kind == 12 || kind == 13 ? 0 : (int) read (1);
            check (a < 128 && b < 128);
            if (kind == 11 && a == 1) ++d.modWheelCount;
            else if (kind == 14) ++d.pitchBendCount;
            else if (kind == 11) ++d.otherControlCount;
            else if (kind != 8 && kind != 9) ++d.otherChannelCount;
            if (kind == 8 || kind == 9 || (kind == 11 && a == 1))
                d.events.push_back ({tick, status, a, b});
        }
    }
    void parse (PresetDemo& d)
    {
        check (read (4) == 0x4d546864 && read (4) == 6);
        auto fmt = read (2), tracks = read (2);
        check (fmt <= 1 && tracks > 0 && tracks <= (fmt ? 32u : 1u));
        d.division = (int) read (2);
        check (d.division > 0 && d.division < 32768);
        int length = 0, count = 0;
        while (tracks--)
        {
            check (read (4) == 0x4d54726b);
            auto size = read (4);
            check (size <= end - p);
            length = std::max (length, Reader {p, p + size}.track (d, count));
            p += size;
        }
        check (p == end);
        auto& events = d.events;
        std::stable_sort (events.begin(), events.end(), [] (auto& a, auto& b) { return a.tick < b.tick; });
        auto& pat = d.pattern;
        auto grid = [&] (int tick) { return juce::roundToInt (tick * 96.0 / d.division); };
        pat.length = std::max (1, grid (length));
        int active[16 * 128] {}, pos = 0, us = 500000, held = 0;
        double time = 0.;
        for (auto& e : events)
        {
            time += (e.tick - pos) * (us * 1.e-6 / d.division);
            e.time = time;
            pos = e.tick;
            if (e.status == 255)
            {
                us = e.value;
                if (! pos) d.bpm = 6.e7 / us;
            }
            e.micros = us;
            if (e.status >= 176) continue;
            auto& index = active[(e.status & 15) * 128 + e.key];
            if ((e.status >> 4) == 9 && e.value)
            {
                check (! index && pat.count < NotePattern::kMaxNotes);
                auto& note = pat.notes[pat.count++];
                note.start = std::min (pat.length - 1, grid (pos));
                note.pitch = e.key;
                note.velocity = e.value / 127.f;
                index = pat.count;
                ++held;
            }
            else if (index)
            {
                auto& note = pat.notes[index - 1];
                note.length = std::max (1, grid (pos) - note.start);
                index = 0;
                --held;
            }
        }
        d.seconds = time + (length - pos) * (us * 1.e-6 / d.division);
        check (pat.count && ! held && d.seconds > 0. && d.seconds <= 60.);
    }
};

inline Data decode (const json& doc) noexcept
{
   #if ! ERRA_FX_ONLY
    try
    {
        if (! doc.count ("erra_demo")) return {};
        const auto& obj = doc.at ("erra_demo");
        if (! obj.at ("version").is_number_integer() || obj.at ("version") != 1) return {};
        const auto& s = obj.at ("smfBase64").get_ref<const std::string&>();
        if (s.empty() || s.size() > 131072 || s.size() % 4
            || s.find_first_not_of ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=")
                != std::string::npos) return {};
        auto d = std::make_shared<PresetDemo>();
        juce::MemoryOutputStream out;
        if (! juce::Base64::convertFromBase64 (out, juce::String (s))
            || juce::Base64::toBase64 (out.getData(), out.getDataSize()).toStdString() != s) return {};
        d->smf = out.getMemoryBlock();
        auto* data = static_cast<const unsigned char*> (d->smf.getData());
        Reader {data, data + d->smf.getSize()}.parse (*d);
        return d;
    }
    catch (...) {} // optional metadata can never block loading the sound
   #else
    juce::ignoreUnused (doc);
   #endif
    return {};
}

inline void encode (json& doc, const Data& d)
{
    if (! d) return;
    auto& obj = doc["erra_demo"];
    obj["version"] = 1;
    obj["smfBase64"] = juce::Base64::toBase64 (d->smf.getData(), d->smf.getSize()).toStdString();
}

class Player
{
    using Buffer = juce::AudioBuffer<float>;
    struct Job
    {
        Data data;
        erra_analysis::AnalysisSnapshot::Tables tables;
        erra_analysis::AnalysisSnapshot snapshot { tables };
        int rate = 0;
        unsigned id = 0;
    };
    enum Phase { idle, waiting, preparing, ready, failed, interrupted, live, inputTaken, stopping };
   #if ! ERRA_FX_ONLY
    Live performance;
    // Only UI/worker own or destroy this storage (under mutex). The audio
    // callback releases its borrow with one atomic store, even on bounce.
    std::unique_ptr<vital::LiveDemoAccess::Spare> stock;
    std::atomic<ErraSynthAudioProcessor*> leaseOwner { nullptr };
    // The processor joins this worker before tearing down the engine.
    // All mutable performance state, including the deferred release,
    // is serialized by the JUCE callback lock. Only poll the flag unlocked.
    std::atomic<ErraSynthAudioProcessor*> parked { nullptr };
    juce::uint32 parkedAt = 0;
    int liveBlock = 0, liveChannels = 0;
    // Callback lock only. Keep the last DEMO sample before any other audition
    // is mixed. Neither the engine nor its borrowed FX buffers need to persist.
    float endpoint[2] {};
    int fadeLeft = 0;
    static constexpr juce::uint32 restartMs = 100;
   #endif
    std::atomic<Phase> phase { idle };
    std::atomic<unsigned> generation { 0 };
    std::atomic<int> cursor { 0 };
    std::atomic<int> clipRate { 1 };
    std::atomic<juce::uint32> lastBlock { 0 };
    juce::SpinLock gate;
    std::unique_ptr<Buffer> clip;
    std::mutex mutex;
    std::condition_variable wake;
    bool quitting = false;
    std::unique_ptr<Job> pending;
    std::thread worker;

    std::unique_ptr<Buffer> render (Job& j)
    {
        juce::ScopedNoDenormals noDenormals;
        auto offline = std::make_unique<erra_analysis::OfflineEngine>();
        auto* synth = offline->getEngine();
        synth->setSampleRate (j.rate);
        offline->initEngine();
        j.snapshot.apply (*offline);
        // Loading a snapshot sets only the targets. Start the new private
        // engine at those values before the first MIDI event, even at frame 0.
        for (const auto& entry : offline->getControls())
            if (auto* smooth = dynamic_cast<vital::SmoothValue*> (entry.second))
                smooth->setHard (smooth->value());
        synth->setBpm ((float) j.data->bpm);
        offline->processModulationChanges();

        const int frames = juce::roundToInt ((j.data->seconds + 0.5) * j.rate);
        auto pcm = std::make_unique<Buffer> (2, frames);
        pcm->clear();
        const auto& events = j.data->events;
        size_t next = 0;
        for (int pos = 0; pos < frames;)
        {
            if (generation.load() != j.id) return {};
            // Split at control boundaries. Never call the live MIDI manager
            // or queue a mod-wheel UI callback from this private engine.
            int end = std::min (frames, pos + (int) vital::kMaxBufferSize);
            while (next < events.size())
            {
                const auto& e = events[next];
                int at = juce::roundToInt (e.time * j.rate);
                if (at >= end) break;
                if (e.status >= 176 && at > pos) { end = at; break; }
                int ch = e.status & 15;
                if (e.status == 255) synth->setBpm (6.e7f / e.value);
                else if (e.status >= 176) synth->setModWheel (e.value / 127.f, ch);
                else if ((e.status >> 4) == 9 && e.value)
                    synth->noteOn (e.key, e.value / 127.f, at - pos, ch);
                else synth->noteOff (e.key, e.value / 127.f, at - pos, ch);
                ++next;
            }
            synth->correctToTime (double (pos) / j.rate);
            offline->processAudio (pcm.get(), 2, end - pos, pos);
            pos = end;
        }
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < frames; ++i)
                if (! std::isfinite (pcm->getSample (c, i))) return {};
        pcm->applyGainRamp (frames - 256, 256, 1.f, 0.f);
        return pcm;
    }

    void run()
    {
        for (;;)
        {
            std::unique_ptr<Job> job;
            {
                std::unique_lock<std::mutex> lock (mutex);
                auto work = [&] { return quitting || pending; };
                auto storage = [&] {
                   #if ! ERRA_FX_ONLY
                    if (stock) return true;
                   #endif
                    return clip != nullptr;
                };
                if (! storage()) wake.wait (lock, [&] { return work() || storage(); });
                if (! work() && ! wake.wait_for (lock, std::chrono::milliseconds (150), work))
                {
                   #if ! ERRA_FX_ONLY
                    if (auto* p = parked.load())
                    {
                        const juce::ScopedTryLock boundary (p->getCallbackLock());
                        if (boundary.isLocked() && parked.load() == p &&
                            juce::Time::getMillisecondCounter() - parkedAt >= restartMs)
                            retireForEngineChange (*p);
                    }
                    // UI Stop may miss the callback lock on the host's last
                    // block. Retry here without waiting for another block.
                    // The mutex excludes a new lease and retireStopped checks
                    // the phase again under the callback lock.
                    if (auto* p = leaseOwner.load (std::memory_order_acquire); p && phase.load() != live)
                        retireStopped (*p);
                    if (stock && ! leaseOwner.load (std::memory_order_acquire))
                    {
                        auto old = std::move (stock);
                        lock.unlock();
                        continue;
                    }
                   #endif
                    // The callback only marks completion. Reclaim the potentially
                    // large clip here, without waking a worker from processBlock.
                    if (phase.load() == ready) continue;
                    lock.unlock();
                    std::unique_ptr<Buffer> retired;
                    const juce::SpinLock::ScopedLockType publish (gate);
                    if (phase.load() != ready) retired.swap (clip);
                    continue;
                }
                if (quitting) return;
                job = std::move (pending);
            }
            if (job->id != generation.load()) continue;
            std::unique_ptr<Buffer> pcm;
            try { pcm = render (*job); } catch (...) {}
            const juce::SpinLock::ScopedLockType lock (gate);
            if (job->id != generation.load() || phase.load() != preparing) continue;
            if (! pcm) { phase.store (failed); continue; }
            clip.swap (pcm);
            cursor.store (0);
            clipRate.store (job->rate);
            lastBlock.store (juce::Time::getMillisecondCounter());
            phase.store (ready);
            // Old PCM and snapshot are released after unlocking on this worker.
        }
    }
public:
    ~Player()
    {
        stop();
        {
            std::lock_guard<std::mutex> lock (mutex);
            quitting = true;
        }
        wake.notify_one();
        if (worker.joinable()) worker.join();
    }

    using Start = ErraSynthAudioProcessor::DemoStart;
    Start start (ErraSynthAudioProcessor& p, Data d, std::optional<unsigned>& ticket, juce::String& error, bool realtime = false)
    {
        error.clear();
        // One generation for the entire click, even if the same SMF is reused
        // by a different preset. Stop, release and offline blocks invalidate it.
        {
            const juce::SpinLock::ScopedLockType lock (gate);
            if (ticket)
            {
                if (*ticket != generation.load() || phase.load() != waiting) return Start::cancelled;
            }
            else
            {
                if (! d) { error = "No example MIDI."; return Start::failed; }
                if (active()) { error = "Stop the current preview first."; return Start::failed; }
                ticket = ++generation;
                phase.store (waiting);
            }
        }
        auto fail = [&] (const char* message)
        {
            const juce::SpinLock::ScopedLockType lock (gate);
            if (*ticket != generation.load()) return Start::cancelled;
            phase.store (idle);
            error = message;
            return Start::failed;
        };
        try
        {
            if (! p.audioPrepared() || p.isNonRealtime()) return fail ("Enable live host audio for preview.");
            if (realtime)
            {
               #if ERRA_FX_ONLY
                return fail ("Live examples require the instrument.");
               #else
                const int rate = juce::roundToInt (p.getSampleRate());
                if (! d || rate < 8000 || rate > 192000) return fail ("Enable live host audio for preview.");
                if (! Live::bounded (*d, rate)) return fail ("Example too dense for live playback.");
                using Access = vital::LiveDemoAccess;
                Access::Sizes sizes;
                {
                    const juce::ScopedTryLock read (p.getCallbackLock());
                    if (! read.isLocked()) return Start::retry;
                    if (*ticket != generation.load()) return Start::cancelled;
                    if (p.isSuspended() || ! p.audioPrepared()) return Start::retry;
                    // The waiting ticket already exists. A busy callback will
                    // retry above without losing the user's DEMO click.
                    p.releaseProjectKeys();
                    if (performance.userTail()) return fail ("Let the current sound finish before preview.");
                    sizes = Access::sizes (*p.engine().getEngine());
                }
                auto clean = std::make_unique<Access::Spare> (sizes);
                std::unique_lock<std::mutex> own (mutex);
                if (! worker.joinable()) worker = std::thread ([this] { run(); });
                const juce::ScopedTryLock callback (p.getCallbackLock());
                if (! callback.isLocked()) return Start::retry;
                if (*ticket != generation.load()) return Start::cancelled;
                if (p.presetDemo() != d) return fail ("Preset changed. Press Play again.");
                if (! p.audioPrepared() || p.isSuspended() || p.isNonRealtime()
                    || rate != juce::roundToInt (p.getSampleRate()))
                    return fail ("Enable live host audio for preview.");
                auto& engine = *p.engine().getEngine();
                if (sizes != Access::sizes (engine)) return Start::retry;
                if (clean->delay->getSize() != sizes[0] || clean->room->getSize() != sizes[1])
                    return fail ("Cannot prepare live effects.");
                if (performance.userTail()) return fail ("Let the current sound finish before preview.");
                retire (p);
                vital::LiveDemoAccess check;
                if (! check.claim (engine)) return fail ("Release keys and pedals before preview.");
                performance.prepare (std::move (d), rate);
                const juce::SpinLock::ScopedLockType publish (gate);
                if (*ticket != generation.load()) return Start::cancelled;
                stock.swap (clean);
                liveBlock = p.getBlockSize();
                fadeLeft = 0;
                liveChannels = p.getTotalNumOutputChannels();
                performance.access.spare = stock.get();
                leaseOwner.store (&p, std::memory_order_release);
                wake.notify_one();
                cursor.store (0);
                clipRate.store (rate);
                lastBlock.store (juce::Time::getMillisecondCounter());
                phase.store (live);
                return Start::started;
               #endif
            }
            auto job = std::make_unique<Job>();
            job->data = std::move (d);
            job->id = *ticket;
            {
                const juce::ScopedTryLock lock (p.getCallbackLock());
                if (! lock.isLocked()) return Start::retry;
                if (job->id != generation.load()) return Start::cancelled;
                if (p.isSuspended()) return fail ("Instrument suspended. Try again.");
                if (p.presetDemo() != job->data) return fail ("Preset changed. Press Preview again.");
                if (! p.audioPrepared() || p.isNonRealtime() || p.getSampleRate() < 8000
                    || p.getSampleRate() > 192000)
                    return fail ("Enable live host audio for preview.");
                job->rate = juce::roundToInt (p.getSampleRate());
                job->snapshot.capture (p.engine(), -1);
            }
            std::lock_guard<std::mutex> lock (mutex);
            if (! worker.joinable()) worker = std::thread ([this] { run(); });
            {
                const juce::SpinLock::ScopedLockType publish (gate);
                if (generation.load() != job->id)
                    return Start::cancelled;
                phase.store (preparing);
            }
            pending = std::move (job);
            wake.notify_one();
            return Start::started;
        }
        catch (...) { return fail ("Cannot prepare preview."); }
    }
   #if ! ERRA_FX_ONLY
    bool rateChangeBusy() const { return performance.access.spare || performance.userTail(); }
    void beforeSoundReset (ErraSynthAudioProcessor& p, vital::SoundEngine& engine)
    {
        const juce::ScopedLock boundary (p.getCallbackLock());
        performance.lastUserId = performance.access.noteId (engine);
        performance.delayTail = {};
        performance.userVoice = false;
        performance.protect = performance.silence = 0;
    }
    bool parkVst2 (ErraSynthAudioProcessor& p)
    {
        if (p.wrapperType != juce::AudioProcessor::wrapperType_VST || phase.load() != live
            || parked.load() || p.isNonRealtime() || ! performance.access.spare) return false;
        parkedAt = juce::Time::getMillisecondCounter();
        parked.store (&p);
        return true;
    }
    bool resumeVst2 (ErraSynthAudioProcessor& p, double rate, int block)
    {
        if (parked.load() != &p || phase.load() != live || p.isNonRealtime()
            || juce::Time::getMillisecondCounter() - parkedAt >= restartMs
            || liveBlock != block || liveChannels != p.getTotalNumOutputChannels()
            || performance.rate != juce::roundToInt (rate)) return false;
        parked.store (nullptr);
        return true;
    }
    // Call only under the callback lock, including processBlock itself.
    // Disarm first, release the storage to the worker only after the last use.
    void retire (ErraSynthAudioProcessor& p)
    {
        if (! performance.access.spare) return;
        const bool detach = parked.exchange (nullptr) != nullptr;
        if (performance.access.owned) performance.finish (p, *p.engine().getEngine());
        performance.access.spare = nullptr;
        if (detach) p.detachUserModuleChain();
        leaseOwner.store (nullptr, std::memory_order_release);
    }
    void observeUser (ErraSynthAudioProcessor& p, const Buffer& out)
    {
        auto* chain = p.getUserModuleChain();
        performance.observeUser (*p.engine().getEngine(), out, juce::roundToInt (p.getSampleRate()),
                                 chain && chain->activeModuleCount() > 0, chain && chain->quietTapeInput());
    }
    void retireStopped (ErraSynthAudioProcessor& p)
    {
        if (leaseOwner.load (std::memory_order_acquire) != &p) return;
        const juce::ScopedTryLock callback (p.getCallbackLock());
        if (callback.isLocked() && phase.load() != live) retire (p);
    }
    // Caller has suspended processing or is at a prepare/release boundary.
    void retireForEngineChange (ErraSynthAudioProcessor& p)
    {
        Phase expected = live;
        phase.compare_exchange_strong (expected, interrupted);
        retire (p);
    }
    int beginLive (ErraSynthAudioProcessor& p, const juce::MidiBuffer& events, bool bounce, int frames)
    {
        if (bounce) fadeLeft = 0;
        if (phase.load() != live)
        {
            retire (p);
            return 0;
        }
        auto& synth = *p.engine().getEngine();
        const bool unavailable = bounce || ! p.audioPrepared()
            || performance.rate != juce::roundToInt (p.getSampleRate());
        if (unavailable
            || (performance.access.owned && performance.access.noteId (synth) != performance.access.through)
            || (! performance.access.owned && ! performance.access.claim (synth)))
        {
            retire (p);
            Phase expected = live;
            phase.compare_exchange_strong (expected, unavailable ? interrupted : inputTaken);
            return 0;
        }
        const int at = Live::firstInput (events, frames);
        if (at == 0 && frames > 0)
        {
            retire (p);
            Phase expected = live;
            phase.compare_exchange_strong (expected, inputTaken);
        }
        return at;
    }
    void handOver (ErraSynthAudioProcessor& p, Buffer& out, int position)
    {
        // Fade only already-rendered demo samples. At zero there is no
        // lookahead. Never fade or move a single sample of the user's attack.
        const int count = std::min (position, performance.rate / 2000);
        if (count > 0)
            out.applyGainRamp (position - count, count, 1.f - 1.f / count, -1.f / count);
        retire (p);
        Phase expected = live;
        phase.compare_exchange_strong (expected, inputTaken);
    }
    int renderLive (ErraSynthAudioProcessor& p, Buffer& out, int channels, int offset, int frames)
    {
        const double bpm = p.uiBpm() > 0.0 ? p.uiBpm() : p.internalBpm();
        return performance.render (p.engine(), out, channels, offset, frames, p.getUserModuleChain(), bpm);
    }
    void endLive (ErraSynthAudioProcessor& p, const Buffer& out)
    {
        for (int ch = 0; ch < std::min (2, out.getNumChannels()); ++ch)
            endpoint[ch] = out.getSample (ch, out.getNumSamples() - 1);
        fadeLeft = performance.rate / 1000;
        cursor.store (performance.position);
        lastBlock.store (juce::Time::getMillisecondCounter());
        if (performance.ended() || phase.load() != live)
        {
            retire (p);
            Phase expected = live;
            phase.compare_exchange_strong (expected, idle);
        }
    }
    void finishStop (Buffer& out, const juce::MidiBuffer& events, bool bounce)
    {
        if (phase.load() != stopping) return;
        // No lookahead. Ease the held endpoint to zero for at most 1 ms.
        // Never replay a stale edge or change existing engine output.
        const int count = std::min (fadeLeft, out.getNumSamples());
        if (count > 0 && ! bounce && events.isEmpty() && liveChannels == out.getNumChannels()
            && juce::Time::getMillisecondCounter() - lastBlock.load() <= 50
            && out.getMagnitude (0, count) == 0.f)
        {
            const float inv = 1.f / float (performance.rate / 1000);
            for (int ch = 0; ch < std::min (2, liveChannels); ++ch)
            {
                if (! std::isfinite (endpoint[ch])) continue;
                auto* dst = out.getWritePointer (ch);
                for (int i = 0; i < count; ++i)
                {
                    const float t = float (fadeLeft - 1 - i) * inv;
                    dst[i] = endpoint[ch] * t * t * (3.f - 2.f * t);
                }
            }
            fadeLeft -= count;
            if (fadeLeft > 0) return;
        }
        Phase expected = stopping;
        phase.compare_exchange_strong (expected, idle);
    }
   #endif

    void stop (bool manual = false)
    {
        const juce::SpinLock::ScopedLockType lock (gate);
        ++generation;
        Phase expected = live;
        if (manual && phase.compare_exchange_strong (expected, stopping)) return;
        phase.store (idle);
    }
    bool active() const
    {
        auto s = phase.load();
        return s == live || s == waiting || s == preparing || s == ready;
    }
    double seconds() const
    {
        const auto s = phase.load();
        return s == live || s == ready ? double (cursor.load()) / clipRate.load() : -1.;
    }
    juce::String status() const
    {
        switch (phase.load())
        {
            case waiting: return "Starting preview...";
            case preparing: return "Rendering example...";
            case failed: return "Example render failed.";
            case interrupted: return "Preview stopped. Enable live audio and press Play.";
            case inputTaken: return "Preview stopped for live input.";
            case live:
            case ready:
                if (juce::Time::getMillisecondCounter() - lastBlock.load() > 500)
                    return "Waiting for host audio. Enable audio processing.";
                return phase.load() == live ? "Live example" : "Example preview";
            default: return {};
        }
    }

    // Audio thread: try once. No waits, allocations, ownership changes or MIDI.
    void mix (Buffer& out, double rate, bool bounce) noexcept
    {
        if (phase.load() == live || ! active()) return;
        const juce::SpinLock::ScopedTryLockType lock (gate);
        if (! lock.isLocked() || ! active()) return;
        if (bounce || (phase.load() == ready && clipRate.load() != juce::roundToInt (rate)))
        {
            ++generation;
            phase.store (interrupted);
            return;
        }
        if (phase.load() != ready || out.getNumSamples() <= 0) return;
        int pos = cursor.load();
        int n = std::min (out.getNumSamples(), clip->getNumSamples() - pos);
        if (out.getNumChannels() == 1)
        {
            out.addFrom (0, 0, *clip, 0, pos, n, .5f);
            out.addFrom (0, 0, *clip, 1, pos, n, .5f);
        }
        else if (out.getNumChannels() >= 2)
            for (int c = 0; c < 2; ++c) out.addFrom (c, 0, *clip, c, pos, n);
        cursor.store (pos + n);
        lastBlock.store (juce::Time::getMillisecondCounter());
        if (pos + n == clip->getNumSamples()) phase.store (idle);
    }
};
}
