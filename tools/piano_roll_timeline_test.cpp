// Standalone C++17 regression, no editor, JUCE, audio or profile required.
// c++ -std=c++17 tools/piano_roll_timeline_test.cpp -o roll-test && ./roll-test
#include "../Source/ui/PianoRollTimeline.h"
#include <cstdio>

#define CHECK(condition) do { if (! (condition)) { \
    std::printf ("FAIL line %d: %s\n", __LINE__, #condition); return 1; } } while (false)

int main()
{
    using Timeline = osui::roll::Timeline;
    using Pattern = errasynth::NotePattern;
    Timeline time;
    time.layout (0, 0);
    CHECK (time.ticks() == 1 && time.width() > 0);

    int cases = 0;
    for (const int view : { 643, 816, 1083, 1260, 1901, 2560 })
    {
        for (const int length : { 1, 23, 24, 25, 192, 384, 768, 1535, 1536, 1537,
                                  3072, 6144, 12288, Pattern::kMaxTicks })
        {
            time.layout (view, length);
            CHECK (time.fullWidth() == view);
            CHECK (time.xForTick (0) == Timeline::keys);
            CHECK (time.xForTick (length) == view);
            for (int x = Timeline::keys; x <= view; ++x)
                CHECK (time.xForTick (time.tickAtX (x)) == x);
            for (int t = 0; t <= length; ++t)
            {
                const double expected = Timeline::keys + double (view - Timeline::keys) * t / length;
                CHECK (std::abs (time.xForTick (t) - expected) <= 0.5);
            }
            CHECK (double (time.gridTicks()) * time.width() / length >= 4.0);
            CHECK (double (time.labelBars()) * Pattern::kTicksPerBar * time.width() / length >= 24.0);

            int left = 0;
            for (int i = 0; i < 40; ++i)
            {
                const auto tick = time.tickAtX (left + view / 2);
                left = time.zoomAt (1, left + view / 2, left);
                CHECK (time.fullWidth() > view && time.fullWidth() <= time.maxFullWidth());
                CHECK (left >= 0 && left <= time.fullWidth() - view);
                CHECK (time.xForTick (tick) - left == view / 2);
            }
            CHECK (time.fullWidth() == time.maxFullWidth());
            const auto zoomed = time.fullWidth();
            time.layout (view, length); // local edit or tab switch
            CHECK (time.fullWidth() == zoomed);
            time.layout (view + 81, length);
            CHECK (time.fullWidth() == zoomed);
            time.layout (view, length);
            for (int i = 0; i < 40; ++i)
                left = time.zoomAt (-1, left + view / 2, left);
            CHECK (left == 0 && time.fullWidth() == view);
            time.zoomToWidth (view * 2);
            CHECK (time.fullWidth() == view * 2);
            time.fit(); // replaced phrase, same length
            CHECK (time.fullWidth() == view);
            time.zoomToWidth (view * 2);
            time.layout (view, length == 1 ? 2 : 1);
            CHECK (time.fullWidth() == view);
            ++cases;
        }
    }
    std::printf ("PASS %d layouts, exact edges, pointer zoom, re-layout, phrase replacement\n", cases);
}
