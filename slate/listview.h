// Pure scroll arithmetic for a fixed-height list that shows at most `page` rows at a time.
// Slate header: extracted from NanoCast for Windows, licensed under the GNU AGPL-3.0 (see LICENSE).
#pragma once
#include <algorithm>
#include <type_traits>
#include <vector>

namespace listview {

// Groups rows by section in the order each section first appears, keeping rank order inside a section,
// so the best row stays first and a section never shows its header twice.
template <class T, class Same>
inline void groupBySection(std::vector<T>& rows, Same same) {
    std::vector<T> out;
    out.reserve(rows.size());
    std::vector<bool> taken(rows.size());
    for (size_t i = 0; i < rows.size(); ++i) {
        if (taken[i]) continue;
        for (size_t j = i; j < rows.size(); ++j)
            if (!taken[j] && same(rows[i], rows[j])) {
                taken[j] = true;
                out.push_back(rows[j]);
            }
    }
    rows.swap(out);
}

inline int visibleCount(int count, int page) {
    return (std::max)(0, (std::min)(count, page));
}

inline int clampScroll(int scroll, int count, int page) {
    return (std::max)(0, (std::min)(scroll, (std::max)(0, count - page)));
}

// Scrolls as little as needed to keep `row` inside the window.
inline int reveal(int scroll, int row, int count, int page) {
    if (page <= 0 || count <= 0) return 0;
    row = (std::max)(0, (std::min)(row, count - 1));
    if (row < scroll) scroll = row;
    if (row >= scroll + page) scroll = row - page + 1;
    return clampScroll(scroll, count, page);
}

inline int scrollBy(int scroll, int delta, int count, int page) {
    return clampScroll(scroll + delta, count, page);
}

// Up/Down keep wrapping, as the launcher did before the list could scroll.
inline int wrap(int sel, int delta, int count) {
    if (count <= 0) return 0;
    int next = (sel + delta) % count;
    return next < 0 ? next + count : next;
}

inline int pageMove(int sel, int delta, int count) {
    if (count <= 0) return 0;
    return (std::max)(0, (std::min)(sel + delta, count - 1));
}

// Maps a click's y offset inside the list to its row, or -1 outside it.
inline int hitRow(int y, int rowHeight, int scroll, int count, int page) {
    if (y < 0 || rowHeight <= 0) return -1;
    int row = y / rowHeight;
    if (row >= visibleCount(count, page)) return -1;
    int index = scroll + row;
    return index < count ? index : -1;
}

// One painted list line: either a section header or a selectable row.
struct Slot {
    int row;
    int top;
    int height;
    bool header;
};

// A fixed row height, or a callable giving each row's height (the calculator's answer card is taller).
template <typename RowHeight>
inline int heightOf(const RowHeight& rowHeight, int row) {
    if constexpr (std::is_invocable_v<const RowHeight&, int>) return rowHeight(row);
    else return rowHeight;
}

// Lays out the visible slice with a section header before the first visible row
// and before any row whose group differs from the row above it. Returns the
// number of slots written (up to capacity) and sets height to the total height.
template <typename RowHeight, typename SameGroup>
inline int layoutSlots(int scroll, int count, int page, RowHeight rowHeight, int headerHeight, int startY,
                       SameGroup sameGroup, Slot* out, int capacity, int& height) {
    height = 0;
    if (headerHeight < 0) return 0;
    int y = startY, written = 0;
    int visible = visibleCount(count, page);
    for (int i = 0; i < visible && scroll + i < count; ++i) {
        int row = scroll + i, rowH = heightOf(rowHeight, row);
        if (rowH <= 0) return 0;
        if (i == 0 || !sameGroup(row - 1, row)) {
            if (out && written < capacity) out[written] = {row, y, headerHeight, true};
            if (written < capacity) ++written;
            y += headerHeight;
        }
        if (out && written < capacity) out[written] = {row, y, rowH, false};
        if (written < capacity) ++written;
        y += rowH;
    }
    height = y - startY;
    return written;
}

// Maps a y offset to its row through a laid-out slot list; headers and gaps give -1.
inline int hitSlot(const Slot* slots, int slotCount, int y) {
    for (int i = 0; i < slotCount; ++i)
        if (!slots[i].header && y >= slots[i].top && y < slots[i].top + slots[i].height) return slots[i].row;
    return -1;
}

}  // namespace listview
