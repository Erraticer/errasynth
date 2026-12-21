#pragma once

// ErraSynth's AI-provider layer, transport half.
//
// All the per-provider knowledge - which dialect an address belongs to, what
// path, what headers, what body shape, how to read the answer back - lives in
// AiProviderProtocol.h and is pure JSON in / JSON out. This file adds the two
// things that need JUCE and nothing else: the POST, and the error reporting.
//
// Keeping the split hard is what makes the dialects testable. The protocol half
// is asserted offline (see _ws/_ai_provider_test.cpp); this half is small enough
// to read in one sitting, which is the only correctness argument a socket can
// have.
//
// One class, not one per provider: after the split above there is no
// provider-specific behaviour left here. A subclass per dialect would be three
// empty overrides, and the seam a fourth provider needs is already
// `dialectForUrl` + `planFor`.

#include <juce_core/juce_core.h>

#include "AiProviderProtocol.h"

#include <functional>
#include <memory>
#include <stdexcept>

namespace osai
{

struct AIProvider
{
    juce::String baseUrl;
    juce::String model;
    juce::String apiKey;

    // SETTINGS > AI DEEP THINKING, per request. Off means the address decides
    // the dialect alone, which is every address except OpenAI's own; on means
    // /v1/responses, where thinking and tool calls can happen in the same turn.
    // Ignored on an address that is not OpenAI-shaped - see effectiveDialect.
    bool useResponses = false;

    explicit AIProvider (juce::String url = {}) : baseUrl (std::move (url)) {}

    Dialect dialect() const
    {
        return effectiveDialect (baseUrl.trim().toStdString(), useResponses);
    }
    const char* name() const { return dialectName (dialect()); }

    bool isConfigured() const { return baseUrl.trim().isNotEmpty(); }

    // The socket timeout, applied to connect / send / receive alike by JUCE's
    // WinINet backend.
    //
    // This number used to be load-bearing for teardown: createInputStream()
    // returned only once the response headers had arrived, abort() had no handle
    // during that window, and ~AiPage therefore had to wait it out on the host's
    // message thread. It no longer is - send() publishes the stream before
    // connect(), so an abort reaches a connect in progress. What is left is the
    // honest question of how long to give a real service, and ten seconds
    // answers it without the number deciding whether a DAW freezes.
    static constexpr int connectionTimeoutMs = 10000;

    // How long a reasoning model is given before the socket is called dead.
    //
    // Ten seconds answers "how long should a service take to answer", and it is
    // right for every model that starts writing immediately. A reasoning model
    // does not: it computes before it emits anything, and on the wire that is
    // silence. Measured elsewhere - Artificial Analysis, and OpenAI's own chart
    // for the o-series - o3 at medium effort needs ~45s to its first token, GPT-5
    // at high ~66s, o3 at high ~180s. Ten seconds therefore kills them, and the
    // report that comes back ("connection reset") names the one thing that was
    // not wrong.
    //
    // Measured here, with a stub that accepts the request and then says nothing
    // (tools/ai_silent_probe.py): the client resets the connection at 12.0s. That
    // is the behaviour this constant exists to prevent, and it is a measurement
    // rather than an inference.
    //
    // Not every reasoning model is like that, which is why this is decided per
    // model rather than globally: DeepSeek's streams its thinking as
    // `reasoning_content` deltas, so a 27-second deliberation arrives as 4184
    // separate chunks and its longest silence is 0.38s. It keeps the short
    // timeout, and so does every ordinary model.
    //
    // 180s covers medium effort and GPT-5 high with room, and stops just short of
    // o3 at high - a wait nobody should sit through inside a plugin. The cost is
    // that a server which accepts a connection and then goes quiet is diagnosed
    // three minutes later instead of ten seconds later. STOP is unaffected: it
    // cancels the socket rather than waiting for this to expire.
    //
    // One value reaches all five WinINet options (juce_Network_windows.cpp:337-341),
    // so this cannot be receive-only - a short connect with a long read would need
    // a second handle and a second handshake, which is more machinery than the
    // case is worth.
    static constexpr int reasoningTimeoutMs = 180000;

