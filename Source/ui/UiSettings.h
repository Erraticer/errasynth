#pragma once
#include <juce_core/juce_core.h>
#include "ProviderKey.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <vector>

// Where the editor keeps the few choices a user makes about the editor itself.
//
// There was no such place before this: nothing in the tree persisted a UI
// preference, so the first one to need it would have had to invent a file. One
// small JSON document under %APPDATA%/ErraSynth/settings.json is that place, and
// it is deliberately not the preset. A preset says what the synth sounds like;
// this says how the editor behaves, so importing someone else's preset must not
// change it.
//
// Reading and writing are both best effort. A preference is not worth failing an
// import over, and a read-only profile directory is a real thing (sandboxed
// hosts, managed machines), so every failure here leaves the defaults in place
// and stays quiet.

namespace osui
{
    // The step a fresh install opens on, and the one every fallback path has to
    // answer with. Named rather than written as a literal because the table
    // below no longer happens to start here: "no value", "NaN" and "a file
    // written by a build with a different table" all have to mean this size,
    // not whichever step happens to sort first.
    inline constexpr float kDefaultUiScale = 1.0f;

    // The sizes the editor may be drawn at, as a fraction of its layout, in
    // ascending order - the order of this array is the order of the SIZE menu.
    //
    // The layout is arithmetic - see kWidth / kHeight in ErraSynthTheme.h - so
    // it is one shape at one size, and this is the whole of what makes it
    // bigger or smaller: one factor applied to the entire window. Discrete
    // steps rather than a slider, and the reason is the text. Every caption
    // here is 11px with a 1.2px stroke; at 137% that lands on half pixels, and
    // half pixels are exactly what makes small text go soft. 100% is a step of
    // its own, so "put it back" is a menu entry rather than a number to
    // remember.
    //
    // 75% at the bottom is not symmetry for its own sake. The layout is
    // 1060 x 701 *logical* pixels and the factor multiplies what the system's
    // own scaling has already produced, so the window's real size is this
    // factor times the desktop's - on a 1920x1080 panel at 150% (what Windows
    // picks for plenty of laptops) the work area is about 693 logical pixels
    // tall, and 100% opens eight pixels taller than the screen. Upstream Vital
    // had no floor to fall off: its window size was a continuous ratio clamped
    // to the work area, with kMinWindowSize = 0.25f (synth_gui_interface.cpp,
    // load_save.cpp). A table of fixed steps needs a floor, and 75% is the
    // smallest step whose 11px captions still read.
    inline constexpr std::array<float, 5> kUiScales { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f };

    static_assert (kUiScales.front() < kDefaultUiScale
                       && kUiScales.back() > kDefaultUiScale,
                   "the table must offer a step below the default and one above it, "
                   "or the SIZE menu cannot bring back a window that does not fit");

    // The nearest step to `s`. A settings file can be hand-edited, and a later
    // build can have a different table, so a value that is not itself a step is
    // read as the closest one - the alternative is a window at a size no menu
    // entry claims, which is a state the menu cannot get the user out of. A
    // value that is not a number at all has nothing to be near, and takes the
    // default rather than the smallest step.
    inline float snapUiScale (float s)
    {
        if (! (s > 0.0f))                       // also catches NaN
            return kDefaultUiScale;

        float best = kDefaultUiScale;
        for (const float c : kUiScales)
            if (std::abs (c - s) < std::abs (best - s))
                best = c;
        return best;
    }

    //  The mascot window's own steps, and a deliberately shorter table than
    //  kUiScales: that window is a picture of a character, not a layout of
    //  controls, so there is nothing to read at 75% and a quarter step buys
    //  nothing. 1.0 is the size the format was designed at (canvas 108x88,
    //  216x176 frames delivered at 2x); 2.0 is for the panel across the room,
    //  which is the whole point of the setting.
    //
    //  Independent of uiScale on purpose. The editor's zoom exists to fit
    //  1060x701 of controls on a screen; pinning the character to it would mean
    //  someone who zoomed out to fit a laptop also lost the character with it.
    //  See docs/MASCOT_FORMAT.md 11.
    inline constexpr std::array<float, 4> kMascotScales { 1.0f, 1.25f, 1.5f, 2.0f };

    //  The nearest step, for the same reasons snapUiScale has: a hand-edited
    //  file, or one written by a build whose table differed, must land on a
    //  step the Size menu can tick - a size no menu entry claims is a state the
    //  menu cannot get the user out of.
    inline float snapMascotScale (float s)
    {
        if (! (s > 0.0f))                       // also catches NaN
            return 1.0f;

        float best = 1.0f;
        for (const float c : kMascotScales)
            if (std::abs (c - s) < std::abs (best - s))
                best = c;
        return best;
    }

    class UiSettings
    {
    public:
        static UiSettings& get()
        {
            static UiSettings instance;            return instance;
        }

        // Whether an import that could not be mapped faithfully says so in the
        // toolbar. With this off the report is still there and still complete -
        // the button just stops flagging itself, so someone who does not want to
        // be told still gets to look.
        bool flagImportGaps() const { return flagImportGaps_; }

        void setFlagImportGaps (bool on)
        {
            if (flagImportGaps_ == on)
                return;
            flagImportGaps_ = on;
            save();
        }

