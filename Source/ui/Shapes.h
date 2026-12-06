#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "NeuStyle.h"

// ============================================================================
//  The shape half of the parts layer.
//
//  NeuStyle says how a surface *shades* - raised, inset, disc, and the depth and
//  area compensations that go with them. It says nothing about how big a shape
//  is or how round its corner should be, which is why seventy-odd components
//  each made that decision locally and the project ended up with thirteen
//  distinct radii in 270 calls: 3 against 4 against 5, repeatedly.
//
//  This header is where that decision lives once. It is deliberately smaller
//  than the plan's sketch of it - the three painters (chip / field / section)
//  arrive with the first call site that is *only* one of those things, not
//  ahead of it. Writing a painter before its call site exists is how a shapes
//  header grows a parameter nobody can justify.
//
//  What is here now is the geometry: the roles, the constants, and the tool for
//  resolving a role against a rectangle under whichever skin is running.
// ============================================================================
namespace osui::shapes
{
    using neu::Corner;

    //  The three radii, by the job the shape does.
    //
    //  These are what a raw `fillRoundedRectangle` should be given instead of a
    //  number. Under a neu skin the primitives resolve a role against the skin
    //  instead (`radius` below), so a constant is only the flat skin's answer -
    //  which is exactly what it should be.
    inline constexpr float r_chip   = 3.0f;   // a row, a tab, a small button
    inline constexpr float r_card   = 6.0f;   // a panel, a popup, a tooltip
    inline constexpr float r_square = 0.0f;   // a separator, a plot frame - written out, not left empty

    //  A capsule: the radius a shape has when its ends are fully round. It is a
    //  function of the rectangle, never a number, because a hand-written 11 or
    //  13 for a 22 or 26px badge is the same decision with a trap in it - resize
    //  the badge and the corner silently stops being a capsule.
    inline float r_pill (juce::Rectangle<float> r)
    {
        return juce::jmin (r.getWidth(), r.getHeight()) * 0.5f;
    }

    //  The role, resolved against the skin that is running. Use this from a call
    //  site that belongs to a neu primitive's family but draws its own shape;
    //  everything else should pass the role straight to `neu::raised` / `inset`.
    inline float radius (Corner role, juce::Rectangle<float> r, float fallback)
    {
        return neu::resolveCorner (fallback, r, role);
    }

    //  Paddings and gaps, on the 4 grid that _notes/docs/UI_DE_AI_PLAN.md §6.3 sets for
    //  anything new. Old numbers stay where they are - they have pixel accounts
    //  to balance - but nothing gets added beside them.
    inline constexpr int pad_chip_h = 8;
    inline constexpr int pad_chip_v = 4;
    inline constexpr int pad_card   = 12;
    inline constexpr int gap_row    = 4;
}
