// Windows only. Render the actual JUCE panel offscreen with a closed test
// boundary. No OS clipboard calls, registry lookup, real child or network.
// Run each target with its own new output directory as the only argument.
#include "ui/AgentPanel.h"
#include <cstdio>
#include <stdexcept>

namespace
{
using namespace juce;
using osui::agentcheck::Stage;

int assertions = 0;
void expect (bool ok, int line)
{
    ++assertions;
    if (! ok) throw std::runtime_error ("check failed at line " + std::to_string (line));
}
#define ENSURE(cond) expect ((cond), __LINE__)

struct Fixture
{
    struct Server
    {
        int port = 52301;
        String identity = "123456789abcdef0123456789abcdef0";
        int getPort() const { return port; }
        String instanceId() const { return identity; }
    };

    static inline File bridge;
    static inline bool zh = false, installed = true, shown = true, writable = true;
    static inline bool launch = true, running = false;
    static inline int exitCode = 0, calls = 0, copies = 0, kills = 0;
    static inline unsigned long revision = 1;
    static inline uint32 clock = 10;
    static inline String clipboard;
    static inline StringArray args;

    static void reset()
    {
        installed = shown = writable = launch = true;
        running = false;
        exitCode = calls = copies = kills = 0;
        clock = 10;
        revision = 1;
        clipboard = "unrelated contents";
        args.clear();
    }

    struct Process
    {
        bool start (const StringArray& a, int streams)
        {
            ENSURE (streams == 0);
            args = a;
            ++calls;
            return launch;
        }
        bool isRunning() const { return running; }
        bool kill() { ++kills; running = false; return true; }
        int getExitCode() const { return exitCode; }
    };

