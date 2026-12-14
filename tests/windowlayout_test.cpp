#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/windowlayout.h"

using namespace windowlayout;

static Rect at(int l, int t, int r, int b) { return {l, t, r, b}; }

static Rect layout(Command c, Rect frame, const std::vector<Screen>& screens,
                   std::optional<Rect> restore = std::nullopt,
                   std::optional<Command> lastTile = std::nullopt) {
    auto p = placement({c, frame, screens, restore, lastTile});
    assert(p);
    return p->rect;
}

int main() {
    // One 1920x1080 display with a 40 px taskbar at the bottom and a 16 px strip on top.
    std::vector<Screen> one = {{1, at(0, 0, 1920, 1080), at(0, 16, 1920, 1040)}};
    Rect screen1 = at(100, 100, 900, 700);

    // Halves use the work area, not the full display.
    assert(layout(Command::LeftHalf, screen1, one) == at(0, 16, 960, 1040));
    assert(layout(Command::RightHalf, screen1, one) == at(960, 16, 1920, 1040));
    assert(layout(Command::TopHalf, screen1, one) == at(0, 16, 1920, 528));
    assert(layout(Command::BottomHalf, screen1, one) == at(0, 528, 1920, 1040));

    // Four quarters.
    assert(layout(Command::TopLeftQuarter, screen1, one) == at(0, 16, 960, 528));
    assert(layout(Command::TopRightQuarter, screen1, one) == at(960, 16, 1920, 528));
    assert(layout(Command::BottomLeftQuarter, screen1, one) == at(0, 528, 960, 1040));
    assert(layout(Command::BottomRightQuarter, screen1, one) == at(960, 528, 1920, 1040));

    // Thirds on an odd width share rounded edges with no seam or overlap.
    std::vector<Screen> odd = {{1, at(0, 0, 1441, 900), at(0, 0, 1441, 900)}};
    Rect left = layout(Command::FirstThird, screen1, odd);
    Rect middle = layout(Command::CenterThird, screen1, odd);
    Rect right = layout(Command::LastThird, screen1, odd);
    assert(left == at(0, 0, 480, 900));
    assert(middle == at(480, 0, 961, 900));
    assert(right == at(961, 0, 1441, 900));
    assert(left.right == middle.left && middle.right == right.left);
    assert(left.left == 0 && right.right == 1441);

    // Portrait display: order-named thirds stack top to bottom, halves keep their side.
    std::vector<Screen> portrait = {{2, at(0, 0, 1080, 1920), at(0, 0, 1080, 1880)}};
    assert(layout(Command::FirstThird, screen1, portrait) == at(0, 0, 1080, 627));
    assert(layout(Command::CenterThird, screen1, portrait) == at(0, 627, 1080, 1253));
    assert(layout(Command::LastThird, screen1, portrait) == at(0, 1253, 1080, 1880));
    assert(layout(Command::TopHalf, screen1, portrait) == at(0, 0, 1080, 940));
    assert(layout(Command::BottomHalf, screen1, portrait) == at(0, 940, 1080, 1880));

    // Maximize fills the work area.
    assert(layout(Command::Maximize, screen1, one) == at(0, 16, 1920, 1040));

    // Almost Maximize is 90% centred; Reasonable Size is 60% capped at 1025x900 and centred.
    assert(layout(Command::AlmostMaximize, screen1, one) == at(96, 67, 1824, 989));
    assert(layout(Command::ReasonableSize, screen1, one) == at(448, 221, 1473, 835));
    std::vector<Screen> big = {{1, at(0, 0, 3840, 2160), at(0, 0, 3840, 2160)}};
    assert(layout(Command::ReasonableSize, screen1, big) == at(1408, 630, 2433, 1530));

    // Center keeps its size, capped to the work area, centred.
    assert(layout(Command::Center, at(100, 120, 700, 620), one) == at(660, 278, 1260, 778));
    assert(layout(Command::Center, at(0, 0, 3000, 2000), one) == at(0, 16, 1920, 1040));
    assert(layout(Command::Center, at(0, 0, 400, 300), one) == at(760, 378, 1160, 678));

    // Two displays side by side: proportional move, wrap around, and single-display no-op.
    std::vector<Screen> two = {
        {1, at(0, 0, 1920, 1080), at(0, 0, 1920, 1040)},
        {2, at(1920, 0, 3840, 1080), at(1920, 0, 3840, 1040)},
    };
    Rect window2 = at(480, 260, 1440, 780);
    assert(layout(Command::NextDisplay, window2, two) == at(2400, 260, 3360, 780));
    assert(layout(Command::PreviousDisplay, window2, two) == at(2400, 260, 3360, 780));
    auto prevFromSecond = placement({Command::PreviousDisplay, at(2400, 260, 3360, 780), two, std::nullopt, std::nullopt});
    assert(prevFromSecond && prevFromSecond->rect == at(480, 260, 1440, 780));
    assert(prevFromSecond->screenId == 1);
    assert(!placement({Command::NextDisplay, window2, one, std::nullopt, std::nullopt}));
    assert(!placement({Command::PreviousDisplay, window2, one, std::nullopt, std::nullopt}));

    // A window tiled on one display re-derives the same tile on the next, including portrait orientation.
    Rect leftHalfOn1 = layout(Command::LeftHalf, window2, two);
    auto movedTile = placement({Command::NextDisplay, leftHalfOn1, two, std::nullopt, Command::LeftHalf});
    assert(movedTile && movedTile->rect == at(1920, 0, 2880, 1040));
    assert(movedTile->screenId == 2 && movedTile->tile == Command::LeftHalf);
    std::vector<Screen> landscapeThenPortrait = {
        {1, at(0, 0, 1920, 1080), at(0, 0, 1920, 1040)},
        {2, at(1920, 0, 3000, 1920), at(1920, 0, 3000, 1880)},
    };
    auto portraitTile = placement({Command::NextDisplay, at(0, 0, 640, 1040),
                                   landscapeThenPortrait, std::nullopt, Command::FirstThird});
    assert(portraitTile && portraitTile->rect == at(1920, 0, 3000, 627));
    assert(portraitTile->tile == Command::FirstThird);

    // Host display: overlap wins over centre, then centre, then first display.
    std::vector<Screen> stacked = {
        {1, at(0, 0, 1000, 1000), at(0, 0, 1000, 1000)},
        {2, at(2000, 0, 3000, 1000), at(2000, 0, 3000, 1000)},
    };
    auto p = placement({Command::LeftHalf, at(950, 100, 2300, 900), stacked, std::nullopt, std::nullopt});
    assert(p && p->screenId == 2 && p->rect == at(2000, 0, 2500, 1000));
    p = placement({Command::LeftHalf, at(5000, 5000, 5200, 5200), stacked, std::nullopt, std::nullopt});
    assert(p && p->screenId == 1);

    // Restore returns the saved rect on its display, or centres a stranded one.
    auto restored = placement({Command::Restore, screen1, one, Rect{200, 200, 1000, 800}, std::nullopt});
    assert(restored && restored->rect == at(200, 200, 1000, 800) && restored->screenId == 1);
    restored = placement({Command::Restore, screen1, one, Rect{-500, -500, -300, -250}, std::nullopt});
    assert(restored && restored->rect == at(860, 403, 1060, 653));
    restored = placement({Command::Restore, screen1, one, Rect{-95, 100, 10, 300}, std::nullopt});
    assert(restored && restored->rect == at(908, 428, 1013, 628));  // only 10x200 visible -> centred
    assert(!placement({Command::Restore, screen1, one, std::nullopt, std::nullopt}));

    // Invisible resize borders: shift the target by the DWM margins so visible bounds land flush.
    Rect target = at(0, 16, 960, 520);
    assert(windowRectFor(target, at(100, 100, 900, 700), at(107, 100, 893, 693)) ==
           at(-7, 16, 967, 527));
    assert(windowRectFor(target, at(100, 100, 900, 700), at(100, 100, 900, 700)) == target);
    assert(windowRectFor(at(-1920, 0, 0, 1080), at(-1800, 100, -200, 900), at(-1793, 100, -207, 893)) ==
           at(-1927, 0, 7, 1087));

    // Bounded memory: newest commits survive, oldest are evicted.
    Memory<int> memory(2);
    memory.commit(1, at(0, 0, 10, 10), at(1, 1, 11, 11), Command::LeftHalf);
    memory.commit(2, at(0, 0, 20, 20), at(2, 2, 22, 22), std::nullopt);
    assert(memory.size() == 2 && memory.find(1) && memory.find(2));
    memory.commit(3, at(0, 0, 30, 30), at(3, 3, 33, 33), std::nullopt);
    assert(memory.size() == 2 && !memory.find(1) && memory.find(2) && memory.find(3));
    memory.commit(2, at(0, 0, 40, 40), at(4, 4, 44, 44), Command::RightHalf);  // refresh keeps it newest
    assert(memory.size() == 2 && memory.find(2) && memory.find(3) && !memory.find(1));
    memory.forget(3);
    assert(memory.size() == 1 && !memory.find(3));
    assert(approximatelyEqual(at(100, 100, 500, 500), at(102, 98, 502, 498)));
    assert(!approximatelyEqual(at(100, 100, 500, 500), at(103, 100, 500, 500)));

    std::puts("windowlayout_test: all passed");
}
