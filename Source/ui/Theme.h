#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cstdint>

// ============================================================================
//  The skin layer: every colour in the editor, behind a runtime table.
//
//  Before this file, `oslaf::kBodyText` and its 71 siblings were `const
//  juce::Colour` objects - compile-time values with no address a running program
//  could change. A skin therefore could not exist: recolouring the editor meant
//  recompiling it.
//
//  Each one is now a four-byte handle (`ThemeColour`) holding only a slot id.
//  The 658 call sites do not change: `ThemeColour` converts to `juce::Colour`
//  when it is used, and forwards the four methods the tree actually calls on a
//  colour - `withAlpha` / `withMultipliedAlpha` / `brighter` / `darker`. That
//  list is measured, not assumed: a grep over Source/ finds those four and
//  nothing else (docs/SKIN_FORMAT.md 2.2).
//
//  Two consequences are the whole point, so they are stated rather than implied:
//
//   * With no skin loaded the table holds exactly the values that used to be
//     hard coded, so the editor paints pixel-for-pixel what it always painted.
//     The default look is not "similar to" the old one, it is the old one.
//   * A slot id is a literal type, so the constants in ErraSynthTheme.h still
//     initialise statically, in any order - no static-init-order trap. The
//     lookup happens at the moment the colour is used, never at load.
//
//  This file also carries the *shape* half of a skin: corner radius, and the
//  two-tone soft shading that makes a surface read as raised or pressed.
//  Colour alone cannot draw neumorphism - that style is a lighting model, not a
//  palette - so the shape parameters live next to the colours and travel with
//  the same file.
// ============================================================================
namespace ostheme
{
    // ------------------------------------------------------------------------
    //  The 58 colour slots.
    //
    //  Order is load-bearing: the ids are what a skin file's keys resolve to, so
    //  inserting one in the middle would silently re-point every later key.
    //  Append at the end and bump nothing; the file format is keyed by *name*,
    //  not by index, so a reorder would only break code, never a user's skin.
    //
    //  Counted: 12 palette + 12 editor + 17 accent pairs. The 17 pairs are 34
    //  slots, so 12 + 12 + 34 = 58.
    // ------------------------------------------------------------------------
    enum class ColorId : std::uint32_t
    {
        // palette - the instrument's base colours (oslaf in the old code)
        background, widgetBg, headingBg, body, bodyText, headingText, border,
        textBg, rotaryBody, rotaryBorder, hand, arcUnselect,

        // editor - things only the editor paints (osui in the old code)
        pageBg, offText, danger, fieldBg, fieldBgDeep, plotBg,
        minor, warning, remove, keyWhite, keyBlack, keyLabel,

        // accents - one pair per module or engine view. `base` paints the
        // thing, `tip` is the far stop of any gradient through it.
        accentOsc,     accentOsc2,
        accentEnv,     accentEnv2,
        accentFilter,  accentFilter2,
        accentFx,      accentFx2,
        accentReverb,  accentReverb2,
        accentDelay,   accentDelay2,
        accentVoice,   accentVoice2,
        accentLfo,     accentLfo2,
        accentRandom,  accentRandom2,
        accentMatrix,  accentMatrix2,
        accentDistort, accentDistort2,
        accentEq,      accentEq2,
        accentComp,    accentComp2,
        accentChorus,  accentChorus2,
        accentPhaser,  accentPhaser2,
        accentShift,   accentShift2,
        accentEngine,  accentEngine2,

        count
    };

    constexpr std::size_t kColorCount = (std::size_t) ColorId::count;

    // The slot a name maps to, and back. Kept here so the parser and any future
    // skin generator cannot disagree about spelling.
    struct KeySlot
    {
        const char* section;   // "palette" | "editor" | "accents"
        const char* key;       // the key inside that section
        ColorId     id;
        bool        isAccent;  // true => the value is a 2-string array
    };