    // ---- stopping a request already in flight -------------------------------
    //
    // The worker thread parks inside a blocking socket call, and nothing the page
    // can write to a flag reaches a thread already inside one. The handle that
    // can reach it is the response stream itself, so it is kept here for exactly
    // as long as the request lives and cancel() is called on it.
    //
    // cancel() is deliberately on WebInputStream rather than InputStream: it is
    // the only class in JUCE that tears down a live socket, and every stream
    // juce::URL hands back is one of these.
    //
    // There are two blocking calls to reach, not one, and getting that wrong cost
    // a freeze:
    //
    //   * the read of the body. cancel() unblocks it in about a hundred
    //     milliseconds, measured, rather than merely setting a flag for a later
    //     read to notice.
    //   * the connect. This one used to be unreachable, and an earlier version of
    //     this comment said so in the wrong direction - it claimed the block was
    //     "in read(), not in connect()" on the strength of a stub that sent its
    //     headers late. A service that accepts the connection and then says
    //     nothing parks the worker here for the whole socket timeout, and because
    //     URL::createInputStream() only hands back a stream once the headers have
    //     arrived, abort() had nothing to cancel. That was the ten seconds
    //     ~AiPage then spent joining the worker on the host's message thread.
    //     send() now builds the stream and publishes it before connect(), which
    //     is what makes this call reach it (measured: dt=+9062 ms -> dt=+16 ms).
    //
    // The one thing cancel() cannot promise is that the read returns usable
    // data: unblocking is not the same as completing. So the loop below checks
    // the flag between chunks as well, and a cancelled request reports itself
    // as stopped rather than as a truncated reply.
    //
    // A connect that is cancelled reports itself as stopped too, rather than as
    // an unreachable service - see the check after connect() in send().
    //
    // Safe to call from any thread. The stream is withdrawn by a scope guard in
    // send(), so a finished request never leaves a dangling pointer behind for a
    // later abort to dereference.
    //
    // One residual window, recorded rather than hidden: cancel() takes the lock
    // the connect path holds across InternetConnect (juce_Network_windows.cpp:346)
    // and that lock is not held across the wait for headers. So an abort arriving
    // while the TCP connect itself is in flight can block its caller for up to
    // the connect timeout. It is not the case that was measured - the header wait
    // is many times wider and is what a hostile endpoint produces - but it is why
    // ~AiPage's abort is not the only thing standing between a teardown and a
    // slow network.

    void abort()
    {
        const juce::ScopedLock sl (streamLock_);
        aborted_ = true;
        if (live_ != nullptr)
            live_->cancel();
    }

    // Canonical (OpenAI-shaped) request in, canonical reply out. Throws
    // std::runtime_error with a message fit to show the user - the AI thread's
    // catch prints it verbatim.
    Json complete (const Json& canonical) const
    {
        return send (canonical, false, nullptr);
    }

