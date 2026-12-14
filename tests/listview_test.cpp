#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../src/listview.h"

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

    std::puts("listview_test: all passed");
}
