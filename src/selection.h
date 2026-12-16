// Palette list selection arithmetic: no row is selected (-1) until the first arrow key.
#pragma once

namespace selection {

// Like listview::wrap, but an invalid selection starts at the first row going down and the last going up.
inline int move(int sel, int delta, int count) {
    if (count <= 0) return 0;
    if (sel < 0 || sel >= count) return delta < 0 ? count - 1 : 0;
    int next = (sel + delta) % count;
    return next < 0 ? next + count : next;
}

}  // namespace selection
