// The skin's command family: read the colour slots, write one or many, save the
// table as a .erratheme, and wear a different one.
//
// WHY THIS IS A COMMAND FAMILY AND NOT A FILE FORMAT
//
// A .erratheme is a JSON document in Documents/ErraSynth/Skins, so a program
// could always edit one. What it could not do was see the result: the file is
// read at launch (ErraSynthSkinBootstrap) or when the SKIN menu is used, and
// nothing outside the window could say "apply it now". Worse, the thing a
// generator most needs - the list of names it is allowed to write - lived only in
// Theme.h and the designer's grid, so a script was writing a format it had to
// reverse-engineer.
//
// So the family is exposed at the level the *editor* works at, not the level a
// file works at:
//
//   list    every slot: its short name, its group, and the colour it holds now
//   get     the same, for names the caller already has
//   set     write one slot and put the window right, live
//   setMany write a map of them (one apply, not one per colour)
//   reset   back to the stock table
//   save    write the table out as a .erratheme and wear it
//   load    wear an existing skin (the SKIN menu's pick)
//
// The names are osui::skinSlotItems() - the same ones the designer's grid and
// ERRA_SYNTH_SKIN_EDIT use, through the same lookup (skinSlotIndex), so there is
// exactly one spelling of "which slot is osc2" in the codebase.
//
// THREADING
//
// The table is global and a write to it is a four-byte store, but *applying* it
// is not: ErraSynthEditor::applySkinChange walks live components on the message
// thread. This handler therefore runs on the socket thread (or the AI page's
// worker) and marshals every write onto the message thread, waiting for it -
// the same shape ControlServer_Pattern.cpp uses for the piano roll, and for the
// same reason. Reads go straight through: only the message thread reads the
// table, and a concurrent read of an atomic-sized value is not a race worth a
// round trip.
//
// NO WINDOW, STILL A TABLE
//
// A host can hold an instance with no editor on screen. In that case the colours
// still land in the table - it is what the next window (and the next launch's
// "unsaved skin" state) will paint - and the reply says appliedToWindow false so
// a caller can tell "it is on screen" from "it will be".

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"
#include "ui/ErraSynthEditor.h"
#include "ui/SkinDesigner.h"        // osui::skinSlotItems / skinSlotIndex
#include "ui/Theme.h"               // ostheme::table, colourFromVar, writeFile
#include "ui/UiSettings.h"

#include <string>

using namespace errasynth_control;

namespace
{
    ErraSynthEditor* editorOf (ErraSynthAudioProcessor& p)
    {
        return dynamic_cast<ErraSynthEditor*> (p.getActiveEditor());
    }

    // Runs `fn` on the message thread, from wherever this is, and does not return
    // until it has run.
    //
    // The caller check is not defensive decoration: this handler is reached from
    // the socket thread and from the AI page's worker, but a probe or a future
    // command could reach it from the message thread itself, and callAsync plus
    // wait would then deadlock on the queue it is standing in.
    template <typename Fn>
    void onMessageThread (Fn&& fn)
    {
        if (juce::MessageManager::existsAndIsCurrentThread())
        {
            fn();
            return;
        }

        juce::WaitableEvent done;
        juce::MessageManager::callAsync ([&fn, &done]() mutable
        {
            fn();
            done.signal();
        });
        done.wait();
    }

    // What a colour may look like on the wire, in one place so `set` and
    // `setMany` cannot accept different spellings.
    //
    //   "#aarrggbb" | "#rrggbb"   the file format's own spelling
    //   [r, g, b] | [r, g, b, a]  integers 0..255, alpha last
    //   0xAARRGGBB                the number the table actually stores
    //
    // A name ("red") is deliberately not supported: the palette a model should
    // use is the one it can read back from `list`, and inventing names here would
    // be a second vocabulary beside the 59 that already exist.
    bool colourFromRequest (const Json& v, juce::Colour& out)
    {
        if (v.is_string())
            return ostheme::colourFromVar (juce::var (juce::String (v.get<std::string>())), out);

        if (v.is_array())
        {
            const auto n = v.size();
            if (n != 3 && n != 4)
                return false;

            int c[4] = { 0, 0, 0, 255 };
            for (std::size_t i = 0; i < n; ++i)
            {
                if (! v[i].is_number())
                    return false;
                const double d = v[i].get<double>();
                if (d < 0.0 || d > 255.0)
                    return false;
                c[i] = (int) d;
            }

            out = juce::Colour::fromRGBA ((juce::uint8) c[0], (juce::uint8) c[1],
                                          (juce::uint8) c[2], (juce::uint8) c[3]);
            return true;
        }

        if (v.is_number())
        {
            const double d = v.get<double>();
            if (d < 0.0 || d > 4294967295.0)
                return false;
            out = juce::Colour ((juce::uint32) d);
            return true;
        }

        return false;
    }