        //  Whether the startup card appears the first time an editor opens in a
        //  host session - the page with the logo, the update check and one fact.
        //
        //  On by default, because the card is how a new install says which build
        //  it is and whether there is a newer one, and a preference nobody can
        //  find is the same as no card at all. Off is per *session*, not per
        //  version: someone who has switched it off does not want it back on the
        //  next release, and asking them again every version is the behaviour
        //  this switch exists to stop.
        bool startupCard() const { return startupCard_; }

        void setStartupCard (bool on)
        {
            if (startupCard_ == on)
                return;
            startupCard_ = on;
            save();
        }

        //  Which pool the startup card draws from: "en" reads facts.txt,
        //  "zh" reads facts.zh.txt (see Facts.h). The card reads it once per
        //  process, so flipping it decides the next session - the same deal
        //  the startupCard switch states beside itself.
        const juce::String& factLanguage() const { return factLanguage_; }

        void setFactLanguage (const juce::String& lang)
        {
            const auto normalised = (lang == "zh") ? juce::String ("zh") : juce::String ("en");
            if (factLanguage_ == normalised)
                return;
            factLanguage_ = normalised;
            save();
        }

        //  The folder every per-user file of ours lives in: settings.json today,
        //  facts.txt beside it (see Facts.h). One function rather than one
        //  expression copied twice - and it carries the override with it, so a
        //  probe that redirects one file redirects all of them.
        static juce::File folder()
        {
            // ERRA_SYNTH_SETTINGS_DIR: the same escape hatch ERRA_AI_SESSION_DIR
            // gives the session store, and for the same reason. A probe that has
            // to write a preference - "does the AI stop auditioning when the
            // switch is off" can only be answered by a run with the switch off -
            // must not write it into the file the user's editor reads.
            // Read Windows paths as UTF-16, avoiding a code-page round trip.
            const auto folderOverride = juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_SETTINGS_DIR", {});
            if (folderOverride.isNotEmpty()) return juce::File (folderOverride);

            return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                       .getChildFile ("ErraSynth");
        }

        static juce::File file() { return folder().getChildFile ("settings.json"); }

        // The AI page's connection. The endpoint is an OpenAI-compatible
        // /chat/completions URL, so a local llama.cpp server and a cloud
        // provider are the same three fields with different values; the key
        // is only sent when non-empty.
        const juce::String& aiEndpoint() const { return aiEndpoint_; }
        const juce::String& aiModel() const { return aiModel_; }
        juce::String aiKey() const { return aiKey_.forAddress (aiEndpoint_); }
        const ProviderKey& aiCredential() const { return aiKey_; }

        void setAiEndpoint (const juce::String& s)
        {
            if (s == aiEndpoint_) return;
            aiEndpoint_ = s; save();
        }
        void setAiModel (const juce::String& s)
        {
            if (s == aiModel_) return;
            aiModel_ = s; save();
        }
        void setAiKey (const juce::String& s) { setAiKeyFor (aiEndpoint_, s); }
        void setAiKeyFor (const juce::String& address, const juce::String& s)
        {
            if (aiKey_.edit (address, s))
                save();
        }

        // Connections the user has saved, on top of the ones the provider header
        // ships.
        //
        // The built-in list is code, so it can only hold the services whoever
        // wrote it thought of; every other OpenAI-compatible address - a
        // work machine, a gateway, a service that did not exist yet - was
        // reachable only by typing the address again next launch. These are the
        // same three facts (label, address, model) kept as data.
        //
        // No key here on purpose: this file is plain JSON in the profile
        // directory, and a connection is a place, not a credential.
        struct AiConnection
        {
            juce::String label;
            juce::String baseUrl;
            juce::String model;
        };

        const std::vector<AiConnection>& aiConnections() const { return aiConnections_; }

        // Adds, or replaces the entry that already points at the same address.
        // An address is what identifies a connection, so saving one twice is an
        // edit - otherwise the list would grow entries that behave identically
        // and cannot be told apart.
        void addAiConnection (const AiConnection& c)
        {
            for (auto& e : aiConnections_)
                if (e.baseUrl == c.baseUrl)
                {
                    e = c;
                    save();
                    return;
                }
            aiConnections_.push_back (c);
            save();
        }

        void removeAiConnection (const juce::String& baseUrl)
        {
            const auto before = aiConnections_.size();
            aiConnections_.erase (std::remove_if (aiConnections_.begin(), aiConnections_.end(),
                                                  [&baseUrl] (const AiConnection& c)
                                                  { return c.baseUrl == baseUrl; }),
                                  aiConnections_.end());
            if (aiConnections_.size() != before)
                save();
        }

        // The sound-generation connection keeps a list of its own, and one SAVE
        // writes to both. They are saved together because they are configured
        // together; they are chosen apart because they are often two services on
        // two machines - a cloud chat model beside a local audio server, or the
        // reverse. A single combined record would make picking a chat entry move
        // the audio one as well, which is the kind of change that is noticed
        // only when a sound comes out wrong.
        const std::vector<AiConnection>& genConnections() const { return genConnections_; }

        void addGenConnection (const AiConnection& c)
        {
            for (auto& e : genConnections_)
                if (e.baseUrl == c.baseUrl)
                {
                    e = c;
                    save();
                    return;
                }
            genConnections_.push_back (c);
            save();
        }

        void removeGenConnection (const juce::String& baseUrl)
        {
            const auto before = genConnections_.size();
            genConnections_.erase (std::remove_if (genConnections_.begin(), genConnections_.end(),
                                                   [&baseUrl] (const AiConnection& c)
                                                   { return c.baseUrl == baseUrl; }),
                                   genConnections_.end());
            if (genConnections_.size() != before)
                save();
        }

