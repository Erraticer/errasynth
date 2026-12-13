#pragma once
#include <juce_core/juce_core.h>
#include "json/json.h"          // the nlohmann json already vendored with vital
#include <memory>
#include <string>
#include <utility>
#include <vector>

class ErraSynthAudioProcessor;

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
class ControlServer : private juce::Thread
{
public:
    ControlServer (ErraSynthAudioProcessor& processor);
    ~ControlServer() override;

    // Binds the first free port from kDefaultPort upwards and writes the discovery
    // file. Returns false (and getPort() == 0) if none could be bound.
    bool start();

    int getPort() const noexcept { return port; }

    // Runs one request line through the same dispatcher the socket clients
    // use, from whatever thread called this. The AI page drives the model's
    // tool calls through here so that they take exactly the path an external
    // client's would - clamping, the audible guards and the parameter table
    // all included - without the page opening a socket to itself.
    juce::String dispatchLocal (const juce::String& line)
    {
        Client local;
        //  In-process: whatever is calling this already runs as the user, which
        //  is exactly what the token is there to establish.
        local.authenticated = true;
        return dispatch (line, local);
    }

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
    static constexpr int kMaxClients = 8;

    //  How many requests one connection may send without the right token before
    //  it is dropped. One is enough to tell a stale client from a guess: the
    //  token is 128 bits, so a client that has the card never gets this wrong,
    //  and one that does not is not going to guess correctly on the fifth try.
    //  The point of the limit is that a refused connection cannot be used as a
    //  free loop either.
    static constexpr int kAuthFailuresBeforeClose = 3;

    // <LOCALAPPDATA>/ErraSynth/instances/<pid>.json - one per running instance
    static juce::File instanceDir();
    static juce::File instanceFileFor (int pid);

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
    struct Client
    {
        std::unique_ptr<juce::StreamingSocket> socket;
        juce::String pending;
        bool watching = false;
        double watchHz = 30.0;
        double lastPush = 0.0;
        juce::String watchPrefix;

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
    };

    void run() override;

    void acceptNewClients();
    void serviceClient (Client& client);
    void pushChanges (double now);

    // Write (or rewrite) this instance's discovery card. Called by start() and
    // again by the heartbeat when the sweep of another instance has removed it.
    void writeDiscoveryCard();

    // Keep the card's mtime inside the staleness window; a no-op until
    // kCardHeartbeatSeconds have passed since the last touch.
    void heartbeatCard (double now);

    juce::String dispatch (const juce::String& line, Client& client);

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
    juce::String handleWrite (const nlohmann::json& request, const nlohmann::json& envelope);
    juce::String handleMod (const nlohmann::json& request, const nlohmann::json& envelope);
    juce::String handlePreset (const nlohmann::json& request, const nlohmann::json& envelope);
    juce::String handleAnalyze (const nlohmann::json& request, const nlohmann::json& envelope);
    //  A file rather than a render: what a recording measures before there is a
    //  patch to analyse. Shares the descriptor definitions with handleAnalyze
    //  (see SampleAnalyzer.h) so the two cannot disagree.
    juce::String handleSample (const nlohmann::json& request, const nlohmann::json& envelope);
    juce::String handleLibrary (const nlohmann::json& request, const nlohmann::json& envelope);
    juce::String handleGenerate (const nlohmann::json& request, const nlohmann::json& envelope);
    //  The editor, not the instrument: bring a tab to the front and render it,
    //  and time a wave shape rebuild. The page half needs a window and fails
    //  when there is none - see ControlServer_Page.cpp.
    juce::String handlePage (const nlohmann::json& request, const nlohmann::json& envelope);
    juce::String handleNote (const nlohmann::json& request, Client& client, const nlohmann::json& envelope);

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

    // Release every client socket without destroying the Client objects.
    // Destructor only - see ~ControlServer for why the order matters, and why
    // this is not simply clients.clear() moved above the wait: that would reset
    // the unique_ptrs the control thread may still be reading.
    void releaseClientSockets();

    ErraSynthAudioProcessor& processor;
    juce::StreamingSocket listener;
    std::vector<std::unique_ptr<Client>> clients;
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

    // `watch` support: the previous value of every control, so a tick can diff
    std::vector<std::string> watchNames;
    std::vector<float> watchValues;
    juce::String watchPresetName;

    // Every (channel, note) pressed through `note` and not yet released, in the
    // order it went down. One list for the whole server rather than one per
    // client: all of them end up on the same keyboard state, and a turn's end
    // cannot know which socket pressed what.
    //
    // Locked because the AI page dispatches here from its worker thread while
    // socket clients dispatch from the control thread.
    std::vector<std::pair<int, int>> heldNotes;
    juce::CriticalSection heldNotesLock;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ControlServer)
};
