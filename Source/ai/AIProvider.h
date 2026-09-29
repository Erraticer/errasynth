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
    // complete(), so a finished request never leaves a dangling pointer behind
    // for a later abort to dereference.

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
                                       apiKey.trim().toStdString(), canonical);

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
            throw std::runtime_error ("could not reach " + base);

        auto* stream = dynamic_cast<juce::WebInputStream*> (replyStream.get());

        // Published so abort() has something to cancel while the read is
        // blocked, and withdrawn on every exit path - including a throw out of
        // readBody() below. The flag is cleared on the way in, so one abort does
        // not poison the next request.
        {
            const juce::ScopedLock sl (streamLock_);
            live_ = stream;
            aborted_ = false;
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

        const juce::String text = readBody (*replyStream);
        if (status >= 400)
        {
            // The body carries the useful half - the server's own message about
            // what was wrong with the request (a bad model name, a bad key).
            juce::String hint = text.length() > 300 ? text.substring (0, 300) : text;
            throw std::runtime_error ("HTTP " + std::to_string (status) + ": " + hint.toStdString());
        }

        Json raw;
        try
        {
            raw = Json::parse (text.toStdString());
        }
        catch (const std::exception&)
        {
            juce::String hint = text.length() > 200 ? text.substring (0, 200) : text;
            throw std::runtime_error ("the reply was not JSON: " + hint.toStdString());
        }

        return parseReplyFor (d, raw);
    }

private:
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

    bool wasAborted() const
    {
        const juce::ScopedLock sl (streamLock_);
        return aborted_;
    }

    // mutable, because complete() is const and these exist only to serve an
    // abort arriving from another thread mid-request.
    mutable juce::CriticalSection streamLock_;
    mutable juce::WebInputStream* live_ = nullptr;   // not owned: cancelled, never freed here
    mutable bool aborted_ = false;
};

}  // namespace osai