        // The sound-generation model - a second, optional connection the AI page
        // may reach for when a sound cannot be synthesised.
        //
        // It is deliberately its own endpoint/model/key rather than a re-use of
        // the chat fields: the chat model is a text model, and a text model
        // cannot be asked for a waveform no matter how the request is dressed
        // up. Keeping them apart also means a user who only wants the assistant
        // never has to point the synth at an audio service, and the "may I
        // generate?" prompt has something to check before it ever asks.
        //
        // An empty endpoint means "not configured", and that is how the AI page
        // reports it to the model: no amount of asking will make it generate,
        // so the model is told to stay with synthesis instead of burning tool
        // rounds on a target that is not there.
        const juce::String& genEndpoint() const { return genEndpoint_; }
        const juce::String& genModel() const { return genModel_; }
        juce::String genKey() const { return genKey_.forAddress (genEndpoint_); }
        const ProviderKey& genCredential() const { return genKey_; }

        void setGenEndpoint (const juce::String& s)
        {
            if (s == genEndpoint_) return;
            genEndpoint_ = s; save();
        }
        void setGenModel (const juce::String& s)
        {
            if (s == genModel_) return;
            genModel_ = s; save();
        }
        void setGenKey (const juce::String& s) { setGenKeyFor (genEndpoint_, s); }
        void setGenKeyFor (const juce::String& address, const juce::String& s)
        {
            if (genKey_.edit (address, s))
                save();
        }

        // The ceiling on one generated clip, in seconds. The sounds this is for
        // - a door, a wave, a vocal stab - are a second or two of material, and
        // a request that says so is both faster to serve and far more likely to
        // come back as the thing that was asked for. It is a hard cap: the tool
        // clamps to it, so a model that asks for a minute gets the ceiling and
        // is told the ceiling applied.
        int genMaxSeconds() const { return genMaxSeconds_; }
        void setGenMaxSeconds (int s)
        {
            s = juce::jlimit (1, 60, s);
            if (s == genMaxSeconds_) return;
            genMaxSeconds_ = s; save();
        }

        // The AI page's chat shows the tool steps behind the answer when this is
        // on. On by default, which it was not while those steps were plain grey
        // lines: a step is now a card with the call's name, how long it took and
        // what came back, and that is the record of what changed the synth
        // rather than noise around the prose. Turn it off for the answer alone.
        bool aiShowProcess() const { return aiShowProcess_; }
        void setAiShowProcess (bool on)
        {
            if (aiShowProcess_ == on) return;
            aiShowProcess_ = on; save();
        }

        // Whether the AI page's connection block is unfolded. Folded by default
        // now that the folded state is a line worth reading - it names the
        // service, its address and its state, which is all the block is for
        // until the day it needs changing. A page with no address at all still
        // opens with the fields showing; AiPage decides that, not this, because
        // only it can see the fields.
        bool aiSettingsOpen() const { return aiSettingsOpen_; }
        void setAiSettingsOpen (bool on)
        {
            if (aiSettingsOpen_ == on) return;
            aiSettingsOpen_ = on; save();
        }

        // Whether the AI may press the built-in keyboard while it works. On by
        // default, because auditioning is what makes the page feel like it is
        // playing the synth rather than describing it - and off is the answer for
        // the user who is recording, or who has the monitors up loud, or who does
        // not want their patch changed under a note they did not ask for.
        //
        // Off means the four audition tools are not offered to the model at all
        // (see AiPage::toolsForRequest), not that they are offered and refused: a
        // tool the model can see is a tool it will spend a round trying.
        bool aiAudition() const { return aiAudition_; }
        void setAiAudition (bool on)
        {
            if (aiAudition_ == on) return;
            aiAudition_ = on; save();
        }

        // Whether the AI page talks to OpenAI's /v1/responses instead of
        // /v1/chat/completions. Off by default, and the default is the point:
        // on that endpoint the model thinks before answering, which costs about
        // five seconds a turn and buys nothing for "list my Serum presets".
        //
        // What it buys is the combination the older endpoint refuses outright:
        // on this one model - gpt-6-luna, the only one a free OpenAI account can
        // call - thinking and tool calls cannot happen in the same turn, and the
        // service says so in a 400. With this on, the same turn answers with 544
        // reasoning tokens and a tool call. Measured 2026-11-02.
        //
        // Ignored on any address that is not OpenAI-shaped: /v1/responses is
        // OpenAI's path, and asking another service for it is a 404 that reads
        // like the user typed the wrong URL. See osai::effectiveDialect.
        bool aiDeepThink() const { return aiDeepThink_; }
        void setAiDeepThink (bool on)
        {
            if (aiDeepThink_ == on) return;
            aiDeepThink_ = on; save();
        }

        // The three sample libraries the tools can browse and load from. An
        // empty string means "find it the usual way" - the env hook, then the
        // standard install location - so a user only types a path when the
        // default guess is wrong. The AI page reads these through the library
        // commands; the SETTINGS card edits them here.
        const juce::String& serumDir() const { return serumDir_; }
        const juce::String& serum2Dir() const { return serum2Dir_; }
        const juce::String& vitalDir() const { return vitalDir_; }

        void setSerumDir (const juce::String& s)  { if (s == serumDir_) return;  serumDir_ = s; save(); }
        void setSerum2Dir (const juce::String& s) { if (s == serum2Dir_) return; serum2Dir_ = s; save(); }
        void setVitalDir (const juce::String& s)  { if (s == vitalDir_) return;  vitalDir_ = s; save(); }

