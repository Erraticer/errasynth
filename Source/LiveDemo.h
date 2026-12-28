#pragma once
// Instrument only. Included by DemoPlayback.h after PresetDemo is defined.
#include "synth_voice_handler.h"
#include "reorderable_effect_chain.h"
#include "decimator.h"
#include "reverb_module.h"
#include "delay_module.h"
#include "chorus_module.h"
#include "distortion_module.h"
#include "digital_svf.h"
#include <array>

namespace vital
{
// This implementation is the sole friend of the patched engine headers.
// No layout change. Never use this on the effect product's SoundEngine.
struct LiveDemoAccess
{
    // Avoid multi-MiB clears when a key arrives or an offline render begins.
    // Capture sizes under the callback lock, allocate outside it and recheck
    // before publishing. Only exchange pointers at the end of the lease.
    using Sizes = std::array<int, 4>;
    struct Spare
    {
       #ifdef ERRA_LIVE_TEST_HOOKS
        inline static std::atomic<int> count { 0 };
        ~Spare() { --count; }
       #endif
        Sizes sizes;
        std::unique_ptr<StereoMemory> delay, room;
        std::unique_ptr<poly_float[]> allpass[Reverb::kNetworkContainers];
        std::unique_ptr<mono_float[]> feedback[Reverb::kNetworkSize];
        explicit Spare (Sizes s) : sizes (s)
        {
            delay = std::make_unique<StereoMemory> (s[0] - 1);
            room = std::make_unique<StereoMemory> (s[1] - 1);
            for (auto& a : allpass) a = std::make_unique<poly_float[]> (s[2]);
            for (auto& f : feedback) f = std::make_unique<mono_float[]> (s[3] + Reverb::kExtraLookupSample);
           #ifdef ERRA_LIVE_TEST_HOOKS
            ++count;
           #endif
        }
    };
    Spare* spare = nullptr; // borrowed until Player::retire publishes completion
    static StereoDelay& delay (SoundEngine& e)
    {
        return *static_cast<DelayModule*> (e.effect_chain_->getEffect (constants::kDelay))->delay_;
    }
    // Track the silent suffix of the actual stereo delay write stream.
    // This includes filtered feedback writes even between audible taps.
    // Both cursor and period are internal sample counts (before decimation).
    struct DelayTail
    {
        int cursor = -1, quietWrites = 0;
    };
    static bool pendingDelay (SoundEngine& e, DelayTail& tail, int frames, bool canRetire)
    {
        auto& d = delay (e);
        auto& ring = *d.memory_;
        const int size = ring.getSize(), head = (int) ring.getOffset();
        const int count = (head - tail.cursor + size) % size;
        // Reset at the last voice or a discontinuity. Never walk historical
        // seconds of audio in one callback, even after a delay resize.
        if (tail.cursor < 0 || tail.cursor >= size || count > frames * 64)
            tail.quietWrites = 0;
        else
        {
            float samples[128];
            bool quiet = true;
            for (int ch = 0; ch < 2 && quiet; ++ch)
                for (int n = 0; n < count && quiet; n += 128)
                {
                    const int take = std::min (128, count - n);
                    // push increments first. Offset -1 includes the newest write.
                    ring.readSamples (samples, take, n - 1, ch);
                    for (int i = 0; i < take; ++i)
                        if (! (std::abs (samples[i]) < 1.e-5f)) { quiet = false; break; }
                }
            tail.quietWrites = quiet ? std::min (size, tail.quietWrites + count) : 0;
        }
        tail.cursor = canRetire && tail.quietWrites == size ? -1 : head;
        // Actual smoothed taps already incorporate sync, auxiliary stereo
        // time and mid ping-pong. Allow the Catmull interpolation footprint.
        const float tap = std::max (d.period_[0], d.period_[1]);
        return (d.wet_[0] > 0.f || d.wet_[1] > 0.f)
            && tail.quietWrites < std::min (size, (int) std::ceil (tap) + 3);
    }
    static Reverb& room (SoundEngine& e)
    {
        return *static_cast<ReverbModule*> (e.effect_chain_->getEffect (constants::kReverb))->reverb_;
    }
    static Sizes sizes (SoundEngine& e)
    {
        auto& r = room (e);
        return { delay (e).memory_->getSize(), r.memory_->getSize(), r.max_allpass_size_, r.max_feedback_size_ };
    }
    void resetWet (SoundEngine& e)
    {
        if (effectsUsed & (1u << constants::kDelay))
        {
            auto& d = delay (e);
            d.memory_.swap (spare->delay);
            d.discardTail (0, 0); // reset filters only
            d.filter_gain_ = 0.f;
            d.damping_coefficient_ = 1.f;
        }
        if (effectsUsed & (1u << constants::kReverb))
        {
            auto& r = room (e);
            r.memory_.swap (spare->room);
            for (int i = 0; i < Reverb::kNetworkContainers; ++i)
            {
                r.allpass_lookups_[i].swap (spare->allpass[i]);
                r.decays_[i] = 0.f;
            }
            for (int i = 0; i < Reverb::kNetworkSize; ++i)
            {
                r.feedback_memories_[i].swap (spare->feedback[i]);
                r.feedback_lookups_[i] = r.feedback_memories_[i].get() + 1;
            }
            r.discardTail (0, 0);
            r.wet_ = r.dry_ = 0.f;
        }
    }
    int before = 0, through = 0;
    unsigned effectsUsed = 0;
    poly_float previousNote {};
    bool owned = false;
    bool claim (SoundEngine& engine)
    {
        auto& voices = *engine.voice_handler_;
        if (voices.getNumActiveVoices() || voices.getNumPressedNotes()) return false;
        for (int c = 0; c < kNumMidiChannels; ++c)
            if (voices.sustain_[c] || voices.sostenuto_[c]) return false;
        before = through = voices.total_notes_;
        effectsUsed = 0;
        previousNote = voices.last_played_note_;
        owned = true;
        return true;
    }
    static void projectWheel (SoundEngine& engine, float value) noexcept
    {
        engine.voice_handler_->project_mod_wheel_ = value;
    }
    static float wheel (SoundEngine& engine, int channel)
    {
        return engine.voice_handler_->mod_wheel_values_[channel];
    }
    static float clock (SoundEngine& engine) { return engine.bps_->value(); }
    // beats_per_minute is an idle cr::Value. Drive only its DSP output,
    // never its base value (serialized even while the callback is running).
    static void driveClock (SoundEngine& engine, float bps) { engine.bps_->output()->buffer[0] = bps; }
    void mark (SoundEngine& engine) { through = engine.voice_handler_->total_notes_; }
    static int noteId (SoundEngine& engine) { return engine.voice_handler_->total_notes_; }
    static unsigned activeEffects (SoundEngine& engine)
    {
        unsigned mask = 0;
        for (int i = 0; i < constants::kNumEffects; ++i)
            if (engine.effect_chain_->getEffect (constants::Effect (i))->enabled()) mask |= 1u << i;
        return mask;
    }
    void markEffects (SoundEngine& engine)
    {
        effectsUsed |= activeEffects (engine);
    }

