#pragma once
#include "../NotePattern.h"
#include <algorithm>
#include <cmath>

namespace osui::roll
{
    // Store the full musical span in pixels. Rounding individual step widths
    // leaves a gap even for ordinary patterns and loses partial MIDI steps.
    class Timeline
    {
        using Pattern = errasynth::NotePattern;

    public:
        static constexpr int keys = 46;

        void layout (int viewportWidth, int lengthTicks) noexcept
        {
            const auto length = std::clamp (lengthTicks, 1, Pattern::kMaxTicks);
            if (length != ticks_) fit();
            ticks_ = length;
            fitWidth_ = std::max (1, viewportWidth - keys);
        }

        void fit() noexcept { manualWidth_ = 0; }
        int ticks() const noexcept { return ticks_; }
        int width() const noexcept { return std::max (fitWidth_, manualWidth_); }
        int fullWidth() const noexcept { return keys + width(); }
        double stepWidth() const noexcept { return double (width()) * Pattern::kTicksPerStep / ticks_; }

        int xForTick (double tick) const noexcept
        {
            return keys + int (std::lround (tick * width() / ticks_));
        }

        double tickAtX (int x) const noexcept
        {
            return double (x - keys) * ticks_ / width();
        }

        // Keep the former 96 px/step zoom range on long rolls. A short
        // phrase may already be wider than that at fit, so allow 4x there.
        int maxFullWidth() const noexcept
        {
            return keys + std::max (4 * fitWidth_, 96 * ticks_ / Pattern::kTicksPerStep);
        }

        void zoomToWidth (int full) noexcept
        {
            manualWidth_ = full <= keys + fitWidth_ ? 0 : std::min (full, maxFullWidth()) - keys;
        }

        int zoomAt (int direction, int anchorX, int viewLeft) noexcept
        {
            const auto tick = tickAtX (anchorX);
            zoomToWidth (keys + int (std::lround (width() * (direction > 0 ? 1.2 : 1.0 / 1.2))));
            return std::clamp (viewLeft + xForTick (tick) - anchorX, 0, width() - fitWidth_);
        }

        // Suppress only the lines that would merge at overview scale.
        int gridTicks() const noexcept
        {
            int step = Pattern::kTicksPerStep;
            while (double (step) * width() < 4.0 * ticks_) step *= 2;
            return step;
        }

        int labelBars() const noexcept
        {
            int bars = 1;
            while (double (bars) * Pattern::kTicksPerBar * width() < 24.0 * ticks_) bars *= 2;
            return bars;
        }

    private:
        int ticks_ = Pattern::kTicksPerBar;
        int fitWidth_ = 1, manualWidth_ = 0;
    };
}