        // The synth's own content tree - Presets / Wavetables / Samples /
        // Skins / Modules / Mascots - normally Documents/ErraSynth. Unlike the
        // three library roots above this is not "where somebody else's sounds
        // are": it is the folder this plugin creates and the wavetable browser
        // reads, so a wrong answer here is the difference between "my tables
        // show up" and an empty list.
        //
        // Empty means the usual place: the ERRA_SYNTH_CONTENT_DIR hook, then
        // Documents. The reason it is settable at all is macOS: a sandboxed
        // host resolves userDocumentsDirectory inside *its own* container, so
        // the folder a user drags wavetables into and the folder the plugin
        // scans are two different ones, and naming the real path is the only
        // way out of that.
        const juce::String& contentDir() const { return contentDir_; }

        void setContentDir (const juce::String& s) { if (s == contentDir_) return; contentDir_ = s; save(); }

        //  Where generated clips and baked takes are written. Empty means the
        //  content tree's own Generated\ folder, which is what every build up to
        //  now used and what a fresh install still uses - this is an *extra*
        //  answer, not a replacement, so a user who never opens SETTINGS gets
        //  exactly the folder they had.
        //
        //  It is a separate preference from contentDir on purpose: content is
        //  the tree a backup copies (presets, tables, skins, samples), while this
        //  one fills up with files the synth writes on the user's behalf and is
        //  the one kind a user may well want on a different, larger disk. Two
        //  questions, two boxes.
        const juce::String& generatedDir() const { return generatedDir_; }

        void setGeneratedDir (const juce::String& s) { if (s == generatedDir_) return; generatedDir_ = s; save(); }

        // How big the editor draws itself, as a multiple of its layout. See
        // kUiScales above for why it is a step and not a number. Stored beside
        // the other editor preferences rather than in the preset, because a
        // preset says what the synth sounds like and this says how big the
        // window is - importing someone else's patch must not resize it.
        float uiScale() const { return uiScale_; }

        void setUiScale (float s)
        {
            s = snapUiScale (s);
            if (s == uiScale_) return;
            uiScale_ = s; save();
        }

        // ---- which skin the editor wears ------------------------------------
        //  Stored by *name* rather than by path: a skin lives in one fixed
        //  directory (Documents/ErraSynth/Skins), and a stored absolute path
        //  would break the first time that folder moved or the machine changed.
        //
        //  A key that is absent reads as the member's own initialiser, and that
        //  is the one place the startup default lives. It is the shipped
        //  NeuLight since 2026-10-15 (it used to be the compiled-in table, whose
        //  own name is now ostheme::kStockSkinName). A settings file that names
        //  a skin keeps it: an old file saying "Default" still resolves to the
        //  stock table - see ostheme::canonicalSkinName - so the rename cannot
        //  move anyone who had already chosen.
        juce::String themeName() const { return themeName_; }

        void setThemeName (const juce::String& s)
        {
            if (s == themeName_) return;
            themeName_ = s; save();
        }

        // ---- how long the REC page records for ------------------------------
        //  Three steps, and they are a preference rather than preset state for
        //  the same reason uiScale is: it says how the editor behaves, so
        //  importing someone else's patch must not change it. Ten is the ceiling
        //  the recorder's buffer is sized for (TakeRecorder::kMaxSeconds), and
        //  the clamp here is what keeps a hand-edited file from asking for a
        //  take longer than the buffer can hold.
        static constexpr int kMaxRecLimitSeconds = 10;

        int recLimitSeconds() const { return recLimitSeconds_; }

        void setRecLimitSeconds (int s)
        {
            s = juce::jlimit (1, kMaxRecLimitSeconds, s);
            if (s == recLimitSeconds_) return;
            recLimitSeconds_ = s; save();
        }

        // The mascot window. Its position is the reason it lives here at all:
        // the window is a bare desktop window with no title bar, so where the
        // user last left it is the only thing that makes it theirs rather than
        // a dialog that forgot where it was. A negative coordinate means "never
        // placed" and the window picks a corner itself - coordinates rather than
        // a corner name, because a draggable window that could only sit in one
        // of four places would not be draggable.
        bool mascotOn() const { return mascotOn_; }

        void setMascotOn (bool on)
        {
            if (mascotOn_ == on) return;
            mascotOn_ = on; save();
        }

        int mascotX() const { return mascotX_; }
        int mascotY() const { return mascotY_; }

        void setMascotPos (int x, int y)
        {
            if (mascotX_ == x && mascotY_ == y) return;
            mascotX_ = x; mascotY_ = y; save();
        }

        // ---- which character the mascot window shows ------------------------
        //  Stored by *name* rather than by path, for the same reason the skin
        //  is: a character lives in one fixed folder (Documents/ErraSynth/
        //  Mascots), and a stored absolute path would break the first time that
        //  folder moved or the machine changed.  "Default" is the shipped
        //  character, and it is also what an absent key reads as - so a
        //  settings file written before characters existed keeps the one it had.
        juce::String mascotName() const { return mascotName_; }

        void setMascotName (const juce::String& s)
        {
            if (s == mascotName_) return;
            mascotName_ = s; save();
        }