    // The same request, read as it arrives: `onDelta` is called on the calling
    // thread once per text fragment and never with an empty string.
    //
    // A server that ignores the streaming request answers with one plain JSON
    // object instead of SSE. There is nothing to decode in that case, so the
    // body is parsed as an ordinary reply and the result is identical to
    // complete()'s - the callback simply never fires. The caller therefore does
    // not have to know which happened, except to avoid showing the answer twice.
    Json completeStreaming (const Json& canonical,
                            const std::function<void (const std::string&)>& onDelta,
                            const std::function<void (const std::string&)>& onThinking = {}) const
    {
        return send (canonical, true, &onDelta, onThinking ? &onThinking : nullptr);
    }

private:
    // The one implementation both wrappers share. `onDelta` is null when the
    // reply is to be read whole.
    Json send (const Json& canonical, bool stream,
               const std::function<void (const std::string&)>* onDelta,
               const std::function<void (const std::string&)>* onThinking = nullptr) const
    {
        // Cleared here, at the top, and not when the stream is published - see
        // the note there for why those are different moments and why the
        // difference cost a teardown delay.
        {
            const juce::ScopedLock sl (streamLock_);
            aborted_ = false;
        }

        const std::string base = baseUrl.trim().toStdString();
        if (base.empty())
            throw std::runtime_error ("no AI endpoint is configured - fill it in at the top of the page");

        // Refused here rather than discovered by the server: an empty key for a
        // paid address is a certain mistake, and the round trip that would
        // prove it is the user's money.
        if (apiKey.trim().isEmpty() && keyIsRequiredFor (base))
            throw std::runtime_error ("this address is a paid service and the key is empty - "
                                      "paste your key, or use a local server");

        const Dialect d = effectiveDialect (base, useResponses);
        const HttpPlan plan = planFor (base, model.trim().toStdString(),
                                       apiKey.trim().toStdString(), canonical, stream,
                                       useResponses);

        if (! plan.error.empty())
            throw std::runtime_error (plan.error);

        juce::String headers;
        for (const auto& h : plan.headers)
            headers += juce::String (h.first) + ": " + juce::String (h.second) + "\r\n";

        // The one place the two timeouts differ. Chosen from the model rather
        // than from the dialect: an OpenAI address serves both kinds, and it is
        // the model that decides whether the first token arrives in a second or
        // in a minute.
        //
        // "thinks before speaking" rather than "is a reasoning model", because
        // the two are not the same set. DeepSeek's reasoner is one of them and
        // streams its thinking, so it answers in 0.16s and needs none of this;
        // keying the timeout off the wider list would make its every stall wait
        // three minutes to be reported.
        const int timeoutMs = thinksBeforeSpeaking (model.trim().toStdString())
                                  ? reasoningTimeoutMs
                                  : connectionTimeoutMs;

        int status = 0;
        juce::URL url = juce::URL (juce::String (plan.url))
                            .withPOSTData (juce::String (plan.body));

        // Construction and connect are split here on purpose, and the split is
        // the fix for a frozen host.
        //
        // URL::createInputStream() does both in one call and hands back the
        // stream only once the *response headers* have arrived. A service that
        // accepts the connection and then says nothing therefore parks the
        // worker inside that call with `live_` still null: abort() has no handle
        // to cancel, and the host's message thread - which is joining this worker
        // from ~AiPage, because the host called effEditClose - waits out the
        // whole socket timeout. At ten seconds that is a DAW showing "not
        // responding"; the generation bridge's longer timeout is one that looks
        // dead for good.
        //
        // Building the WebInputStream first and publishing it **before** connect()
        // closes that window. The abort then lands one of two ways, and both are
        // cheap:
        //
        //   * arrived first  - connect() checks hasBeenCancelled on entry and
        //                      returns without touching the network
        //                      (juce_Network_windows.cpp:88)
        //   * arrived during - the connection lock is held only across
        //                      InternetConnect / HttpOpenRequest, never across the
        //                      wait for headers, so cancel() gets the lock, sets
        //                      the flag and closes the handles, which aborts the
        //                      pending request
        //
        // Measured with tools/vst2_close_probe.c + tools/vst2_ai_close_probe.py,
        // which drive the real host sequence (effEditOpen -> effEditClose ->
        // effClose): effEditClose blocked 9062 ms at the old code and the plugin's
        // own trace put the wait in "~AiPage stopThread (chat worker)" on the host
        // thread. Publishing the stream first is what takes that to milliseconds.
        std::unique_ptr<juce::InputStream> replyStream;
        std::unique_ptr<juce::WebInputStream> webStream;

        if (url.isLocalFile())
        {
            // Not a network request, so there is no connect to make cancellable;
            // the options path is the only way in.
            replyStream = url.createInputStream (juce::URL::InputStreamOptions (
                             juce::URL::ParameterHandling::inPostData)
                             .withExtraHeaders (headers)
                             .withConnectionTimeoutMs (timeoutMs)
                             .withStatusCode (&status));
        }
        else
        {
            // The same three settings URL::createInputStream would have applied,
            // applied by hand so the object exists before it connects.
            webStream = std::make_unique<juce::WebInputStream> (url, true);
            webStream->withExtraHeaders (headers);
            webStream->withConnectionTimeout (timeoutMs);
            webStream->withNumRedirectsToFollow (apiKey.isEmpty() ? 5 : 0);
        }

        // Published so abort() has something to cancel while the read *or the
        // connect* is blocked, and withdrawn on every exit path - including a
        // throw out of readBody() or readStream() below.
        //
        // The guard is declared after both owners, so it is destroyed first and
        // an abort arriving later can never dereference a stream that has already
        // gone. That ordering is the whole reason the publishing happens here
        // rather than inside the branch above.
        {
            const juce::ScopedLock sl (streamLock_);
            live_ = webStream.get();
        }
        struct Withdraw
        {
            const AIProvider& p;
            ~Withdraw()
            {
                const juce::ScopedLock sl (p.streamLock_);
                p.live_ = nullptr;
            }
        } withdraw { *this };

        // Note what is deliberately NOT done here: the flag is not cleared. It
        // used to be, and that silently ate an abort that arrived while the
        // connect was still in progress. The flag is cleared at the top of
        // send() instead, which is where "this request has not been aborted yet"
        // really starts being true. An abort that arrives during the connect is
        // honoured here - before a packet is sent - rather than after one more
        // read.
        if (wasAborted())
            throw std::runtime_error ("stopped");

        if (webStream != nullptr)
        {
            const bool connected = webStream->connect (nullptr);

            if (! connected || webStream->isError())
            {
                // A connect that failed because it was cancelled is a stop, not
                // an unreachable service. Reporting it as unreachable would put a
                // wrong sentence in front of the user, and a teardown abort is by
                // far the likeliest reason to get here.
                if (wasAborted())
                    throw std::runtime_error ("stopped");

                throw std::runtime_error (describeUnreachable (plan.url));
            }

            status = webStream->getStatusCode();
            replyStream = std::move (webStream);
        }

        if (replyStream == nullptr)
            throw std::runtime_error (describeUnreachable (plan.url));

        // A streamed reply is decoded as it is read, so `streamed` already holds
        // the answer by the time this returns. Both paths hand back the raw body
        // as well, because a server that did not stream has to be re-read from
        // it - and the raw text is the only copy there is.
        StreamState streamed;
        const std::function<void (const std::string&)> noThinking;
        const juce::String text = (stream && onDelta != nullptr)
                                      ? readStream (*replyStream, d, streamed, *onDelta,
                                                    onThinking != nullptr ? *onThinking : noThinking)
                                      : readBody (*replyStream);

        if (status >= 400)
        {
            // The body carries the useful half - the service's own sentence
            // about what was wrong - and describeFailure puts it in the right
            // place. The status this was reached with is far more useful than
            // the one the server chose to repeat in the body, so it is the
            // status of the exchange that is passed on.
            throw std::runtime_error (describeFailure (status, text.toStdString(), plan.url));
        }

        // Actually streamed. An SSE body is not JSON, so parsing it as one
        // object would fail; the decoded state is the answer.
        if (streamed.sawEvent)
        {
            // A 200 whose stream reported a failure is not a reply. Thrown here,
            // in the shape the page already prints, rather than returned as an
            // empty answer that reads like the model had nothing to say.
            if (! streamed.failure.empty())
                throw std::runtime_error (streamed.failure);

            return streamed.reply();
        }

        Json raw;
        try
        {
            raw = Json::parse (text.toStdString());
        }
        catch (const std::exception&)
        {
            throw std::runtime_error (describeNonJson (text.toStdString()));
        }

        return parseReplyFor (d, raw);
    }