    static File locate() { return installed ? bridge : File(); }
    static bool chinese() { return zh; }
    static bool visible (const Component& c) { return shown && c.isVisible(); }
    static uint32 now() { return clock; }
    static unsigned long sequence() { return revision; }
    static bool copy (Component& c, unsigned long seq, const String& data)
    {
        if (! visible (c) || ! writable || ! seq || seq != revision) return false;
        clipboard = data;
        ++copies;
        ++revision;
        return true;
    }
};

using Panel = osui::AgentPanelView<Fixture>;

String tr (const char* en, const char* zh)
{
    return osui::agentcheck::text (Fixture::zh, en, zh);
}

TextButton* findButton (Panel& panel, const String& key)
{
    for (auto* child : panel.getChildren())
        if (auto* b = dynamic_cast<TextButton*> (child))
            if (b->getButtonText() == key || b->getComponentID() == key)
                return b;
    return nullptr;
}

TextButton& button (Panel& panel, const String& key)
{
    auto* b = findButton (panel, key);
    ENSURE (b != nullptr);
    return *b;
}

void click (Panel& panel, const String& key)
{
    auto& b = button (panel, key);
    ENSURE (b.isEnabled() && b.onClick);
    b.onClick();
}

TextEditor& editor (Panel& panel)
{
    for (auto* child : panel.getChildren())
        if (auto* t = dynamic_cast<TextEditor*> (child)) return *t;
    throw std::runtime_error ("no read-only field");
}

String label (Panel& panel, const String& key)
{
    auto* l = dynamic_cast<Label*> (panel.findChildWithID (key));
    ENSURE (l != nullptr);
    return l->getText();
}

void pump()
{
    MessageManager::getInstance()->runDispatchLoopUntil (180);
    Timer::callPendingTimersSynchronously();
}

void present (Panel& panel)
{
    panel.setVisible (true);
    panel.setSize (1016, 548);
    ENSURE (editor (panel).isReadOnly());
    ENSURE (label (panel, "agentExternal") == tr ("Assistant unconfirmed", "外部助手待确认"));
    ENSURE (button (panel, "agentSupportSummary").getWantsKeyboardFocus());
   #if ERRA_FX_ONLY
    ENSURE (! findButton (panel, "agentCheckCopy"));
   #else
    ENSURE (button (panel, "agentCheckCopy").getButtonText() == tr ("CHECK & COPY", "检查并复制"));
   #endif
}

void snapshot (Panel& p, File dir, const String& name, int w, int h, float scale = 1.0f)
{
    p.setSize (w, h);
    for (auto* c : p.getChildren())
    {
        ENSURE (c->getWidth() > 0 && c->getHeight() > 0);
        ENSURE (p.getLocalBounds().contains (c->getBounds()));
        for (auto* other : p.getChildren())
            if (c != other) ENSURE (! c->getBounds().intersects (other->getBounds()));
    }
    auto& field = editor (p);
    ENSURE (field.getTextHeight() + field.getBorder().getTopAndBottom() <= field.getHeight());
    ENSURE (! field.getText().contains ("--session") && ! field.getText().contains ("private-fixture"));
    auto image = p.createComponentSnapshot (p.getLocalBounds(), true, scale);
    ENSURE (image.isValid());
    auto fn = dir.getChildFile (tr ("en-", "zh-") + name + ".png");
    ENSURE (! fn.exists());
    FileOutputStream stream (fn);
    ENSURE (stream.openedOk() && PNGImageFormat().writeImageToStream (image, stream));
}

void checkSummary (const String& data, Stage stage, bool reported)
{
    const auto fields = StringArray::fromLines (data);
    ENSURE (fields.size() == 5);
   #if ERRA_FX_ONLY
    const auto name = "ErraSynth FX";
   #else
    const auto name = "ErraSynth";
   #endif
    ENSURE (fields[0] == tr ("Product  ", "产品　") + name);
    ENSURE (fields[1] == tr ("Platform  Windows", "平台　Windows"));
    ENSURE (fields[2] == tr ("Version  ", "版本　") + ERRA_VERSION);
    ENSURE (fields[3].startsWith (tr ("Stage  ", "错误阶段　")));
    ENSURE (fields[4] == tr ("Next step  ", "下一步　") + osui::agentcheck::next (stage, Fixture::zh));
    ENSURE (fields[4].length() > 12);
    for (auto marker : { "52301", "123456789a", "private-fixture", "ErraSynthBridge.exe",
                         "ERRASYNTH_PROFILE", "mcpServers", "--", "instanceId", "127.0.0.1",
                         "file:", "\\", "://", "unrelated contents" })
        ENSURE (! data.containsIgnoreCase (marker));
    ENSURE (fields[3].contains (tr ("User reports", "用户报告")) == (reported && stage == Stage::verified));
    ENSURE (data == osui::agentcheck::summary (stage, Fixture::zh, reported));
}

void checkStage (Panel& p, Stage stage)
{
    if (stage != Stage::offline)
        ENSURE (label (p, "agentLocalCheck").contains (osui::agentcheck::status (stage, Fixture::zh)));
    else
        ENSURE (label (p, "agentListener").contains (tr ("off", "未监听")));
    ENSURE (label (p, "agentNextStep") == osui::agentcheck::next (stage, Fixture::zh));
    ENSURE (label (p, "agentExternal") == tr ("Assistant unconfirmed", "外部助手待确认"));
    auto& report = button (p, "agentSupportSummary");
    ENSURE (report.getButtonText().contains (tr ("No instance?", "找不到实例")) == (stage == Stage::verified));
    ENSURE (report.getTitle() == report.getButtonText() && report.getDescription().isNotEmpty());
}

void report (Panel& p, Stage stage)
{
    const int before = Fixture::copies;
    click (p, "agentSupportSummary");
    checkStage (p, stage);
    checkSummary (editor (p).getText(), stage, stage == Stage::verified);
    if (Fixture::writable)
    {
        ENSURE (Fixture::copies == before + 1);
        ENSURE (editor (p).getText() == Fixture::clipboard);
    }
    else
    {
        ENSURE (Fixture::copies == before);
        ENSURE (editor (p).getHighlightedText() == editor (p).getText());
        ENSURE (label (p, "agentResult").contains (tr ("Copy failed", "复制失败")));
    }
}

void checkProbe (const Fixture::Server& server)
{
    ENSURE (Fixture::args.size() == 5);
    ENSURE (Fixture::args[0] == Fixture::bridge.getChildFile ("ErraSynthBridge.exe").getFullPathName());
    ENSURE (Fixture::args[1] == "--session" && Fixture::args[2] == String (server.port));
    ENSURE (Fixture::args[3] == server.identity && Fixture::args[4] == "--help");
}

void settings (Panel& p)
{
    auto* toggle = static_cast<ToggleButton*> (nullptr);
    for (auto* item : p.getChildren())
        if (auto* t = dynamic_cast<ToggleButton*> (item)) toggle = t;
    ENSURE (toggle && ! toggle->getToggleState() && toggle->onClick);
    toggle->onClick();
}

void run (File root)
{
    for (auto stage : { Stage::offline, Stage::missing, Stage::noIdentity, Stage::ready, Stage::checking,
                        Stage::launch, Stage::timeout, Stage::failed, Stage::cancelled, Stage::changed,
                        Stage::verified, Stage::clipboard })
        for (auto reported : { false, true })
            checkSummary (osui::agentcheck::summary (stage, Fixture::zh, reported), stage, reported);

    for (auto stage : { Stage::offline, Stage::missing, Stage::noIdentity })
    {
        Fixture::reset();
        Fixture::Server target;
        if (stage == Stage::offline) target.port = 0;
        if (stage == Stage::missing) Fixture::installed = false;
        if (stage == Stage::noIdentity) target.identity.clear();
        Panel p (&target);
        present (p);
        checkStage (p, stage);
        ENSURE (! button (p, "TEST CONNECTION").isEnabled() && ! button (p, "COPY PROMPT").isEnabled());
        ENSURE (! editor (p).getText().contains ("--session"));
        if (stage == Stage::missing) snapshot (p, root, "missing", 1016, 548);
        report (p, stage);
        ENSURE (Fixture::calls == 0);
    }

    {
        Fixture::reset();
        Fixture::Server target;
        Panel p (&target);
        present (p);
        checkStage (p, Stage::ready);
        ENSURE (label (p, "agentListener").contains (tr ("listening", "已监听")));
        const auto original = editor (p).getText();
        ENSURE (original.contains ("--session 52301 " + target.identity));
        ENSURE (original.contains ("list_instances") && original.contains ("editTarget"));
        ENSURE (original.contains ("get_status(instance=\"port:52301\")"));
        ENSURE (original.contains ("pluginKind") && original.contains ("effectChain"));
        ENSURE (original.contains ("no_instance") && original.contains ("COPY PROMPT"));
        ENSURE (original.contains (tr ("If absent, changed or ambiguous, stop", "若缺失、变化或有歧义，停止")));
        report (p, Stage::ready);
        click (p, "COPY PROMPT");
        ENSURE (Fixture::calls == 0 && Fixture::clipboard == original);
        checkStage (p, Stage::ready);
        click (p, "COPY MCP CONFIG");
        ENSURE (Fixture::clipboard.contains ("mcpServers") && ! Fixture::clipboard.contains (target.identity));
        ENSURE (Fixture::clipboard.contains ("ERRASYNTH_HEARING"));
        auto conf = JSON::parse (Fixture::clipboard);
        ENSURE (conf["mcpServers"]["errasynth"]["env"]["ERRASYNTH_HEARING"].toString() == "0");
        report (p, Stage::ready);
        const auto before = Fixture::copies;
        click (p, "TEST CONNECTION");
        checkProbe (target);
        checkStage (p, Stage::checking);
        ENSURE (! button (p, "TEST CONNECTION").isEnabled());
        pump();
        checkStage (p, Stage::verified);
        ENSURE (Fixture::calls == 1 && Fixture::copies == before);
        ENSURE (label (p, "agentResult").startsWith (tr ("Local port and instance ID verified.",
                                                         "本机端口和实例 ID 已核验。")));
        report (p, Stage::verified);
        snapshot (p, root, "summary", 1016, 548);
        snapshot (p, root, "scaled", 1060, osui::metrics::kHeight - 58, 0.75f);
        snapshot (p, root, "narrow", 560, 472);
        snapshot (p, root, "small", 400, 480);
        snapshot (p, root, "extra-small", 360, 480);
        snapshot (p, root, "short", 800, 400);
        click (p, "COPY PROMPT");
        ENSURE (Fixture::clipboard == original);
        Fixture::writable = false;
        report (p, Stage::verified);
        ENSURE (Fixture::clipboard == original);
        snapshot (p, root, "fallback", 716, 500);
        Fixture::writable = true;
        report (p, Stage::verified);
    }

    for (auto expected : { Stage::launch, Stage::timeout, Stage::failed })
    {
        Fixture::reset();
        Fixture::Server target;
        Panel p (&target);
        present (p);
        Fixture::launch = expected != Stage::launch;
        Fixture::running = expected == Stage::timeout;
        Fixture::exitCode = expected == Stage::failed ? 2 : 0;
        Fixture::clock = 0xfffffff0u;
        click (p, "TEST CONNECTION");
        checkProbe (target);
        if (expected == Stage::timeout) Fixture::clock += 12001;
        if (expected != Stage::launch) pump();
        checkStage (p, expected);
        ENSURE (Fixture::kills == (expected == Stage::timeout ? 1 : 0));
        ENSURE (Fixture::copies == 0);
        report (p, expected);
        if (expected == Stage::failed) snapshot (p, root, "failed", 654, 482);
        Fixture::launch = true;
        Fixture::exitCode = 0;
        click (p, "TEST CONNECTION");
        pump();
        checkStage (p, Stage::verified);
        ENSURE (Fixture::calls == 2 && Fixture::copies == 1);
    }

    // A stale response must be rejected even for TEST CONNECTION (no copy).
    for (int mode = 0; mode < 4; ++mode)
    {
        Fixture::reset();
        Fixture::Server target;
        Panel p (&target);
        present (p);
        click (p, "TEST CONNECTION");
        if (mode == 0) target.identity = "replacement";
        if (mode == 1) ++target.port;
        if (mode == 2) Fixture::installed = false;
        if (mode == 3) ENSURE (Fixture::bridge.getChildFile ("ErraSynthBridge.exe").appendText ("altered"));
        ENSURE (p.bridgeLocationChanged());
        pump();
        checkStage (p, Stage::changed);
        ENSURE (Fixture::copies == 0 && editor (p).isEmpty());
        ENSURE (! button (p, "COPY PROMPT").isEnabled() && ! button (p, "TEST CONNECTION").isEnabled());
        report (p, Stage::changed);
        ENSURE (Fixture::calls == 1);
    }
    {
        Fixture::reset();
        Fixture::Server target;
        Panel p (&target);
        present (p);
        target.identity = "replacement";
        click (p, "COPY PROMPT");
        checkStage (p, Stage::changed);
        ENSURE (Fixture::calls == 0 && Fixture::copies == 0 && editor (p).isEmpty());
        target.identity = Fixture::Server().identity;
        ENSURE (p.bridgeLocationChanged());
        Panel reopened (&target);
        present (reopened);
        ENSURE (! reopened.bridgeLocationChanged());
        click (reopened, "COPY PROMPT");
        ENSURE (Fixture::copies == 1 && Fixture::clipboard.contains (target.identity));
    }

   #if ERRA_FX_ONLY
    const auto startButton = "TEST CONNECTION";
   #else
    const auto startButton = "agentCheckCopy";
   #endif
    {
        Fixture::reset();
        Fixture::Server target;
        Panel p (&target);
        Component parent;
        parent.addAndMakeVisible (p);
        present (p);
        Fixture::shown = false;
        click (p, "TEST CONNECTION");
        click (p, startButton);
        ENSURE (Fixture::calls == 0 && Fixture::copies == 0);
        checkStage (p, Stage::ready);
    }
    // The old timer cannot overwrite the user's newer action.
    for (const auto* action : { "agentSupportSummary", "COPY PROMPT", "COPY MCP CONFIG",
                               "BACK", "settings", "hidden" })
    {
        Fixture::reset();
        Fixture::Server target;
        Panel p (&target);
        Component parent;
        parent.addAndMakeVisible (p);
        present (p);
        Fixture::running = true;
        click (p, startButton);
        checkStage (p, Stage::checking);
        button (p, startButton).onClick(); // duplicate before the asynchronous result
        ENSURE (Fixture::calls == 1);
        const String next (action);
        if (next == "settings") settings (p);
        else if (next == "hidden") { Fixture::shown = false; pump(); }
        else click (p, next);
        checkStage (p, Stage::cancelled);
        ENSURE (Fixture::kills == 1);
        if (next == "agentSupportSummary") checkSummary (Fixture::clipboard, Stage::cancelled, false);
        if (next == "COPY PROMPT") ENSURE (Fixture::clipboard.contains ("--session"));
        if (next == "COPY MCP CONFIG") ENSURE (Fixture::clipboard.contains ("mcpServers"));
        const auto copies = Fixture::copies;
        const auto previous = Fixture::clipboard;
        Fixture::shown = true;
        p.setVisible (true);
        pump();
        ENSURE (Fixture::copies == copies && Fixture::clipboard == previous && Fixture::calls == 1);
        checkStage (p, Stage::cancelled);
    }
    {
        Fixture::reset();
        Fixture::Server target;
        {
            Panel p (&target);
            present (p);
            Fixture::running = true;
            click (p, startButton);
        }
        pump();
        ENSURE (Fixture::copies == 0 && Fixture::kills == 1);
    }

   #if ! ERRA_FX_ONLY
    for (int mode = 0; mode < 7; ++mode)
    {
        Fixture::reset();
        Fixture::Server target;
        Panel p (&target);
        present (p);
        click (p, startButton);
        checkProbe (target);
        if (mode == 1) ++Fixture::revision;
        if (mode == 2) Fixture::writable = false;
        if (mode == 3) target.identity = "replacement";
        if (mode == 4) editor (p).setText ("different prompt", false);
        if (mode == 5) Fixture::exitCode = 2;
        if (mode == 6) Fixture::clock += 12000; // completed too late
        pump();
        checkStage (p, mode == 0 ? Stage::verified : mode <= 2 ? Stage::clipboard :
                       mode <= 4 ? Stage::changed : mode == 5 ? Stage::failed : Stage::timeout);
        ENSURE (Fixture::copies == (mode == 0 ? 1 : 0));
        if (mode == 0) ENSURE (Fixture::clipboard == editor (p).getText());
        else ENSURE (Fixture::clipboard == "unrelated contents");
        if (mode == 1 || mode == 2)
        {
            Fixture::writable = true;
            click (p, "COPY PROMPT");
            checkStage (p, Stage::verified);
            ENSURE (Fixture::copies == 1 && Fixture::clipboard.contains (target.identity));
        }
    }
   #endif
}

}