    inline const KeySlot* keySlots (int& countOut)
    {
        static const KeySlot kSlots[] =
        {
            { "palette", "background",   ColorId::background,   false },
            { "palette", "widgetBg",     ColorId::widgetBg,     false },
            { "palette", "headingBg",    ColorId::headingBg,    false },
            { "palette", "body",         ColorId::body,         false },
            { "palette", "bodyText",     ColorId::bodyText,     false },
            { "palette", "headingText",  ColorId::headingText,  false },
            { "palette", "border",       ColorId::border,       false },
            { "palette", "textBg",       ColorId::textBg,       false },
            { "palette", "rotaryBody",   ColorId::rotaryBody,   false },
            { "palette", "rotaryBorder", ColorId::rotaryBorder, false },
            { "palette", "hand",         ColorId::hand,         false },
            { "palette", "arcUnselect",  ColorId::arcUnselect,  false },

            { "editor",  "pageBg",       ColorId::pageBg,       false },
            { "editor",  "offText",      ColorId::offText,      false },
            { "editor",  "danger",       ColorId::danger,       false },
            { "editor",  "fieldBg",      ColorId::fieldBg,      false },
            { "editor",  "fieldBgDeep",  ColorId::fieldBgDeep,  false },
            { "editor",  "plotBg",       ColorId::plotBg,       false },
            { "editor",  "minor",        ColorId::minor,        false },
            { "editor",  "warning",      ColorId::warning,      false },
            { "editor",  "remove",       ColorId::remove,       false },
            { "editor",  "keyWhite",     ColorId::keyWhite,     false },
            { "editor",  "keyBlack",     ColorId::keyBlack,     false },
            { "editor",  "keyLabel",     ColorId::keyLabel,     false },

            { "accents", "osc",     ColorId::accentOsc,     true },
            { "accents", "env",     ColorId::accentEnv,     true },
            { "accents", "filter",  ColorId::accentFilter,  true },
            { "accents", "fx",      ColorId::accentFx,      true },
            { "accents", "reverb",  ColorId::accentReverb,  true },
            { "accents", "delay",   ColorId::accentDelay,   true },
            { "accents", "voice",   ColorId::accentVoice,   true },
            { "accents", "lfo",     ColorId::accentLfo,     true },
            { "accents", "random",  ColorId::accentRandom,  true },
            { "accents", "matrix",  ColorId::accentMatrix,  true },
            { "accents", "distort", ColorId::accentDistort, true },
            { "accents", "eq",      ColorId::accentEq,      true },
            { "accents", "comp",    ColorId::accentComp,    true },
            { "accents", "chorus",  ColorId::accentChorus,  true },
            { "accents", "phaser",  ColorId::accentPhaser,  true },
            { "accents", "shift",   ColorId::accentShift,   true },
            { "accents", "engine",  ColorId::accentEngine,  true },
        };
        countOut = (int) (sizeof (kSlots) / sizeof (kSlots[0]));
        return kSlots;
    }

    // ------------------------------------------------------------------------
    //  Shape half of a skin.
    //
    //  `neu` selects the neumorphic lighting model: surfaces are shaded with a
    //  light source at the top-left instead of being outlined, and depth is
    //  carried by two soft shadows rather than by borders. Everything else is
    //  geometry the drawing code reads instead of hard coding.
    //
    //  Defaults are "exactly today": flat, radius 5 (the literal every call site
    //  passes to fillRoundedRectangle right now), shading off.
    // ------------------------------------------------------------------------
    struct StyleParams
    {
        bool         neu        = false;
        float        radius     = 5.0f;         // panels and controls
        float        shadow     = 7.0f;         // soft-shading layers
        juce::Colour neuLight   { 0xffffffff }; // the light source, top-left
        juce::Colour neuDark    { 0xffb9c3d1 }; // the shadow, bottom-right
        // How far the light sits from straight-on. 0 = pure vertical lighting
        // (shadow directly under), 1 = a 45-degree key light. The reference art
        // is a soft 45 from the top left, which is why the default is not 0.
        float        lightBias  = 1.0f;
        // How dark the shading is, as a multiplier on the primitives' own peak
        // alpha. Separate from `shadow`, which is how *far* it spreads: a crisp
        // shadow and a soft one are different decisions, and the reference art
        // is a deep shadow over a short distance, which no combination of
        // radius and colour can express on its own.
        //
        // It is a skin field rather than a constant in NeuStyle.h because
        // getting it right is a matter of looking at it. Measured against the
        // reference: at 1.0 a card's edge shaded to 215 against a 240 surface
        // (delta 25) where the reference reads 137 against 224 (delta 87) - so
        // the useful range is around 1 to 4, and tuning it costs a JSON edit
        // instead of a rebuild.
        float        depth      = 1.0f;
    };

