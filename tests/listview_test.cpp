#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../slate/listview.h"
#include "../src/selection.h"

using namespace listview;

int main() {
    // At most `page` rows show, and shorter lists take only their own height.
    assert(visibleCount(0, 8) == 0);
    assert(visibleCount(5, 8) == 5);
    assert(visibleCount(50, 8) == 8);

    // Scroll stays within [0, count - page].
    assert(clampScroll(-2, 20, 8) == 0);
    assert(clampScroll(3, 20, 8) == 3);
    assert(clampScroll(99, 20, 8) == 12);
    assert(clampScroll(4, 5, 8) == 0);

    // Moving the selection scrolls only when it would leave the window.
    assert(reveal(0, 3, 20, 8) == 0);
    assert(reveal(0, 8, 20, 8) == 1);
    assert(reveal(5, 6, 20, 8) == 5);
    assert(reveal(5, 4, 20, 8) == 4);
    assert(reveal(12, 19, 20, 8) == 12);
    assert(reveal(0, 19, 5, 8) == 0);  // everything fits: never scrolls

    // Wheel scrolling clamps at both ends.
    assert(scrollBy(0, 3, 20, 8) == 3);
    assert(scrollBy(10, 3, 20, 8) == 12);
    assert(scrollBy(0, -3, 20, 8) == 0);

    // Up/Down wrap in both directions, even past a whole list.
    assert(wrap(0, -1, 20) == 19);
    assert(wrap(19, 1, 20) == 0);
    assert(wrap(0, -8, 5) == 2);
    assert(wrap(3, 8, 1) == 0);
    assert(wrap(0, 0, 0) == 0);

    // A hidden selection (-1) enters at the first row going down and the last going up, then wraps as usual.
    assert(selection::move(-1, 1, 4) == 0);
    assert(selection::move(-1, -1, 4) == 3);
    assert(selection::move(-1, 1, 0) == 0);
    assert(selection::move(0, -1, 4) == 3);
    assert(selection::move(3, 1, 4) == 0);

    // Page keys stop at the first and last row.
    assert(pageMove(0, 8, 20) == 8);
    assert(pageMove(8, 8, 20) == 16);
    assert(pageMove(16, 8, 20) == 19);
    assert(pageMove(0, -8, 20) == 0);
    assert(pageMove(3, 8, 5) == 4);

    // Click maps through the scroll offset and ignores outside rows.
    assert(hitRow(-1, 44, 2, 20, 8) == -1);
    assert(hitRow(0, 44, 2, 20, 8) == 2);
    assert(hitRow(44, 44, 2, 20, 8) == 3);
    assert(hitRow(43, 44, 2, 20, 8) == 2);
    assert(hitRow(7 * 44 + 43, 44, 2, 20, 8) == 9);
    assert(hitRow(8 * 44, 44, 2, 20, 8) == -1);  // below the visible rows
    assert(hitRow(4 * 44, 44, 0, 5, 8) == 4);
    assert(hitRow(5 * 44, 44, 0, 5, 8) == -1);   // below a short list
    assert(hitRow(0, 0, 0, 5, 8) == -1);

    // Section headers appear before the first visible row and on group changes.
    const int groups[] = {0, 0, 1, 1, 1, 0};
    auto same = [&](int a, int b) { return groups[a] == groups[b]; };
    Slot slots[16];
    int height = -1;
    int n = layoutSlots(0, 6, 4, 40, 20, 0, same, slots, 16, height);
    assert(n == 6);
    assert(height == 200);
    assert(slots[0].header && slots[0].row == 0 && slots[0].top == 0 && slots[0].height == 20);
    assert(!slots[1].header && slots[1].row == 0 && slots[1].top == 20);
    assert(!slots[2].header && slots[2].row == 1 && slots[2].top == 60);
    assert(slots[3].header && slots[3].row == 2 && slots[3].top == 100);
    assert(!slots[4].header && slots[4].row == 2 && slots[4].top == 120);
    assert(!slots[5].header && slots[5].row == 3 && slots[5].top == 160);
    assert(hitSlot(slots, n, 0) == -1);    // header
    assert(hitSlot(slots, n, 19) == -1);
    assert(hitSlot(slots, n, 20) == 0);
    assert(hitSlot(slots, n, 59) == 0);
    assert(hitSlot(slots, n, 60) == 1);
    assert(hitSlot(slots, n, 100) == -1);  // second header
    assert(hitSlot(slots, n, 120) == 2);
    assert(hitSlot(slots, n, 199) == 3);
    assert(hitSlot(slots, n, 200) == -1);

    // A scrolled window starts with a header for the first visible row's group.
    n = layoutSlots(2, 6, 4, 40, 20, 10, same, slots, 16, height);
    assert(n == 6);
    assert(height == 200);
    assert(slots[0].header && slots[0].row == 2 && slots[0].top == 10);
    assert(!slots[1].header && slots[1].row == 2 && slots[1].top == 30);
    assert(slots[4].header && slots[4].row == 5 && slots[4].top == 150);
    assert(!slots[5].header && slots[5].row == 5 && slots[5].top == 170);
    assert(hitSlot(slots, n, 10) == -1);
    assert(hitSlot(slots, n, 30) == 2);
    assert(hitSlot(slots, n, 150) == -1);
    assert(hitSlot(slots, n, 170) == 5);
    assert(hitSlot(slots, n, 209) == 5);
    assert(hitSlot(slots, n, 210) == -1);

    // Empty lists and page limits behave.
    n = layoutSlots(0, 0, 4, 40, 20, 0, same, slots, 16, height);
    assert(n == 0 && height == 0);
    n = layoutSlots(0, 6, 2, 40, 20, 0, same, slots, 16, height);
    assert(n == 3 && height == 100);  // header + rows 0 and 1, both in group 0
    assert(hitSlot(slots, n, 40) == 0);
    assert(hitSlot(slots, n, 99) == 1);

    // Per-row heights: a tall first row (the answer card) pushes the rest down and hit-tests as one row.
    n = layoutSlots(0, 6, 4, [](int row) { return row == 0 ? 140 : 38; }, 26, 0, same, slots, 16, height);
    assert(n == 6 && height == 26 + 140 + 38 + 26 + 38 + 38);
    assert(!slots[1].header && slots[1].top == 26 && slots[1].height == 140);
    assert(!slots[2].header && slots[2].row == 1 && slots[2].top == 166 && slots[2].height == 38);
    assert(hitSlot(slots, n, 165) == 0);
    assert(hitSlot(slots, n, 166) == 1);
    n = layoutSlots(0, 6, 4, 0, 20, 0, same, slots, 16, height);
    assert(n == 0 && height == 0);  // a zero row height lays out nothing

    {
        std::vector<int> rows{1, 20, 2, 30, 21, 3};  // section = tens digit
        groupBySection(rows, [](int a, int b) { return a / 10 == b / 10; });
        assert((rows == std::vector<int>{1, 2, 3, 20, 21, 30}));
    }
    std::puts("listview_test: all passed");
}