int main (int argc, char** argv)
{
    try
    {
        ENSURE (argc == 2);
        ENSURE (String (ERRA_VERSION) == JucePlugin_VersionString);
        ScopedJuceInitialiser_GUI init;
        ErraSynthLookAndFeel theme;
        LookAndFeel::setDefaultLookAndFeel (&theme);
        const ScopeGuard resetTheme { [] { LookAndFeel::setDefaultLookAndFeel (nullptr); } };
        auto root = File::getCurrentWorkingDirectory().getChildFile (String::fromUTF8 (argv[1]));
        ENSURE (! root.exists() && root.createDirectory().wasOk());
        Fixture::bridge = root.getChildFile ("private-fixture");
        ENSURE (Fixture::bridge.createDirectory().wasOk());
        ENSURE (Fixture::bridge.getChildFile ("ErraSynthBridge.exe").replaceWithText ("never run"));
        for (auto zh : { false, true }) { Fixture::zh = zh; run (root); }
        std::printf ("PASS %d assertions, product %s, editor %dx%d\n", assertions,
                     ERRA_VERSION, osui::metrics::kWidth, osui::metrics::kHeight);
        return 0;
    }
    catch (const std::exception& e)
    {
        std::fprintf (stderr, "FAIL %s\n", e.what());
        return 1;
    }
}