    // The three groups the file format is organised by, derived from the id.
    //
    // Derived rather than stored because Theme.h documents the order of ColorId as
    // load-bearing and it *is* the twelve-thirteen-thirty-four split the file's
    // three sections have - so the number is the authority and there is no second
    // table of group names to keep in step with it.
    const char* groupOf (int slot)
    {
        if (slot <= (int) ostheme::ColorId::arcUnselect) return "palette";
        if (slot <= (int) ostheme::ColorId::keyLabel)    return "editor";
        return "accents";
    }

    // One slot as a caller sees it.
    //
    // `id` is the table index, which is also the ColorId - they are the same
    // number by construction (SkinDesigner.h), and printing it lets a caller use
    // it as a stable handle if it prefers one. `use` is the designer's own one
    // line about what the slot paints, and it rides along because it is the one
    // thing that turns "pageBg" from a guess into a decision: a model told to
    // darken the window has no way to know that pageBg is the biggest surface and
    // bodyText is what the words are drawn in.
    Json slotView (const osui::SkinSlotItem& item)
    {
        const auto c = ostheme::table()[(std::size_t) item.slot];

        return Json { { "name",  item.name.toStdString() },
                      { "id",    item.slot },
                      { "group", groupOf (item.slot) },
                      { "use",   item.use.toStdString() },
                      { "value", ostheme::hexOf (c).toStdString() } };
    }
}

