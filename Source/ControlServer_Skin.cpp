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
//   list    every slot: its short name, its group, what it paints, the colour it
//           holds now, and the sections that pin their own copy of it - plus the
//           skins this build can wear, the sections block in full, and the shape
//           half (see below) with the keys it accepts
//   get     the same values, for names the caller already has
//   set     write one slot and put the window right, live
//   setMany write a map of them (one apply, not one per colour)
//   reset   back to the stock table
//   save    write the table out as a .erratheme and wear it
//   load    wear an existing skin (the SKIN menu's pick)
//   style   the shape half alone: shape / radius / shadow / depth / lightBias /
//           light / dark, and the family (read only)
//   setStyle write any of those seven, live
//
// SECTION OVERRIDES ARE READ ONLY
//
// A skin file may carry a `sections` block: per-page copies of some slots and of
// the style, so that the dock can be darker than the page it sits on. They beat
// the global table for the pixels inside that section, and until now nothing
// outside the window said so - a caller writing accentOsc saw `applied: 1` and no
// change in the dock. `list` now names them on the slot (`overriddenIn`) and as a
// block (`sections`), and the write replies say which of the slots or keys they
// just wrote were pinned somewhere (`shadowed`, `pinned`). Writing one is still a
// file edit followed by `load`, on purpose: a section written over a socket would
// make the running window and the saved file disagree about which sections exist.
//
// THE SHAPE HALF
//
// A skin is two things, and a colour table is only one of them. The other is the
// `style` block: whether surfaces are lit at all, how round they are, and - the
// one that decides whether a dark skin is possible - what colour the highlight and
// the shadow are. Until this family had `style`/`setStyle`, those seven values
// could only be reached by hand-editing a .erratheme and restarting, so "make it
// dark" produced a dark page under a white highlight, which does not read as a
// style but as a rendering fault. Measured on the shipped NeuLight: `light` is
// #ffffff and `depth` is 3, and no list of 59 colours says so.
//
// `font` is the eighth key in the file and is deliberately not writable here: the
// family is resolved once, while the window is built (UiFont.h), so a write would
// store a value nothing reads until the next launch. It is reported and refused
// by name rather than silently kept.
//
// The names are osui::skinSlotItems() - the same ones the designer's grid and
// ERRA_SYNTH_SKIN_EDIT use, through the same lookup (skinSlotIndex), so there is
// exactly one spelling of "which slot is osc2" in the codebase. `use` rides along
// because it is the one field that turns a name from a guess into a decision: a
// model told to darken the window has no other way to know that pageBg is the
// biggest surface and bodyText is what the words are drawn in.
//
// THREADING
//
// The table is global and a write to it is a four-byte store, but *applying* it
// is not: ErraSynthEditor::applySkinChange walks live components on the message
// thread. This handler runs on the socket thread (or the AI page's worker),
// which is why every write goes through errasynth_control::onMessageThread - the
// same helper ControlServer_Match.cpp and ControlServer_Pattern.cpp use, with the
// same timeout. Reads go straight through: only the message thread writes, and a
// concurrent read of an atomic-sized value is not a race worth a round trip.
//
// NO WINDOW, STILL A TABLE
//
// A host can hold an instance with no editor on screen. `set` then writes the
// table - it is what the next window will paint - and the reply says
// windowOpen:false, so a caller can tell "it is on screen" from "it will be".
// `save` and `load` have no such fallback: both belong to an editor (the save
// moves the loader's name and the menu; the load re-colours a tree), so they
// refuse with a reason instead of half-working.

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

    // A style value as JSON. juce::var has no nlohmann conversion and the shapes
    // here are fixed (one enum string, six numbers), so the cast is spelled out
    // rather than templated.
    Json varToJson (const juce::var& v)
    {
        if (v.isString()) return v.toString().toStdString();
        if (v.isBool())   return (bool) v;
        return (double) v;
    }

    // Which sections carry their own copy of a slot.
    //
    // A section override beats the global table for the pixels inside that
    // section, and it is invisible in `slots` by construction - the table only
    // ever holds the current global value. Naming the sections here is what turns
    // "I set accentOsc and the dock did not move" from a mystery into a fact the
    // caller can read and work around (write the section's own copy through the
    // skin file, or accept that section as an exception).
    Json overriddenIn (int slot)
    {
        int n = 0;
        const auto* keys = ostheme::sectionKeys (n);
        Json out = Json::array();
        for (int i = 0; i < n; ++i)
            if (ostheme::sections()[(std::size_t) keys[i].id]
                    .colours[(std::size_t) slot] != 0)
                out.push_back (keys[i].key);
        return out;
    }

    // One section that the loaded skin overrides, in the file's own spelling.
    //
    // Only the style keys that actually differ from the global are listed: the
    // section's copy is the *resolved* struct, so a key it named with the value
    // the global already had is not a difference and would read as noise.
    Json sectionView (const ostheme::SectionKey& key)
    {
        const auto& sec  = ostheme::sections()[(std::size_t) key.id];
        const auto& base = ostheme::baseStyle();

        Json colours = Json::object();
        for (const auto& item : osui::skinSlotItems())
            if (sec.colours[(std::size_t) item.slot] != 0)
                colours[item.name.toStdString()] =
                    ostheme::hexOf (juce::Colour (sec.colours[(std::size_t) item.slot]))
                        .toStdString();

        Json style = Json::object();
        if (sec.hasStyle)
            for (int k = 0; k < (int) ostheme::StyleKey::count; ++k)
            {
                const auto sk = (ostheme::StyleKey) k;
                if (sk == ostheme::StyleKey::font)
                    continue;
                const auto v = ostheme::styleValue (sec.style, sk);
                if (v != ostheme::styleValue (base, sk))
                    style[ostheme::styleKeyName (sk)] = varToJson (v);
            }

        Json o;
        o["section"] = key.key;
        if (! colours.empty()) o["colours"] = colours;
        if (! style.empty())   o["style"]   = style;
        return o;
    }

    // Sections whose own style still disagrees with the global after a write.
    //
    // `patchBaseStyle` carries the copies that inherited the key and leaves the
    // ones that named their own value, which is the right rule but an invisible
    // one: the reply would otherwise say "3 applied" while the dock's radius sat
    // where the file put it. Read after the write, so this compares the new
    // global against what each section ended up with.
    Json pinnedSections (const juce::Array<ostheme::StyleKey>& keys)
    {
        int n = 0;
        const auto* sk = ostheme::sectionKeys (n);
        const auto& base = ostheme::baseStyle();

        Json out = Json::object();
        for (int i = 0; i < keys.size(); ++i)
        {
            const auto k = keys[i];
            Json names = Json::array();
            for (int s = 0; s < n; ++s)
            {
                const auto& sec = ostheme::sections()[(std::size_t) sk[s].id];
                if (sec.hasStyle && ostheme::styleValue (sec.style, k) != ostheme::styleValue (base, k))
                    names.push_back (sk[s].key);
            }
            if (! names.empty())
                out[ostheme::styleKeyName (k)] = names;
        }
        return out;
    }

    // One slot as a caller sees it.
    //
    // `id` is the table index, which is also the ColorId - they are the same
    // number by construction (SkinDesigner.h), and printing it lets a caller use
    // it as a stable handle if it prefers one.
    Json slotView (const osui::SkinSlotItem& item)
    {
        const auto c = ostheme::table()[(std::size_t) item.slot];

        Json o { { "name",  item.name.toStdString() },
                 { "id",    item.slot },
                 { "group", groupOf (item.slot) },
                 { "use",   item.use.toStdString() },
                 { "value", ostheme::hexOf (c).toStdString() } };

        // Absent when nothing overrides it, so the common case stays 59 short
        // lines rather than 59 lines with an empty array each.
        auto over = overriddenIn (item.slot);
        if (! over.empty())
            o["overriddenIn"] = over;

        return o;
    }

    // ---- the shape half -----------------------------------------------------
    //
    // Read straight from baseStyle() rather than through a message-thread hop, for
    // the reason the colour reads are: only the message thread writes, and every
    // field but `font` is a float or a colour - twenty-odd bytes that a caller
    // either sees whole or does not. `font` is a String, so it would be the one
    // field worth a hop; it is also the one field nothing here writes (see
    // setStyle below), which is what makes reading it safe.
    Json styleView()
    {
        const auto& s = ostheme::baseStyle();

        Json o;
        o["shape"]     = s.neu ? "neu" : "flat";
        o["radius"]    = (double) s.radius;
        o["shadow"]    = (double) s.shadow;
        o["depth"]     = (double) s.depth;
        o["lightBias"] = (double) s.lightBias;
        o["light"]     = ostheme::hexOf (s.neuLight).toStdString();
        o["dark"]      = ostheme::hexOf (s.neuDark).toStdString();
        o["font"]      = s.font.toStdString();
        return o;
    }

    // What a caller may write, in the shape `slots` already gives the colours.
    //
    // The `use` lines are not decoration: the difference between `shadow` and
    // `depth` is "how far it spreads" against "how dark it is", and a model that
    // has to guess between them will darken a light skin until it looks broken.
    // `range` is taken from ostheme::styleKeyRange, which is the same table
    // setStyleKey clamps to - one definition, so a documented bound and an
    // enforced one cannot disagree.
    Json styleKeysView()
    {
        Json keys = Json::array();

        auto numbers = [&keys] (ostheme::StyleKey k, const char* use)
        {
            float lo = 0.0f, hi = 0.0f;
            ostheme::styleKeyRange (k, lo, hi);
            keys.push_back (Json { { "key",  ostheme::styleKeyName (k) },
                                   { "type", "number" },
                                   { "range", Json::array ({ (double) lo, (double) hi }) },
                                   { "use",  use } });
        };

        keys.push_back (Json {
            { "key",   "shape" },
            { "type",  "enum" },
            { "range", Json::array ({ "neu", "flat" }) },
            { "use",   "the lighting model. neu shades a surface with a light source at "
                       "the top left instead of outlining it; flat draws plain borders. "
                       "Set flat before darkening anything: a white highlight on a dark "
                       "surface reads as a rendering fault, not as a style." } });

        numbers (ostheme::StyleKey::radius,    "corner radius of panels and controls, px");
        numbers (ostheme::StyleKey::shadow,    "how far the soft shading spreads, px");
        numbers (ostheme::StyleKey::depth,     "how dark the shading is, as a multiplier on "
                                               "each primitive's peak alpha. 1..4 is the "
                                               "useful range on a light surface; 0 erases "
                                               "the lighting model and nothing reads as "
                                               "raised or pressed any more");
        numbers (ostheme::StyleKey::lightBias, "where the light sits: 0 = straight above "
                                               "(shadow directly under), 1 = 45 degrees "
                                               "from the top left");

        keys.push_back (Json {
            { "key",  "light" },
            { "type", "colour" },
            { "use",  "the highlight: the top-left edge of every raised surface. On a dark "
                      "skin this is the one value that cannot stay white" } });

        keys.push_back (Json {
            { "key",  "dark" },
            { "type", "colour" },
            { "use",  "the shadow: the bottom-right edge of every raised surface" } });

        keys.push_back (Json {
            { "key",      "font" },
            { "type",     "string" },
            { "readOnly", true },
            { "use",      "the typeface family, as an id from this build's own table. "
                          "Resolved while the window is built, so it cannot change live: "
                          "save the skin and load it back to wear a different one" } });

        return keys;
    }
}

