#pragma once

// ============================================================================
//  UpdateCheck - "is there a newer build?" asked without a server of our own.
//
//  Why our own file first and GitHub's API second
//  ---------------------------------------------
//  Two addresses can answer, and the one that answers first is ours:
//
//    * `https://errasynth.pages.dev/version.json` - a four-field JSON written by
//      `site/build.py` and uploaded with the page. It is public by construction
//      (it is a static file on a site anyone can read), it has no rate limit, no
//      token and no CDN cache to wait out, and its `version` is the version of
//      the package the page describes - the same number, from the same build, so
//      the two cannot drift apart without a diff showing it.
//
//    * `releases/latest` on the GitHub API - authoritative for tags, cache-free,
//      so a release published a minute ago is already visible. It is asked
//      *second* because it answers 404 to anonymous callers while the mirror
//      repository is private, which is every caller today. It stays because the
//      day the mirror opens it becomes the faster answer: a tag appears at once,
//      while version.json only changes when the site is uploaded again.
//
//  One parser reads both: a payload with a `version` (or GitHub's `tag_name`)
//  and a `url`/`html_url` is a payload, wherever it came from.
//
//  The one trap worth naming: Cloudflare Pages answers ANY unknown path with
//  index.html and a 200. A missing version.json therefore does not 404 - it
//  returns a page of HTML with a 200 on it - so success is decided by whether
//  JSON with a version came back, never by the status code.
//
//  What this deliberately does NOT do
//  ----------------------------------
//  It does not download, install or restart anything. A plugin that replaces its
//  own DLL while a host has it loaded is a file lock and a crash, not an update
//  path. This answers "there is a newer one, here is the page" and stops.
//
//  It also says nothing when it cannot: a failed check is a state with no
//  version and no url, and the two surfaces that show it - the startup card and
//  the SETTINGS strip - decide how loudly to say so. The card says it quietly,
//  because a first launch is the worst possible moment to show a network error.
//
//  ERRA_SYNTH_UPDATE_URL
//  ---------------------
//  The address may be overridden, and an override may be a local file path. That
//  is how the check is tested without a network and without publishing anything:
//  point it at a file with the same fields and the same code path runs. When it
//  is set the API is *not* tried at all - a probe wants a deterministic answer,
//  not "the real one, eventually".
// ============================================================================

#include <juce_core/juce_core.h>

#include "erra_build_stamp.h"

#include <atomic>
#include <cstdlib>
#include <functional>
#include <memory>

namespace osui
{
namespace update
{
    struct Result
    {
        enum class State
        {
            never,      // nobody has asked yet
            checking,   // a request is in flight
            upToDate,   // answered, and this build is the newest
            newer,      // answered, and `version` is newer than this build
            failed      // no answer, or an answer that could not be read
        };

        State        state   = State::never;
        juce::String version;   // the published version, when one was read
        juce::String url;       // the page a user gets it from
        juce::String detail;    // one short line: what was found, or why not
    };

    /** The version this build reports - the one CMake writes into the stamp. */
    inline juce::String currentVersion() { return juce::String (ERRA_VERSION); }

    juce::String versionJsonUrl();
    juce::String releasesApiUrl();
    juce::String releasePageUrl();

    /** Whether `candidate` is a later version than `current`.

        Dotted integers, `v` prefix and `-suffix` tolerated on both sides. A
        non-numeric part reads as 0, so a malformed answer lands on "not newer"
        rather than on a false "update available" - the failure that costs a user
        a pointless download is the one worth designing against.
    */
    bool isNewerVersion (const juce::String& candidate, const juce::String& current);

    /** Turns a payload (either source) into a Result. `failed` if it holds no
        version at all. */
    Result parsePayload (const juce::String& payload, const juce::String& current);

    /** The whole check, synchronously. Blocks on the network - background only. */
    Result fetch (const juce::String& current);

    // ------------------------------------------------------------------------
    //  Checker - one request at a time, answered on the message thread.
    //
    //  A plugin's editor is the caller, and an editor can be destroyed while a
    //  4-second connection attempt is still running (the host closes the window,
    //  the user closes the plugin). So the job holds a weak reference to the
    //  result slot and the callback is only called if that slot is still alive
    //  and still the current request - the component is never touched from the
    //  worker thread, and a stale answer is dropped rather than delivered.
    // ------------------------------------------------------------------------
    class Checker
    {
    public:
        using Callback = std::function<void (const Result&)>;

        Checker() = default;
        ~Checker();

        Checker (const Checker&) = delete;
        Checker& operator= (const Checker&) = delete;

        /** Starts a check. A check already running is abandoned, not joined. */
        void start (Callback done);

        bool busy() const { return state_ != nullptr && state_->result.state == Result::State::checking; }

        const Result& result() const;

    private:
        struct State
        {
            std::atomic<bool> cancelled { false };
            Result result;
        };

        std::shared_ptr<State> state_;
    };
}
}
