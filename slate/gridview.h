// Grid layout and 2D selection arithmetic for Grid extension screens.
// Slate header: extracted from NanoCast for Windows, licensed under the GNU AGPL-3.0 (see LICENSE).
#pragma once
#include <algorithm>
#include <vector>

namespace gridview {

struct VisualRow {
    bool header = false;
    int first = -1;  // g_rows index of the header or the first tile
    int count = 0;   // tiles in this row when !header
};

struct Layout {
    int columns = 5;
    std::vector<VisualRow> rows;  // visual rows in paint order, headers included
    std::vector<int> rowOf;       // per g_rows index: VisualRow index, -1 for a header
    std::vector<int> colOf;       // per g_rows index: column in the row, -1 for a header
};

// Groups consecutive non-header rows into rows of `columns`, starting a fresh tile row after a header.
template <class IsHeader>
inline Layout build(int count, int columns, IsHeader isHeader) {
    Layout out;
    out.columns = columns < 1 ? 1 : columns;
    int n = (std::max)(0, count);
    out.rowOf.assign((size_t)n, -1);
    out.colOf.assign((size_t)n, -1);
    int open = -1;
    for (int i = 0; i < n; ++i) {
        if (isHeader(i)) {
            open = -1;
            VisualRow row;
            row.header = true;
            row.first = i;
            out.rows.push_back(row);
            continue;
        }
        if (open < 0 || out.rows[(size_t)open].count >= out.columns) {
            VisualRow row;
            row.first = i;
            out.rows.push_back(row);
            open = (int)out.rows.size() - 1;
        }
        VisualRow& row = out.rows[(size_t)open];
        int col = row.count++;
        out.rowOf[(size_t)i] = open;
        out.colOf[(size_t)i] = col;
    }
    return out;
}

inline int firstCell(const Layout& layout) {
    for (int i = 0; i < (int)layout.rowOf.size(); ++i)
        if (layout.rowOf[(size_t)i] >= 0) return i;
    return -1;
}

// Moves selection by dx columns within its row or dy grid rows, never landing on a header.
// Left/Right stop at the row edges; Up/Down clamp the column on a shorter row.
inline int move(const Layout& layout, int sel, int dx, int dy) {
    int count = (int)layout.rowOf.size();
    if (sel < 0 || sel >= count) return sel;
    int r = layout.rowOf[(size_t)sel];
    if (r < 0) return sel;
    const VisualRow& current = layout.rows[(size_t)r];
    int col = layout.colOf[(size_t)sel];
    if (dx) {
        int targetCol = col + dx;
        if (targetCol < 0 || targetCol >= current.count) return sel;
        return current.first + targetCol;
    }
    if (dy) {
        int step = dy > 0 ? 1 : -1;
        int remaining = dy > 0 ? dy : -dy;
        int rr = r;
        while (remaining > 0) {
            int next = rr + step;
            while (next >= 0 && next < (int)layout.rows.size() && layout.rows[(size_t)next].header) next += step;
            if (next < 0 || next >= (int)layout.rows.size()) break;
            rr = next;
            --remaining;
        }
        if (rr == r) return sel;
        const VisualRow& target = layout.rows[(size_t)rr];
        return target.first + (std::min)(col, target.count - 1);
    }
    return sel;
}

}  // namespace gridview
