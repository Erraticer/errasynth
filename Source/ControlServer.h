#pragma once
#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include "json/json.h"          // the nlohmann json already vendored with vital
#include <atomic>
#include <array>
#include <memory>
#include <map>
#include <functional>
#include <string>
#include <utility>
#include <vector>

class ErraSynthAudioProcessor;
namespace osai { struct TurnAssets; struct AssetEdit; enum class AssetResult; }

// A loopback TCP server that lets an external program - or an AI agent - read and
// write every engine control by name.
//
// Wire format is one JSON object per line, in both directions. The client sends a
// request line and gets exactly one response line back, except when it has asked
// for `watch`, in which case the server may also push {"event":"changed",...}.
//
//   -> {"cmd":"set","name":"filter_1_cutoff","value":60}
//   <- {"ok":true,"name":"filter_1_cutoff","value":60,"display":"60"}
//
// Bound to 127.0.0.1 only, so nothing outside this machine can reach it, and the
// port is picked at startup (see kDefaultPort) because several instances may run
// at once - each one writes its port to a discovery file so clients can find it.
//
//  Loopback is per machine, not per account: on a shared or remote-desktop box,
//  every other logged-in user can connect to 127.0.0.1:9765 and drive this synth
//  - spend its generation credits, overwrite its presets, play notes into a
//  session that is being recorded. So each server draws a token at startup and
//  publishes it in its discovery card, which lives under the account's own
//  profile and is readable only by that account. A request without the right
//  token gets UNAUTHORIZED and nothing else; with it, the rule stops being "any
//  process on this machine" and becomes "a process running as you".
//  The in-process door (dispatchLocal) is already inside that boundary.
//
//  Threading: one thread per accepted connection, plus this object's own thread
//  for accepting, reaping and the discovery-card heartbeat. A connection's
//  socket is touched only by its own thread, so its replies cannot interleave
//  with its own watch events; the engine it drives is the one the audio thread
//  already drives, and everything that needs the editor is marshalled to the
//  message thread. The five commands that hold the engine for seconds are
//  serialised by heavyCommandLock. See Connection for the full argument.
class ControlServer : private juce::Thread
{
public:
    ControlServer (ErraSynthAudioProcessor& processor);
    ~ControlServer() override;

    // Binds the first free port from kDefaultPort upwards and writes the discovery
    // file. Returns false (and getPort() == 0) if none could be bound.
    bool start();

    int getPort() const noexcept { return port; }
    // Public lifetime identity for pasted handoffs. Never used for authentication.
    juce::String instanceId() const { return sessionId.toString(); }

    // Runs one request line through the same dispatcher the socket clients
    // use, from whatever thread called this. The AI page drives the model's
    // tool calls through here so that they take exactly the path an external
    // client's would - clamping, the audible guards and the parameter table
    // all included - without the page opening a socket to itself.
    // Only a synchronous in-process caller can collect the isolated renders.
    // No socket, shared buffer, file or additional wire field is involved.
    struct PatchReview
    {
        juce::String id, summary, details;
    };
    bool readPatchReview (PatchReview& out);
    std::uint64_t listenPatchReview (const juce::String& id, bool alternative);
    juce::String resolvePatchReview (const juce::String& id, bool apply);

    struct LocalAudition
    {
        std::vector<juce::AudioBuffer<float>> clips;
        int rate = 0;
        // In-process only. No request key selects this mode.
        bool warp = false;
        std::array<std::array<float, 192>, 4> frames {};
        nlohmann::json ticket;
    };

    juce::String dispatchLocal (const juce::String& line, LocalAudition* audition = nullptr)
    {
        Client local;
        //  In-process: whatever is calling this already runs as the user, which
        //  is exactly what the token is there to establish.
        local.authenticated = true;
        local.audition = audition;
        return dispatch (line, local);
    }

    // In-process only. Asset snapshots never cross the socket.
    juce::String editAiAsset (osai::TurnAssets&, const nlohmann::json&, LocalAudition* = nullptr);
    nlohmann::json aiSampleStamp();
    bool landAiSample (osai::TurnAssets&, const juce::File&, const juce::String&,
                       const std::function<void (bool)>& snapshot, const nlohmann::json& expected = {});
    osai::AssetResult restoreAiAsset (const osai::AssetEdit&, int& revision);