        // ---- how big the mascot window is ------------------------------------
        //  A step from kMascotScales, not a free number: the window's whole
        //  geometry scales with it (padding 6, BPM strip 16, meter 18, canvas
        //  108x88), and
        //  an arbitrary factor would put the canvas at a fraction of a pixel
        //  where the frames stop landing on the same edges.
        //
        //  A settings file that predates this key reads as 1.0, which is exactly
        //  what those installs were showing - so nothing moves for them.
        float mascotScale() const { return mascotScale_; }

        void setMascotScale (float s)
        {
            s = snapMascotScale (s);
            if (s == mascotScale_) return;
            mascotScale_ = s; save();
        }

        // ---- whether the desktop window carries the level meter --------------
        //  Off by default, like the tempo strip, and for the same reason: what
        //  the window says when nobody has asked for anything is the character,
        //  its reflection, and nothing else. Anything hung beside it is a reading
        //  you opt into, not a piece of the desktop someone has to switch off.
        //
        //  It is a column rather than a band for a reason worth keeping: it used
        //  to be a pair of graphs *under* the character - 76px of window height
        //  at 1.0 and 171 at 1.5, spent on two pictures that are a curiosity
        //  while a note rings and nothing between notes. A column costs width
        //  instead, so switching it on never makes the window taller.
        //
        //  A settings file that predates this key reads as false, which is also
        //  the deliberate direction: an install that has never seen the key is
        //  one that has never switched the meter on either.
        bool mascotMeter() const { return mascotMeter_; }

        void setMascotMeter (bool on)
        {
            if (on == mascotMeter_) return;
            mascotMeter_ = on; save();
        }

        //  Whether the tempo readout exists at all.
        //
        //  It is a fourth thing the window can say about itself and the only one
        //  that is not the character: a chip that appears under it on hover. That
        //  made the window taller by a strip of its own even when the pointer was
        //  somewhere else on the desktop, which is a permanent cost for an
        //  occasional reading - and the reading is already in the host's transport
        //  and in the SETTINGS card. So it is off unless asked for, and the strip
        //  is only laid out when it is on: a window that never shows the number
        //  should not reserve a band for it.
        bool mascotTempo() const { return mascotTempo_; }

        void setMascotTempo (bool on)
        {
            if (on == mascotTempo_) return;
            mascotTempo_ = on; save();
        }

        // ---- the ROLL page's display switches --------------------------------
        //  Small choices about how the step grid is drawn and how its edits
        //  snap. They are preferences rather than preset state for the reason
        //  this file exists: a preset says how the synth sounds, and none of
        //  these changes a note.
        //
        //  One bit each in a single integer, because they are all switched from
        //  one table (the page's settings sheet) - the caller has an index, and
        //  eight switches deserve one key in the file rather than eight. The
        //  clamp below leaves room for the four more that came with the tick
        //  model, so an old file reads back with the new bits clear.
        enum RollFlag
        {
            rollShadowBit = 0,      // a note casts a soft shadow
            rollRoundedBit,         // ... and has rounded corners
            rollNoteNamesBit,       // long notes are labelled with their pitch
            rollVelocityBit,        // velocity shows as brightness
            rollBlackRowsBit,       // black-key rows are shaded
            rollBeatShadingBit,     // bar and beat lines are drawn at two weights
            rollInvertGridBit,      // ... and that shading goes on the white rows
            rollFollowBit,          // the view follows the playhead while playing
            rollScaleSnapBit        // a drawn or nudged note is pulled onto the scale
        };

        bool rollFlag (RollFlag f) const { return (rollFlags_ & (1 << (int) f)) != 0; }

        void setRollFlag (RollFlag f, bool on)
        {
            const int next = on ? (rollFlags_ | (1 << (int) f))
                                : (rollFlags_ & ~(1 << (int) f));
            if (next == rollFlags_) return;
            rollFlags_ = next; save();
        }

        // 0 low, 1 medium, 2 high - the three steps FL offers, because a slider
        // here would be a control for something nobody ever tunes twice.
        int rollContrast() const { return rollContrast_; }

        void setRollContrast (int v)
        {
            v = juce::jlimit (0, 2, v);
            if (v == rollContrast_) return;
            rollContrast_ = v; save();
        }

        // 0 none, 1 the root of each octave (the page's default), 2 every key,
        // 3 white keys only. FL's menu carries all four.
        int rollKeyLabels() const { return rollKeyLabels_; }

        void setRollKeyLabels (int v)
        {
            v = juce::jlimit (0, 3, v);
            if (v == rollKeyLabels_) return;
            rollKeyLabels_ = v; save();
        }

        //  Pixels per semitone in the roll's grid. 0 means "never dragged", and
        //  the page falls back to its own default - so a session that has not
        //  touched the grip keeps following the default if that ever changes.
        int rollRowHeight() const { return rollRowHeight_; }

        void setRollRowHeight (int v)
        {
            v = juce::jlimit (0, 64, v);
            if (v == rollRowHeight_) return;
            rollRowHeight_ = v; save();
        }

        //  Pixels per sixteenth in the roll's grid. 0 means "fit the pattern to
        //  the width", which is what the page does when the grip has never been
        //  dragged - the default is not a number but a behaviour, so it cannot
        //  live in a constant here.
        int rollCellWidth() const { return rollCellWidth_; }

        void setRollCellWidth (int v)
        {
            v = juce::jlimit (0, 128, v);
            if (v == rollCellWidth_) return;
            rollCellWidth_ = v; save();
        }