    // No host events have been dispatched yet. Only release voices created
    // during our lease, never send a MIDI panic or change pedal/MPE state.
    using Keys = std::array<std::array<bool, 128>, 16>;
    bool retire (SoundEngine& engine, const Keys& held)
    {
        if (! owned) return false;
        owned = false;
        auto& v = *engine.voice_handler_;
        auto& active = v.active_voices_;
        // Sending note-offs here could retrigger a stolen chord member.
        // VoiceHandler stores (channel << 8) | pitch. Remove only our keys
        // before dispatching the next owner's first event.
        for (int i = v.pressed_notes_.size(); i-- > 0;)
        {
            const unsigned code = v.pressed_notes_[i];
            if (code >> 8 >= held.size() || (code & 255u) >= 128 || ! held[code >> 8][code & 255u])
                continue;
            if (v.total_notes_ != through && v.isNotePlaying (code & 255u, code >> 8)) continue;
            v.pressed_notes_.removeAt (i);
        }
        for (int i = active.size(); i-- > 0;)
        {
            auto* voice = active[i];
            const auto id = voice->state().note_count;
            if (unsigned (id) - unsigned (before) - 1u >= unsigned (through) - unsigned (before))
                continue;
            voice->kill();
            voice->markDead();
            v.free_voices_.push_back (voice);
            active.removeAt (i);
        }
        if (v.total_notes_ != through || active.size() || v.getNumPressedNotes()) return false;
        v.last_played_note_ = previousNote;
        v.total_notes_ = before;
        if (before == through) return false;
        // A live preview can leave wet memory after its last voice has gone.
        // Clear only at the boundary of an exclusive lease, before user MIDI.
        if (spare && sizes (engine) == spare->sizes)
            resetWet (engine);
        else // defensive fallback for a resize outside prepareToPlay
        {
            if (effectsUsed & (1u << constants::kDelay)) delay (engine).hardReset();
            if (effectsUsed & (1u << constants::kReverb))
            {
                room (engine).hardReset();
                room (engine).memory_->clearAll();
            }
        }
        for (int i = 0; i < constants::kNumEffects; ++i)
            if (i != constants::kDelay && i != constants::kReverb && (effectsUsed & (1u << i)))
            {
                auto* fx = engine.effect_chain_->getEffect (constants::Effect (i));
                fx->hardReset();
                // These wrappers don't forward hardReset to their processors.
                if (i == constants::kChorus)
                    for (auto* line : static_cast<ChorusModule*> (fx)->delays_) line->hardReset();
                if (i == constants::kFilterFx)
                    for (auto* filter : fx->data_->sub_modules) filter->hardReset();
                if (i == constants::kDistortion)
                    static_cast<DistortionModule*> (fx)->filter_->hardReset();
            }
        engine.decimator_->hardReset();
        return true;
    }
};
}

