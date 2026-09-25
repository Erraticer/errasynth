#pragma once
#include <juce_core/juce_core.h>

// Where the editor keeps the few choices a user makes about the editor itself.
//
// There was no such place before this: nothing in the tree persisted a UI
// preference, so the first one to need it would have had to invent a file. One
// small JSON document under %APPDATA%/OpenSynth/settings.json is that place, and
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
    class UiSettings
    {
    public:
        static UiSettings& get()
        {
            static UiSettings instance;
            return instance;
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

        static juce::File file()
        {
            return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                       .getChildFile ("OpenSynth")
                       .getChildFile ("settings.json");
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
        }

        void save() const
        {
            auto* obj = new juce::DynamicObject();
            obj->setProperty ("flagImportGaps", flagImportGaps_);

            const juce::File f = file();
            f.getParentDirectory().createDirectory();
            f.replaceWithText (juce::JSON::toString (juce::var (obj), false));
        }

        bool flagImportGaps_ = true;
    };
}