    // Release every note this server pressed and was never told to let go, and
    // say how many there were.
    //
    // `note` used to be fire and forget: a `note_on` whose `note_off` never came
    // - the model forgetting, or a turn stopped between the two - rang until the
    // user played something else. On a patch with a long release that is
    // indistinguishable from a hung synth, which is how it gets reported. The AI
    // page calls this when a turn ends and when it tears down; nothing else needs
    // to, because a turn is the whole life of an audition.
    //
    // Lives here rather than in the page because the notes outlive the page: they
    // are held by the engine's keyboard state, which belongs to the processor.
    int releaseHeldNotes();

    static constexpr int kDefaultPort = 9765;

    //  How many consecutive ports to try. It was 10, which meant the eleventh
    //  instance on a machine - several projects open at once, or a test run that
    //  forgot to close what it started - got no control port at all, and said so
    //  nowhere: the synth played fine, the port simply was not there. 25 keeps the
    //  range small enough to stay out of anything else's way and wide enough that
    //  running out is a fact worth logging rather than a routine occurrence.
    static constexpr int kPortAttempts = 25;

    //  How many connections can be served at once. Each one now has its own
    //  thread, so this is also the thread count: 8 was the ceiling of the old
    //  single-threaded loop, where a ninth client simply waited, and 16 leaves
    //  room for an MCP session, a CLI and the AI page without making any of them
    //  wait for a slot. A connection over the limit is answered with
    //  TOO_MANY_CLIENTS and closed, so the caller learns why instead of timing
    //  out against a socket nobody is reading.
    static constexpr int kMaxClients = 16;

    //  How many requests one connection may send without the right token before
    //  it is dropped. One is enough to tell a stale client from a guess: the
    //  token is 128 bits, so a client that has the card never gets this wrong,
    //  and one that does not is not going to guess correctly on the fifth try.
    //  The point of the limit is that a refused connection cannot be used as a
    //  free loop either.
    static constexpr int kAuthFailuresBeforeClose = 3;

    // <user app data>/ErraSynth/instances/<pid>.json - one per running instance
    static juce::File instanceDir();

    //  A card outlives the process that wrote it whenever that process is killed
    //  rather than closed: a crash, a host force-quit, the task manager, a
    //  machine that loses power. ~ControlServer's deleteFile() only covers the
    //  orderly case, and the numbers say that case is the rare one - of 3158
    //  cards on the development machine, 3157 carried distinct pids, i.e. every
    //  launch for months left one behind, and 2500 of them claimed port 9765.
    //
    //  So the card is also kept alive on purpose. The control thread touches its
    //  mtime every kCardHeartbeatSeconds, and each start() sweeps cards that
    //  have gone both quiet for longer than kCardStaleSeconds and whose port no
    //  longer answers. Both halves are needed: an instance running a build older
    //  than this heartbeat never writes again while being perfectly alive, and
    //  deleting its card takes a live plugin off the map. Asking the port rather
    //  than the pid is also why a recycled pid cannot matter here.
    static constexpr int kCardHeartbeatSeconds = 10;
    static constexpr int kCardStaleSeconds = 90;

    // How many cards one launch may delete. The sweep shares a thread with the
    // command service, and a machine that has been accumulating since the first
    // release can hold thousands: at the ~26 ms per file this folder costs on
    // Windows, all of them at once would hold the port for over a minute, past
    // the 20 s a client waits for its reply. 100 keeps the worst case around
    // 2.5 s - invisible, because the client's socket is already queued in the
    // listen backlog by then - and successive launches carry on where the last
    // one stopped. The Python side prunes the same folder in parallel and far
    // faster; this is the net for when nothing Python is running.
    static constexpr int kCardSweepMax = 100;

    // Ceiling on cards *examined* per launch, each of which costs a read and a
    // loopback connect. Without it a folder of thousands would still be walked
    // in full every launch even when none of it was deletable.
    static constexpr int kCardExamMax = 500;

    // Delete the cards of instances that stopped heartbeating. Runs on the
    // control thread, never on the caller's: a folder that has accumulated
    // thousands of them deletes at ~26 ms per file on Windows (roaming profile
    // plus the antivirus filter driver), which is not something to hold a
    // plugin's construction for. Returns how many were removed.
    //
    // A member rather than a static because the sweep has to know which port it
    // is listening on: a card claiming that port can only be a leftover.
    int pruneStaleCards();