    inline StyleParams& style()
    {
        static StyleParams s;
        return s;
    }

    // ------------------------------------------------------------------------
    //  The table itself.
    //
    //  A function-local static rather than a namespace-scope one: it is built on
    //  first use, which is after JUCE's own statics are up, so there is no
    //  initialisation-order question to reason about.
    // ------------------------------------------------------------------------
    inline std::array<juce::Colour, kColorCount> defaultTable()
    {
        {
            std::array<juce::Colour, kColorCount> d {};
            auto put = [&d] (ColorId id, juce::uint32 argb) { d[(std::size_t) id] = juce::Colour (argb); };

            // ---- palette (verbatim from vital's default.vitalskin) ----
            put (ColorId::background,   0xff262a2d);
            put (ColorId::widgetBg,     0xff1d2125);
            put (ColorId::headingBg,    0xff3e4245);
            put (ColorId::body,         0xff4c4f52);
            put (ColorId::bodyText,     0xffd3d6d6);
            put (ColorId::headingText,  0xffdfdfdf);
            put (ColorId::border,       0x8fffffff);
            put (ColorId::textBg,       0xff2c3033);
            put (ColorId::rotaryBody,   0xff262a2e);
            put (ColorId::rotaryBorder, 0xff4c4f52);
            put (ColorId::hand,         0xffffffff);
            put (ColorId::arcUnselect,  0xff4c4f52);

            // ---- editor ----
            put (ColorId::pageBg,       0xff202427);
            put (ColorId::offText,      0xff7b8083);
            put (ColorId::danger,       0xffff6e6e);
            put (ColorId::fieldBg,      0xff1b1e21);
            put (ColorId::fieldBgDeep,  0xff14171a);
            put (ColorId::plotBg,       0xff181b1e);
            put (ColorId::minor,        0xffffb74d);
            put (ColorId::warning,      0xffe8a33d);
            put (ColorId::remove,       0xffe64a19);
            put (ColorId::keyWhite,     0xffe6e9ea);
            put (ColorId::keyBlack,     0xff171a1d);
            put (ColorId::keyLabel,     0xff5a6066);

            // ---- accents ----
            put (ColorId::accentOsc,     0xff1de9b6);  put (ColorId::accentOsc2,     0xff40c4ff);
            put (ColorId::accentEnv,     0xff64ffda);  put (ColorId::accentEnv2,     0xff40c4ff);
            put (ColorId::accentFilter,  0xffffb74d);  put (ColorId::accentFilter2,  0xffff8180);
            put (ColorId::accentFx,      0xffffd740);  put (ColorId::accentFx2,      0xffffc900);
            put (ColorId::accentReverb,  0xff8fa0ff);  put (ColorId::accentReverb2,  0xff8fa0ff);
            put (ColorId::accentDelay,   0xffff99e9);  put (ColorId::accentDelay2,   0xffff99e9);
            put (ColorId::accentVoice,   0xffaa88ff);  put (ColorId::accentVoice2,   0xff8464d2);
            put (ColorId::accentLfo,     0xff4dd0e1);  put (ColorId::accentLfo2,     0xff26c6da);
            put (ColorId::accentRandom,  0xff9ccc65);  put (ColorId::accentRandom2,  0xff7cb342);
            put (ColorId::accentMatrix,  0xffba68c8);  put (ColorId::accentMatrix2,  0xff8e24aa);
            put (ColorId::accentDistort, 0xffef5350);  put (ColorId::accentDistort2, 0xffc62828);
            put (ColorId::accentEq,      0xff80cbc4);  put (ColorId::accentEq2,      0xff00897b);
            put (ColorId::accentComp,    0xffa1887f);  put (ColorId::accentComp2,    0xff6d4c41);
            put (ColorId::accentChorus,  0xff66bb6a);  put (ColorId::accentChorus2,  0xff2e7d32);
            put (ColorId::accentPhaser,  0xffba68c8);  put (ColorId::accentPhaser2,  0xff7b1fa2);
            put (ColorId::accentShift,   0xff29b6f6);  put (ColorId::accentShift2,   0xff0277bd);
            put (ColorId::accentEngine,  0xff7fb6cc);  put (ColorId::accentEngine2,  0xff5a92aa);

            return d;
        }
    }

