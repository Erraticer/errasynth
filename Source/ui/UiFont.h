#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <BinaryData.h>

#include <array>
#include <atomic>
#include <cstdlib>
#include <mutex>

#include "Theme.h"

// ============================================================================
//  UiFont - the faces the interface draws with, and the one place a family is
//  chosen.
//
//  History, because it explains the shape. Until 2026-10-17 every string was
//  drawn in whatever the platform calls its default sans-serif: not one of the
//  ~140 font constructions in Source/ named a family, so
//  `juce::FontOptions (10.0f)` became "<Sans-Serif>" and DirectWrite answered
//  with Arial. resources/fonts/ had carried Lato and Montserrat since the fork,
//  but nothing referenced their BinaryData symbols - they were compiled in and
//  never drawn. The first fix swept all of it through a single `font()` call;
//  this file is the second pass, which turned that single entry point into a
//  *table*, so a skin can say which family it wants.
//
//  Where the choice is written
//  ---------------------------
//  In the skin: `style.font` in a .erratheme file. An unrecognised name falls
//  back to the default family rather than to nothing, which is the same
//  contract a mistyped colour already has. ERRA_SYNTH_FONT=<id> overrides it
//  for one process, so two families can be photographed without editing a skin
//  and without touching settings.json.
//
//  The choice is read once, as the window is built, exactly like the colour
//  table it travels with - the SKIN menu already answers "reopen this window to
//  see it", so a font that needed a different ritual would be the odd one out.
//  It is also the safer direction: every `g.setFont()` inside a paint() would
//  follow a late switch for free, but the Label and TextEditor objects that
//  cache a Font at construction time would not, and a window half in one family
//  is worse than a window that tells you to reopen it.
//
//  Why no CJK face
//  ---------------
//  MiSans Latin is Xiaomi's Latin-only subset (213 KB per weight against a
//  23 MB binary) and Lato is Latin-only by definition. A CJK face is 10-19 MB,
//  so Chinese is left to the platform. JUCE replaces glyphs missing from the
//  main typeface by walking setPreferredFallbackFamilies() and then the system
//  fallback - and fallback is on by default (juce_Font.h:198). The names below
//  are not load-bearing; they exist so that Windows does not answer Chinese in
//  a serif face, which it otherwise does.
//
//  Why each weight is its own Typeface::Ptr
//  ----------------------------------------
//  MiSans does not use the OpenType weight scale: its Regular is 330 and its
//  Heavy is 700, where the spec expects 400 and 700. Asking JUCE for
//  "MiSans Latin" + bold searches by name and style and finds whatever Windows
//  registered, not what is compiled in here. Handing over the faces as pointers
//  skips the lookup, which is why bold is a second Typeface::Ptr and not a
//  style flag - and why every family in the table has to name both, even when
//  the two happen to be the same file.
//
//  Licence
//  -------
//  MiSans is free for commercial use and may be embedded, on the condition that
//  the software names MiSans as a typeface (Xiaomi's FAQ, hyperos.mi.com/font/faq).
//  It is NOT under the OFL, and its download ships with no licence text of its
//  own. resources/fonts/MiSans-LICENSE.txt is that text. Lato is under the SIL
//  OFL 1.1 (resources/fonts/OFL.txt). pack-release.sh copies both into every
//  release's licences/ folder, and the Diagnostics page names the family in
//  force, which is the in-software half of the MiSans requirement.
// ============================================================================
namespace osui::uifont
{
    /** One selectable family.

        `id` is what a skin writes and what ERRA_SYNTH_FONT takes: lower case,
        no spaces, because it ends up in a JSON string that somebody will
        eventually hand-edit. `label` is what the Diagnostics page prints.

        `regular` and `bold` are BinaryData blocks. They cannot be null - a
        family that is in the table has both faces compiled in - so there is no
        "is this family available" question at runtime. That is the point of
        shipping them: a table entry is a promise that it renders.
    */
    struct Family
    {
        const char* id;
        const char* label;
        const void* regular;
        int         regularSize;
        const void* bold;
        int         boldSize;
        // The credit this family's licence asks for, printed by the Diagnostics
        // page. It is a field rather than a constant next to the Diagnostics
        // code because only the family in force has to be credited - printing
        // MiSans's notice while drawing Lato would be a false statement in a
        // file whose whole job is to be accurate.
        const char* notice;
    };

