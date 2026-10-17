#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <BinaryData.h>

#include <mutex>

// ============================================================================
//  UiFont - the faces the interface draws with.
//
//  Until now every string was drawn in whatever the platform calls its default
//  sans-serif: not one of the ~140 font constructions in Source/ named a
//  family, so `juce::FontOptions (10.0f)` became "<Sans-Serif>" and DirectWrite
//  answered with Arial. resources/fonts/ has carried Lato and Montserrat since
//  the fork, but nothing ever referenced their BinaryData symbols - they were
//  compiled into the binary and never drawn.
//
//  This header is now the one place a family is chosen. labelFont() /
//  valueFont() in ErraSynthTheme.h route through it, and so does the
//  LookAndFeel, so "what does this interface look like" has one answer instead
//  of one per call site.
//
//  Why MiSans Latin and why no CJK face
//  ------------------------------------
//  MiSans Latin is Xiaomi's Latin-only subset: 213 KB per weight against a
//  23 MB binary. A CJK face is 10-19 MB, so Chinese is left to the platform.
//  JUCE replaces glyphs missing from the main typeface by walking
//  setPreferredFallbackFamilies() and then the system fallback - and fallback
//  is on by default (juce_Font.h:198). The names below are not load-bearing;
//  they exist so Windows does not answer Chinese in a serif face, which it
//  otherwise does.
//
//  Why each weight is its own Typeface::Ptr
//  ----------------------------------------
//  MiSans does not use the OpenType weight scale: its Regular is 330 and its
//  Bold is 630, where the spec expects 400 and 700. Asking JUCE for
//  "MiSans Latin" + bold would search for 700 and not find it. Handing over the
//  faces as pointers skips the lookup, which is why bold text here is a second
//  Typeface::Ptr and not a style flag.
//
//  Licence
//  -------
//  MiSans is free for commercial use and may be embedded, on the condition that
//  the software names MiSans as a typeface (Xiaomi's FAQ, hyperos.mi.com/font/faq).
//  It is NOT under the OFL, and the font files ship with no licence text of
//  their own. resources/fonts/MiSans-LICENSE.txt is that text; pack-release.sh
//  copies it into every release's licences/ folder, and the Diagnostics page
//  names the typeface for the in-software half of the requirement.
// ============================================================================
namespace osui::uifont
{
    inline constexpr const char* kFamily = "MiSans Latin";

    /** Consulted before the platform fallback, in order, for any glyph MiSans
        Latin does not carry - in practice every CJK character, since this face
        is the Latin subset. A name that is not installed is skipped silently.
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
        struct Faces
        {
            juce::Typeface::Ptr regular;
            juce::Typeface::Ptr bold;
        };

        inline Faces& storage()
        {
            static Faces f;          // both members are null until load() runs
            return f;
        }

        inline void load()
        {
            auto& f = storage();

            // createSystemTypefaceFor takes its own copy of the data, so the
            // static BinaryData block stays valid for the life of the process.
            f.regular = juce::Typeface::createSystemTypefaceFor (BinaryData::MiSansLatinRegular_ttf,
                                                                (size_t) BinaryData::MiSansLatinRegular_ttfSize);
            f.bold    = juce::Typeface::createSystemTypefaceFor (BinaryData::MiSansLatinBold_ttf,
                                                                (size_t) BinaryData::MiSansLatinBold_ttfSize);
        }

        // std::call_once rather than a magic static: JUCE itself works around
        // thread-safety in MSVC's function-local statics (juce_Font.cpp:453),
        // and this runs on the message thread and on whatever thread first
        // asks for a font.
        inline const Faces& faces()
        {
            static std::once_flag once;
            std::call_once (once, load);
            return storage();
        }
    }

    /** The two faces, at a given height. Passing a face it failed to load would
        assert inside JUCE, so a failed load falls back to the platform default
        rather than to nothing at all.
    */
    inline juce::Font font (float height, bool bold = false)
    {
        const auto& f    = detail::faces();
        const auto& face = bold ? f.bold : f.regular;

        juce::Font out = face != nullptr ? juce::Font (face)
                                         : juce::Font (juce::FontOptions());

        out.setHeight (height);
        out.setPreferredFallbackFamilies (cjkFallbacks());
        return out;
    }
}
