#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#if JUCE_LINUX
 #include <BinaryData.h>
#endif
#include <array>
#include <cmath>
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
    //  Counted: 12 palette + 13 editor + 17 accent pairs. The 17 pairs are 34
    //  slots, so 12 + 13 + 34 = 59.
    // ------------------------------------------------------------------------
    enum class ColorId : std::uint32_t
    {
        // palette - the instrument's base colours (oslaf in the old code)
        background, widgetBg, headingBg, body, bodyText, headingText, border,
        textBg, rotaryBody, rotaryBorder, hand, arcUnselect,

        // editor - things only the editor paints (osui in the old code)
        pageBg, offText, danger, fieldBg, fieldBgDeep, plotBg,
        //  cardBg is the one surface in here that is *above* the page, and it
        //  exists because the page had no such surface. Every other editor slot
        //  is either the page (pageBg) or something cut into it (fieldBg,
        //  fieldBgDeep, plotBg) - so a message that is meant to read as a thing
        //  lying *on* the transcript had nowhere to get a colour from, and the
        //  first attempt at one reached for keyWhite, which is a picture of a
        //  piano. A card needs a card's colour.
        cardBg,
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
            { "editor",  "cardBg",       ColorId::cardBg,       false },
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
    //  Sections: the same skin, per region.
    //
    //  A slot without a section is one value for the whole window. That is what
    //  a palette is, and it is not what a *style* is: "the dock is sunk into the
    //  page while the cards float on top of it" cannot be said with 58 global
    //  colours. `sections` says it per region, and it is the axis the format
    //  grows along (_notes/docs/SKIN_ECOSYSTEM.md D2) - never a new flat key.
    //
    //  Granularity is the *region*, on purpose. Per-module already exists: the
    //  17 accent pairs each address one module. What was missing is "this whole
    //  block looks different", and 30 module-level sections would buy no new
    //  ability while adding a key to maintain every time the engine grows.
    //  `plots` is the one non-region entry: it is a drawing *layer* (EngineView
    //  is the single exit for every plot in the editor), and a layer nests
    //  inside a region, so scopes compose instead of competing.
    //
    //  ⚠ THE ONE THING THAT MAKES THIS WORK, AND THE ONE THAT DOES NOT.
    //  JUCE paints a component's own paint() and *then* its children, so a scope
    //  opened in a container's paint() is closed before any child paints:
    //  wrapping a page in a scope does nothing for the page's contents. A scope
    //  therefore has to be opened by whatever is actually drawing, and the
    //  section has to be derivable *from that component* - which is what
    //  sectionOf() below is for: it walks up the parent chain to the nearest
    //  tagged ancestor. Containers are tagged once where the structure is known
    //  (ErraSynthEditor), leaves open a scope from themselves, and the
    //  LookAndFeel does it for every widget it is asked to draw, which is what
    //  covers all the gadgets inside a region.
    // ------------------------------------------------------------------------
    enum class SectionId : std::uint32_t
    {
        none = 0,   // no scope open: the global table is the answer
        bar,        // the preset bar
        tabs,       // the tab strip
        osc, sample, fx, matrix, modules, ai, rec, roll, presets,   // the nine self-drawn pages
        dock,       // the standing modulation-source dock
        keyboard,   // the MIDI keyboard
        plots,       // the plot layer: every EngineView plate, wherever it sits
        //  Appended rather than slotted in beside `presets`, where it belongs on
        //  screen. The order of this enum is a wire format: a skin file and the
        //  per-section colour overrides both name a section by its value, so
        //  inserting one in the middle would silently move dock / keyboard /
        //  plots onto the wrong slots in every skin already written. Tab order
        //  is decided in ErraSynthEditor's place() list, not here.
        transcribe,  // the TRANSCRIBE page: audio in, notes out
        count
    };

    constexpr std::size_t kSectionCount = (std::size_t) SectionId::count;

    // The name a skin file uses for a section. Same spelling rule as the colour
    // keys: short, lowercase, semantic.
    struct SectionKey { const char* key; SectionId id; };

    inline const SectionKey* sectionKeys (int& countOut)
    {
        static const SectionKey kKeys[] =
        {
            { "bar",      SectionId::bar      },
            { "tabs",     SectionId::tabs     },
            { "osc",      SectionId::osc      },
            { "sample",   SectionId::sample   },
            { "fx",       SectionId::fx       },
            { "matrix",   SectionId::matrix   },
            { "modules",  SectionId::modules  },
            { "ai",       SectionId::ai       },
            { "rec",      SectionId::rec      },
            { "roll",     SectionId::roll     },
            { "presets",  SectionId::presets  },
            { "dock",     SectionId::dock     },
            { "keyboard", SectionId::keyboard },
            { "plots",    SectionId::plots    },
            { "transcribe", SectionId::transcribe },
        };
        countOut = (int) (sizeof (kKeys) / sizeof (kKeys[0]));
        return kKeys;
    }

    // `count` means "no such section" - the loader counts those and carries on
    // rather than refusing the file, so a skin written for a later version does
    // not lose the parts this version does understand.
    inline SectionId sectionIdFromKey (const juce::String& key)
    {
        int n = 0;
        const auto* keys = sectionKeys (n);
        for (int i = 0; i < n; ++i)
            if (key.equalsIgnoreCase (keys[i].key))
                return keys[i].id;
        return SectionId::count;
    }

    // Back again, for the writer. Empty for `none` / out of range, which is what
    // a caller should treat as "no such section" rather than as a name.
    inline const char* sectionKeyFor (SectionId id)
    {
        int n = 0;
        const auto* keys = sectionKeys (n);
        for (int i = 0; i < n; ++i)
            if (keys[i].id == id)
                return keys[i].key;
        return "";
    }

    // The section a component belongs to: its own tag if it has one, otherwise
    // the nearest tagged ancestor. A tag is a component property, so it survives
    // reparenting and costs one small-integer lookup per level.
    inline SectionId sectionOf (const juce::Component& c)
    {
        for (const juce::Component* p = &c; p != nullptr; p = p->getParentComponent())
        {
            const int id = (int) p->getProperties().getWithDefault ("erraSection",
                                                                    (int) SectionId::none);
            if (id > (int) SectionId::none && id < (int) SectionId::count)
                return (SectionId) id;
        }
        return SectionId::none;
    }

    inline void tagSection (juce::Component& c, SectionId s)
    {
        c.getProperties().set ("erraSection", (int) s);
    }

    // Which section is being painted right now.
    //
    // One ambient rather than a parameter, for the same reason the colour
    // slots are handles: `ThemeColour` converts to a colour at 658 call sites,
    // and none of them can be asked to pass a section through. A plain global
    // rather than thread_local because only the message thread paints, and the
    // audio thread never reads a colour.
    inline SectionId& currentSection_()
    {
        static SectionId s = SectionId::none;
        return s;
    }
    inline SectionId currentSection() { return currentSection_(); }

    // RAII. Constructed either from an id or from the component being drawn
    // (the common case), and it restores whatever was there before, so the
    // innermost scope wins and sibling regions cannot leak into each other.
    struct SectionScope
    {
        explicit SectionScope (SectionId s)
            : prev_ (currentSection_()) { currentSection_() = s; }

        // A section that is not ours leaves the ambient alone rather than
        // clearing it: an untagged component inside a tagged region is still
        // part of that region, and clearing would silently drop it back to the
        // global table.
        explicit SectionScope (const juce::Component& c)
            : prev_ (currentSection_())
        {
            const auto s = sectionOf (c);
            if (s != SectionId::none)
                currentSection_() = s;
        }

        ~SectionScope() { currentSection_() = prev_; }

        SectionScope (const SectionScope&) = delete;
        SectionScope& operator= (const SectionScope&) = delete;

    private:
        SectionId prev_;
    };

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
        //  Which typeface family the interface draws with, as an id from
        //  osui::uifont::families() - not a font name. A name would let a skin
        //  ask for something the binary does not carry and get the platform's
        //  silence instead of an answer; an id either matches a row in the
        //  table or falls back to the default row, which is the same contract a
        //  mistyped colour already has.
        //
        //  Synchronised by the editor on startup and on live skin changes.
        juce::String font       { "misans" };
    };

    // ------------------------------------------------------------------------
    //  The style's keys, by name.
    //
    //  Enumerated rather than left as string compares in three places. The file
    //  parser, the file writer and the control port all have to agree on the
    //  spelling of eight keys, and every previous round of "two places decide one
    //  format" here cost a build cycle to discover. `count` is not a key.
    // ------------------------------------------------------------------------
    enum class StyleKey
    {
        shape, radius, shadow, depth, lightBias, light, dark, font,
        count
    };

    inline const char* styleKeyName (StyleKey k)
    {
        switch (k)
        {
            case StyleKey::shape:     return "shape";
            case StyleKey::radius:    return "radius";
            case StyleKey::shadow:    return "shadow";
            case StyleKey::depth:     return "depth";
            case StyleKey::lightBias: return "lightBias";
            case StyleKey::light:     return "light";
            case StyleKey::dark:      return "dark";
            case StyleKey::font:      return "font";
            case StyleKey::count:
            default:                  return "";
        }
    }

    inline StyleKey styleKeyFromName (const juce::String& name)
    {
        for (int i = 0; i < (int) StyleKey::count; ++i)
            if (name == styleKeyName ((StyleKey) i))
                return (StyleKey) i;
        return StyleKey::count;
    }

    // The global shape, and the only mutable one: the parser writes here.
    inline StyleParams& baseStyle()
    {
        static StyleParams s;
        return s;
    }

    // ------------------------------------------------------------------------
    //  What one section may say.
    //
    //  A colour is stored as raw ARGB with **zero meaning "not named"**. That
    //  sentinel is free rather than invented: colourFromVar() already refuses
    //  ARGB 0 (a transparent-black surface is not a thing in this editor), so a
    //  named colour can never collide with "unset".
    //
    //  The style is stored as a *whole* StyleParams seeded from the global one
    //  at load time and then patched with the keys the section named. Resolving
    //  it once at load rather than per frame is why `style()` can keep returning
    //  a reference - the primitives call it several times per layer, and a
    //  rebuilt copy there would be a per-frame allocation of a struct that never
    //  changes. It also makes the inheritance rule exact: a section that names
    //  only `radius` keeps the global shape, depth and light.
    // ------------------------------------------------------------------------
    struct SectionOverride
    {
        std::array<juce::uint32, kColorCount> colours {};   // 0 = not named
        bool        hasStyle = false;
        StyleParams style;
    };

    inline std::array<SectionOverride, kSectionCount>& sections()
    {
        static std::array<SectionOverride, kSectionCount> s;
        return s;
    }

    // How many sections the loaded skin actually overrides.
    //
    // Used by the writer to decide whether the file needs a `sections` block at
    // all, and by the runtime trace - "the skin is loaded" and "the skin's
    // sections are loaded" turned out to be two different questions, and the
    // second one answers "why does the dock look unchanged" without anyone
    // having to guess which of three files was actually read.
    inline int sectionsInUse()
    {
        int n = 0;
        for (std::size_t s = 1; s < kSectionCount; ++s)
        {
            const auto& o = sections()[s];
            bool any = o.hasStyle;
            for (std::size_t c = 0; c < kColorCount && ! any; ++c)
                if (o.colours[c] != 0)
                    any = true;
            n += any ? 1 : 0;
        }
        return n;
    }

    // What the drawing code reads. The section's copy if this section named a
    // style, else the global one - both live in stable storage, so a reference
    // is safe to hand out.
    inline const StyleParams& style()
    {
        const auto sec = currentSection();
        if (sec != SectionId::none)
        {
            const auto& o = sections()[(std::size_t) sec];
            if (o.hasStyle)
                return o.style;
        }
        return baseStyle();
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
            put (ColorId::offText,      0xff868b8f);
            put (ColorId::danger,       0xffff6e6e);
            put (ColorId::fieldBg,      0xff1b1e21);
            put (ColorId::fieldBgDeep,  0xff14171a);
            put (ColorId::plotBg,       0xff181b1e);
            // The raised surface a message sits on. Not a palette colour: on the
            // dark skin it is the page lifted by about eleven levels per channel,
            // which is the least that reads as "on top of" without a border, and
            // a skin that wants a white card states white.
            put (ColorId::cardBg,       0xff2b3036);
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
            //  Slate grey, not vital's Material brown (a1887f / 6d4c41). The
            //  brown is a low-saturation orange sitting next to an off-white
            //  body, so it reads as dirty rather than as a colour; slate is
            //  cooler and darker at the same lightness and stays clear of every
            //  other pedal - red (distortion), green (chorus), amber (flanger),
            //  orange (filter FX), purple (phaser), teal (EQ), pink (delay),
            //  indigo (reverb), light blue (shift). A compressor changes level,
            //  not timbre, so a neutral identity suits it anyway.
            put (ColorId::accentComp,    0xff78909c);  put (ColorId::accentComp2,    0xff37474f);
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

    // The global value of a slot. Still used where a caller means *this slot*
    // rather than "the slot as it should be drawn here" - the skin writer and
    // the designer both do.
    inline juce::Colour colour (ColorId id) { return table()[(std::size_t) id]; }

    // The value to draw with: the current section's override if it has one, else
    // the global value. This is what a ThemeColour resolves through, so a paint
    // function that opens a SectionScope gets its region's colours for free.
    inline juce::Colour colourFor (ColorId id)
    {
        const auto sec = currentSection();
        if (sec != SectionId::none)
        {
            const auto argb = sections()[(std::size_t) sec].colours[(std::size_t) id];
            if (argb != 0)
                return juce::Colour (argb);
        }
        return table()[(std::size_t) id];
    }

    // The name of the compiled-in skin - the one that needs no file on disk.
    //
    // NOT "Default" any more. Since 2026-10-15 the startup default is the
    // shipped NeuLight (`UiSettings::themeName_`), and a stock look still called
    // "Default" would be naming a role it no longer holds: the SKIN menu would
    // tick the word next to a look that a fresh install does not open on. So the
    // stock table was renamed - it is the look the first releases had, and it is
    // still here, under its own name.
    //
    // "Default" is still *read* as this name (canonicalSkinName), which is what
    // keeps a settings file written before the rename on exactly the look it was
    // written with - an old "Default" must not silently become NeuLight.
    inline const char* const kStockSkinName = "Classic";

    // One name for the stock table, however it was spelled. Empty means it (a
    // value that never named a file has always meant the built-in table), and
    // the pre-rename spelling means it too. Every comparison against a skin name
    // - the menu's tick, the button's label, the designer's refusal to save over
    // the table - goes through here, so that there is one answer to "is this the
    // stock look" rather than three.
    inline juce::String canonicalSkinName (const juce::String& name)
    {
        if (name.isEmpty() || name.equalsIgnoreCase ("Default") || name.equalsIgnoreCase (kStockSkinName))
            return juce::String (kStockSkinName);
        return name;
    }

    // The name of the skin currently in the table, for the UI to echo back.
    inline juce::String& loadedName_()
    {
        static juce::String name (kStockSkinName);
        return name;
    }
    inline juce::String loadedName() { return loadedName_(); }

    inline void resetToDefaults()
    {
        table() = defaultTable();
        baseStyle() = StyleParams();
        // The section overrides are part of the loaded skin, not part of the
        // table, so they have to be cleared here as well - a skin whose
        // `sections` survived into the next one would be a skin that leaked.
        sections() = {};
        loadedName_() = kStockSkinName;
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

        operator juce::Colour() const { return colourFor (id); }

        juce::Colour withAlpha (float a) const              { return colourFor (id).withAlpha (a); }
        juce::Colour withMultipliedAlpha (float a) const    { return colourFor (id).withMultipliedAlpha (a); }
        juce::Colour brighter (float a) const               { return colourFor (id).brighter (a); }
        juce::Colour darker (float a) const                 { return colourFor (id).darker (a); }
    };

    // ------------------------------------------------------------------------
    //  Live update: what a widget cached, and how to put it right.
    //
    //  A widget that stored a resolved colour at construction holds a copy of
    //  the table as it was *then*. Repainting cannot fix that, and neither can
    //  LookAndFeel::refresh() - Component::findColour returns the widget's own
    //  stored colour and only falls back to the LookAndFeel when it has none
    //  (measured: 101 such calls, all of them in constructors; the scanner is
    //  _ws/_skin_cache_scan.py). So the designer needs, for each of them, the
    //  slot it came from - and that is the whole of `skinColour`: setColour that
    //  also writes the slot down, in the component's own properties.
    //
    //  Properties rather than a registry, for the same reason `erraSection` is a
    //  property: the record dies with the component. A registry of pointers would
    //  have to be unwound by hand and would crash on the first widget a rebuild
    //  forgot to unregister - and this editor rebuilds plenty of children.
    //
    //  One property per colour id, prefix `erraSkin.`:
    //      "erraSkin.<colourId>" = "<slot>"          follow the slot's own alpha
    //      "erraSkin.<colourId>" = "<slot>:<alpha>"  pin the alpha (withAlpha)
    //  The two are not the same and must not be merged. `setColour (id, kBodyText)`
    //  should track the slot's alpha wherever a *later* skin puts it, while
    //  `kBodyText.withAlpha (0.7f)` deliberately overrides it; recording one
    //  alpha for both would freeze the first kind at today's skin.
    //
    //  A colour that is *computed* - style-dependent (`neu::on() ? a : b`) or
    //  state-dependent (`bad ? kDanger : kOffText`) - cannot be written down as a
    //  slot at all. Those components implement SkinAware and recompute instead.
    //
    //  ★ TEXT IS NOT A PLACE FOR THIS ALPHA. The `alpha` argument is fine on a
    //  fill, a stroke, a grid line or a glow - things that sit on top of
    //  something and are meant to show it through. On text it does not thin the
    //  glyph, it thins the ink: the slot may be solved to 4.5:1 against its own
    //  ground and the composite still lands at 2:1. On the light page
    //  (#e0e6ef~#f6f9fd) even *black* at 0.80 alpha only reaches ~4.0:1, so
    //  "less important" cannot be expressed here at all.
    //  Two tiers exist for that: kBodyText (5.5:1) and kOffText (4.5:1). Pick
    //  one and pass no alpha. The 22 `Label::textColourId` sites that used to
    //  pass 0.45f..0.75f were composite-unsafe and have been folded back into
    //  those two slots; the worst of them (the MODULES empty state) measured
    //  2.15:1 on screen before.
    // ------------------------------------------------------------------------
    inline const char* kSkinColourPropPrefix = "erraSkin.";

    inline void skinColour (juce::Component& c, int colourId,
                            const ThemeColour& tc, float alpha = -1.0f)
    {
        c.setColour (colourId, alpha >= 0.0f ? ((juce::Colour) tc).withAlpha (alpha)
                                             : (juce::Colour) tc);

        juce::String rec ((int) tc.id);
        if (alpha >= 0.0f)
            rec << ":" << juce::String (alpha, 4);
        c.getProperties().set (juce::String (kSkinColourPropPrefix) + juce::String (colourId), rec);
    }

    //  The same record, for a component that paints the colour *itself*.
    //
    //  A control that hands its colour to juce (`Slider::rotarySliderFillColourId`)
    //  needs `skinColour`: the walk puts the value back through setColour. A
    //  component that instead does `g.setColour (kWidgetBg)` in its own paint()
    //  has no such id - and used to have no way to say what it was painting, so
    //  the designer's hit table listed it as an empty gap and offered the panel
    //  behind it. On the FX page that was every pedal card: ten 99x168
    //  rectangles, all resolving to pageBg, which is why the page felt like it
    //  had almost no colours and why clicking a pedal recoloured the whole page.
    //
    //  Recording without setting is the point. setColour here would write a
    //  value nothing reads, and the next paint would overwrite the reading with
    //  the real one anyway - paint reads the slot directly, so it follows a skin
    //  change by itself. The walk may still put a value back under this id; it
    //  is inert.
    //
    //  `which` orders several slots on one component. The designer shows all of
    //  them at the same rectangle and makes the first one active, so pass the
    //  most characteristic colour first.
    inline constexpr int kSkinPaintSlotId = 0x7E5C0000;

    inline void skinSlot (juce::Component& c, const ThemeColour& tc, int which = 0)
    {
        c.getProperties().set (juce::String (kSkinColourPropPrefix)
                                   + juce::String (kSkinPaintSlotId + which),
                               juce::String ((int) tc.id));
    }

    // Puts one component's recorded colours back. Collects the keys first:
    // setColour rewrites the same names rather than adding any, but reading the
    // set while writing to it is the kind of coupling that breaks silently the
    // first time the encoding changes.
    // Returns how many colours it put back.
    //
    // The count is not decoration. "The walk ran it and found nothing" and "the
    // walk ran and found everything" look identical from outside - same pixels
    // either way if the skin did not move - and telling those two apart is the
    // whole of the bug this pair of functions exists to fix. A caller that can
    // print the number can answer it from a log instead of from a diff.
    inline int reapplySkinColours (juce::Component& c)
    {
        auto& props = c.getProperties();
        juce::Array<juce::Identifier> keys;
        for (int i = 0; i < props.size(); ++i)
            if (props.getName (i).toString().startsWith (kSkinColourPropPrefix))
                keys.add (props.getName (i));

        int restored = 0;
        for (const auto& k : keys)
        {
            const auto rec  = props[k].toString();
            const auto slot = rec.upToFirstOccurrenceOf (":", false, false).getIntValue();
            if (slot < 0 || slot >= (int) ColorId::count)
                continue;

            const auto id   = (ColorId) slot;
            const auto tail = rec.fromFirstOccurrenceOf (":", false, false);
            const juce::Colour v = tail.isEmpty() ? colourFor (id)
                                                  : colourFor (id).withAlpha (tail.getFloatValue());

            c.setColour (k.toString().fromFirstOccurrenceOf (kSkinColourPropPrefix, false, false)
                           .getIntValue(), v);
            ++restored;
        }
        return restored;
    }

    // For a component whose colours are computed rather than named. It has to be
    // this narrow: a colour that depends on the style or on a runtime state
    // cannot be re-derived from a slot, so the component has to be asked to run
    // its own assignment again. Same shape as ErraSynthLookAndFeel::refresh() -
    // one method, called from the constructor and from here, so the two cannot
    // list different colours.
    struct SkinAware
    {
        virtual ~SkinAware() = default;
        virtual void refreshSkinColours() = 0;
    };

    // The one entry point for "the table just changed". Returns the number of
    // components it reached - one per recorded colour put back, plus one per
    // SkinAware component asked to recompute itself. Recursion in a tree of
    // components whose height is a handful, so the running total costs nothing
    // next to the setColour calls it is counting.
    inline int refreshSkinTree (juce::Component& c)
    {
        // Inherit the parent scope unless this node starts its own section.
        const auto tag = (int) c.getProperties().getWithDefault ("erraSection", 0);
        SectionScope scope (tag > 0 && tag < (int) SectionId::count
                              ? (SectionId) tag : currentSection());

        // Children first, then this node. The order is not cosmetic: a
        // SkinAware component is allowed to recompute colours *onto its own
        // children* - PresetBar::refreshSkinColours calls updateMascotButton,
        // which paints the mascot lamp from a runtime flag - and a child's
        // recorded slot would overwrite exactly that if the walk had already
        // been through it. Measured on the MASCOT label: slots-first left it
        // drawn in kHeadingText while the window was off, which reads as the
        // lamp being lit when it is not (538 px of the OSC page, and the whole
        // of the difference between a launch on Classic and a live switch to
        // it that was not a shape change).
        int reached = 0;
        for (auto* child : c.getChildren())
            reached += refreshSkinTree (*child);

        reached += reapplySkinColours (c);
        if (auto* aware = dynamic_cast<SkinAware*> (&c))
        {
            aware->refreshSkinColours();
            ++reached;              // asked to recompute rather than given a slot
        }

        // A ComboBox keeps a Label of its own to print the chosen item, and
        // `ComboBox::colourChanged()` copies `ComboBox::textColourId` into it
        // (juce_ComboBox.cpp:405). `colourChanged()` only runs when the combo's
        // *own* colour changes, and writing the LookAndFeel's map is not that -
        // so the text stayed in the previous skin while the box around it, which
        // asks `findColour` at paint time, followed. Measured on MODULES: 1 494 px
        // of "Available modules (7)" and nothing else, under a background and an
        // outline that were already correct.
        //
        // Follow the section's body text unless the box registered a specific
        // colour slot of its own, which reapplySkinColours already restored.
        //
        // Deliberately not `sendLookAndFeelChange()` on the whole tree, which is
        // the obvious version of this and is measurably wrong here: it re-applies
        // `getSliderTextBoxFont()` to every dial's readout
        // (Slider::lookAndFeelChanged), which puts those readouts in a different
        // font from the same skin loaded at launch - 4896 px of glyph weight, see
        // the note above applySkinChange. A colour change must not smuggle in a
        // font change, so the repair is this narrow.
        if (auto* box = dynamic_cast<juce::ComboBox*> (&c))
        {
            const auto textId = juce::ComboBox::textColourId;
            if (! box->getProperties().contains (juce::String (kSkinColourPropPrefix) + juce::String (textId)))
                box->setColour (textId, colourFor (ColorId::bodyText));
        }

        return reached;
    }

    // ------------------------------------------------------------------------
    //  Parsing a .erratheme file.
    // ------------------------------------------------------------------------
    constexpr int kFormatVersion = 1;

    inline juce::String normaliseHex (juce::String s)
    {
        s = s.trim();
        if (s.startsWithChar ('#')) s = s.substring (1);
        if (! s.containsOnly ("0123456789abcdefABCDEF")) return {};
        if (s.length() == 6)  s = "ff" + s;
        if (s.length() != 8)  return {};
        return "#" + s;
    }

    // Returns true and writes `out` when `v` is a usable colour string.
    inline bool colourFromVar (const juce::var& v, juce::Colour& out)
    {
        if (! v.isString()) return false;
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

    // A missing group inherits defaults. An explicitly malformed one is a failed edit.
    inline const juce::DynamicObject* skinGroup (const juce::DynamicObject& parent,
                                                 const juce::Identifier& key, int& refused)
    {
        auto* group = parent.getProperty (key).getDynamicObject();
        if (! group && parent.hasProperty (key)) ++refused;
        return group;
    }

    // Applies a skin file over the *defaults* (not over whatever was loaded
    // before), so a missing key falls back to the stock look rather than to the
    // previous skin. A rejected file leaves the live skin untouched.
    // One colour parser for both levels.
    //
    // The top-level sections and a `sections.<name>` block have the *same*
    // skeleton - that is the contract (_notes/docs/SKIN_ECOSYSTEM.md D3) - so they get
    // the same code and `set` decides where a colour lands: the live table at
    // the top level, a section's override array inside. Writing this loop twice
    // is how the two would drift.
    template <typename SetFn>
    inline void applyColours (const juce::DynamicObject& container, SetFn&& set,
                              int& applied, int& refused)
    {
        for (const auto* sectionName : { "palette", "editor", "accents" })
        {
            auto* sec = skinGroup (container, sectionName, refused);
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
                    if (colourFromVar (v, c)) { set (slot.id, c); ++applied; }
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

                    set (slot.id, a);
                    set ((ColorId) ((std::size_t) slot.id + 1), b);
                    applied += 2;
                }
            }
        }
    }

    // Defined with the writer, below; named here because the style accessors
    // below speak it and they have to be readable from the control port.
    inline juce::String hexOf (juce::Colour c);

    // What one key holds, as the same `var` the parser reads.
    //
    // A `var` rather than eight typed getters because the one job it has is to be
    // compared: "did this section name the key itself, or inherit it?" is asked
    // once per key per live-patch, and eight field compares written out twice is
    // how `font` would end up missing from one of them.
    inline juce::var styleValue (const StyleParams& s, StyleKey k)
    {
        switch (k)
        {
            case StyleKey::shape:     return juce::var (s.neu ? "neu" : "flat");
            case StyleKey::radius:    return juce::var ((double) s.radius);
            case StyleKey::shadow:    return juce::var ((double) s.shadow);
            case StyleKey::depth:     return juce::var ((double) s.depth);
            case StyleKey::lightBias: return juce::var ((double) s.lightBias);
            case StyleKey::light:     return juce::var (hexOf (s.neuLight));
            case StyleKey::dark:      return juce::var (hexOf (s.neuDark));
            case StyleKey::font:      return juce::var (s.font);
            case StyleKey::count:
            default:                  return {};
        }
    }

    // The bounds setStyleKey clamps to, in one place.
    //
    // A caller that has to *report* a bad number needs the same bounds the
    // writer enforces, and the port is such a caller: "depth = 10" is either
    // refused with the range or silently written as 6, and which one it is has to
    // be one decision rather than two that can drift apart.
    inline bool styleKeyRange (StyleKey k, float& lo, float& hi)
    {
        switch (k)
        {
            case StyleKey::radius:    lo = 0.0f; hi = 64.0f; return true;
            case StyleKey::shadow:    lo = 0.0f; hi = 64.0f; return true;
            case StyleKey::depth:     lo = 0.0f; hi = 6.0f;  return true;
            case StyleKey::lightBias: lo = 0.0f; hi = 1.0f;  return true;
            default:                                          return false;
        }
    }

    // Write one key. False means the value was not usable and `s` is untouched -
    // the same contract colourFromVar has, and the reason both the file parser
    // and the control port can call this without pre-checking.
    //
    // The numeric ranges are clamped here rather than in the two callers, because
    // an out-of-range value is not a typo to report, it is a value that would
    // break the picture: `depth` multiplies every shading alpha, so a zero or
    // negative one silently erases the lighting model - the surfaces are still
    // there but nothing reads as raised or pressed, which looks like a rendering
    // bug and not like a skin. Every shipped skin is inside these bounds, so the
    // clamp is a floor and not a policy; the port reads the same bounds through
    // styleKeyRange and refuses rather than clamps, because a caller over a socket
    // can be told, while a file on disk cannot.
    inline bool setStyleKey (StyleParams& s, StyleKey k, const juce::var& v)
    {
        switch (k)
        {
            case StyleKey::shape:
            {
                const auto how = v.toString().trim();
                if (how.equalsIgnoreCase ("neu"))  { s.neu = true;  return true; }
                if (how.equalsIgnoreCase ("flat")) { s.neu = false; return true; }
                return false;
            }

            case StyleKey::radius:
            case StyleKey::shadow:
            case StyleKey::depth:
            case StyleKey::lightBias:
            {
                if (! v.isDouble() && ! v.isInt())
                    return false;

                float lo = 0.0f, hi = 0.0f;
                if (! styleKeyRange (k, lo, hi))
                    return false;

                const auto value = juce::jlimit (lo, hi, (float) (double) v);
                if (k == StyleKey::radius)    s.radius    = value;
                if (k == StyleKey::shadow)    s.shadow    = value;
                if (k == StyleKey::depth)     s.depth     = value;
                if (k == StyleKey::lightBias) s.lightBias = value;
                return true;
            }

            case StyleKey::light:
            case StyleKey::dark:
            {
                juce::Colour c;
                if (! colourFromVar (v, c))
                    return false;
                if (k == StyleKey::light) s.neuLight = c;
                else                      s.neuDark  = c;
                return true;
            }

            case StyleKey::font:
            {
                // Not validated here, for the reason the file parser gives: the
                // table in UiFont.h owns which ids exist, and an unknown one
                // resolves to the default family there.
                const auto want = v.toString().trim();
                if (want.isEmpty())
                    return false;
                s.font = want;
                return true;
            }

            case StyleKey::count:
            default:
                return false;
        }
    }

    // Write one key of the *global* style, carrying the sections with it.
    //
    // A section's style is a resolved copy seeded from the global one when the
    // skin was read (see SectionOverride), so patching the global alone would
    // leave every section that has a style of its own painting the old radius and
    // the old light - a bug whose symptom is "the dock did not change".
    //
    // The copy cannot say which keys its author named, but it does not need to:
    // a key whose copy differs from the *old* global value is one the section
    // named, and a key that matches it is one it inherited. So this compares
    // before writing. The one case the inference gets wrong is a section that
    // named a key and gave it the global value - and there the two answers are
    // the same value, so the picture does not distinguish them either.
    inline bool patchBaseStyle (StyleKey k, const juce::var& v)
    {
        const auto was = styleValue (baseStyle(), k);
        if (! setStyleKey (baseStyle(), k, v))
            return false;

        for (auto& sec : sections())
            if (sec.hasStyle && styleValue (sec.style, k) == was)
                setStyleKey (sec.style, k, v);

        return true;
    }

    // Likewise one `style` parser. `out` is passed in so the top level patches
    // the global shape and a section patches its own copy.
    //
    // Ignore unknown keys. Count invalid known keys without losing usable siblings.
    inline bool applyStyle (const juce::DynamicObject& st, StyleParams& out, int& refused)
    {
        bool applied = false;
        for (int i = 0; i < (int) StyleKey::count; ++i)
        {
            const auto k = (StyleKey) i;
            const auto key = styleKeyName (k);
            if (! st.hasProperty (key)) continue;
            const auto& value = st.getProperty (key);
            if ((k == StyleKey::font && ! value.isString()) || ! setStyleKey (out, k, value))
                ++refused;
            // Preserve font IDs for fallback, but a font hint alone cannot rescue bad colours.
            else if (k != StyleKey::font)
                applied = true;
        }
        return applied;
    }

    // ------------------------------------------------------------------------
    //  The one derived slot.
    //
    //  cardBg is a slot a skin written before it cannot name, and unlike every
    //  other slot that is fine here, because its value is a fact about a colour
    //  the skin certainly does name. A card is a step *up* from the page, and
    //  which way up is, is decided by the page: a light page wants a white card,
    //  a dark one wants its own colour lifted.
    //
    //  Derived rather than left to the stock default, and the stock default here
    //  is the dark palette's lift - so every existing skin with a light page
    //  would have been handed a near-black card. That is not a subtle
    //  wrongness: measured on NeuLight, the welcome chips came out as black
    //  pills on a pale page, which is the loudest thing on the screen.
    //
    //  A skin that names the key is never touched, so this is a floor and not a
    //  policy. Both numbers are the smallest that read as a step: white is the
    //  end of the ladder a light page has room for, and 6% toward white is what
    //  the stock dark table's own cardBg already is.
    // ------------------------------------------------------------------------
    inline void applyCardFallback (bool named)
    {
        if (named)
            return;

        const auto page = table()[(std::size_t) ColorId::pageBg];
        table()[(std::size_t) ColorId::cardBg] =
            page.getPerceivedBrightness() > 0.5f ? juce::Colours::white
                                                 : page.brighter (0.06f);
    }

   #if JUCE_LINUX
    inline constexpr const char* bundledFactoryNames[] = { "Graphite", "Mist", "NeuLight", "Porcelain" };

    inline juce::String bundledFactoryText (const juce::File& file)
    {
        for (const auto* name : bundledFactoryNames)
            if (file.getFileName().equalsIgnoreCase (juce::String (name) + ".erratheme"))
            {
                int size = 0;
                const auto key = juce::String (name) + "_erratheme";
                if (const auto* bytes = BinaryData::getNamedResource (key.toRawUTF8(), size))
                    return juce::String::fromUTF8 (bytes, size);
            }
        return {};
    }
   #endif

    inline LoadResult loadFromFile (const juce::File& file)
    {
        LoadResult r;

        const bool onDisk = file.existsAsFile();
        juce::String text;
        if (onDisk)
            text = file.loadFileAsString();
       #if JUCE_LINUX
        else
            text = bundledFactoryText (file);
       #endif
        if (! onDisk && text.isEmpty())
        {
            r.ok = false;
            r.detail = "skin not found: " + file.getFileName();
            return r;
        }

        const auto parsed = juce::JSON::parse (text);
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

        // Parse off the live table so a failed import also preserves unsaved edits.
        auto colours = defaultTable();
        StyleParams style;
        std::array<SectionOverride, kSectionCount> overrides {};
        bool hasStyle = false;
        int applied = 0, refused = 0;

        bool cardNamed = false;
        applyColours (*obj, [&] (ColorId id, juce::Colour c)
                      {
                          colours[(std::size_t) id] = c;
                          if (id == ColorId::cardBg)
                              cardNamed = true;
                      },
                      applied, refused);

        // ---- style: the shape half ----
        if (auto* st = skinGroup (*obj, "style", refused))
            hasStyle = applyStyle (*st, style, refused);

        // ---- sections: the same skeleton, per region ----
        //
        //  A section that names nothing usable is simply not counted. An
        //  unrecognised section *name* is ignored and counted rather than
        //  refused - a skin written against a later build must not lose the
        //  parts this build does understand (_notes/docs/SKIN_ECOSYSTEM.md D4).
        //
        //  A `null` section is "this section says nothing", not bad data: it is
        //  exactly how vital writes "no override here", and a reader that calls
        //  it an error would reject files that are correct.
        int sectionsUsed = 0, sectionsUnknown = 0;
        if (auto* secs = skinGroup (*obj, "sections", refused))
        {
            const auto& props = secs->getProperties();
            for (int i = 0; i < props.size(); ++i)
            {
                const auto sid = sectionIdFromKey (props.getName (i).toString());
                auto* so = props.getValueAt (i).getDynamicObject();

                if (sid == SectionId::count || props.getValueAt (i).isVoid()) { ++sectionsUnknown; continue; }
                if (! so) { ++refused; continue; }

                auto& target = overrides[(std::size_t) sid];
                int a = 0, rf = 0;
                applyColours (*so, [&target] (ColorId id, juce::Colour c)
                              { target.colours[(std::size_t) id] = c.getARGB(); }, a, rf);

                if (auto* st = skinGroup (*so, "style", rf))
                {
                    // Seeded from the *global* shape, so a section that names
                    // only `radius` keeps the global depth, light direction and
                    // both shading colours. Resolved here rather than per frame;
                    // see SectionOverride.
                    target.style = style;
                    target.hasStyle = applyStyle (*st, target.style, rf);
                    hasStyle |= target.hasStyle;
                }

                if (a > 0 || target.hasStyle) ++sectionsUsed;
                applied += a;
                refused += rf;
            }
        }

        // Keep partial skins and intentional empty/default skins compatible.
        if (refused > 0 && applied == 0 && ! hasStyle)
        {
            r.ok = false;
            r.detail = "No usable skin settings. Check colour and style values.";
            return r;
        }

        table() = colours;
        applyCardFallback (cardNamed);
        baseStyle() = style;
        sections() = std::move (overrides);

        r.name = obj->getProperty ("name").toString();
        if (r.name.isEmpty())
            r.name = file.getFileNameWithoutExtension();

        // The menu and REVERT identify a file by its stem, even after a
        // downloaded skin has been renamed outside the editor.
        loadedName_() = file.getFileNameWithoutExtension();

        if (refused > 0)
            r.detail = juce::String (applied) + " colours applied, "
                     + juce::String (refused) + " invalid entries skipped";
        else
            r.detail = juce::String (applied) + " colours applied";

        if (sectionsUsed > 0)
            r.detail += ", " + juce::String (sectionsUsed) + " section"
                      + (sectionsUsed == 1 ? "" : "s");
        if (sectionsUnknown > 0)
            r.detail += ", " + juce::String (sectionsUnknown) + " section"
                      + (sectionsUnknown == 1 ? "" : "s") + " skipped";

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

    // Empty, the stock name, or the pre-rename spelling of the stock name means
    // the stock table. Anything else is a file; a file that is missing or bad
    // leaves the current skin in place and says why.
    inline LoadResult applyByName (const juce::String& name, const juce::File& skinsDir)
    {
        if (canonicalSkinName (name) == kStockSkinName)
        {
            resetToDefaults();
            LoadResult r;
            r.name = kStockSkinName;
            r.detail = "stock colours";
            return r;
        }

        return loadFromFile (skinsDir.getChildFile (skinFileName (name)));
    }

    // The stock look first, then the directory, alphabetically. The stock look is
    // listed even when the directory does not exist, because it always applies -
    // it is the table, not a file.
    inline juce::StringArray listSkins (const juce::File& skinsDir)
    {
        juce::StringArray out;
        out.add (kStockSkinName);

        juce::StringArray found;
        if (skinsDir.isDirectory())
            for (const auto& entry : juce::RangedDirectoryIterator (skinsDir, false, "*.erratheme"))
                found.add (entry.getFile().getFileNameWithoutExtension());

       #if JUCE_LINUX
        // Keep a user's spelling and contents when a factory name is already on disk.
        for (const auto* name : bundledFactoryNames)
            found.addIfNotAlreadyThere (name, true);
       #endif
        found.sort (true);
        for (const auto& f : found)
            // A file that spells one of the stock table's names can never be
            // opened: applyByName answers those from the table without looking
            // at the folder, so listing it would offer a skin that selecting
            // would not load.
            if (canonicalSkinName (f) != kStockSkinName)
                out.add (f);

        return out;
    }

    // ------------------------------------------------------------------------
    //  Writing the format back out.
    //
    //  The designer's SAVE and "start from what is on screen" are the same
    //  operation, and both are deliberately the *inverse of the reader*: the
    //  same keySlots table drives both, so a file the designer writes is one a
    //  hand-editor could have written (_notes/docs/SKIN_ECOSYSTEM.md D6). There is no
    //  designer-only field, and nothing here knows that a designer exists.
    // ------------------------------------------------------------------------
    // ------------------------------------------------------------------------
    //  Ink: which end of the greyscale a mark on `surface` should be drawn in.
    //
    //  A widget that hard-codes white text on a pale key is a widget that
    //  disappears the moment the skin moves under it. Measured on the roll:
    //  recolouring keyWhite dark left "C3" invisible, because the legend was
    //  black at 70% over a key that had turned dark. Nothing crashed and nothing
    //  failed to paint - the mark simply had nothing to contrast against, and a
    //  pixel diff cannot see it because the pixels did change.
    //
    //  `preferred` is what the call site has always used, and it is kept whenever
    //  it still reads. That is what makes this a repair rather than a restyle: on
    //  the skin the editor ships with, every call site answers with the colour it
    //  hard-coded before, so the picture does not move - and on a skin that turned
    //  the surface pale or dark it flips to the end that still reads.
    //
    //  3:1 is WCAG 2.1 AA's threshold for graphical objects and large text, which
    //  is what every call site is: hairlines, 9px note names, key legends. It is
    //  deliberately below body copy's 4.5:1, because 4.5 would flip colours the
    //  current design gets away with and this file is not a redesign.
    // ------------------------------------------------------------------------
    inline float relativeLuminance (juce::Colour c)
    {
        const auto lin = [] (float v)
        {
            return v <= 0.03928f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f);
        };

        return 0.2126f * lin (c.getFloatRed())
             + 0.7152f * lin (c.getFloatGreen())
             + 0.0722f * lin (c.getFloatBlue());
    }

    inline float contrastRatio (juce::Colour a, juce::Colour b)
    {
        const auto la = relativeLuminance (a);
        const auto lb = relativeLuminance (b);
        return (juce::jmax (la, lb) + 0.05f) / (juce::jmin (la, lb) + 0.05f);
    }

    inline juce::Colour inkOn (juce::Colour surface, juce::Colour preferred,
                               float alpha = 1.0f)
    {
        if (contrastRatio (surface, preferred) >= 3.0f)
            return preferred.withAlpha (alpha);

        return (contrastRatio (surface, juce::Colours::white)
                    >= contrastRatio (surface, juce::Colours::black)
                ? juce::Colours::white : juce::Colours::black).withAlpha (alpha);
    }

    // Small captions need stronger contrast than decorative marks.
    inline juce::Colour captionOn (juce::Colour surface, juce::Colour preferred)
    {
        if (contrastRatio (surface, surface.overlaidWith (preferred)) >= 4.5f)
            return preferred;
        return contrastRatio (surface, juce::Colours::black) >= contrastRatio (surface, juce::Colours::white)
            ? juce::Colours::black : juce::Colours::white;
    }

    // The file's own spelling: "#aarrggbb", hash included, lower case.
    //
    // Spelled out rather than taken from Colour::toDisplayString, which this JUCE
    // build answers as "FFE0E6EF" - no hash, upper case. Both load, because
    // normaliseHex strips a hash and pads a six-digit value to eight, so the
    // round trip was never broken. What was broken is the one thing this format
    // is most careful about: a file the designer saved and the shipped example in
    // resources/skins/ looked different for no reason a reader could act on.
    // Same number, one spelling, and it is the spelling a hand-editor writes.
    inline juce::String hexOf (juce::Colour c)
    {
        return "#" + juce::String::toHexString ((juce::int64) c.getARGB())
                         .paddedLeft ('0', 8).toLowerCase();
    }

    // A fresh object as a var. `var` takes a reference (it does not adopt), so
    // the var is the owner from here on and there is no raw pointer to leak.
    inline juce::var newJsonObject() { return juce::var (new juce::DynamicObject()); }

    inline bool writeFile (const juce::File& file, const juce::String& name,
                           const juce::String& author, const juce::String& description,
                           juce::String& detail)
    {
        const auto root = newJsonObject();
        auto* o = root.getDynamicObject();
        o->setProperty ("format", "erratheme");
        o->setProperty ("version", kFormatVersion);
        o->setProperty ("name", name);
        if (author.isNotEmpty())      o->setProperty ("author", author);
        if (description.isNotEmpty()) o->setProperty ("description", description);

        // Every slot is written, including the ones still holding the stock
        // value. The point of an export is that it is a *complete* starting
        // point: "which 41 of the 58 do I have to write" is exactly the question
        // a partial file leaves the author guessing at.
        //
        // `ov == nullptr` means the top level; otherwise only the slots that
        // section actually overrides are written, because writing all of them
        // would turn every section into a copy of the whole skin and the file
        // would stop saying what it means.
        auto putColours = [] (juce::DynamicObject& into,
                              const std::array<juce::Colour, kColorCount>& src,
                              const SectionOverride* ov)
        {
            const auto pal = newJsonObject();
            const auto ed  = newJsonObject();
            const auto ac  = newJsonObject();

            int n = 0;
            const auto* slots = keySlots (n);
            for (int i = 0; i < n; ++i)
            {
                const auto& slot = slots[i];
                const juce::String sec (slot.section);
                auto* target = sec == "palette" ? pal.getDynamicObject()
                             : sec == "editor"  ? ed.getDynamicObject()
                                                : ac.getDynamicObject();

                const auto global0 = (juce::uint32) src[(std::size_t) slot.id].getARGB();
                const auto global1 = (juce::uint32) src[(std::size_t) slot.id + 1].getARGB();
                const auto over0 = ov != nullptr ? ov->colours[(std::size_t) slot.id] : 0;
                const auto over1 = ov != nullptr ? ov->colours[(std::size_t) slot.id + 1] : 0;

                if (slot.isAccent)
                {
                    // A pair has to be complete to be readable, so an override
                    // that named only one half writes the global value for the
                    // other; the format has no "leave this one alone" spelling
                    // for half a pair.
                    if (ov != nullptr && over0 == 0 && over1 == 0)
                        continue;

                    juce::Array<juce::var> pair;
                    pair.add (hexOf (juce::Colour (over0 != 0 ? over0 : global0)));
                    pair.add (hexOf (juce::Colour (over1 != 0 ? over1 : global1)));
                    target->setProperty (slot.key, pair);
                }
                else
                {
                    if (ov != nullptr && over0 == 0)
                        continue;
                    target->setProperty (slot.key,
                                         hexOf (juce::Colour (over0 != 0 ? over0 : global0)));
                }
            }

            into.setProperty ("palette", pal);
            into.setProperty ("editor",  ed);
            into.setProperty ("accents", ac);
        };

        // A section's style is stored as a *resolved* copy, so all seven keys
        // are written even if the author named one. Re-reading it gives the same
        // shape back; the only cost is that the file no longer records which key
        // was the author's - and that is a note about the file's history, not
        // about what it means.
        //
        // `font` is the one key that is NOT a section's to make: a window is in
        // one family, and applyStyle() will happily copy a section's font into
        // its override without anything ever reading it back (UiFont.h draws
        // from baseStyle()). Writing it there would put a decision in the file
        // that the loader cannot honour, which is worse than omitting it.
        auto styleObject = [] (const StyleParams& s, bool withFont)
        {
            const auto v = newJsonObject();
            auto* sv = v.getDynamicObject();
            sv->setProperty ("shape",     s.neu ? "neu" : "flat");
            sv->setProperty ("radius",    s.radius);
            sv->setProperty ("shadow",    s.shadow);
            sv->setProperty ("depth",     s.depth);
            sv->setProperty ("lightBias", s.lightBias);
            sv->setProperty ("light",     hexOf (s.neuLight));
            sv->setProperty ("dark",      hexOf (s.neuDark));
            if (withFont)
                sv->setProperty ("font",  s.font);
            return v;
        };

        putColours (*o, table(), nullptr);
        o->setProperty ("style", styleObject (baseStyle(), true));

        // Only the sections that say something are written; a skin that does not
        // use `sections` produces a file that does not mention it, which is what
        // keeps the format additive rather than mandatory.
        int used = 0;
        const auto secsVar = newJsonObject();
        for (std::size_t s = 1; s < kSectionCount; ++s)
        {
            const auto& ov = sections()[s];

            bool any = ov.hasStyle;
            for (std::size_t c = 0; c < kColorCount && ! any; ++c)
                if (ov.colours[c] != 0)
                    any = true;
            if (! any)
                continue;

            const auto one = newJsonObject();
            putColours (*one.getDynamicObject(), table(), &ov);
            if (ov.hasStyle)
                one.getDynamicObject()->setProperty ("style", styleObject (ov.style, false));

            secsVar.getDynamicObject()->setProperty (sectionKeyFor ((SectionId) s), one);
            ++used;
        }
        if (used > 0)
            o->setProperty ("sections", secsVar);

        if (! file.getParentDirectory().isDirectory()
            && file.getParentDirectory().createDirectory().failed())
        {
            detail = "could not create " + file.getParentDirectory().getFullPathName();
            return false;
        }

        const auto text = juce::JSON::toString (root, false);
        if (! file.replaceWithText (text))
        {
            detail = "could not write " + file.getFileName();
            return false;
        }

        detail = juce::String (text.length()) + " chars, " + juce::String (used) + " sections";
        return true;
    }
    enum class SaveIntent { current, copy, named };

    inline bool isFactorySkin (const juce::String& name)
    {
        return canonicalSkinName (name) == kStockSkinName
            || name.equalsIgnoreCase ("NeuLight") || name.equalsIgnoreCase ("Mist")
            || name.equalsIgnoreCase ("Graphite") || name.equalsIgnoreCase ("Porcelain");
    }

    // The designer and the control port must agree on the file that a save
    // selects. Only an explicit save of the current personal skin may replace it.
    inline juce::String saveCurrentSkin (const juce::File& dir, SaveIntent intent,
                                         juce::String& name, juce::String& detail,
                                         juce::String author = {}, juce::String description = {})
    {
        const auto current = loadedName();
        name = name.trim();
        if (name.endsWithIgnoreCase (".erratheme"))
            name = name.dropLastCharacters (10).trimEnd();
        if (name.isEmpty() || name.containsAnyOf ("\r\n\t") || name.endsWithChar ('.') || name.endsWithIgnoreCase (".erratheme")
            || name != juce::File::createLegalFileName (name))
            return "Enter a valid skin name.";

        const bool same = name.equalsIgnoreCase (current);
        const bool fromFactory = intent == SaveIntent::current
            || (intent == SaveIntent::named && canonicalSkinName (name) != kStockSkinName);
        if (fromFactory && same && isFactorySkin (name))
            name = dir.getNonexistentChildFile (current + " Copy", ".erratheme", true)
                      .getFileNameWithoutExtension();
        else if (isFactorySkin (name))
            return "Reserved skin name. Choose a new name.";

        const auto file = dir.getChildFile (skinFileName (name));
        if (file.exists())
        {
            if (intent == SaveIntent::copy || name != current)
                return "Name in use. Choose a new name.";
            const auto old = juce::JSON::parse (file.loadFileAsString());
            if (old.getProperty ("format", {}).toString() != "erratheme"
                || (int) old.getProperty ("version", 0) > kFormatVersion)
                return "File changed. Save under a new name.";
            if (author.isEmpty()) author = old.getProperty ("author", {}).toString();
            if (description.isEmpty()) description = old.getProperty ("description", {}).toString();
        }

        if (! writeFile (file, name, author, description, detail))
            return detail;
        loadedName_() = name;
        return {};
    }

}