    /** Every family the binary carries.

        Adding one is three edits and no code: drop the two faces into
        resources/fonts/, re-run configure (that glob has no CONFIGURE_DEPENDS),
        and add a row here.
    */
    inline const std::array<Family, 2>& families()
    {
        static const std::array<Family, 2> table {{
            // MiSans Latin ships ten weights; the two here are the ones the
            // editor draws with. Heavy, not Bold: MiSans's Bold is 630, which
            // reads a step lighter than the 700 every other font on the OS
            // calls bold, and value text is 10-11.5 px where that shows.
            { "misans", "MiSans Latin",
              BinaryData::MiSansLatinRegular_ttf, BinaryData::MiSansLatinRegular_ttfSize,
              BinaryData::MiSansLatinHeavy_ttf,   BinaryData::MiSansLatinHeavy_ttfSize,
              "MiSans, (c) 2020-2024 Beijing Xiaomi Mobile Software Co.,Ltd. "
              "See licences/MiSans-LICENSE.txt." },

            // The stock alternative: a humanist sans with a taller x-height and
            // a slightly narrower fit (124 px against MiSans's 132 for the same
            // 17-character caption at 10 px).
            { "lato", "Lato",
              BinaryData::LatoRegular_ttf, BinaryData::LatoRegular_ttfSize,
              BinaryData::LatoBold_ttf,    BinaryData::LatoBold_ttfSize,
              "Lato, (c) 2010-2015 tyPoland Lukasz Dziedzic, "
              "SIL Open Font License 1.1. See licences/OFL-1.1.txt." },
        }};
        return table;
    }

    /** The family a skin gets when it names one that is not in the table, and
        the one the interface has worn since 2026-10-17.
    */
    inline constexpr const char* kDefaultId = "misans";

    // ---- making a size mean the same thing in every family ------------------
    //  A JUCE font height is not the em. juce_Typeface.h:99-104 says it
    //  outright: ascent and descent are normalised so that they sum to 1 of
    //  the height, and "the sum of the ascent and descent will normally differ
    //  from the em size". So the glyphs a family paints at height h are as big
    //  as its (ascent + descent) / em allows, and a family whose vertical
    //  metrics are generous paints *smaller* letters at the same number.
    //
    //  That is what happened when the default became MiSans. Its win metrics
    //  are 1044 + 282 over 1000 units per em (1.326), Lato's 1974 + 426 over
    //  2000 (1.200), Arial's 1854 + 434 over 2048 (1.117). At one height the
    //  three come out as different sizes, and the difference at the top of the
    //  scale is visible without a ruler - the FX module names shrank by a
    //  measured 6.7% against Lato, 14% against the Arial they were designed on.
    //
    //  The reference is Arial, because that is what was drawing when the five
    //  sizes in ErraSynthTheme.h were judged: 1.1172, so a height of h is an em
    //  of h * 0.8951. Every family is scaled so its em comes out the same.
    //
    //  The scale is *read from the face*, not typed into the table:
    //  Font::getHeightToPointsFactor() is exactly "em per JUCE height"
    //  (juce_Typeface.cpp:205 multiplies a height by it to set the point size),
    //  so dividing the reference by it is the whole compensation. That is why
    //  a third family costs no arithmetic - drop in the two faces, add the row,
    //  and it measures itself. A number in the table would have been a second
    //  thing to get wrong, and the first to go stale when someone swaps a file.
    inline constexpr float kReferenceHeightToPoints = 0.8951f;

