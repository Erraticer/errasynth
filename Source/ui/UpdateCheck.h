#pragma once

// ============================================================================
//  UpdateCheck - "is there a newer build?" asked without a server of our own.
//
//  Why the API first and a static file second
//  ------------------------------------------
//  The plugin is distributed from GitHub Releases, so the release list already
//  *is* the answer, and there are two ways to read it:
//
//    * `releases/latest` on the API - authoritative, no cache, and rate limited
//      to 60 requests an hour per IP for anonymous callers. One request per
//      launch per machine is nowhere near that limit; a shared NAT (a school, a
//      studio, a VPN) that does get a 403 simply falls through to the file
//      below instead of telling the user the synth is broken.
//    * a small JSON file committed to the repository - one `version`, one `url`,
//      one `notes` line, served by jsDelivr with no limit, no token and no JSON
//      shape that can change under us. Its one weakness is a branch cache
//      measured in hours, and that is exactly what disqualifies it from being
//      asked first: for half a day after a release it would still say "up to
//      date", which is a silent wrong answer rather than a visible failure.
//
//  So the API is asked first and the file is the fallback for the day the API is
//  rate limited, unreachable, or has no release yet. Both are parsed by the same
//  code: a payload with `version` (or GitHub's `tag_name`) and
//  `html_url`/`url` is a payload, wherever it came from.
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
//  point it at a file with the same three fields and the same code path runs.
//  When it is set the API is *not* tried at all - a probe wants a deterministic
//  answer, not "the real one, eventually".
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

    juce::String latestJsonUrl();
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
