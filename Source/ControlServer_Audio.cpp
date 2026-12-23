// // The live audio stream: `listen` pushes the synth's output as PCM frames
// over the connection that asked for it.
//
// One of the control server's command families, and the second push family
// after `watch`. Where watch pushes changed control values, listen pushes the
// finished output itself: processBlock copies the block into AudioTap's ring
// (see AudioTap.h), and this connection's thread drains it from pushAudio on
// its ordinary 20 ms tick.
//
// The frames are JSON lines with base64 PCM (s16le by default, f32le on
// request), so the existing line protocol is unchanged: a client that sent
// {"cmd":"listen"} simply keeps reading lines, as it already does for watch.
// The window is bounded (seconds, max 30) and ends with an audio_end event.
//
// This is the path for a model that can hear the audio. A text-only model
// should use analyze_preset (numbers) instead; the hearing gate lives on the
// MCP surface where this is exposed as a tool (see errasynth_mcp.py).

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace errasynth_control;

namespace
{
    constexpr double kListenMinSeconds = 1.0;
    constexpr double kListenMaxSeconds = 30.0;
    constexpr double kListenDefaultSeconds = 5.0;
    constexpr double kListenDefaultHz = 20.0;
    constexpr int    kListenMaxHz = 60;
}

juce::String ControlServer::handleListen (const Json& request, Client& client,
                                          const Json& envelope)
{
    if (request.value ("cmd", std::string()) != "listen")
        return {};

    auto& tap = processor.audioTap();
    const bool on = request.value ("on", true);

    if (! on)
    {
        if (client.listening)
        {
            client.listening = false;
            tap.removeListener();
        }

        Json b;
        b["listening"] = false;
        return reply (b, envelope);
    }

   #if ERRA_FX_ONLY
    // processBlockFx returns before the instrument output tap.
    return fail ("ErraSynth FX has no output tap. Record the effect track in the host.", "UNSUPPORTED");
   #else
    const auto generation = tap.generation();
    const auto sampleRate = tap.sampleRate();
    if ((generation & 1) || ! tap.isPrepared() || generation != tap.generation())
        return fail ("audio is not running: the engine has not been prepared yet "
                     "(no audio device, or the host has not started it)");

    const double seconds = juce::jlimit (kListenMinSeconds, kListenMaxSeconds,
                                         request.value ("seconds", kListenDefaultSeconds));
    const double hz = juce::jlimit (1.0, (double) kListenMaxHz,
                                    request.value ("hz", kListenDefaultHz));

    int channels = 2;
    if (request.count ("channels") && request["channels"].is_number())
        channels = juce::jlimit (1, 2, request["channels"].get<int>());

    std::string format = "s16le";
    if (request.count ("format") && request["format"].is_string())
    {
        format = request["format"].get<std::string>();
        if (format != "s16le" && format != "f32le")
            return fail ("unknown listen format '" + juce::String (format)
                         + "': use s16le or f32le");
    }

    if (! client.listening)
        tap.addListener();

    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;

    client.audioGeneration = generation;
    client.listening = true;
    client.listenHz = hz;
    client.listenChannels = channels;
    client.listenFormat = format;
    client.listenUntil = now + seconds;
    client.lastAudioPush = 0.0;             // first push at the next tick
    client.audioCursor = tap.written();     // from now, not from the ring's history
    client.audioSeq = 0;
    client.audioExpected = (int64_t) std::llround (seconds * sampleRate);
    client.audioSent = client.audioDropped = 0;

    Json b;
    b["listening"] = true;
    b["seconds"] = seconds;
    b["hz"] = hz;
    b["channels"] = channels;
    b["format"] = format;
    b["sampleRate"] = (int) std::lround (sampleRate);
    return reply (b, envelope);
   #endif
}

