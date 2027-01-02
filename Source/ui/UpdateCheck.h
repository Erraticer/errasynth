#pragma once

// ============================================================================
//  UpdateCheck - "is there a newer build?" asked without a server of our own.
//
//  Windows reads the stable site feed with GitHub Latest as a fallback.
//  macOS and Linux read architecture-specific site feeds with the matching
//  file from the public repository as a fallback. The user always lands on
//  the product and platform that asked, even when a feed links elsewhere.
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
            upToDate,   // answered, no newer release was found
            newer,      // answered, and `version` is newer than this build
            failed,     // no answer, or an answer that could not be read
            localAhead  // installed build is ahead of its published channel
        };

        State        state   = State::never;
        juce::String version;   // the published version, when one was read
        juce::String url;       // the page a user gets it from
        juce::String detail;    // one short line: what was found, or why not
    };

    /** The version this build reports - the one CMake writes into the stamp. */
    inline juce::String currentVersion() { return juce::String (ERRA_VERSION); }

    enum class Channel { windows, macArm, macIntel, linuxX64, unsupported };
    Channel currentChannel();
    juce::String versionJsonUrl (Channel = currentChannel());
    juce::String releasesApiUrl (Channel = currentChannel());
    juce::String releasePageUrl (Channel = currentChannel(), bool chinese = false);

    /** Local, on-demand information for Settings only. A plug-in must identify
        its own module, never the host executable. Keep paths out of Result. */
    juce::String loadedBinaryPath();
    juce::String upgradeAdvice (Channel, bool chinese);

    /** Whether `candidate` is a later version than `current`.

        Compare releases within a channel by numeric version (optional v, three or four
        numeric components). Local build suffixes do not affect ordering.
    */
    bool isNewerVersion (const juce::String& candidate, const juce::String& current);

    /** An unusable payload, including a non-stable Windows offer, returns
        `failed` so the next configured source can be tried. */
    Result parsePayload (const juce::String& payload, const juce::String& current,
                         Channel = currentChannel());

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
