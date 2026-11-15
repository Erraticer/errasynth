#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "Theme.h"

// ============================================================================
//  Neumorphic drawing primitives.
//
//  Neumorphism is not a palette, it is a lighting model: a surface is the same
//  colour as what it sits on, and the only thing that says "raised" or "pressed"
//  is where the light falls. So the work is not recolouring - it is shading, and
//  shading has to be drawn.
//
//  Three rules are what the whole style reduces to, and every helper here is one
//  of them:
//
//    raised   the surface plus a soft dark shade at the bottom-right and a soft
//             light wash at the top-left. Both fall outside the shape, which is
//             why a raised thing looks like it grew out of its background.
//    inset    the same two, reversed and *inside* the shape, which reads as a
//             groove cut into the surface.
//    flat     the old drawing, unchanged. Every helper takes this path when no
//             skin asks for neu, so the stock look does not go through a single
//             new line of drawing code.
//
//  The shading is layered fills rather than a blur. A Gaussian pass per frame
//  per panel is the kind of cost that only shows up on someone else's machine;
//  a handful of offset fills at decreasing alpha read the same at these radii
//  and cost a few dozen microseconds.
//
//  Depth and spread are two numbers, and they come from two places. `shadow` in
//  the skin says how many layers - how far the shading reaches. `depth` says how
//  strong each layer is. They cannot be reduced to one another: the reference is
//  a deep shadow over a short distance, which needs many alpha and few pixels,
//  and a soft diffuse glow needs the opposite. Measured against that reference,
//  a card edge shades to 215 against a 240 surface (delta 25) at depth 1 where
//  the reference reads 137 against 224 (delta 87), so the useful range starts
//  well above 1 - and because it is a skin field, finding it costs a JSON edit.
//
//  Radii: the skin states one radius and the primitives resolve it against the
//  shape they are handed (`resolveCorner`), so a 5px-of-before panel becomes an
//  11px-of-now panel while a 16px black key keeps a 5px corner instead of
//  becoming a capsule. The call site still passes the literal it always passed,
//  which is what the flat path uses and what a skin-less build draws.
// ============================================================================
namespace osui
{
    namespace neu
    {
        inline bool on() { return ostheme::style().neu; }

        inline float depth()
        {
            return ostheme::style().depth;
        }

        // The corner a shape actually gets.
        //
        // A skin states one radius, and one radius is only right for one size.
        // JUCE clamps a rounded rectangle's corner to half the shorter side, so a
        // skin that says 11 turns every control shorter than 22px into a capsule:
        // measured, that was the black keys of the keyboard, the family member
        // tabs and every chip in the dock, which together read as a row of pills
        // rather than as a rack of controls. The reference does not do that - it
        // holds a *ratio*: about a third of the shorter side on a control, a
        // tenth on a card. So the skin's radius is treated as a ceiling and the
        // ratio as the rule, which is what makes one number work at both ends.
        // What the shape *is*, as opposed to how round it happens to be.
        //
        // A radius only means something next to the job the shape does, which is
        // why thirteen numbers were in use and the ones that read as "not quite
        // the same" were the neighbouring pairs - 3 against 4 against 5 - rather
        // than the extremes. Those three are not three decisions; they are one
        // decision made three times by people who could not see the other two.
        //
        // `Auto` is the rule that existed before this enum, so every call site
        // that does not name a role keeps its pixels exactly. The other four are
        // asked for, not guessed: a call site that names one is stating which
        // role the shape has instead of picking a number.
        //
        //   Chip    a row, a tab, a small button - sits on a surface, barely round
        //   Card    a panel, a popup, a tooltip - a thing that could be picked up
        //   Pill    a track, a switch rail - *is* half its own height
        //   Square  a separator, a plot frame, a progress bar - explicitly 0
        enum class Corner
        {
            Auto,
            Chip,
            Card,
            Pill,
            Square
        };

        // The roles are shares of the skin's one radius rather than numbers of
        // their own, so a skin still gets to say how soft this build is: 0.6 and
        // 1.2 around the default 5 give the intended 3 and 6, and a skin that
        // says 8 gets 4.8 and 9.6 instead of a build that ignores it.
        inline constexpr float kChipShare = 0.6f;
        inline constexpr float kCardShare = 1.2f;