    inline std::size_t indexOf (const juce::String& id)
    {
        const auto& t = families();
        for (std::size_t i = 0; i < t.size(); ++i)
            if (id.equalsIgnoreCase (t[i].id))
                return i;
        return 0;                       // families()[0] is kDefaultId
    }

    inline const Family& familyById (const juce::String& id)
    {
        return families()[indexOf (id)];
    }

    /** Consulted before the platform fallback, in order, for any glyph the
        chosen face does not carry - in practice every CJK character, since
        both families are Latin subsets. A name that is not installed is
        skipped silently.
    */
    inline const juce::StringArray& cjkFallbacks()
    {
        static const juce::StringArray names { "Microsoft YaHei UI",
                                               "Microsoft YaHei",
                                               "PingFang SC",
                                               "Hiragino Sans GB",
                                               "Noto Sans CJK SC",
                                               "SimHei" };
        return names;
    }

    namespace detail
    {
        /** The row the window is drawing with, as an index into families().
            -1 means "not resolved yet": a hint rather than a lock, because this
            is read once per Font and an atomic load costs nothing next to the
            Font construction that follows it.
        */
        inline std::atomic<int>& activeIndex()
        {
            static std::atomic<int> i { -1 };
            return i;
        }

        /** ERRA_SYNTH_FONT, resolved once. Empty when the variable is unset. */
        inline const juce::String& forcedId()
        {
            static const juce::String forced = []
            {
                const char* v = std::getenv ("ERRA_SYNTH_FONT");
                return v != nullptr ? juce::String (v).trim() : juce::String();
            }();
            return forced;
        }
    }

    /** Take the skin's choice as the family to draw with.

        Called once per window, from the editor's skin bootstrap, right after
        applyByName() - i.e. after the skin has been parsed and before a single
        widget exists. **Not** called when the designer writes a new name: a
        family picked inside a window that is already on screen would reach only
        the strings a paint() draws, because a Label caches its Font at
        setFont() time; the window would end up in two families at once. The
        designer therefore says "reopen to see it", which is the same rule the
        SKIN menu already follows, and reopening runs this function again.

        The distinction matters because the alternative - reading baseStyle()
        on every call - is a half-switched window, and this one is the reason
        the *snapshot* is a variable rather than a `static const`.
    */
    inline void syncActiveFromSkin()
    {
        detail::activeIndex().store ((int) indexOf (ostheme::baseStyle().font),
                                     std::memory_order_relaxed);
    }

    /** Which family this window draws with.

        Cheap enough to ask a thousand times per repaint: an int and a table
        index, where reading the skin would have been a String comparison on
        every caption.
    */
    inline const Family& current()
    {
        if (detail::forcedId().isNotEmpty())
            return familyById (detail::forcedId());

        int idx = detail::activeIndex().load (std::memory_order_relaxed);
        if (idx < 0)
        {
            // Nothing has bootstrapped yet (a Font built during static
            // initialisation, say). Resolve from the skin, but do not let it
            // stick: syncActiveFromSkin() still owns the real answer.
            idx = (int) indexOf (ostheme::baseStyle().font);
            detail::activeIndex().store (idx, std::memory_order_relaxed);
        }

        return families()[(std::size_t) idx];
    }

    /** The label of the family in force, for anything that has to name it. */
    inline juce::String currentLabel() { return current().label; }
    inline juce::String currentId()    { return current().id; }

    /** The ids a font menu would offer, in table order. */
    inline juce::StringArray availableIds()
    {
        juce::StringArray out;
        for (const auto& f : families())
            out.add (f.id);
        return out;
    }

