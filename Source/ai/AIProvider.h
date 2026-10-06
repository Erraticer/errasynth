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

    explicit AIProvider (juce::String url = {}) : baseUrl (std::move (url)) {}

    Dialect dialect() const { return dialectForUrl (baseUrl.trim().toStdString()); }
    const char* name() const { return dialectName (dialect()); }

    bool isConfigured() const { return baseUrl.trim().isNotEmpty(); }

    // ---- stopping a request already in flight -------------------------------
    //
    // The worker thread parks inside read() waiting on a socket, and nothing the
    // page can write to a flag reaches a thread already inside a blocking call.
    // The handle that can reach it is the response stream itself, so it is kept
    // here for exactly as long as the request lives and cancel() is called on it.
    //
    // cancel() is deliberately on WebInputStream rather than InputStream: it is
    // the only class in JUCE that tears down a live socket, and every stream
    // juce::URL hands back is one of these.
    //
    // Two properties were measured against the stub rather than assumed, because
    // both are load-bearing and neither is obvious:
    //
    //   * the block really is in read(), not in connect(). createInputStream()
    //     returns in tens of milliseconds; the wait is on the body. (An earlier
    //     stub sent its headers last, which made connect() look like the
    //     culprit. It was the stub that was wrong.)
    //   * cancel() really does unblock it, in about a hundred milliseconds,
    //     rather than merely setting a flag for a later read to notice.
    //
    // The one thing cancel() cannot promise is that the read returns usable
    // data: unblocking is not the same as completing. So the loop below checks
    // the flag between chunks as well, and a cancelled request reports itself
    // as stopped rather than as a truncated reply.
    //
    // Safe to call from any thread. The stream is withdrawn by a scope guard in
    // send(), so a finished request never leaves a dangling pointer behind for a
    // later abort to dereference.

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
                            const std::function<void (const std::string&)>& onDelta) const
    {
        return send (canonical, true, &onDelta);
    }

private:
    // The one implementation both wrappers share. `onDelta` is null when the
    // reply is to be read whole.
    Json send (const Json& canonical, bool stream,
               const std::function<void (const std::string&)>* onDelta) const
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

        const Dialect d = dialectForUrl (base);
        const HttpPlan plan = planFor (base, model.trim().toStdString(),
                                       apiKey.trim().toStdString(), canonical, stream);

        if (! plan.error.empty())
            throw std::runtime_error (plan.error);

        juce::String headers;
        for (const auto& h : plan.headers)
            headers += juce::String (h.first) + ": " + juce::String (h.second) + "\r\n";

        int status = 0;
        juce::URL url = juce::URL (juce::String (plan.url))
                            .withPOSTData (juce::String (plan.body));

        // The concrete type, not the base: WebInputStream::cancel() is the
        // only way to unblock the read below, and it does not exist on
        // InputStream. Taking ownership of the base pointer and deleting it
        // through the base is safe - InputStream's destructor is virtual - so
        // the null check that used to be on the same statement still holds, and
        // a throw still frees the stream on the way out.
        std::unique_ptr<juce::InputStream> replyStream (
            url.createInputStream (juce::URL::InputStreamOptions (
                                       juce::URL::ParameterHandling::inPostData)
                                       .withExtraHeaders (headers)
                                       .withConnectionTimeoutMs (10000)
                                       .withStatusCode (&status)));

        if (replyStream == nullptr)
            throw std::runtime_error (describeUnreachable (plan.url));

        auto* webStream = dynamic_cast<juce::WebInputStream*> (replyStream.get());

        // Published so abort() has something to cancel while the read is
        // blocked, and withdrawn on every exit path - including a throw out of
        // readBody() or readStream() below.
        //
        // Note what is deliberately NOT done here: the flag is not cleared. It
        // used to be, and that silently ate an abort that arrived while the
        // connect was still in progress. createInputStream does not return until
        // the response headers arrive, so a service that accepts the connection
        // and then says nothing parks the worker inside that call for the whole
        // socket timeout - and abort() can do nothing about it, because live_ is
        // still null and there is no stream to cancel. Clearing the flag on the
        // way out of that window threw away the request to stop, and the read
        // then ran to its own timeout. The flag is cleared at the top of send()
        // instead, which is where "this request has not been aborted yet" really
        // starts being true.
        {
            const juce::ScopedLock sl (streamLock_);
            live_ = webStream;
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

        // An abort that arrived during the connect is honoured here rather than
        // after one more read. The stream exists now, but there is no reason to
        // use it.
        if (wasAborted())
            throw std::runtime_error ("stopped");

        // A streamed reply is decoded as it is read, so `streamed` already holds
        // the answer by the time this returns. Both paths hand back the raw body
        // as well, because a server that did not stream has to be re-read from
        // it - and the raw text is the only copy there is.
        StreamState streamed;
        const juce::String text = (stream && onDelta != nullptr)
                                      ? readStream (*replyStream, d, streamed, *onDelta)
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
            return streamed.reply();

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
                             const std::function<void (const std::string&)>& onDelta) const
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

                const std::string got = feedStream (d, state, line);
                if (! got.empty())
                    onDelta (got);
            }

            // [DONE] / message_stop means the answer is finished even though the
            // socket may stay open for a while yet. Waiting for the close would
            // add a round trip to every reply for nothing.
            if (state.done)
                break;
        }

        if (! pending.empty())
        {
            const std::string got = feedStream (d, state, pending);
            if (! got.empty())
                onDelta (got);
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
