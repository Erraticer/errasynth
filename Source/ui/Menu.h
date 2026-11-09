#pragma once

//  One way to open a popup menu.
//
//  Before this, every one of the editor's twenty-odd call sites wrote the same
//  three lines by hand, and each of them could get one of them wrong:
//
//      menu.setLookAndFeel (&getLookAndFeel());      // a menu is its own window
//      menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
//                          [] (int result) { ... });
//
//  Two of the three failed in ways that are invisible until someone measures:
//
//  *  A menu window resolves the *desktop* LookAndFeel, not the editor's, so a
//     site that forgot the setLookAndFeel call drew a dark V4 plate with 17px
//     Arial over a light interface. Nothing about the code says so.
//
//  *  The anchor decides where the menu goes - `calculateWindowPos` puts it at
//     `target.getX()` and `target.getBottom()`, left-aligned under the target
//     (`juce_PopupMenu.cpp:856-882`). Anchoring to a *container* instead of to
//     the thing that was clicked therefore puts the menu at the container's top
//     left, which on a `< name >` strip is the far end of the strip and on a
//     page is the far end of the page. That is the whole of "the positions are
//     not consistent": the menus were consistent with their anchors, and the
//     anchors were not consistent with the click.
//
//  So both decisions live here: the LookAndFeel comes from the anchor (no call
//  site can forget it, because there is nothing to remember), and the anchor is
//  named in the function being called - `show` for "under this control",
//  `showAt` for "at this point", which is what a right-click means.
//
//  Row height and menu width are not decided here. They come from
//  ErraSynthLookAndFeel::getIdealPopupMenuItemSizeWithOptions, which is the one
//  path every popup measures itself through.

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <utility>

namespace osui::menu
{
    //  Options for a menu that belongs to a control: left edge of the control,
    //  just under its bottom edge, flipping above it when there is no room.
    inline juce::PopupMenu::Options anchoredTo (juce::Component& anchor)
    {
        return juce::PopupMenu::Options().withTargetComponent (&anchor);
    }

    //  Options for a menu that belongs to a *point* - a right-click on a canvas,
    //  a curve, a cell. One pixel square rather than a zero-size rectangle:
    //  JUCE treats an empty target area as "no target" and centres the menu on
    //  the screen instead, which is a different bug that also looks like a
    //  positioning bug.
    inline juce::PopupMenu::Options anchoredAt (juce::Point<int> screenPosition)
    {
        return juce::PopupMenu::Options().withTargetScreenArea (
                   juce::Rectangle<int> (screenPosition.x, screenPosition.y, 1, 1));
    }

    //  Under `anchor`. `onResult` is called only for a real choice (result > 0);
    //  a dismissed menu is not a call with 0 to decode. It still has to carry
    //  its own lifetime guard - these menus are async and outlive the call, and
    //  only the caller knows what the owner is.
    template <typename OnResult>
    inline void show (juce::PopupMenu& menu, juce::Component& anchor, OnResult&& onResult)
    {
        menu.setLookAndFeel (&anchor.getLookAndFeel());
        menu.showMenuAsync (anchoredTo (anchor), std::forward<OnResult> (onResult));
    }

    //  At a point, in the anchor's skin. The anchor is still needed for the
    //  LookAndFeel even though it is not what the menu is positioned against.
    template <typename OnResult>
    inline void showAt (juce::PopupMenu& menu, juce::Component& anchor,
                        juce::Point<int> screenPosition, OnResult&& onResult)
    {
        menu.setLookAndFeel (&anchor.getLookAndFeel());
        menu.showMenuAsync (anchoredAt (screenPosition), std::forward<OnResult> (onResult));
    }

    //  For the call sites that need more than an anchor - a scroll position to
    //  start at, a width floor, a maximum column count. Same LookAndFeel rule.
    template <typename OnResult>
    inline void showWith (juce::PopupMenu& menu, juce::Component& anchor,
                          juce::PopupMenu::Options options, OnResult&& onResult)
    {
        menu.setLookAndFeel (&anchor.getLookAndFeel());
        menu.showMenuAsync (options, std::forward<OnResult> (onResult));
    }
}