namespace errasynth::demo
{
struct Live
{
    // The retained data is replaced on the UI thread under the callback
    // lock. No shared_ptr operations or plan destruction in processBlock.
    std::shared_ptr<const PresetDemo> data;
    vital::LiveDemoAccess access;
    int position = 0, rate = 0, quiet = 0, end = 0;
    size_t next = 0;
    float wheels[16] {};
    unsigned wheelMask = 0;
    double bpm = 120.0;
    vital::LiveDemoAccess::Keys held {};

    // Guard the gap after the last user voice, including silence before a
    // delayed tap. Meter only while a user tail is at risk, before REC/PCM.
    int lastUserId = 0, protect = 0, silence = 0;
    vital::LiveDemoAccess::DelayTail delayTail;
    bool userVoice = false;
    bool userTail() const { return userVoice || protect > 0; }
    void observeUser (vital::SoundEngine& synth, const juce::AudioBuffer<float>& audio,
                      int sr, bool rack, bool quietTape)
    {
        const int id = access.noteId (synth);
        if (synth.getNumActiveVoices() || id != lastUserId)
        {
            lastUserId = id;
            delayTail = {};
            userVoice = true;
            return;
        }
        if (userVoice)
        {
            userVoice = false;
            const auto mask = access.activeEffects (synth);
            const auto longFx = (1u << vital::constants::kDelay) | (1u << vital::constants::kReverb);
            protect = (mask & longFx) || rack ? sr * 4 : (mask ? sr / 3 : 0);
            silence = 0;
        }
        const int frames = audio.getNumSamples();
        if (protect <= 0 && delayTail.cursor < 0) return;
        // Continue tracking while older writes can still be reached by
        // a tempo change. A longer tap can re-arm an expired guard.
        if (access.activeEffects (synth) & (1u << vital::constants::kDelay))
        {
            if (access.pendingDelay (synth, delayTail, frames, protect <= 0))
            {
                protect = std::max (1, protect - frames);
                silence = 0;
                return;
            }
        }
        else delayTail = {};
        if (protect <= 0) return;
        // Factory tape can hiss forever with no input. Keep the full rack
        // guard and require continuous quiet before its 20 ms delay line.
        silence = (quietTape || audio.getMagnitude (0, frames) < 1.e-5f) ? silence + frames : 0;
        protect = std::max (silence >= sr / 3 ? 0 : 1, protect - frames);
    }

    static bool bounded (const PresetDemo& demo, int rate)
    {
        // Vital's pressed-note queue has 128 positions. Reject pathological
        // densities instead of dropping an off or stalling the audio callback.
        bool keys[16][128] {};
        int down = 0;
        size_t oldest = 0;
        for (size_t i = 0; i < demo.events.size(); ++i)
        {
            const auto& e = demo.events[i];
            while (oldest < i && (e.time - demo.events[oldest].time) * rate > 128.) ++oldest;
            if (i - oldest >= 128) return false;
            if (e.status >= 176) continue;
            auto& key = keys[e.status & 15][e.key];
            if ((e.status >> 4) == 9 && e.value)
            {
                key = true;
                if (++down > 120) return false;
            }
            else if (key) { key = false; --down; }
        }
        return true;
    }

