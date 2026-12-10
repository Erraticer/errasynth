#include "UpdateCheck.h"

#include <juce_events/juce_events.h>

namespace osui
{
namespace update
{
namespace
{
    //  Six seconds. Measured against the two addresses this actually asks: the
    //  API answered in 0.7-1.6s over four tries, the jsDelivr copy of
    //  latest.json in 2.0-3.8s, neither timing out once - while the same probes
    //  against raw.githubusercontent.com and erraticer.github.io stalled past
    //  12s on two of seven. Six is ~1.6x the slowest good answer, and still
    //  short enough that the startup card is not showing "CHECKING" while the
    //  user is already playing. All of it runs on a worker thread; the message
    //  thread is never asked to wait.
    constexpr int kTimeoutMs = 6000;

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
            why = "the server did not answer";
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

    //  jsDelivr, not raw.githubusercontent.com: raw stalled past 12s on two of
    //  seven probes from here, jsDelivr answered in 2.0-3.8s every time. It also
    //  has no rate limit, which is why a copy of the file is still worth keeping
    //  even though the API is asked first.
    return juce::String ("https://cdn.jsdelivr.net/gh/Erraticer/errasynth-public@main/latest.json");
}

juce::String releasesApiUrl()
{
    //  The public mirror, not the private development tree: the private one
    //  answers 404 to anyone who is not signed in, which is everyone.
    return juce::String ("https://api.github.com/repos/Erraticer/errasynth-public/releases/latest");
}

juce::String releasePageUrl()
{
    return juce::String ("https://github.com/Erraticer/errasynth-public/releases/latest");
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

    //  A tag is written `v0.4.1`; the `version` field of latest.json is written
    //  `0.4.1`. One shape for the button, whichever source answered - without
    //  this the same build says "GET v0.4.1" when the API replies and
    //  "GET 0.4.1" when the file does.
    if (version.startsWithIgnoreCase ("v"))
        version = version.substring (1);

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

    //  The API is asked first because it carries no cache: a release published a
    //  minute ago is already visible there, while a CDN copy of latest.json comes
    //  from a branch cache that runs to hours. Reporting "up to date" for half a
    //  day after a release is a worse failure than the one the file protects
    //  against, so the file became the fallback and the API the primary.
    //
    //  An override is a probe, and a probe must be the only thing consulted - so
    //  it skips the API entirely and *is* the file.
    const bool overridden = std::getenv ("ERRA_SYNTH_UPDATE_URL") != nullptr;

    if (! overridden)
    {
        const auto api = readAddress (releasesApiUrl(), why);

        if (api.isNotEmpty())
        {
            auto r = parsePayload (api, current);
            if (r.state != Result::State::failed)
                return r;

            why = r.detail;   // "no version in it" - the answer is there but wrong
        }
    }

    //  The file: the fallback when the API is rate limited, unreachable, or has no
    //  release yet - and the whole answer when overridden.
    juce::String whyFile;
    const auto file = readAddress (latestJsonUrl(), whyFile);

    if (file.isNotEmpty())
    {
        auto r = parsePayload (file, current);
        if (r.state != Result::State::failed)
            return r;

        if (why.isEmpty())
            why = r.detail;
    }

    if (why.isEmpty())
        why = whyFile;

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