    // Env var override for the base port, so a second copy of the synth can be
    // told to stay out of the way.
    static int basePortFromEnvironment();

private:
    //  One connection's state. Owned and touched by exactly one thread - the
    //  Connection that serves it - which is what makes the fields plain members
    //  rather than atomics. The control thread reads none of them except through
    //  Connection::hasFinished(), and that is atomic. See Connection below.
    struct Client
    {
        LocalAudition* audition = nullptr;
        std::unique_ptr<juce::StreamingSocket> socket;
        juce::String pending;

        //  Closed rather than reset, so the socket object outlives the thread
        //  that served it: the destructor closes every socket before joining, and
        //  resets the pointers only after the joins. A reset from inside the
        //  serving thread would be a write to the same unique_ptr the destructor
        //  is about to touch.
        bool closed = false;
        bool isOpen() const noexcept { return socket != nullptr && ! closed; }

        bool watching = false;
        double watchHz = 30.0;
        double lastPush = 0.0;
        juce::String watchPrefix;

        //  This connection's baseline for `watch`. It used to be one baseline per
        //  server, which was fine while one thread served everybody; with a
        //  thread per connection it would be two threads writing the same vector.
        std::vector<std::string> watchNames;
        std::vector<float> watchValues;
        juce::String watchPresetName;

        //  False until this connection has sent the token once. The connection
        //  is the credential after that: repeat requests are not re-checked,
        //  which is what keeps `watch` and a long generate from having to carry
        //  the token again.
        bool authenticated = false;
        int authFailures = 0;
        //  Set when the failure count reached its ceiling. The socket is closed
        //  by serviceClient *after* the refusal goes out, so the caller reads
        //  "unauthorized" rather than a bare disconnect.
        bool closeAfterReply = false;

        // ---- the live audio stream (`listen`) ----
        //  All of it belongs to this connection and is touched only by its own
        //  thread, like the watch baseline above.
        bool listening = false;
        double listenHz = 20.0;            // pushes per second, 1..60
        double lastAudioPush = 0.0;
        double listenUntil = 0.0;          // HiRes seconds; when to send audio_end
        int listenChannels = 2;            // 1 = mono mix, 2 = stereo
        std::string listenFormat = "s16le"; // "s16le" or "f32le"
        uint64_t audioGeneration = 0;
        int64_t audioCursor = 0;           // frames already read from the tap
        uint64_t audioSeq = 0;
        int64_t audioExpected = 0, audioSent = 0, audioDropped = 0;
    };

    void run() override;

    //  One thread per accepted connection.
    //
    //  The server used to be one thread serving all of them in a 50 Hz loop. A
    //  command that takes time - `analyze` renders, `generate` waits on a remote
    //  service for up to 320 s, `transcribe` runs a model - therefore held the
    //  loop, and every other client's `get` stood behind it. That is not a
    //  hypothetical: the AI page already dispatches on its own worker thread
    //  (dispatchLocal keeps the caller's thread), so the dispatcher has always
    //  had to be safe to call from more than one thread at once. What was
    //  missing was letting the sockets in on the same arrangement.
    //
    //  What is shared, and how:
    //   - the engine controls: read and written by the audio thread already, so
    //     they are atomic and were never the control thread's to own;
    //   - the editor: every touch of it is marshalled to the message thread
    //     through onMessageThread, which serialises there regardless of how many
    //     callers queue up;
    //   - heldNotes: its own lock, added when the AI page started dispatching
    //     from a worker thread;
    //   - the heavy commands: one lock in dispatch(), because two renders at once
    //     both suspend audio and two `generate`s both load a preset at the end.
    //
    //  What is not shared: the socket. Read, written and closed only here, so a
    //  reply can never interleave with a watch event on the same connection.
    class Connection : public juce::Thread
    {
    public:
        Connection (ControlServer& ownerToUse,
                    std::unique_ptr<juce::StreamingSocket> accepted);
        ~Connection() override;

        void run() override;

        //  True once run() has returned. The control thread reaps on this rather
        //  than on the socket, so a connection that is finishing a long command
        //  is not pulled out from under itself.
        bool hasFinished() const noexcept { return finished.load(); }

        //  Close the handle without resetting it. Called by the destructor before
        //  the join: a thread parked in a blocking read cannot see a flag, and the
        //  socket is the only thing that reaches it.
        void closeSocket();

    private:
        ControlServer& owner;
        Client client;
        std::atomic<bool> finished { false };
    };