        inline float resolveCorner (float fallback, juce::Rectangle<float> r,
                                    Corner role = Corner::Auto)
        {
            const float shortSide = juce::jmin (r.getWidth(), r.getHeight());
            const float skin = ostheme::style().radius;

            // A named role resolves the same way on both skins: naming one is
            // saying the shape's job, and the job does not change because the
            // lighting model did. Only `Auto` keeps the flat call site's literal
            // - which is every call site today, so the flat look is untouched.
            switch (role)
            {
                case Corner::Square: return 0.0f;

                // Not `jmin (skin, shortSide * 0.5)` - the whole point of a rail
                // is that it is a capsule, and the 0.3 ratio below is what used
                // to square it off. A caller that means "half my height" gets
                // half its height.
                case Corner::Pill:   return shortSide * 0.5f;

                // The ratio is still the rule: it is what stops a 3px chip from
                // asking for more corner than it has height.
                case Corner::Chip:   return juce::jmin (skin * kChipShare, shortSide * 0.30f);
                case Corner::Card:   return juce::jmin (skin * kCardShare, shortSide * 0.30f);

                case Corner::Auto:   break;
            }

            if (! on())
                return fallback;

            return juce::jmin (skin, shortSide * 0.30f);
        }

        // For the call sites that resolve a corner themselves (a caller drawing a
        // background the primitive cannot, or one whose rectangle is not the
        // shape). Same rule, spelled out so both paths cannot drift.
        inline float corner (float fallback, float shortSide, Corner role = Corner::Auto)
        {
            return resolveCorner (fallback, juce::Rectangle<float> (0.0f, 0.0f, shortSide, shortSide),
                                  role);
        }

        // Layers for this call. `depthScale` lets a small control (a switch, a
        // tab) shade with fewer, tighter layers than a panel without needing a
        // second parameter in the skin file.
        inline int layers (float depthScale)
        {
            const float d = ostheme::style().shadow * depthScale;
            return juce::jlimit (2, 40, juce::roundToInt (d));
        }

        // The alpha an accent *area* fill gets, given what flat would use.
        //
        // Every plot in this app fills its area at 0.15-0.30, and every one of
        // those numbers was chosen against a plate that is a deliberately darker
        // box (kTextBg versus kWidgetBg) - the wash has to clear the plate's own
        // fill to be seen at all. Under neu the plate is the surface the widget
        // is standing on, so the same wash lands on a much lighter ground and
        // reads as a slab of colour: measured on the OSC page, the oscillator
        // fill came out (199,215,238) over a card of (216,226,244), i.e. a
        // 17-level step, where the reference's own oscillator measures a
        // 28-level step *from the card's own colour* and its envelope fades to
        // nothing at the baseline.
        //
        // One factor rather than ten hand-picked numbers, and the same argument
        // as `layers`: the difference between the two skins is systematic, so
        // the correction should be too. 0.60 was picked by matching the
        // reference's oscillator fill; the pale plots move by less, which is
        // what they needed.
        inline float areaAlpha (float flat)
        {
            return on() ? flat * 0.60f : flat;
        }

        // ---- raised: a box that looks like it comes out of the surface ------
        inline void raised (juce::Graphics& g, juce::Rectangle<float> r, float fallbackCorner,
                            juce::Colour fill, float depthScale = 1.0f,
                            Corner role = Corner::Auto)
        {
            const float c = resolveCorner (fallbackCorner, r, role);

            if (! on())
            {
                g.setColour (fill);
                g.fillRoundedRectangle (r, c);
                return;
            }

            const auto& st = ostheme::style();
            const int n = layers (depthScale);
            const float bias = juce::jmax (0.0f, st.lightBias);
            const float k = st.depth;

            // The shadow first and furthest, so the shape's own fill lands on
            // top of both and the middle stays clean. The two runs share their
            // geometry: 0.85 across and 1.0 down is the reference's key light,
            // and the alpha falls off faster than the offset grows, which is
            // what keeps the shading a rim instead of a haze.
            for (int i = n; i >= 1; --i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuDark.withAlpha (0.075f * k * (1.0f - t * 0.78f)));
                g.fillRoundedRectangle (r.expanded (t * 0.80f)
                                         .translated (t * 0.85f * bias, t * 1.00f),
                                        c + t * 0.80f);
            }