        // ---- the tick model's settings ---------------------------------------
        //  The snap is an index into the page's divisor table rather than the
        //  tick value itself, for the same reason the flags are bits: the sheet
        //  cycles an index, and the meaning of an index lives in one place.
        //
        //  0 one step (16th) · 1 half · 2 a third (the triplet) · 3 a quarter
        //  · 4 a sixth (64th triplet) · 5 off, the pointer's own tick. Every
        //  divisor lands on an exact tick, which is the entire reason the
        //  pattern's resolution is 96 to the beat.
        int rollSnap() const { return rollSnap_; }

        void setRollSnap (int v)
        {
            v = juce::jlimit (0, 5, v);
            if (v == rollSnap_) return;
            rollSnap_ = v; save();
        }

        // The scale: a root 0..11 (C..B) and an index into the page's table.
        // 0 is "off", which shades nothing and snaps nothing.
        int rollScaleRoot() const { return rollScaleRoot_; }
        int rollScaleType() const { return rollScaleType_; }

        void setRollScaleRoot (int v)
        {
            v = juce::jlimit (0, 11, v);
            if (v == rollScaleRoot_) return;
            rollScaleRoot_ = v; save();
        }

        void setRollScaleType (int v)
        {
            v = juce::jlimit (0, 13, v);
            if (v == rollScaleType_) return;
            rollScaleType_ = v; save();
        }

        // What a click stamps: 0 is off, anything else is a chord in the page's
        // table. An edit tool, but a persistent one - the thing a person leaves
        // switched on for a whole session.
        int rollChord() const { return rollChord_; }

        void setRollChord (int v)
        {
            v = juce::jlimit (0, 19, v);
            if (v == rollChord_) return;
            rollChord_ = v; save();
        }

    private:
        UiSettings() { load(); }