juce::String ControlServer::handleSkin (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());
    if (cmd != "skin")
        return {};

    const std::string action = request.value ("action", std::string ("list"));
    const auto& skinsDir = ErraSynthAudioProcessor::erraSynthSkinsDir();
    auto* editor = editorOf (processor);

    // ---- list ---------------------------------------------------------------
    //
    // Everything a caller needs to write a skin without opening a header: the 59
    // names, what each holds now, which skin they came from, where the folder is,
    // and which names exist. One round trip on purpose - a generator that has to
    // ask three times is a generator that will guess at least once.
    if (action == "list")
    {
        Json slots = Json::array();
        for (const auto& item : osui::skinSlotItems())
            slots.push_back (slotView (item));

        Json names = Json::array();
        for (const auto& s : ostheme::listSkins (skinsDir))
            names.push_back (s.toStdString());

        const auto wearing = ostheme::loadedName();
        const bool stock = ostheme::canonicalSkinName (wearing) == ostheme::kStockSkinName;

        Json b;
        b["skin"] = wearing.toStdString();
        // Null for the stock table: it is the table, not a file, so there is no
        // path to report and a made-up one would send a caller looking for it.
        b["file"] = stock ? Json()
                          : Json (skinsDir.getChildFile (ostheme::skinFileName (wearing))
                                          .getFullPathName().toStdString());
        b["dir"] = skinsDir.getFullPathName().toStdString();
        b["windowOpen"] = editor != nullptr;
        b["count"] = (int) slots.size();
        b["slots"] = slots;
        b["skins"] = names;
        return reply (b, envelope);
    }

    // ---- get ----------------------------------------------------------------
    // `names` accepts a string as well as an array, because a model that wants one
    // value writes the obvious thing and should not be told to wrap it.
    if (action == "get")
    {
        juce::StringArray wanted;
        if (request.count ("name") && request["name"].is_string())
            wanted.add (juce::String (request["name"].get<std::string>()));
        if (request.count ("names") && request["names"].is_array())
            for (const auto& n : request["names"])
                if (n.is_string())
                    wanted.add (juce::String (n.get<std::string>()));

        Json values = Json::object();
        Json missing = Json::array();

        if (wanted.isEmpty())
        {
            for (const auto& item : osui::skinSlotItems())
                values[item.name.toStdString()] =
                    ostheme::hexOf (ostheme::table()[(std::size_t) item.slot]).toStdString();
        }
        else
        {
            for (const auto& name : wanted)
            {
                const auto slot = osui::skinSlotIndex (name);
                if (slot < 0)
                {
                    missing.push_back (name.toStdString());
                    continue;
                }
                values[name.toStdString()] =
                        ostheme::hexOf (ostheme::table()[(std::size_t) slot]).toStdString();
            }
        }

        Json b;
        b["values"] = values;
        if (! missing.empty())
            b["missing"] = missing;
        return reply (b, envelope);
    }

    // ---- set / setMany ------------------------------------------------------
    //
    // One implementation for both: `set` is a one-entry map. Two would be two
    // places that decide when to apply, and the whole point of the batch form is
    // that six colours cost one tree walk rather than six.
    if (action == "set" || action == "setMany")
    {
        Json pairs = Json::object();

        if (action == "set")
        {
            if (! request.count ("name") || ! request["name"].is_string())
                return fail ("set needs a 'name' (see action=list for the 59)");
            pairs[request["name"].get<std::string>()] = request.value ("value", Json());
        }
        else
        {
            if (! request.count ("values") || ! request["values"].is_object())
                return fail ("setMany needs 'values' as an object of name -> colour");
            pairs = request["values"];
        }

        juce::StringArray names;
        juce::Array<juce::Colour> colours;
        Json rejected = Json::object();      // sent, but not a colour
        Json unknown = Json::array();        // a colour, but not a slot

        for (auto it = pairs.begin(); it != pairs.end(); ++it)
        {
            juce::Colour c;
            if (! colourFromRequest (it.value(), c))
            {
                rejected[it.key()] = "not a colour: send #aarrggbb, #rrggbb, [r,g,b] or 0xAARRGGBB";
                continue;
            }

            // Checked here rather than left to the editor, so that "how many
            // landed" is a number this reply can stand behind. The editor's own
            // refusal list is the same lookup; this one just needs the count.
            if (osui::skinSlotIndex (juce::String (it.key())) < 0)
            {
                unknown.push_back (it.key());
                continue;
            }

            names.add (juce::String (it.key()));
            colours.add (c);
        }

        int applied = 0;

        if (! names.isEmpty())
        {
            if (editor != nullptr)
            {
                // The window is up: its own path, which also repairs the tree and
                // repaints. This is the designer's onChanged, reached from a
                // socket.
                juce::String problem;
                onMessageThread ([&] { problem = editor->applySkinColours (names, colours); });
                applied = problem.isEmpty() ? names.size() : 0;
            }
            else
            {
                // No window. The table is still the truth for the next one to
                // appear, so the write lands and the reply says what did not.
                for (int i = 0; i < names.size(); ++i)
                {
                    const auto slot = osui::skinSlotIndex (names[i]);
                    if (slot < 0)
                        continue;
                    ostheme::table()[(std::size_t) slot] = colours[i];
                    ++applied;
                }
            }
        }

        Json b;
        b["applied"] = applied;
        b["windowOpen"] = editor != nullptr;
        b["skin"] = ostheme::loadedName().toStdString();
        if (! rejected.empty())
            b["rejected"] = rejected;
        if (! unknown.empty())
            b["unknown"] = unknown;
        if (! rejected.empty() || ! unknown.empty())
        {
            b["ok"] = false;                  // partial: the fields above say which
            b["message"] = "some colours were not applied";
        }
        return reply (b, envelope);
    }

    // ---- reset --------------------------------------------------------------
    // The stock table, not "the skin on disk". A caller undoing its own
    // experiments wants the values a fresh install has; a caller that wants a
    // named skin back uses action=load.
    if (action == "reset")
    {
        if (request.count ("names") || request.count ("name"))
        {
            // Per-slot reset is deliberately not offered: the stock values are not
            // addressable individually without a second table of defaults, and a
            // caller that wants one slot back can read it from a skin it saved.
            return fail ("reset restores the whole table; to put back one colour, "
                         "set it to the value from a saved skin or from a fresh list");
        }

        const int before = (int) osui::skinSlotItems().size();
        if (editor != nullptr)
            onMessageThread ([&] { ostheme::resetToDefaults(); editor->reapplySkin(); });
        else
            ostheme::resetToDefaults();

        Json b;
        b["reset"] = before;
        b["windowOpen"] = editor != nullptr;
        return reply (b, envelope);
    }

    // ---- save ---------------------------------------------------------------
    // The table as a file, wearing it afterwards. This is the one command that
    // puts something on disk, and it refuses the stock name for the reason the
    // designer does: applyByName answers that name from the table and would never
    // open the file, so a skin saved under it is a skin nobody can pick again.
    if (action == "save")
    {
        if (! request.count ("name") || ! request["name"].is_string())
            return fail ("save needs a 'name' - the name the SKIN menu will list");

        const auto name = juce::String (request["name"].get<std::string>());
        const auto author = request.count ("author") && request["author"].is_string()
                                ? juce::String (request["author"].get<std::string>())
                                : juce::String();
        const auto description = request.count ("description") && request["description"].is_string()
                                     ? juce::String (request["description"].get<std::string>())
                                     : juce::String();

        juce::String problem = "the window is closed, so there is nothing to save";
        if (editor != nullptr)
            onMessageThread ([&] { problem = editor->saveSkinAs (name, author, description); });

        if (problem.isNotEmpty())
            return fail (problem);

        Json b;
        b["name"] = ostheme::loadedName().toStdString();
        b["file"] = skinsDir.getChildFile (ostheme::skinFileName (ostheme::loadedName()))
                            .getFullPathName().toStdString();
        return reply (b, envelope);
    }

    // ---- load ---------------------------------------------------------------
    // The SKIN menu's pick. Refusals come back with the loader's own reason
    // (missing / not JSON / not an erratheme / newer version), which is the text
    // the menu would have shown.
    if (action == "load")
    {
        if (! request.count ("name") || ! request["name"].is_string())
            return fail ("load needs a 'name' (see action=list for the names this build can see)");

        const auto name = juce::String (request["name"].get<std::string>());

        juce::String problem = "the window is closed, so no skin can be applied";
        if (editor != nullptr)
            onMessageThread ([&] { problem = editor->selectSkin (name); });

        if (problem.isNotEmpty())
            return fail (problem);

        Json b;
        b["skin"] = ostheme::loadedName().toStdString();
        return reply (b, envelope);
    }

    return fail ("unknown skin action: " + juce::String (action)
                 + " (list, get, set, setMany, reset, save, load)");
}
