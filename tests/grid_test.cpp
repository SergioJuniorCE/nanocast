#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../tinygui/gridview.h"

using namespace gridview;

int main() {
    // Plain grid: rows of `columns`, partial last row.
    auto grid = build(7, 3, [](int) { return false; });
    assert(grid.rows.size() == 3);
    assert(grid.rows[0].first == 0 && grid.rows[0].count == 3);
    assert(grid.rows[1].first == 3 && grid.rows[1].count == 3);
    assert(grid.rows[2].first == 6 && grid.rows[2].count == 1);
    assert(grid.rowOf[4] == 1 && grid.colOf[4] == 1);
    assert(firstCell(grid) == 0);

    // Left/Right stay inside the row; Up/Down move a full row and stop at the ends.
    assert(move(grid, 1, -1, 0) == 0);
    assert(move(grid, 1, 1, 0) == 2);
    assert(move(grid, 0, -1, 0) == 0);
    assert(move(grid, 2, 1, 0) == 2);
    assert(move(grid, 1, 0, 1) == 4);
    assert(move(grid, 4, 0, -1) == 1);
    assert(move(grid, 1, 0, -1) == 1);
    assert(move(grid, 4, 0, 1) == 7 - 1);  // clamps into the partial last row
    assert(move(grid, 6, 0, 1) == 6);
    assert(move(grid, 6, 0, -1) == 3);
    assert(move(grid, 1, 0, 4) == 6);      // page moves stop at the last row

    // Columns default to at least one.
    auto single = build(4, 0, [](int) { return false; });
    assert(single.columns == 1 && single.rows.size() == 4);

    // Sections: a header starts its own visual row and breaks tile rows.
    const bool headers[] = {true, false, false, true, false, false, false};
    auto sectioned = build(7, 2, [&](int i) { return headers[i]; });
    assert(sectioned.rows.size() == 5);
    assert(sectioned.rows[0].header && sectioned.rows[0].first == 0);
    assert(!sectioned.rows[1].header && sectioned.rows[1].first == 1 && sectioned.rows[1].count == 2);
    assert(sectioned.rows[2].header && sectioned.rows[2].first == 3);
    assert(!sectioned.rows[3].header && sectioned.rows[3].first == 4 && sectioned.rows[3].count == 2);
    assert(!sectioned.rows[4].header && sectioned.rows[4].first == 6 && sectioned.rows[4].count == 1);
    assert(firstCell(sectioned) == 1);
    assert(sectioned.rowOf[0] == -1 && sectioned.rowOf[3] == -1);
    assert(move(sectioned, 1, 1, 0) == 2);
    assert(move(sectioned, 2, 1, 0) == 2);      // row edge before header
    assert(move(sectioned, 1, 0, 1) == 4);      // skips the next header
    assert(move(sectioned, 2, 0, 1) == 5);
    assert(move(sectioned, 5, 0, -1) == 2);     // returns to same column
    assert(move(sectioned, 4, 0, 1) == 6);      // clamps into short row
    assert(move(sectioned, 4, 0, -1) == 1);
    assert(move(sectioned, 0, 1, 0) == 0);      // header is not selectable
    assert(move(sectioned, 2, 0, 2) == 7 - 1);  // two rows down past header and short row

    std::puts("grid tests passed");
    return 0;
}