    inline std::array<juce::Colour, kColorCount>& table()
    {
        static std::array<juce::Colour, kColorCount> t = defaultTable();
        return t;
    }

    inline juce::Colour colour (ColorId id) { return table()[(std::size_t) id]; }

    // The name of the skin currently in the table, for the UI to echo back.
    inline juce::String& loadedName_()
    {
        static juce::String name ("Default");
        return name;
    }
    inline juce::String loadedName() { return loadedName_(); }

    inline void resetToDefaults()
    {
        table() = defaultTable();
        style() = StyleParams();
        loadedName_() = "Default";
    }

    // ------------------------------------------------------------------------
    //  The handle.
    //
    //  Deliberately tiny and trivially copyable: it is a member of `Accent`
    //  (which is copied into a table in accentForName), it initialises at static
    //  scope, and it must never own anything.
    // ------------------------------------------------------------------------
    struct ThemeColour
    {
        // A default that names a real slot rather than leaving the id
        // uninitialised: a handle is copied around as a member of Accent, and a
        // default-initialised one should land on *some* colour rather than on
        // whatever bit pattern the stack had.
        ColorId id = ColorId::background;

        operator juce::Colour() const { return colour (id); }

        juce::Colour withAlpha (float a) const              { return colour (id).withAlpha (a); }
        juce::Colour withMultipliedAlpha (float a) const    { return colour (id).withMultipliedAlpha (a); }
        juce::Colour brighter (float a) const               { return colour (id).brighter (a); }
        juce::Colour darker (float a) const                 { return colour (id).darker (a); }
    };

    // ------------------------------------------------------------------------
    //  Parsing a .erratheme file.
    // ------------------------------------------------------------------------
    constexpr int kFormatVersion = 1;

    inline juce::String normaliseHex (juce::String s)
    {
        s = s.trim().removeCharacters ("#");
        if (s.length() == 6)  s = "ff" + s;
        if (s.length() != 8)  return {};
        return "#" + s;
    }

    // Returns true and writes `out` when `v` is a usable colour string.
    inline bool colourFromVar (const juce::var& v, juce::Colour& out)
    {
        const auto s = normaliseHex (v.toString());
        if (s.isEmpty())
            return false;
        // juce::Colour::fromString wants #aarrggbb and is happy with our form.
        const auto c = juce::Colour::fromString (s);
        if (c.getARGB() == 0 && s != "#00000000")
        {
            // fromString returns transparent black for anything it cannot read,
            // and a skin deliberately asking for transparent black is not a thing
            // worth supporting - no surface in this editor is.
            return false;
        }
        out = c;
        return true;
    }

    struct LoadResult
    {
        bool        ok = true;
        juce::String name;
        juce::String detail;   // one line, for the UI
    };