        void load()
        {
            const juce::File f = file();
            if (! f.existsAsFile())
                return;

            const juce::var parsed = juce::JSON::parse (f.loadFileAsString());
            const juce::DynamicObject* obj = parsed.getDynamicObject();
            if (obj == nullptr)
                return;                   // truncated or hand-broken: keep the defaults

            // hasProperty first, because an absent key and a false key both
            // convert to false - reading without this test would silently turn a
            // default that is ON into OFF for every existing user.
            if (obj->hasProperty ("flagImportGaps"))
                flagImportGaps_ = (bool) obj->getProperty ("flagImportGaps");

            //  Absent reads as ON, which is why the test is here rather than a
            //  blind read: every settings file written before this key existed
            //  belongs to someone who has never switched the card off.
            if (obj->hasProperty ("startupCard"))
                startupCard_ = (bool) obj->getProperty ("startupCard");

            // An absent key is the default "en"; only an exact "zh" switches.
            if (obj->hasProperty ("factLanguage"))
            {
                const auto lang = obj->getProperty ("factLanguage").toString();
                if (lang == "zh" || lang == "en")
                    factLanguage_ = lang;
            }

            // hasProperty first here too: an absent key and an empty key both
            // mean "not configured", but only one of them converts to "".
            if (obj->hasProperty ("aiEndpoint"))
                aiEndpoint_ = obj->getProperty ("aiEndpoint").toString();
            if (obj->hasProperty ("aiModel"))
                aiModel_ = obj->getProperty ("aiModel").toString();
            aiKey_.load (*obj, "aiKey");
            // An array, so it is read element by element and an entry that lost
            // its address on the way is dropped rather than kept as a row that
            // fills in nothing.
            if (obj->hasProperty ("aiConnections"))
            {
                if (const auto* arr = obj->getProperty ("aiConnections").getArray())
                    for (const auto& v : *arr)
                        if (const auto* o = v.getDynamicObject())
                        {
                            AiConnection c;
                            c.label   = o->getProperty ("label").toString();
                            c.baseUrl = o->getProperty ("baseUrl").toString();
                            c.model   = o->getProperty ("model").toString();
                            if (c.baseUrl.isNotEmpty())
                            {
                                if (c.label.isEmpty())
                                    c.label = c.baseUrl;
                                aiConnections_.push_back (c);
                            }
                        }
            }
            if (obj->hasProperty ("aiShowProcess"))
                aiShowProcess_ = (bool) obj->getProperty ("aiShowProcess");

            // Read exactly like the chat list, and with the same tolerance: an
            // entry whose address did not survive is dropped rather than kept as
            // a row that fills in nothing.
            if (obj->hasProperty ("genConnections"))
            {
                if (const auto* arr = obj->getProperty ("genConnections").getArray())
                    for (const auto& v : *arr)
                        if (const auto* o = v.getDynamicObject())
                        {
                            AiConnection c;
                            c.label   = o->getProperty ("label").toString();
                            c.baseUrl = o->getProperty ("baseUrl").toString();
                            c.model   = o->getProperty ("model").toString();
                            if (c.baseUrl.isNotEmpty())
                            {
                                if (c.label.isEmpty())
                                    c.label = c.baseUrl;
                                genConnections_.push_back (c);
                            }
                        }
            }
            // Guards a default that is ON, which is why the test above matters:
            // an existing user's file has no such key, and reading it blind
            // would fold their settings away on the next launch.
            if (obj->hasProperty ("aiSettingsOpen"))
                aiSettingsOpen_ = (bool) obj->getProperty ("aiSettingsOpen");

            // Same guard, same reason: a file written before this switch existed
            // has no such key, and reading it blind would mute the AI on upgrade.
            if (obj->hasProperty ("aiAudition"))
                aiAudition_ = (bool) obj->getProperty ("aiAudition");

            // Absent means off, which is the right answer twice over: a file
            // written before this switch existed must not silently turn a
            // slower path on, and off is the faster default anyway.
            if (obj->hasProperty ("aiDeepThink"))
                aiDeepThink_ = (bool) obj->getProperty ("aiDeepThink");

            if (obj->hasProperty ("genEndpoint"))
                genEndpoint_ = obj->getProperty ("genEndpoint").toString();
            if (obj->hasProperty ("genModel"))
                genModel_ = obj->getProperty ("genModel").toString();
            genKey_.load (*obj, "genKey");
            if (obj->hasProperty ("genMaxSeconds"))
                genMaxSeconds_ = juce::jlimit (1, 60, (int) obj->getProperty ("genMaxSeconds"));

            if (obj->hasProperty ("serumDir"))
                serumDir_ = obj->getProperty ("serumDir").toString();
            if (obj->hasProperty ("serum2Dir"))
                serum2Dir_ = obj->getProperty ("serum2Dir").toString();
            if (obj->hasProperty ("vitalDir"))
                vitalDir_ = obj->getProperty ("vitalDir").toString();
            if (obj->hasProperty ("contentDir"))
                contentDir_ = obj->getProperty ("contentDir").toString();
            if (obj->hasProperty ("generatedDir"))
                generatedDir_ = obj->getProperty ("generatedDir").toString();

            // Snapped, so a hand-edited file or one written by a build with a
            // different table still lands on a step the menu can tick.
            if (obj->hasProperty ("uiScale"))
                uiScale_ = snapUiScale ((float) (double) obj->getProperty ("uiScale"));

            // Left at the initialiser when absent: the shipped NeuLight, which
            // is what a fresh install opens on.
            if (obj->hasProperty ("themeName"))
                themeName_ = obj->getProperty ("themeName").toString();

            // Clamped rather than trusted: this number decides how long a take
            // may be, and the recorder's buffer is sized from a constant.
            if (obj->hasProperty ("recLimitSeconds"))
                recLimitSeconds_ = juce::jlimit (1, kMaxRecLimitSeconds,
                                                 (int) obj->getProperty ("recLimitSeconds"));

            // hasProperty for mascotOn, like the flags above: an absent key and
            // an explicit false both convert to false, and the default is on.
            if (obj->hasProperty ("mascotOn"))
                mascotOn_ = (bool) obj->getProperty ("mascotOn");
            if (obj->hasProperty ("mascotX"))
                mascotX_ = (int) obj->getProperty ("mascotX");
            if (obj->hasProperty ("mascotY"))
                mascotY_ = (int) obj->getProperty ("mascotY");
            if (obj->hasProperty ("mascotName"))
                mascotName_ = obj->getProperty ("mascotName").toString();
            if (obj->hasProperty ("mascotScale"))
                mascotScale_ = snapMascotScale ((float) (double) obj->getProperty ("mascotScale"));
            //  Absent reads as false, which is what a file written before these
            //  views existed should mean: that install has never had them on.
            if (obj->hasProperty ("mascotMeter"))
                mascotMeter_ = (bool) obj->getProperty ("mascotMeter");
            if (obj->hasProperty ("mascotTempo"))
                mascotTempo_ = (bool) obj->getProperty ("mascotTempo");

            // hasProperty for all three, and it matters most for rollFlags: its
            // default has six bits set, so reading an absent key blind would
            // switch six of the page's looks off on the first launch after these
            // were added.
            if (obj->hasProperty ("rollFlags"))
                rollFlags_ = juce::jlimit (0, 0xffff, (int) obj->getProperty ("rollFlags"));
            if (obj->hasProperty ("rollContrast"))
                rollContrast_ = juce::jlimit (0, 2, (int) obj->getProperty ("rollContrast"));
            if (obj->hasProperty ("rollKeyLabels"))
                rollKeyLabels_ = juce::jlimit (0, 3, (int) obj->getProperty ("rollKeyLabels"));
            if (obj->hasProperty ("rollRowHeight"))
                rollRowHeight_ = juce::jlimit (0, 64, (int) obj->getProperty ("rollRowHeight"));
            if (obj->hasProperty ("rollCellWidth"))
                rollCellWidth_ = juce::jlimit (0, 128, (int) obj->getProperty ("rollCellWidth"));

            if (obj->hasProperty ("rollSnap"))
                rollSnap_ = juce::jlimit (0, 5, (int) obj->getProperty ("rollSnap"));
            if (obj->hasProperty ("rollScaleRoot"))
                rollScaleRoot_ = juce::jlimit (0, 11, (int) obj->getProperty ("rollScaleRoot"));
            if (obj->hasProperty ("rollScaleType"))
                rollScaleType_ = juce::jlimit (0, 13, (int) obj->getProperty ("rollScaleType"));
            if (obj->hasProperty ("rollChord"))
                rollChord_ = juce::jlimit (0, 19, (int) obj->getProperty ("rollChord"));
        }