    namespace detail
    {
        /** "Points per unit of JUCE height" for one face - i.e. the em a height
            of 1 would produce. Read once per family, alongside the faces.

            Asked of the typeface rather than of a Font: Font's own accessor for
            this is private (juce_Font.h:580), while Typeface::getMetrics() is
            public. The kind is `portable` because that is what FontOptions
            defaults to, and therefore what a Font built from a Typeface::Ptr
            draws with - the measurement has to come from the same table the
            renderer will use, or it corrects the wrong thing.
        */
        inline float heightToPointsOf (const juce::Typeface::Ptr& face)
        {
            if (face == nullptr)
                return kReferenceHeightToPoints;    // unmeasurable: no correction

            const float htp = face->getMetrics (juce::TypefaceMetricsKind::portable).heightToPoints;
            return htp > 0.0f ? htp : kReferenceHeightToPoints;
        }

        struct Faces
        {
            juce::Typeface::Ptr regular;
            juce::Typeface::Ptr bold;

            /** Multiplier applied to every height handed to font(), so that one
                nominal size means one em across families. 1.0 for a family that
                happens to match the reference.
            */
            float scale = 1.0f;
        };

        inline std::array<Faces, 2>& storage()
        {
            static std::array<Faces, 2> f;      // null until load() runs
            return f;
        }

        inline std::array<std::once_flag, 2>& flags()
        {
            static std::array<std::once_flag, 2> f;
            return f;
        }

        // createSystemTypefaceFor takes its own copy of the data, so the static
        // BinaryData block stays valid for the life of the process.
        inline void load (std::size_t index)
        {
            const auto& fam = families()[index];
            auto&       out = storage()[index];

            out.regular = juce::Typeface::createSystemTypefaceFor (fam.regular, (size_t) fam.regularSize);
            out.bold    = juce::Typeface::createSystemTypefaceFor (fam.bold,    (size_t) fam.boldSize);

            // Measured from the regular face: a family's two weights share a
            // upem and a vertical metric, so asking twice would only add a way
            // for the two halves of one font to disagree.
            out.scale = kReferenceHeightToPoints / heightToPointsOf (out.regular);
        }

        // std::call_once rather than a magic static: JUCE itself works around
        // thread-safety in MSVC's function-local statics (juce_Font.cpp:453),
        // and a font can be asked for from the message thread and from whatever
        // thread happens to render first.
        inline const Faces& faces()
        {
            const auto index = indexOf (current().id);
            std::call_once (flags()[index], load, index);
            return storage()[index];
        }
    }

    /** The two faces of the family in force, at a given height.

        `height` is the JUCE height the interface asks for - one of the five
        sizes in ErraSynthTheme.h - and is scaled internally by the family's
        measured factor, so callers keep passing the same numbers they always
        did and the em comes out the same in every family. Nothing above this
        line has to know which typeface is in force.

        A face that failed to load would assert inside JUCE, so a failed load
        falls back to the platform default rather than to nothing at all - which
        is also what a build without the BinaryData target would produce.
    */
    inline juce::Font font (float height, bool bold = false)
    {
        const auto& f    = detail::faces();
        const auto& face = bold ? f.bold : f.regular;

        juce::Font out = face != nullptr ? juce::Font (face)
                                         : juce::Font (juce::FontOptions());

        out.setHeight (height * f.scale);
        out.setPreferredFallbackFamilies (cjkFallbacks());
        return out;
    }

    /** The multiplier font() is applying, for anything that has to report it. */
    inline float currentScale() { return detail::faces().scale; }
}

