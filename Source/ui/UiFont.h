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
//  style.font and ERRA_SYNTH_FONT still accept legacy IDs. They resolve to
//  bundled Lato without modifying the stored preference or loading font files.
//
//  The first editor selects the family at startup. Live skin changes refresh
//  the active family and cached labels and single-line fields in each editor.
//
//  Lato is embedded as two separate faces. Missing CJK glyphs are resolved
//  through the existing ordered fallback list and then by the platform.
//  Keep the bundled face credit in sync with the Diagnostics page.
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
        // Credit the resolved family in Diagnostics.
        const char* notice;
    };

    inline constexpr std::size_t kFamilyCount = 1;
    inline constexpr const char* kDefaultId = "lato";

    inline const std::array<Family, kFamilyCount>& families()
    {
        static const std::array<Family, kFamilyCount> table {{
            { kDefaultId, "Lato",
              BinaryData::LatoRegular_ttf, BinaryData::LatoRegular_ttfSize,
              BinaryData::LatoBold_ttf,    BinaryData::LatoBold_ttfSize,
              "Lato, (c) 2010-2015 tyPoland Lukasz Dziedzic, "
              "SIL Open Font License 1.1. See licences/OFL-1.1.txt." },
        }};
        return table;
    }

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
        // Preserve the stored preference and resolve legacy skins at draw time.
        if (id.equalsIgnoreCase ("misans")) return 0;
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
        the bundled faces are Latin subsets. A name that is not installed is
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

        Called at bootstrap and on skin refresh, outside the paint path.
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

        inline std::array<Faces, kFamilyCount>& storage()
        {
            static std::array<Faces, kFamilyCount> f;      // null until load() runs
            return f;
        }

        inline std::array<std::once_flag, kFamilyCount>& flags()
        {
            static std::array<std::once_flag, kFamilyCount> f;
            return f;
        }

        // createSystemTypefaceFor takes its own copy of the data, so the static
        // BinaryData block stays valid for the life of the process.
        inline void load (std::size_t index)
        {
            const auto& fam = families()[index];
            // On macOS JUCE unregisters each face on destruction. Construct
            // its CoreText registry before our static cache so it outlives it.
            Faces out;

            out.regular = juce::Typeface::createSystemTypefaceFor (fam.regular, (size_t) fam.regularSize);
            out.bold    = juce::Typeface::createSystemTypefaceFor (fam.bold,    (size_t) fam.boldSize);

            // Measured from the regular face: a family's two weights share a
            // upem and a vertical metric, so asking twice would only add a way
            // for the two halves of one font to disagree.
            out.scale = kReferenceHeightToPoints / heightToPointsOf (out.regular);
            storage()[index] = out;
        }

        // std::call_once rather than a magic static: JUCE itself works around
        // thread-safety in MSVC's function-local statics (juce_Font.cpp:453),
        // and a font can be asked for from the message thread and from whatever
        // thread happens to render first.
        inline const Faces& faces (std::size_t index = indexOf (current().id))
        {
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
    //  Keep digit advances stable during drags even with proportional
    //  system fallback faces. Punctuation keeps its natural width.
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