        void save() const
        {
            auto* obj = new juce::DynamicObject();
            obj->setProperty ("flagImportGaps", flagImportGaps_);
            obj->setProperty ("startupCard", startupCard_);
            obj->setProperty ("factLanguage", factLanguage_);
            obj->setProperty ("aiEndpoint", aiEndpoint_);
            obj->setProperty ("aiModel", aiModel_);
            aiKey_.save (*obj, "aiKey", aiEndpoint_);

            juce::Array<juce::var> conns;
            for (const auto& c : aiConnections_)
            {
                auto* o = new juce::DynamicObject();
                o->setProperty ("label", c.label);
                o->setProperty ("baseUrl", c.baseUrl);
                o->setProperty ("model", c.model);
                conns.add (juce::var (o));
            }
            obj->setProperty ("aiConnections", conns);

            juce::Array<juce::var> genConns;
            for (const auto& c : genConnections_)
            {
                auto* o = new juce::DynamicObject();
                o->setProperty ("label", c.label);
                o->setProperty ("baseUrl", c.baseUrl);
                o->setProperty ("model", c.model);
                genConns.add (juce::var (o));
            }
            obj->setProperty ("genConnections", genConns);
            obj->setProperty ("aiShowProcess", aiShowProcess_);
            obj->setProperty ("aiSettingsOpen", aiSettingsOpen_);
            obj->setProperty ("aiAudition", aiAudition_);
            obj->setProperty ("aiDeepThink", aiDeepThink_);
            obj->setProperty ("genEndpoint", genEndpoint_);
            obj->setProperty ("genModel", genModel_);
            genKey_.save (*obj, "genKey", genEndpoint_);
            obj->setProperty ("genMaxSeconds", genMaxSeconds_);
            obj->setProperty ("serumDir", serumDir_);
            obj->setProperty ("serum2Dir", serum2Dir_);
            obj->setProperty ("vitalDir", vitalDir_);
            obj->setProperty ("contentDir", contentDir_);
            obj->setProperty ("generatedDir", generatedDir_);
            obj->setProperty ("uiScale", uiScale_);
            obj->setProperty ("themeName", themeName_);
            obj->setProperty ("recLimitSeconds", recLimitSeconds_);
            obj->setProperty ("mascotOn", mascotOn_);
            obj->setProperty ("mascotX", mascotX_);
            obj->setProperty ("mascotY", mascotY_);
            obj->setProperty ("mascotName", mascotName_);
            obj->setProperty ("mascotScale", mascotScale_);
            obj->setProperty ("mascotMeter", mascotMeter_);
            obj->setProperty ("mascotTempo", mascotTempo_);
            obj->setProperty ("rollFlags", rollFlags_);
            obj->setProperty ("rollContrast", rollContrast_);
            obj->setProperty ("rollKeyLabels", rollKeyLabels_);
            obj->setProperty ("rollRowHeight", rollRowHeight_);
            obj->setProperty ("rollCellWidth", rollCellWidth_);
            obj->setProperty ("rollSnap", rollSnap_);
            obj->setProperty ("rollScaleRoot", rollScaleRoot_);
            obj->setProperty ("rollScaleType", rollScaleType_);
            obj->setProperty ("rollChord", rollChord_);

            const juce::File f = file();
            f.getParentDirectory().createDirectory();
            f.replaceWithText (juce::JSON::toString (juce::var (obj), false));
        }

        bool flagImportGaps_ = true;
        bool startupCard_ = true;
        juce::String factLanguage_ { "zh" };

        juce::String aiEndpoint_ { "http://127.0.0.1:8080" };
        juce::String aiModel_ { "local" };
        ProviderKey aiKey_;
        std::vector<AiConnection> aiConnections_;
        std::vector<AiConnection> genConnections_;
        bool aiShowProcess_ = true;
        bool aiSettingsOpen_ = false;
        bool aiAudition_ = true;
        bool aiDeepThink_ = false;

        juce::String genEndpoint_;
        juce::String genModel_;
        ProviderKey genKey_;
        int genMaxSeconds_ = 8;

        juce::String serumDir_;
        juce::String serum2Dir_;
        juce::String vitalDir_;
        juce::String contentDir_;   // Documents/ErraSynth unless overridden
        juce::String generatedDir_; // empty = <contentDir>/Generated

        float uiScale_ = 1.0f;   // one of kUiScales; 1.0f is the layout's own size
        //  The startup default, and the only place it lives. A fresh install (no
        //  settings file) opens on the shipped NeuLight; the compiled-in table is
        //  still reachable under its own name - see ostheme::kStockSkinName.
        juce::String themeName_ { "NeuLight" };

        // Five is the middle step, so the page opens on a length that suits a
        // phrase without being the one the user cannot extend without noticing.
        int recLimitSeconds_ = 5;

        bool mascotOn_ = true;
        int mascotX_ = -1;      // negative = never placed; the window decides
        int mascotY_ = -1;
        juce::String mascotName_ { "Default" };   // the shipped character's folder
        float mascotScale_ = 1.0f;                // one of kMascotScales; 1.0 is the designed size
        bool  mascotMeter_ = false;               // the level column beside the character
        bool  mascotTempo_ = false;               // the BPM chip on hover, and its strip

        // The piano roll's edit settings. Snap 0 = one step: the grid the page
        // has always drawn, so the model's new precision costs nothing until
        // the user asks for it. The scale is off and so is the chord stamp -
        // defaults that change nothing until they are switched on.
        int rollSnap_       = 0;
        int rollScaleRoot_  = 0;
        int rollScaleType_  = 0;
        int rollChord_      = 0;

        // The six that default on: shadow, rounded, note names, velocity, black
        // rows, beat shading - 0x3f. Invert-grid and follow-playhead start off.
        int rollFlags_ = 0x3f;
        int rollContrast_ = 1;
        int rollKeyLabels_ = 1;
        int rollRowHeight_ = 0;        // 0 = the page's own default (see kRowH)
        int rollCellWidth_ = 0;        // 0 = fit the pattern to the visible width
    };
}