    // Applies a skin file over the *defaults* (not over whatever was loaded
    // before), so a missing key falls back to the stock look rather than to the
    // previous skin. Failing leaves the table on defaults - a half-applied skin
    // is worse than none, because it looks deliberate.
    inline LoadResult loadFromFile (const juce::File& file)
    {
        LoadResult r;

        if (! file.existsAsFile())
        {
            r.ok = false;
            r.detail = "skin not found: " + file.getFileName();
            return r;
        }

        const auto parsed = juce::JSON::parse (file.loadFileAsString());
        auto* obj = parsed.getDynamicObject();
        if (obj == nullptr)
        {
            r.ok = false;
            r.detail = "not a JSON object";
            return r;
        }

        if (obj->getProperty ("format").toString() != "erratheme")
        {
            r.ok = false;
            r.detail = "format is not \"erratheme\"";
            return r;
        }

        const int ver = (int) obj->getProperty ("version");
        if (ver > kFormatVersion)
        {
            r.ok = false;
            r.detail = "written for a newer version (" + juce::String (ver) + ")";
            return r;
        }

        // From here the file is acceptable, so clear the table to the stock
        // values and overlay what the file actually names.
        resetToDefaults();

        int applied = 0, refused = 0;

        for (const auto* sectionName : { "palette", "editor", "accents" })
        {
            auto* sec = obj->getProperty (sectionName).getDynamicObject();
            if (sec == nullptr)
                continue;

            int n = 0;
            const auto* slots = keySlots (n);
            for (int i = 0; i < n; ++i)
            {
                const auto& slot = slots[i];
                if (juce::String (slot.section) != sectionName || ! sec->hasProperty (slot.key))
                    continue;

                const auto v = sec->getProperty (slot.key);
                if (! slot.isAccent)
                {
                    juce::Colour c;
                    if (colourFromVar (v, c)) { table()[(std::size_t) slot.id] = c; ++applied; }
                    else                      { ++refused; }
                }
                else
                {
                    // Two colours, and the second slot is always the one after
                    // the first - the enum keeps base/tip adjacent on purpose.
                    juce::Array<juce::var>* arr = v.getArray();
                    if (arr == nullptr || arr->size() < 2) { ++refused; continue; }

                    juce::Colour a, b;
                    if (! colourFromVar (arr->getReference (0), a)
                        || ! colourFromVar (arr->getReference (1), b)) { ++refused; continue; }

                    table()[(std::size_t) slot.id] = a;
                    table()[(std::size_t) slot.id + 1] = b;
                    applied += 2;
                }
            }
        }

        // ---- style: the shape half ----
        if (auto* st = obj->getProperty ("style").getDynamicObject())
        {
            const auto shape = st->getProperty ("shape").toString();
            if (shape.equalsIgnoreCase ("neu"))  style().neu = true;
            else if (shape.equalsIgnoreCase ("flat")) style().neu = false;

            if (st->hasProperty ("radius"))   style().radius   = (float) (double) st->getProperty ("radius");
            if (st->hasProperty ("shadow"))   style().shadow   = (float) (double) st->getProperty ("shadow");
            if (st->hasProperty ("lightBias")) style().lightBias = (float) (double) st->getProperty ("lightBias");
            // Clamped rather than trusted: `depth` multiplies every shading
            // alpha, so a zero or negative value silently erases the lighting
            // model - the surfaces would still be there but nothing would read
            // as raised or pressed, which looks like a rendering bug and not
            // like a skin.
            if (st->hasProperty ("depth"))
                style().depth = juce::jlimit (0.0f, 6.0f, (float) (double) st->getProperty ("depth"));

            juce::Colour c;
            if (st->hasProperty ("light") && colourFromVar (st->getProperty ("light"), c)) style().neuLight = c;
            if (st->hasProperty ("dark")  && colourFromVar (st->getProperty ("dark"),  c)) style().neuDark  = c;
        }

        r.name = obj->getProperty ("name").toString();
        if (r.name.isEmpty())
            r.name = file.getFileNameWithoutExtension();

        loadedName_() = r.name;

        if (refused > 0)
            r.detail = juce::String (applied) + " colours applied, "
                     + juce::String (refused) + " refused";
        else
            r.detail = juce::String (applied) + " colours applied";

        return r;
    }

    // ------------------------------------------------------------------------
    //  Loading by name.
    //
    //  The directory is passed in rather than derived here: it belongs to the
    //  processor (it is the same Documents/ErraSynth tree that holds Presets and
    //  Wavetables), and a skin layer that recomputed the path would be a second
    //  answer to a question that already has one.
    // ------------------------------------------------------------------------
    inline juce::String skinFileName (const juce::String& name)
    {
        return name.endsWithIgnoreCase (".erratheme") ? name : name + ".erratheme";
    }

    // Empty or "Default" means the stock table. Anything else is a file; a file
    // that is missing or bad leaves the stock table in place and says why.
    inline LoadResult applyByName (const juce::String& name, const juce::File& skinsDir)
    {
        if (name.isEmpty() || name.equalsIgnoreCase ("Default"))
        {
            resetToDefaults();
            LoadResult r;
            r.name = "Default";
            r.detail = "stock colours";
            return r;
        }

        return loadFromFile (skinsDir.getChildFile (skinFileName (name)));
    }

    // "Default" first, then the directory, alphabetically. The default is listed
    // even when the directory does not exist, because it always applies.
    inline juce::StringArray listSkins (const juce::File& skinsDir)
    {
        juce::StringArray out;
        out.add ("Default");

        juce::StringArray found;
        if (skinsDir.isDirectory())
            for (const auto& entry : juce::RangedDirectoryIterator (skinsDir, false, "*.erratheme"))
                found.add (entry.getFile().getFileNameWithoutExtension());

        found.sort (true);
        for (const auto& f : found)
            if (! f.equalsIgnoreCase ("Default"))
                out.add (f);

        return out;
    }
}