            for (int i = n; i >= 1; --i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuLight.withAlpha (0.105f * k * (1.0f - t * 0.70f)));
                g.fillRoundedRectangle (r.expanded (t * 0.80f)
                                         .translated (-t * 0.85f * bias, -t * 1.00f),
                                        c + t * 0.80f);
            }

            g.setColour (fill);
            g.fillRoundedRectangle (r, c);
        }

        // ---- inset: a groove cut into the surface ---------------------------
        inline void inset (juce::Graphics& g, juce::Rectangle<float> r, float fallbackCorner,
                           juce::Colour fill, float depthScale = 1.0f,
                           Corner role = Corner::Auto)
        {
            const float c = resolveCorner (fallbackCorner, r, role);

            if (! on())
            {
                g.setColour (fill);
                g.fillRoundedRectangle (r, c);
                return;
            }

            const auto& st = ostheme::style();
            const int n = layers (depthScale);
            const float k = st.depth;

            g.setColour (fill);
            g.fillRoundedRectangle (r, c);

            g.saveState();
            juce::Path clip;
            clip.addRoundedRectangle (r, c);
            g.reduceClipRegion (clip);

            // Top-left goes dark, bottom-right goes light - the exact opposite of
            // `raised`, and the whole reason the two read differently. The light
            // side is the stronger of the two here: a groove's far wall catches
            // the key light, and the reference draws it as a clearly visible
            // highlight rather than as the mere absence of a shadow.
            for (int i = 1; i <= n; ++i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuDark.withAlpha (0.15f * k * (1.0f - t * 0.80f)));
                g.drawRoundedRectangle (r.reduced (t * 1.8f).translated (-t * 0.9f, -t * 1.05f),
                                        juce::jmax (0.0f, c - t * 1.8f), 2.0f);
            }
            for (int i = 1; i <= n; ++i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuLight.withAlpha (0.19f * k * (1.0f - t * 0.80f)));
                g.drawRoundedRectangle (r.reduced (t * 1.8f).translated (t * 0.9f, t * 1.05f),
                                        juce::jmax (0.0f, c - t * 1.8f), 2.0f);
            }

            g.restoreState();
        }

        // ---- the same two, for a disc (knobs are round) ---------------------
        inline void raisedDisc (juce::Graphics& g, juce::Rectangle<float> r,
                                juce::Colour fill, float depthScale = 1.0f)
        {
            if (! on())
            {
                g.setColour (fill);
                g.fillEllipse (r);
                return;
            }

            const auto& st = ostheme::style();
            const int n = layers (depthScale);
            const float bias = juce::jmax (0.0f, st.lightBias);
            const float k = st.depth;

            for (int i = n; i >= 1; --i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuDark.withAlpha (0.085f * k * (1.0f - t * 0.76f)));
                g.fillEllipse (r.expanded (t * 0.75f)
                                .translated (t * 0.80f * bias, t * 0.95f));
            }
            for (int i = n; i >= 1; --i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuLight.withAlpha (0.115f * k * (1.0f - t * 0.65f)));
                g.fillEllipse (r.expanded (t * 0.75f)
                                .translated (-t * 0.80f * bias, -t * 0.95f));
            }

            g.setColour (fill);
            g.fillEllipse (r);
        }

        // ---- a groove, for a disc -------------------------------------------
        //  `inset` cannot do this one: its rim walks inward with rounded
        //  rectangles, so a socket drawn with it around a round lamp comes out a
        //  rounded square, and the lamp's own light runs out of it at the
        //  corners. Needed for exactly that shape - an LED is a lamp in a
        //  socket, and the socket has to be round because the lamp is.
        inline void insetDisc (juce::Graphics& g, juce::Rectangle<float> r,
                               juce::Colour fill, float depthScale = 1.0f)
        {
            if (! on())
            {
                g.setColour (fill);
                g.fillEllipse (r);
                return;
            }

            const auto& st = ostheme::style();
            const int n = layers (depthScale);
            const float k = st.depth;

            g.setColour (fill);
            g.fillEllipse (r);

            g.saveState();
            juce::Path clip;
            clip.addEllipse (r);
            g.reduceClipRegion (clip);

            for (int i = 1; i <= n; ++i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuDark.withAlpha (0.15f * k * (1.0f - t * 0.80f)));
                g.drawEllipse (r.reduced (t * 1.8f).translated (-t * 0.9f, -t * 1.05f), 2.0f);
            }
            for (int i = 1; i <= n; ++i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuLight.withAlpha (0.19f * k * (1.0f - t * 0.80f)));
                g.drawEllipse (r.reduced (t * 1.8f).translated (t * 0.9f, t * 1.05f), 2.0f);
            }

            g.restoreState();
        }

        // ---- a groove with no floor of its own ------------------------------
        //  `inset` minus its fill: the rim is drawn over whatever is already
        //  there, so the same call reads correctly on a card and on the page.
        //
        //  That context-independence is the whole point, and it came out of a
        //  measurement rather than a preference. `inset` takes a fill, so every
        //  caller has to name the surface it is cutting into - and EngineView,
        //  which draws every plot in the editor, is used both inside raised
        //  cards (the dock's envelope/LFO/random tiles) and directly on the page
        //  (the sample and take editors, the Fx responses). Handed kTextBg - the
        //  flat language's deliberately darker plot plate - it turned the
        //  oscillator plate into (206,217,237) against a card of (216,226,244),
        //  a *darker box*, which is the flat reading. Handed kWidgetBg it would
        //  have been wrong for the tiles instead, since the page's own colour is
        //  not the card's. Filling with nothing is right in both places, and it
        //  is also what the reference does: its oscillator plate measures
        //  (227,232,238) against a card of (223,228,234) - the same surface.
        inline void insetBehind (juce::Graphics& g, juce::Rectangle<float> r, float fallbackCorner,
                                 float depthScale = 1.0f)
        {
            if (! on())
                return;

            const auto& st = ostheme::style();
            const int n = layers (depthScale);
            const float c = resolveCorner (fallbackCorner, r);
            const float k = st.depth;

            // Kept in step with `inset`'s two runs, so a caller that switches
            // between them gets the same groove for the same rectangle.
            g.saveState();
            juce::Path clip;
            clip.addRoundedRectangle (r, c);
            g.reduceClipRegion (clip);

            for (int i = 1; i <= n; ++i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuDark.withAlpha (0.15f * k * (1.0f - t * 0.80f)));
                g.drawRoundedRectangle (r.reduced (t * 1.8f).translated (-t * 0.9f, -t * 1.05f),
                                        juce::jmax (0.0f, c - t * 1.8f), 2.0f);
            }
            for (int i = 1; i <= n; ++i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuLight.withAlpha (0.19f * k * (1.0f - t * 0.80f)));
                g.drawRoundedRectangle (r.reduced (t * 1.8f).translated (t * 0.9f, t * 1.05f),
                                        juce::jmax (0.0f, c - t * 1.8f), 2.0f);
            }

            g.restoreState();
        }

        // ---- a soft outline that is not a border ----------------------------
        //  `raised` on a shape whose fill the caller draws itself (a path, a
        //  waveform plate). Same shading, no fill.
        inline void raisedBehind (juce::Graphics& g, juce::Rectangle<float> r, float fallbackCorner,
                                  float depthScale = 1.0f)
        {
            if (! on())
                return;

            const auto& st = ostheme::style();
            const int n = layers (depthScale);
            const float c = resolveCorner (fallbackCorner, r);
            const float bias = juce::jmax (0.0f, st.lightBias);
            const float k = st.depth;

            // Kept byte-for-byte in step with `raised`: the two differ only in
            // whether they fill the shape, and a caller that switches between
            // them (the Fx pedal card, whose fill is a gradient) must not get a
            // different shadow for the same rectangle.
            for (int i = n; i >= 1; --i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuDark.withAlpha (0.075f * k * (1.0f - t * 0.78f)));
                g.fillRoundedRectangle (r.expanded (t * 0.80f)
                                         .translated (t * 0.85f * bias, t * 1.00f),
                                        c + t * 0.80f);
            }
            for (int i = n; i >= 1; --i)
            {
                const float t = (float) i / (float) n;
                g.setColour (st.neuLight.withAlpha (0.105f * k * (1.0f - t * 0.70f)));
                g.fillRoundedRectangle (r.expanded (t * 0.80f)
                                         .translated (-t * 0.85f * bias, -t * 1.00f),
                                        c + t * 0.80f);
            }
        }
    }
}