juce::String ControlServer::handleSkin (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());
    if (cmd != "skin")
        return {};

    const std::string action = request.value ("action", std::string ("list"));
    const auto& skinsDir = ErraSynthAudioProcessor::erraSynthSkinsDir();
    auto* editor = dynamic_cast<ErraSynthEditor*> (processor.getActiveEditor());

    // ---- list ---------------------------------------------------------------
    //
    // Everything a caller needs to write a skin without opening a header: the 59
    // names, what each paints, what it holds now, which skin they came from, where
    // the folder is, and which names exist. One round trip on purpose - a
    // generator that has to ask three times is a generator that will guess at
    // least once.
    if (action == "list")
    {
        Json slots = Json::array();
        for (const auto& item : osui::skinSlotItems())
            slots.push_back (slotView (item));

        Json names = Json::array();
        for (const auto& s : ostheme::listSkins (skinsDir))
            names.push_back (s.toStdString());

        // The sections this skin overrides, and what each of them pins.
        //
        // Read only, and deliberately so: a section override is part of the file
        // format, not of the live session, and writing one over a socket would
        // mean the running window and the saved file disagree about which
        // sections exist. A caller that needs to change one edits `sections` in
        // the .erratheme and loads it back - `save` then `load` already round
        // trips it, and `sectionsInUse` says whether the file needs the block at
        // all.
        int secCount = 0;
        const auto* secKeys = ostheme::sectionKeys (secCount);
        Json secs = Json::array();
        for (int i = 0; i < secCount; ++i)
        {
            const auto& sec = ostheme::sections()[(std::size_t) secKeys[i].id];
            bool any = sec.hasStyle;
            for (std::size_t c = 0; c < ostheme::kColorCount && ! any; ++c)
                if (sec.colours[c] != 0)
                    any = true;
            if (any)
                secs.push_back (sectionView (secKeys[i]));
        }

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
        // Present even when zero: "this skin overrides no section" is the answer
        // to "why does every one of my writes land everywhere", and a missing key
        // would read as "unknown" instead.
        b["sectionsInUse"] = ostheme::sectionsInUse();
        if (! secs.empty())
            b["sections"] = secs;
        // The shape half rides along here rather than behind its own action,
        // because every caller that starts from `list` is about to decide what to
        // write, and "what is the window shaped like" is part of that decision -
        // a dark page under a white 45-degree highlight is the one thing a colour
        // list cannot show.
        b["style"] = styleView();
        b["styleKeys"] = styleKeysView();
        return reply (b, envelope);
    }

    // ---- get ----------------------------------------------------------------
    // `name` accepts a string as well as `names` accepting an array, because a
    // model that wants one value writes the obvious thing and should not be told
    // to wrap it.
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
        // Always, not only for a caller that asked: the undo snapshot is taken
        // from this reply (AiProviderProtocol::attachSkin), and a style that
        // changed without being in the snapshot is a change the undo button
        // cannot take back.
        b["style"] = styleView();
        if (! missing.empty())
            b["missing"] = missing;
        return reply (b, envelope);
    }

    // ---- style --------------------------------------------------------------
    // The shape half on its own, for a caller that wants to know how the window is
    // shaped without reading 59 colours to find out.
    if (action == "style")
    {
        Json b;
        b["style"] = styleView();
        b["keys"]  = styleKeysView();
        b["windowOpen"] = editor != nullptr;
        return reply (b, envelope);
    }

    // ---- setStyle -----------------------------------------------------------
    //
    // The shape half, written live. Values are checked against a *copy* of the
    // struct first, so a batch with one bad key does not leave the style half
    // written: the editor only ever sees values that already landed in a probe.
    //
    // Out of range is refused rather than clamped. The file parser clamps - a
    // skin on disk was written by someone who is not there to answer - but a
    // caller over a socket is, and `depth` silently becoming 6 would make a
    // model believe it had darkened something it had not.
    if (action == "setStyle")
    {
        Json pairs = Json::object();

        if (request.count ("key") && request["key"].is_string())
            pairs[request["key"].get<std::string>()] = request.value ("value", Json());
        else if (request.count ("values") && request["values"].is_object())
            pairs = request["values"];
        else
            return fail ("setStyle needs 'values' as an object of style key -> value, "
                         "or 'key' together with 'value'. action=style lists the keys");

        juce::Array<ostheme::StyleKey> keys;
        juce::Array<juce::var> values;
        Json rejected = Json::object();
        Json unknown  = Json::array();

        auto probe = ostheme::baseStyle();

        for (auto it = pairs.begin(); it != pairs.end(); ++it)
        {
            const juce::String name (it.key());
            const auto k = ostheme::styleKeyFromName (name);

            if (k == ostheme::StyleKey::count)
            {
                unknown.push_back (it.key());
                continue;
            }

            if (k == ostheme::StyleKey::font)
            {
                rejected[it.key()] = "read only: the family is resolved while the window "
                                     "is built. Save the skin and load it back to change it.";
                continue;
            }

            juce::var v;
            if (it.value().is_string())
                v = juce::var (juce::String (it.value().get<std::string>()));
            else if (it.value().is_number())
                v = juce::var (it.value().get<double>());
            else
            {
                rejected[it.key()] = "a style value is a string or a number";
                continue;
            }

            // Range first, so the reason names the bound instead of "not a value
            // this key takes" - which is what a clamp would have let through.
            float lo = 0.0f, hi = 0.0f;
            if (ostheme::styleKeyRange (k, lo, hi))
            {
                const auto d = (double) v;
                if (d < (double) lo || d > (double) hi)
                {
                    rejected[it.key()] = ("out of range: "
                        + juce::String ((int) lo) + ".." + juce::String ((int) hi))
                            .toStdString();
                    continue;
                }
            }

            if (! ostheme::setStyleKey (probe, k, v))
            {
                rejected[it.key()] = (k == ostheme::StyleKey::shape)
                                         ? "shape is \"neu\" or \"flat\""
                                         : "not a value this key takes (see action=style)";
                continue;
            }

            keys.add (k);
            values.add (v);
        }

        int applied = 0;

        if (! keys.isEmpty())
        {
            if (editor != nullptr)
            {
                if (! onMessageThread ([&] { applied = editor->applySkinStyle (keys, values); }))
                    return fail ("the editor did not answer in time");
            }
            else
            {
                // No window: the shape is still what the next window is built with,
                // so the write lands and the reply says windowOpen:false - the same
                // half-landing `set` does. There is no tree to apply to.
                for (int i = 0; i < keys.size(); ++i)
                    if (ostheme::patchBaseStyle (keys[i], values[i]))
                        ++applied;
            }
        }

        Json b;
        b["applied"] = applied;
        b["windowOpen"] = editor != nullptr;
        b["skin"] = ostheme::loadedName().toStdString();
        b["style"] = styleView();             // what it is now, not what was asked
        // The sections that read their shape from the file rather than from this
        // call. Same reason as `shadowed` on the colour path: `applied` counts the
        // keys that landed, and this says where the pixels did not follow.
        if (! keys.isEmpty())
        {
            auto pinned = pinnedSections (keys);
            if (! pinned.empty())
                b["pinned"] = pinned;
        }
        if (! rejected.empty())
            b["rejected"] = rejected;
        if (! unknown.empty())
            b["unknown"] = unknown;
        if (! rejected.empty() || ! unknown.empty() || applied != keys.size())
        {
            b["ok"] = false;
            b["message"] = "some style keys were not applied";
        }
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
                if (! onMessageThread ([&] { problem = editor->applySkinColours (names, colours); }))
                    return fail ("the editor did not answer in time");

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
        // A slot that a section pins did not reach the pixels there, even though
        // `applied` counted it - the write did land in the table. Saying so at
        // write time is the only moment a caller can do anything about it; the
        // same fact buried in `list` is one they would have to have thought to
        // ask for before writing.
        Json shadowed = Json::object();
        for (const auto& name : names)
        {
            const int slot = osui::skinSlotIndex (name);
            if (slot < 0)
                continue;
            auto over = overriddenIn (slot);
            if (! over.empty())
                shadowed[name.toStdString()] = over;
        }
        if (! shadowed.empty())
            b["shadowed"] = shadowed;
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
        {
            if (! onMessageThread ([&] { ostheme::resetToDefaults(); editor->reapplySkin(); }))
                return fail ("the editor did not answer in time");
        }
        else
        {
            ostheme::resetToDefaults();
        }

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

        if (editor == nullptr)
            return fail ("no editor window: saving a skin also makes it the one this "
                         "window wears, which needs a window");

        const auto name = juce::String (request["name"].get<std::string>());
        const auto author = request.count ("author") && request["author"].is_string()
                                ? juce::String (request["author"].get<std::string>())
                                : juce::String();
        const auto description = request.count ("description") && request["description"].is_string()
                                     ? juce::String (request["description"].get<std::string>())
                                     : juce::String();

        juce::String problem;
        if (! onMessageThread ([&] { problem = editor->saveSkinAs (name, author, description); }))
            return fail ("the editor did not answer in time");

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

        if (editor == nullptr)
            return fail ("no editor window: a skin is only applied to a window");

        const auto name = juce::String (request["name"].get<std::string>());

        juce::String problem;
        if (! onMessageThread ([&] { problem = editor->selectSkin (name); }))
            return fail ("the editor did not answer in time");

        if (problem.isNotEmpty())
            return fail (problem);

        Json b;
        b["skin"] = ostheme::loadedName().toStdString();
        // "The skin loaded" and "the skin's sections loaded" are two different
        // questions, and this is the one that answers why the dock still looks
        // like the dock. Reading it here rather than making the caller ask `list`
        // keeps the diagnostic on the reply that could have gone wrong.
        b["sectionsInUse"] = ostheme::sectionsInUse();
        return reply (b, envelope);
    }

    return fail ("unknown skin action: " + juce::String (action)
                 + " (list, get, set, setMany, reset, save, load, style, setStyle)");
}