    void prepare (std::shared_ptr<const PresetDemo> d, int sr)
    {
        delayTail = {};
        data = std::move (d);
        position = quiet = 0;
        next = wheelMask = 0;
        held = {};
        rate = sr;
        bpm = data->bpm;
        end = juce::roundToInt (data->seconds * rate);
    }

    static int firstInput (const juce::MidiBuffer& events, int frames)
    {
        // Orphan note-offs and transport cleanup cannot correspond to a held
        // external note: admission requires an idle engine and released pedals.
        for (const auto e : events)
        {
            if (e.numBytes < 1) continue;
            const auto kind = e.data[0] & 0xf0;
            if (kind == 0x80 || (kind == 0x90 && e.numBytes >= 3 && e.data[2] == 0)) continue;
            if (kind == 0xb0 && e.numBytes >= 3)
            {
                const int cc = e.data[1];
                if (cc == 120 || cc == 121 || cc == 123 ||
                    ((cc == 64 || cc == 66) && e.data[2] < 64)) continue;
            }
            if (e.data[0] >= 0xf8 || e.data[0] == 0xf2) continue;
            return juce::jlimit (0, frames, e.samplePosition);
        }
        return frames;
    }

    void finish (ErraSynthAudioProcessor& p, vital::SoundEngine& synth)
    {
        if (! access.owned) return;
        if (access.retire (synth, held))
            if (auto* chain = p.getUserModuleChain()) chain->reset();
    }

    // Render one normal engine chunk, split only at tempo/CC changes.
    int render (VitalEngine& engine, juce::AudioBuffer<float>& out, int channels,
                int offset, int frames, WasmModuleChain* chain, double transportBpm)
    {
        auto& synth = *engine.getEngine();
        while (next < data->events.size())
        {
            const auto& e = data->events[next];
            const int at = juce::roundToInt (e.time * rate) - position;
            if (at >= frames) break;
            if (e.status >= 176 && at > 0) { frames = at; break; }
            const auto ch = e.status & 15;
            if (e.status == 255) bpm = 6.e7 / e.value;
            else if (e.status >= 176)
            {
                wheels[ch] = e.value / 127.f;
                wheelMask |= 1u << ch;
            }
            else if ((e.status >> 4) == 9 && e.value)
            {
                held[ch][e.key] = true;
                synth.noteOn (e.key, e.value / 127.f, at, ch);
            }
            else if (held[ch][e.key])
            {
                synth.noteOff (e.key, e.value / 127.f, at, ch);
                held[ch][e.key] = false;
            }
            ++next;
        }
        access.mark (synth);
        float previous[16];
        access.driveClock (synth, float (bpm / 60.0));
        if (chain) chain->setHostTempo ((float) bpm);
        for (int ch = 0; ch < 16; ++ch)
            if (wheelMask & (1u << ch))
            {
                previous[ch] = access.wheel (synth, ch);
                synth.setModWheel (wheels[ch], ch);
            }
        synth.correctToTime (double (position) / rate);
        engine.processAudio (&out, channels, frames, offset);
        access.markEffects (synth);
        for (int ch = 0; ch < 16; ++ch)
            if (wheelMask & (1u << ch)) synth.setModWheel (previous[ch], ch);
        access.driveClock (synth, access.clock (synth));
        if (chain) chain->restoreAfterDemo ((float) transportBpm);
        position += frames;
        if (position >= end)
        {
            bool silent = synth.getNumActiveVoices() == 0;
            for (int ch = 0; silent && ch < channels; ++ch)
                silent = out.getMagnitude (ch, offset, frames) < 1.e-5f;
            quiet = silent ? quiet + frames : 0;
        }
        return frames;
    }

    bool ended() const
    {
        const auto longFx = (1u << vital::constants::kDelay) | (1u << vital::constants::kReverb);
        const int hold = (access.effectsUsed & longFx) ? rate * 4 : rate / 2;
        return position >= end + rate * 8 ||
               (position >= end + hold && quiet >= rate / 3);
    }
};
} // namespace errasynth::demo