void ControlServer::pushAudio (Client& client, double now)
{
    if (! client.isOpen() || ! client.listening)
        return;

    auto& tap = processor.audioTap();

    // Flush the tail before sending audio_end. A normal push can precede
    // the deadline by a full interval even when the ring never overflowed.
    const auto changed = [&] { return client.audioGeneration != tap.generation(); };
    const bool ending = changed() || now >= client.listenUntil;
    auto push = [&]() -> bool
    {
        const double interval = 1.0 / juce::jmax (1.0, client.listenHz);
        if (! ending && now - client.lastAudioPush < interval)
            return false;

        const int rate = (int) std::lround (tap.sampleRate());
        if (rate <= 0)
            return false;

        //  A push normally carries one interval's worth. The cap (a quarter second)
        //  stops a client that stalled for a while from being handed one giant line
        //  when it comes back; the rest stays queued and follows on the next ticks.
        const int64_t left = client.audioExpected - client.audioSent - client.audioDropped;
        if (client.audioExpected > 0 && left <= 0)
            return false;
        const int maxFrames = (int) juce::jmin<int64_t> (client.audioExpected > 0 ? left : rate, juce::jmax (1, rate / 4));
        const int outChannels = juce::jlimit (1, 2, client.listenChannels);

        //  A client that has stopped reading would otherwise block this connection's
        //  thread inside send()'s write loop. If the socket is not writable right
        //  now, skip this push *before* reading the tap: reading advances the cursor,
        //  and advancing it without sending would lose those frames with no trace in
        //  `dropped`. Skipped here, the frames stay in the ring and the ring's own
        //  overrun handling reports what was lost on the next push that does go out.
        if (client.socket == nullptr || client.socket->waitUntilReady (false, 0) <= 0)
            return false;

        std::vector<float> interleaved ((size_t) maxFrames * (size_t) outChannels);
        int64_t dropped = 0;
        const int got = tap.readInterleaved (client.audioCursor, outChannels,
                                             interleaved.data(), maxFrames, dropped);

        if (changed()) return false;
        if (got <= 0 && dropped <= 0)
            return false;

        Json ev;
        ev["event"] = "audio";
        ev["seq"] = client.audioSeq++;
        ev["t"] = now;

        if (got > 0)
        {
            const bool s16 = client.listenFormat == "s16le";
            juce::MemoryBlock raw;

            if (s16)
            {
                raw.setSize ((size_t) got * (size_t) outChannels * sizeof (int16_t));
                auto* dst = static_cast<int16_t*> (raw.getData());
                const size_t total = (size_t) got * (size_t) outChannels;
                for (size_t i = 0; i < total; ++i)
                {
                    const float v = juce::jlimit (-1.0f, 1.0f, interleaved[i]);
                    dst[i] = (int16_t) std::lround (v * 32767.0f);
                }
            }
            else
            {
                raw.setSize ((size_t) got * (size_t) outChannels * sizeof (float));
                std::memcpy (raw.getData(), interleaved.data(), raw.getSize());
            }

            ev["sampleRate"] = rate;
            ev["channels"] = outChannels;
            ev["format"] = client.listenFormat;
            ev["frames"] = got;
            ev["b64"] = juce::Base64::toBase64 (raw.getData(), raw.getSize()).toStdString();
        }
        else
        {
            ev["frames"] = 0;
        }

        if (dropped > 0)
            ev["dropped"] = dropped;

        send (client, juce::String (ev.dump()));
        client.lastAudioPush = now;
        client.audioSent += got;
        client.audioDropped += dropped;
        return got > 0;
    };

    if (! ending)
    {
        push();
        return;
    }
    // A two-second ring holds at most eight quarter-second chunks. Never
    // wait for new samples after the requested wall-clock interval.
    for (int i = 0; i < 8 && client.audioCursor < tap.written(); ++i)
        if (! push()) break;
    // Host block scheduling can trail wall time. Drain on subsequent ticks
    // without sleeping the connection thread or inventing samples on idle hosts.
    if (! changed() && client.audioSent > 0 && client.audioDropped == 0
        && client.audioSent < client.audioExpected && now < client.listenUntil + 0.200)
        return;

    Json end;
    end["event"] = "audio_end";
    end["reason"] = changed() ? "format_changed" : "seconds";
    end["seq"] = client.audioSeq;
    end["expectedFrames"] = client.audioExpected;
    end["frames"] = client.audioSent;
    end["dropped"] = client.audioDropped;
    end["clock"] = "wall";
    send (client, juce::String (end.dump()));
    client.listening = false;
    tap.removeListener();
}