    void acceptNewClients();
    void reapFinishedConnections();

    //  Serve one buffered round of this connection: read what has arrived, run
    //  each complete line, write each reply. Called only from its own thread.
    void serviceClient (Client& client);
    void pushChanges (Client& client, double now);

    //  The `listen` stream: pushAudio is called from Connection::run() on the
    //  connection's own thread, like pushChanges; handleListen is the command
    //  that turns the stream on and off (ControlServer_Audio.cpp).
    void pushAudio (Client& client, double now);

    // Write (or rewrite) this instance's discovery card. Called by start() and
    // again by the heartbeat when the sweep of another instance has removed it.
    void writeDiscoveryCard();

    // Keep the card's mtime inside the staleness window; a no-op until
    // kCardHeartbeatSeconds have passed since the last touch.
    void heartbeatCard (double now);

    juce::String dispatch (const juce::String& line, Client& client);

    //  The family chain, in the order dispatch() asks. Split out so the heavy
    //  commands can be wrapped in the one lock that makes them take turns with
    //  each other - and only with each other.
    juce::String runFamilies (const nlohmann::json& request,
                              const nlohmann::json& envelope,
                              Client& client);

    // The gate every socket request goes through before its command is looked
    // at. Empty means "carry on"; a refusal is what gets sent instead.
    juce::String authenticate (const nlohmann::json& request, Client& client);

    juce::String ok (nlohmann::json body) const;
    juce::String fail (const juce::String& message) const;

    // A failure that carries a machine-readable code. Only two things use it so
    // far - a refused token and a refused path - and both are cases an agent
    // must not retry blindly: UNAUTHORIZED means re-read the card, PATH_REFUSED
    // means choose a different file.
    juce::String fail (const juce::String& message, const juce::String& code) const;

    // Wraps a command's own body: merges the request id in, then applies the
    // ok/fail convention. See the definition for why a body that says ok:false
    // has to go out as a failure with its fields intact.
    juce::String reply (nlohmann::json b, const nlohmann::json& envelope) const;

    // The command families. Each returns an empty string when the request is
    // not one of its own, so the order dispatch() calls them in decides who
    // sees what - and two of those positions are load-bearing. See
    // ControlServer.cpp.
    juce::String handleIntrospect (const nlohmann::json& request, const nlohmann::json& envelope);
    juce::String handleRead (const nlohmann::json& request, const nlohmann::json& envelope);
    using DirectWrites = std::map<std::string, std::pair<float, float>>;
    juce::String handleWrite (const nlohmann::json& request, const nlohmann::json& envelope,
                              DirectWrites* direct = nullptr);
    juce::String handleMod (const nlohmann::json& request, const nlohmann::json& envelope);
    juce::String handlePreset (const nlohmann::json& request, const nlohmann::json& envelope);
    juce::String handleAnalyze (const nlohmann::json& request, const nlohmann::json& envelope, LocalAudition*);
    //  A file rather than a render: what a recording measures before there is a
    //  patch to analyse. Shares the descriptor definitions with handleAnalyze
    //  (see SampleAnalyzer.h) so the two cannot disagree.
    juce::String handleSample (const nlohmann::json& request, const nlohmann::json& envelope);
    juce::String handleModules (const nlohmann::json& request);
    juce::String handleLibrary (const nlohmann::json& request, const nlohmann::json& envelope, LocalAudition* = nullptr);
    juce::String handleGenerate (const nlohmann::json& request, const nlohmann::json& envelope);
    //  The editor, not the instrument: bring a tab to the front and render it,
    //  and time a wave shape rebuild. The page half needs a window and fails
    //  when there is none - see ControlServer_Page.cpp.
    juce::String handlePage (const nlohmann::json& request, const nlohmann::json& envelope);
    juce::String handleNote (const nlohmann::json& request, Client& client, const nlohmann::json& envelope);

    //  The live audio stream: `listen` starts/stops a push of the output's PCM
    //  frames over this connection. Its own family because it is the only
    //  command whose reply is followed by audio rather than a changed value.
    juce::String handleListen (const nlohmann::json& request, Client& client, const nlohmann::json& envelope);

    // The piano roll's note pattern: get / set / clear / load / export (a .mid).
    // No client state, so unlike handleNote it takes no Client - but every one
    // of its writes is marshalled to the message thread, because the pattern is
    // the editor's document. See ControlServer_Pattern.cpp.
    juce::String handlePattern (const nlohmann::json& request, const nlohmann::json& envelope);

