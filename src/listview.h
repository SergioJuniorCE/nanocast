// Pure scroll arithmetic for a fixed-height list that shows at most `page` rows at a time.
#pragma once
#include <algorithm>

namespace listview {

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

}  // namespace listview