    // Reads the whole reply, a bounded chunk at a time.
    //
    // Not readEntireStreamAsString(), for one reason: it loops on read() without
    // ever consulting a flag, so a cancelled request would keep going back for
    // another chunk until the stream ended. Checking between chunks is what
    // turns "the socket was torn down" into "the request is over".
    //
    // A read of 0 is treated as the end of the body, which is what JUCE means by
    // it, but the flag is tested first and separately - an unblocked read can
    // return 0 without the body being finished, and that case has to come out as
    // a stop rather than as a truncated-but-valid reply.
    //
    // Throws the same plain "stopped" the page already knows how to show, so no
    // extra plumbing is needed above this point.
    juce::String readBody (juce::InputStream& stream) const
    {
        juce::MemoryOutputStream out;
        char buffer[4096];

        for (;;)
        {
            if (wasAborted())
                throw std::runtime_error ("stopped");

            const int n = stream.read (buffer, (int) sizeof (buffer));

            if (n <= 0)
                break;

            out.write (buffer, (size_t) n);
        }

        // A stop that landed on the last chunk would otherwise return a partial
        // body as though it were the whole reply.
        if (wasAborted())
            throw std::runtime_error ("stopped");

        return out.toString();
    }

    // Reads a streamed reply, decoding a line at a time and handing each text
    // fragment to `onDelta` as it arrives. Returns everything that came off the
    // socket.
    //
    // The raw text is returned as well as decoded because of the fallback above:
    // a server that did not stream has to be re-read as a plain reply, and what
    // was collected here is the only copy of its body. `sawEvent` is what tells
    // the caller which of the two it got.
    //
    // The abort handling matches readBody's exactly, and for the same reasons:
    // cancel() unblocks the read but cannot promise it returned anything usable,
    // so the flag is checked around every read rather than trusted to the
    // socket. A reply that is cut mid-stream must come out as a stop, never as a
    // shorter answer.
    juce::String readStream (juce::InputStream& in, Dialect d, StreamState& state,
                             const std::function<void (const std::string&)>& onDelta,
                             const std::function<void (const std::string&)>& onThinking) const
    {
        juce::MemoryOutputStream raw;
        std::string pending;      // the tail of a line that has not ended yet
        char buffer[4096];

        for (;;)
        {
            if (wasAborted())
                throw std::runtime_error ("stopped");

            const int n = in.read (buffer, (int) sizeof (buffer));

            if (n <= 0)
                break;

            raw.write (buffer, (size_t) n);
            pending.append (buffer, (size_t) n);

            // A network read has nothing to do with line boundaries: one read
            // can carry three events or half of one, so the split is kept here
            // and the leftover is carried into the next read.
            for (;;)
            {
                const size_t nl = pending.find ('\n');
                if (nl == std::string::npos)
                    break;

                const std::string line = pending.substr (0, nl);
                pending.erase (0, nl + 1);

                std::string thought;
                const std::string got = feedStream (d, state, line, &thought);
                if (! got.empty())
                    onDelta (got);
                if (! thought.empty() && onThinking != nullptr)
                    onThinking (thought);
            }

            // [DONE] / message_stop means the answer is finished even though the
            // socket may stay open for a while yet. Waiting for the close would
            // add a round trip to every reply for nothing.
            if (state.done)
                break;
        }

        if (! pending.empty())
        {
            std::string thought;
            const std::string got = feedStream (d, state, pending, &thought);
            if (! got.empty())
                onDelta (got);
            if (! thought.empty() && onThinking != nullptr)
                onThinking (thought);
        }

        // Same reason as readBody's trailing check: a stop that landed on the
        // last fragment must not come out as a finished answer.
        if (wasAborted())
            throw std::runtime_error ("stopped");

        return raw.toString();
    }

    bool wasAborted() const
    {
        const juce::ScopedLock sl (streamLock_);
        return aborted_;
    }

    // mutable, because send() is const and these exist only to serve an abort
    // arriving from another thread mid-request.
    mutable juce::CriticalSection streamLock_;
    mutable juce::WebInputStream* live_ = nullptr;   // not owned: cancelled, never freed here
    mutable bool aborted_ = false;
};

}  // namespace osai