namespace osui
{
    // ========================================================================
    //  Figures at one advance.
    //
    //  MiSans Latin's digits are proportional - "1" is 40/1000 em and "0" is 63 -
    //  so a readout that goes from 0.111 to 0.888 is a different width even
    //  though the string is the same length. Centred, the whole number slides
    //  sideways while a dial is dragged; right-aligned, it grows leftwards, which
    //  is also what makes a bubble that measures itself from its text change
    //  size mid-drag.
    //
    //  A tabular figure would fix this at the face, and the face cannot: JUCE
    //  8.0.6 hard-codes hb_shape's feature list to the ligature kill-switches
    //  (juce_Typeface.cpp:608-620), so there is no way to ask for `tnum` without
    //  forking it. MiSans does carry the table; nothing can turn it on.
    //
    //  So the advance is imposed here instead: every digit is given the widest
    //  digit's width, which is the same trade a tabular cut makes, and the
    //  punctuation keeps its own. One character per drawText call - fine at the
    //  eight or nine characters a readout holds, and it is already what the
    //  preset browser's date column has been doing since 2026-11-19.
    // ========================================================================
    //  The widest digit in the face. Everything drawn at one advance asks this
    //  once and reuses it: a readout is eight characters, and a digit printed
    //  narrower than the widest would shift the ones after it.
    inline float tabularDigitWidth (const juce::Font& font)
    {
        float w = 0.0f;
        for (auto c = (juce::juce_wchar) '0'; c <= (juce::juce_wchar) '9'; ++c)
            w = juce::jmax (w, font.getStringWidthFloat (juce::String::charToString (c)));
        return w;
    }

    //  What drawTabular will need for this string, without drawing it - for the
    //  callers that size a box around the number (ValueBubble::measure) and
    //  would otherwise size it to the proportional width and watch it grow.
    inline float tabularWidth (const juce::String& text, const juce::Font& font)
    {
        const float digitW = tabularDigitWidth (font);
        float total = 0.0f;
        for (auto p = text.getCharPointer(); ! p.isEmpty();)
        {
            const auto c = p.getAndAdvance();
            total += (c >= (juce::juce_wchar) '0' && c <= (juce::juce_wchar) '9')
                       ? digitW
                       : font.getStringWidthFloat (juce::String::charToString (c));
        }
        return total;
    }

    inline void drawTabular (juce::Graphics& g, const juce::String& text,
                             juce::Rectangle<int> area, const juce::Font& font,
                             juce::Justification just = juce::Justification::centredLeft)
    {
        if (text.isEmpty())
            return;

        const float digitW = tabularDigitWidth (font);

        const auto advanceOf = [digitW, &font] (juce::juce_wchar c) -> float
        {
            return (c >= (juce::juce_wchar) '0' && c <= (juce::juce_wchar) '9')
                     ? digitW
                     : font.getStringWidthFloat (juce::String::charToString (c));
        };

        float total = 0.0f;
        for (auto p = text.getCharPointer(); ! p.isEmpty();)
            total += advanceOf (p.getAndAdvance());

        g.setFont (font);

        //  Wider than the box: it would not fit at any advance, so hand it to
        //  drawText and let the justification clip it rather than draw past the
        //  column. (3 is the centre flag - both horizontal bits - so it is tested
        //  before `right`, which would otherwise claim it.)
        if (total > (float) area.getWidth())
        {
            g.drawText (text, area, just, false);
            return;
        }

        float x = (float) area.getX();
        if (just.testFlags (juce::Justification::horizontallyCentred))
            x += ((float) area.getWidth() - total) * 0.5f;
        else if (just.testFlags (juce::Justification::right))
            x += (float) area.getWidth() - total;

        for (auto p = text.getCharPointer(); ! p.isEmpty();)
        {
            const auto c = p.getAndAdvance();
            const float w = advanceOf (c);

            //  Each glyph centred in its own advance, which is what a tabular cut
            //  does - "1" is narrower than "0" and a tabular face puts the space
            //  on both sides of it. Left-aligning in a wide box instead leaves
            //  "0.125" reading as "0.1 25", and the eye takes that gap for a
            //  space rather than for a figure.
            //
            //  The box is one pixel wider than the advance on each side: a box
            //  measured exactly to the advance clips the right-hand curve of a
            //  glyph on some faces (the reason the tracked labels carry the same
            //  slack).
            g.drawText (juce::String::charToString (c),
                        juce::Rectangle<float> (x - 1.0f, (float) area.getY(), w + 2.0f,
                                                (float) area.getHeight()).toNearestInt(),
                        juce::Justification::centred, false);
            x += w;
        }
    }
}
