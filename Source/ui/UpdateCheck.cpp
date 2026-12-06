#include "UpdateCheck.h"

#include <juce_events/juce_events.h>

namespace osui
{
namespace update
{
namespace
{
    //  Four seconds: long enough for a slow-but-working connection, short enough
    //  that the startup card's status line is not still "CHECKING" while the user
    //  is already playing. The jumper is that this runs on a worker thread - the
    //  message thread is never asked to wait for it at all.
    constexpr int kTimeoutMs = 4000;

    /** Reads an address that is either an http(s) URL or a local file.

        The local-file branch is not a fallback: it is the probe path (see the
        banner in UpdateCheck.h), and it runs the same parse and the same
        comparison as the network one so a green test there means something.
    */
    juce::String readAddress (const juce::String& address, juce::String& why)
    {
        if (! address.startsWithIgnoreCase ("http://")
            && ! address.startsWithIgnoreCase ("https://"))
        {
            const juce::File f (address);
            if (! f.existsAsFile())
            {
                why = "the file named by ERRA_SYNTH_UPDATE_URL is not there";
                return {};
            }
            return f.loadFileAsString();
        }

        int status = 0;
        auto stream = juce::URL (address).createInputStream (
            juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                .withConnectionTimeoutMs (kTimeoutMs)
                .withNumRedirectsToFollow (3)
                //  GitHub answers 403 to a request with no User-Agent, and a
                //  version in it is what makes our traffic identifiable in a log
                //  rather than an anonymous GET.
                .withExtraHeaders ("User-Agent: ErraSynth/" + currentVersion()
                                   + "\r\nAccept: application/json")
                .withStatusCode (&status));

        if (stream == nullptr)
        {
            why = "github.com did not answer";
            return {};
        }

        const auto text = stream->readEntireStreamAsString();

        if (status != 0 && (status < 200 || status > 299))
        {
            why = "the server answered " + juce::String (status);
            return {};
        }

        if (text.isEmpty())
        {
            why = "an empty answer";
            return {};
        }

        return text;
    }

    juce::Array<int> versionNumbers (juce::String v)
    {
        v = v.trim();
        if (v.startsWithIgnoreCase ("v"))
            v = v.substring (1);

        //  A semver suffix is not part of the ordering this needs: 0.5.0-rc1 is
        //  still "newer than 0.4.0", and the user's decision is the same either
        //  way.
        v = v.upToFirstOccurrenceOf ("-", false, false);
        v = v.upToFirstOccurrenceOf ("+", false, false);

        juce::Array<int> out;
        for (const auto& part : juce::StringArray::fromTokens (v, ".", ""))
            out.add (part.trim().getIntValue());
        return out;
    }
}

juce::String latestJsonUrl()
{
    if (auto* override = std::getenv ("ERRA_SYNTH_UPDATE_URL");
        override != nullptr && *override != 0)
        return juce::String::fromUTF8 (override);

    return juce::String ("https://raw.githubusercontent.com/Erraticer/errasynth/main/latest.json");
}

juce::String releasesApiUrl()
{
    return juce::String ("https://api.github.com/repos/Erraticer/errasynth/releases/latest");
}

juce::String releasePageUrl()
{
    return juce::String ("https://github.com/Erraticer/errasynth/releases/latest");
}

bool isNewerVersion (const juce::String& candidate, const juce::String& current)
{
    const auto a = versionNumbers (candidate);
    const auto b = versionNumbers (current);

    if (a.isEmpty())
        return false;

    for (int i = 0; i < juce::jmax (a.size(), b.size()); ++i)
    {
        const int x = i < a.size() ? a[i] : 0;
        const int y = i < b.size() ? b[i] : 0;
        if (x != y)
            return x > y;
    }

    return false;   // equal, including "0.5.0" against "0.5.0.0"
}

Result parsePayload (const juce::String& payload, const juce::String& current)
{
    Result r;

    const auto parsed = juce::JSON::parse (payload);
    const auto* obj = parsed.getDynamicObject();
    if (obj == nullptr)
    {
        r.state = Result::State::failed;
        r.detail = "the answer was not JSON";
        return r;
    }

    //  `version` is our own file's field; `tag_name` is GitHub's. One parser for
    //  both sources is the point - see the banner in the header.
    auto version = obj->getProperty ("version").toString().trim();
    if (version.isEmpty())
        version = obj->getProperty ("tag_name").toString().trim();

    if (version.isEmpty())
    {
        r.state = Result::State::failed;
        r.detail = "no version in it";
        return r;
    }

    //  `html_url` first: in an API answer `url` is the *api.github.com* address,
    //  which opens JSON in a browser rather than the page a user can read.
    auto page = obj->getProperty ("html_url").toString().trim();
    if (page.isEmpty())
        page = obj->getProperty ("url").toString().trim();
    if (page.isEmpty())
        page = releasePageUrl();

    r.version = version;
    r.url = page;

    if (isNewerVersion (version, current))
    {
        r.state = Result::State::newer;
        r.detail = "v" + version + " is available";
    }
    else
    {
        r.state = Result::State::upToDate;
        r.detail = "v" + current + " is the latest";
    }

    return r;
}

Result fetch (const juce::String& current)
{
    juce::String why;

    const auto primary = readAddress (latestJsonUrl(), why);
    if (primary.isNotEmpty())
    {
        auto r = parsePayload (primary, current);
        if (r.state != Result::State::failed)
            return r;

        why = r.detail;   // "no version in it" - the file is there but wrong
    }

    //  The API is only tried when the address was not overridden: an override is
    //  a probe, and a probe that silently consults the real site is not a probe.
    if (std::getenv ("ERRA_SYNTH_UPDATE_URL") == nullptr)
    {
        juce::String whyFallback;
        const auto api = readAddress (releasesApiUrl(), whyFallback);

        if (api.isNotEmpty())
        {
            auto r = parsePayload (api, current);
            if (r.state != Result::State::failed)
                return r;
            if (whyFallback.isEmpty())
                whyFallback = r.detail;
        }

        if (why.isEmpty())
            why = whyFallback;
    }

    Result r;
    r.state = Result::State::failed;
    r.detail = why.isNotEmpty() ? why : juce::String ("no answer");
    return r;
}

// ---------------------------------------------------------------------------

Checker::~Checker()
{
    if (state_ != nullptr)
        state_->cancelled.store (true);
}

const Result& Checker::result() const
{
    static const Result never;
    return state_ != nullptr ? state_->result : never;
}

void Checker::start (Callback done)
{
    //  A second start abandons the first: its callback finds this flag set and
    //  returns without touching anything, so the newest request is the only one
    //  whose answer is delivered.
    if (state_ != nullptr)
        state_->cancelled.store (true);

    auto state = std::make_shared<State>();
    state->result.state = Result::State::checking;
    state_ = state;

    const juce::String current = currentVersion();
    std::weak_ptr<State> weak = state;

    juce::Thread::launch ([weak, done, current]
    {
        const auto answer = fetch (current);

        juce::MessageManager::callAsync ([weak, done, answer]
        {
            auto s = weak.lock();
            if (s == nullptr || s->cancelled.load())
                return;

            s->result = answer;
            if (done != nullptr)
                done (s->result);
        });
    });
}
}
}