    // Audio file -> notes on the roll. Its own family rather than a `pattern`
    // action because it is the only command that reads from disk and runs the
    // model; see ControlServer_Transcribe.cpp for the threading split.
    juce::String handleTranscribe (const nlohmann::json& request, const nlohmann::json& envelope);

    // plan / collect / open the diagnostics bundle. Same osui::diagnostics the
    // SETTINGS page's button calls, so an agent that cannot click still gets the
    // list the user would have seen.
    juce::String handleDiagnostics (const nlohmann::json& request, const nlohmann::json& envelope);

    // The skin: list / get / set / setMany / reset / save / load. The one family
    // whose writes are not engine controls - they are the editor's colour table,
    // which is why nothing here goes through writeControl and why every write is
    // marshalled to the message thread. See ControlServer_Skin.cpp.
    juce::String handleSkin (const nlohmann::json& request, const nlohmann::json& envelope);

    void send (Client& client, const juce::String& line);
    void closeClient (Client& client);

    // Close every connection's socket without destroying anything. Destructor
    // only - see ~ControlServer for why the order matters: a reset here would
    // pull the unique_ptr out from under the thread that is reading it.
    void releaseClientSockets();
    void expireOfflineEngine (bool closing);

    ErraSynthAudioProcessor& processor;
    juce::StreamingSocket listener;
    std::vector<std::unique_ptr<Connection>> connections;
    int port = 0;
    juce::File discoveryFile;

    //  The secret a socket client has to send once. Drawn per process rather
    //  than stored, so it dies with the instance: a token that leaked into a log
    //  or a screenshot is worthless the next time the synth starts, and there is
    //  no file for anyone to keep a copy of.
    juce::String token;

    // Seconds (millisecond counter, not wall clock) of the last card touch;
    // wall clock would jump with a DST or NTP correction and misjudge the age.
    double lastCardTouch = 0.0;

    //  One heavy command at a time, and no assumptions about how long it holds
    //  this. The three that need it are not slow for the same reason - one
    //  renders, one waits on a remote service, one runs a model - but they all
    //  end up doing something to the same engine: a render suspends audio for
    //  its duration, a generate loads the patch it fetched, a transcribe writes
    //  the roll. Two of those at once is not an optimisation, it is a race.
    //
    //  Read commands do not take it. That is the whole point of the change: the
    //  lock makes the heavy commands take turns with each other, and with
    //  nothing else.
    juce::CriticalSection heavyCommandLock;

    // Every (channel, note) pressed through `note` and not yet released, in the
    // order it went down. One list for the whole server rather than one per
    // client: all of them end up on the same keyboard state, and a turn's end
    // cannot know which socket pressed what.
    //
    // Locked because every connection dispatches on its own thread, and the AI
    // page dispatches on a worker thread of its own on top of that.
    std::vector<std::pair<int, int>> heldNotes;
    juce::CriticalSection heldNotesLock;
    const juce::Uuid sessionId;
    // Serialise bridge patch mutations with offline measurement, without
    // keeping editors out during a remote generation request.
    juce::CriticalSection patchCommandLock;
    // Bounded, per-instance, message thread only. Excluded from saved state.
    struct ParameterPreview;
    std::vector<std::shared_ptr<ParameterPreview>> parameterPreviews;
    // Keep only actual writes, independent of the single-use preview and history.
    struct ParameterCheck
    {
        static constexpr int lifetimeSeconds = 300;
        std::string id = juce::Uuid().toString().toStdString();
        double expires = juce::Time::getMillisecondCounterHiRes() + 1000.0 * lifetimeSeconds;
        std::map<std::string, float> expected;
        std::uint64_t samples = 0;
        unsigned reset = 0;
    };
    std::vector<ParameterCheck> parameterChecks; // message thread only, at most eight
    // Protected by patchCommandLock. Only recipes, never PCM or live pointers.
    nlohmann::json pendingAudition;

    // Opt-in, one bounded reference per instance under patchCommandLock.
    // A new reference invalidates the old ticket. No project serialization.
    struct PhraseReference;
    std::shared_ptr<PhraseReference> phraseReference;
    struct PendingPatch;
    std::shared_ptr<PendingPatch> pendingPatch; // per instance, never serialized


    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ControlServer)
};
