// Rooms: saved sets of windows for a project, with a layout that brings them to one display while
// other apps step back. Pure model, layout engine, matching, storage and Win32 glue, ported from
// Tinycast's Features/WindowManagement (Room*, RoomPlan, RoomLayoutEngine, RoomGrid, RoomArrangement,
// RoomParking, RoomStore, RoomRunner). AGPL-3.0, as Tinycast; adapted upstream from Rooms (MIT).
// shortcut: at most 64 windows per room and 128 rooms; raise if anyone needs more.
#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <winver.h>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "layouts.h"
#include "match.h"
#include "windowlayout.h"

namespace rooms {

using windowlayout::Rect;
constexpr int kMaxWindows = 64;
constexpr size_t kMaxRooms = 128;

struct Size {
    int width = 0, height = 0;
    bool operator==(const Size&) const = default;
};

struct Point {
    int x = 0, y = 0;
    bool operator==(const Point&) const = default;
};

struct Display {
    std::wstring device;
    Rect frame;  // full display bounds, for parking and overlap
    Rect work;   // work area
    bool operator==(const Display&) const = default;
};

struct Cell {
    int column = 0, columns = 0, row = 0, rows = 0;
    bool operator==(const Cell&) const = default;
};

enum class LayoutKind { Auto, Focus, Stack, Columns, Grid, Custom, Saved };

inline const wchar_t* kindName(LayoutKind kind) {
    switch (kind) {
    case LayoutKind::Auto: return L"auto";
    case LayoutKind::Focus: return L"focus";
    case LayoutKind::Stack: return L"stack";
    case LayoutKind::Columns: return L"columns";
    case LayoutKind::Grid: return L"grid";
    case LayoutKind::Custom: return L"custom";
    default: return L"saved";
    }
}

inline const wchar_t* kindTitle(LayoutKind kind) {
    switch (kind) {
    case LayoutKind::Auto: return L"Auto";
    case LayoutKind::Focus: return L"Focus";
    case LayoutKind::Stack: return L"Stack";
    case LayoutKind::Columns: return L"Columns";
    case LayoutKind::Grid: return L"Grid";
    case LayoutKind::Custom: return L"Custom";
    default: return L"As Arranged";
    }
}

inline std::optional<LayoutKind> parseKind(const std::wstring& text) {
    std::wstring s = layouts::trim(text);
    for (LayoutKind k : {LayoutKind::Auto, LayoutKind::Focus, LayoutKind::Stack, LayoutKind::Columns,
                         LayoutKind::Grid, LayoutKind::Custom, LayoutKind::Saved})
        if (_wcsicmp(s.c_str(), kindName(k)) == 0) return k;
    return std::nullopt;
}

inline const std::vector<LayoutKind>& allKinds() {
    static const std::vector<LayoutKind> kinds = {
        LayoutKind::Auto, LayoutKind::Focus, LayoutKind::Stack, LayoutKind::Columns,
        LayoutKind::Grid, LayoutKind::Custom, LayoutKind::Saved};
    return kinds;
}

// App identity for keeps, parks and minimums: the friendly app name, which both a window and an
// app picked from the launcher carry. Falls back to AppUserModelID or exe path when it is empty.
inline std::wstring appKey(const std::wstring& app, const std::wstring& appId, const std::wstring& appName) {
    if (!appName.empty()) return layouts::folded(appName);
    if (!appId.empty()) return layouts::folded(appId);
    return layouts::folded(app);
}

inline std::wstring windowKey(const std::wstring& app, const std::wstring& appId,
                              const std::wstring& appName = L"") {
    return appKey(app, appId, appName);
}

// ---- Layout engine -----------------------------------------------------------

constexpr Size kComfortable{480, 360};
constexpr Size kUsable{320, 240};
constexpr double kPeek = 32;

struct Area {
    Rect canvas;
    double gap = 0;
};

inline Area areaFor(Rect visible, double gap) {
    double g = windowlayout::sanitizedGap(gap, visible);
    return {windowlayout::canvas(visible, g), g};
}

inline std::vector<Size> padded(const std::vector<Size>& minimums, int count) {
    if ((int)minimums.size() == count) return minimums;
    return std::vector<Size>((size_t)(std::max)(0, count));
}

// Splits `total` by `weights` in whole pixels, never below `minimums`, which may overflow.
inline std::vector<int> distribute(double total, double gap, const std::vector<double>& minimums,
                                   const std::vector<double>& weights) {
    int count = (int)minimums.size();
    if (count <= 0) return {};
    double available = total - gap * (count - 1);
    std::vector<bool> fixed((size_t)count, false);
    std::vector<double> sizes((size_t)count, 0);
    auto weightAt = [&](int i) { return i < (int)weights.size() ? weights[(size_t)i] : 1.0; };
    for (;;) {
        double flexibleWeight = 0, fixedSpace = 0;
        for (int i = 0; i < count; ++i) {
            if (fixed[(size_t)i]) fixedSpace += sizes[(size_t)i];
            else flexibleWeight += weightAt(i);
        }
        if (flexibleWeight <= 0) break;
        for (int i = 0; i < count; ++i)
            if (!fixed[(size_t)i]) sizes[(size_t)i] = (std::max)(0.0, available - fixedSpace) * weightAt(i) / flexibleWeight;
        bool changed = false;
        for (int i = 0; i < count; ++i)
            if (!fixed[(size_t)i] && sizes[(size_t)i] < minimums[(size_t)i]) {
                sizes[(size_t)i] = minimums[(size_t)i];
                fixed[(size_t)i] = true;
                changed = true;
            }
        if (!changed) break;
    }
    std::vector<int> rounded((size_t)count, 0);
    double sum = 0;
    for (int i = 0; i < count; ++i) {
        rounded[(size_t)i] = (int)std::floor(sizes[(size_t)i]);
        sum += rounded[(size_t)i];
    }
    int spare = (int)std::floor(available - sum);
    std::vector<int> order((size_t)count);
    for (int i = 0; i < count; ++i) order[(size_t)i] = i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        double ra = sizes[(size_t)a] - rounded[(size_t)a], rb = sizes[(size_t)b] - rounded[(size_t)b];
        return ra != rb ? ra > rb : a < b;
    });
    for (int index : order) {
        if (spare <= 0) break;
        rounded[(size_t)index] += 1;
        spare -= 1;
    }
    return rounded;
}

inline std::vector<Rect> gridRects(int count, int columns, Rect rect, double gap,
                                   const std::vector<Size>& given) {
    if (count <= 0) return {};
    columns = (std::max)(1, columns);
    int rows = (count + columns - 1) / columns;
    std::vector<Size> minimums = padded(given, count);
    std::vector<std::vector<int>> rowItems;
    std::vector<double> rowMinimums;
    for (int row = 0; row < rows; ++row) {
        int start = row * columns, end = (std::min)(count, start + columns);
        std::vector<int> items;
        double minHeight = 0;
        for (int i = start; i < end; ++i) {
            items.push_back(i);
            minHeight = (std::max)(minHeight, (double)minimums[(size_t)i].height);
        }
        rowItems.push_back(std::move(items));
        rowMinimums.push_back(minHeight);
    }
    std::vector<double> evenRows((size_t)rows, 1.0);
    std::vector<int> heights = distribute(rect.bottom - rect.top, gap, rowMinimums, evenRows);
    std::vector<Rect> frames;
    double y = rect.top;
    for (int row = 0; row < rows; ++row) {
        const auto& items = rowItems[(size_t)row];
        std::vector<double> mins;
        for (int item : items) mins.push_back((double)minimums[(size_t)item].width);
        std::vector<double> even((size_t)items.size(), 1.0);
        std::vector<int> widths = distribute(rect.right - rect.left, gap, mins, even);
        double x = rect.left;
        for (int width : widths) {
            frames.push_back(windowlayout::rounded(x, y, x + width, y + heights[(size_t)row]));
            x += width + gap;
        }
        y += heights[(size_t)row] + gap;
    }
    return frames;
}

using Rects = std::vector<Rect>;

inline double rowMinimumWidth(const std::vector<int>& order, int columns, const std::vector<Size>& minimums,
                              double gap) {
    double best = 0;
    for (size_t start = 0; start < order.size(); start += (size_t)columns) {
        size_t end = (std::min)(order.size(), start + (size_t)columns);
        double sum = 0;
        for (size_t i = start; i < end; ++i) sum += minimums[(size_t)order[i]].width;
        sum += gap * (double)(end - start - 1);
        best = (std::max)(best, sum);
    }
    return best;
}

inline std::vector<Rects> focusArrangements(int count, const Area& area, const std::vector<Size>& minimums) {
    if (count <= 1) return {{area.canvas}};
    std::vector<int> side;
    for (int i = 1; i < count; ++i) side.push_back(i);
    int preferredColumns = (int)side.size() > 3 ? 2 : 1;
    std::vector<std::vector<int>> orders{side};
    int widest = side[0];
    for (int index : side)
        if (minimums[(size_t)index].width > minimums[(size_t)widest].width) widest = index;
    if (widest != side.back() && minimums[(size_t)widest].width > 0) {
        std::vector<int> reordered;
        for (int index : side)
            if (index != widest) reordered.push_back(index);
        reordered.push_back(widest);
        orders.push_back(std::move(reordered));
    }
    struct Option {
        Rects rects;
        int heroWidth = 0;
        bool isPreferred = false, isReordered = false;
        int rank = 0;
    };
    std::vector<Option> options;
    const Rect canvas = area.canvas;
    for (double share : {0.6, 0.5}) {
        for (int columns = 1; columns <= (std::min)(3, (int)side.size()); ++columns) {
            for (size_t orderIndex = 0; orderIndex < orders.size(); ++orderIndex) {
                const auto& order = orders[orderIndex];
                double sideWidth = rowMinimumWidth(order, columns, minimums, area.gap);
                std::vector<int> widths = distribute(canvas.right - canvas.left, area.gap,
                                                     {(double)minimums[0].width, sideWidth}, {share, 1 - share});
                Rect hero{canvas.left, canvas.top, canvas.left + widths[0], canvas.bottom};
                Rect column = windowlayout::rounded((double)hero.right + area.gap, canvas.top,
                                                    (double)hero.right + area.gap + widths[1], canvas.bottom);
                std::vector<Size> sideMin;
                for (int index : order) sideMin.push_back(minimums[(size_t)index]);
                Rects cells = gridRects((int)order.size(), columns, column, area.gap, sideMin);
                Rects rects((size_t)count);
                rects[0] = hero;
                for (size_t i = 0; i < order.size() && i < cells.size(); ++i) rects[(size_t)order[i]] = cells[i];
                options.push_back({std::move(rects), widths[0],
                                   columns == preferredColumns && share == 0.6 && orderIndex == 0,
                                   orderIndex > 0, (int)options.size()});
            }
        }
    }
    std::stable_sort(options.begin(), options.end(), [](const Option& lhs, const Option& rhs) {
        if (lhs.isPreferred != rhs.isPreferred) return lhs.isPreferred;
        if (std::abs(lhs.heroWidth - rhs.heroWidth) > 1) return lhs.heroWidth > rhs.heroWidth;
        if (lhs.isReordered != rhs.isReordered) return !lhs.isReordered;
        return lhs.rank < rhs.rank;
    });
    std::vector<Rects> out;
    out.reserve(options.size());
    for (auto& option : options) out.push_back(std::move(option.rects));
    return out;
}

inline Rects stackArrangement(int count, const Area& area, const std::vector<Size>& minimums) {
    const Rect& canvas = area.canvas;
    if (count <= 1) return {canvas};
    Size sideMinimum;
    for (int i = 1; i < count; ++i) {
        sideMinimum.width = (std::max)(sideMinimum.width, minimums[(size_t)i].width);
        sideMinimum.height = (std::max)(sideMinimum.height, minimums[(size_t)i].height);
    }
    std::vector<int> widths = distribute(canvas.right - canvas.left, area.gap,
                                         {(double)minimums[0].width, (double)sideMinimum.width}, {0.6, 0.4});
    Rect hero{canvas.left, canvas.top, canvas.left + widths[0], canvas.bottom};
    int behind = count - 2;
    double peek = (std::min)(kPeek, std::floor((std::max)(0.0, (canvas.bottom - canvas.top - sideMinimum.height) /
                                                                  (double)(std::max)(1, behind))));
    double height = (canvas.bottom - canvas.top) - peek * behind;
    double x = hero.right + area.gap;
    Rects frames{hero};
    for (int index = 0; index < count - 1; ++index) {
        double y = canvas.top + peek * (behind - index);
        frames.push_back(windowlayout::rounded(x, y, x + widths[1], y + height));
    }
    return frames;
}

inline std::vector<Rects> arrangements(int count, LayoutKind kind, const Area& area,
                                       const std::vector<Size>& given) {
    std::vector<Size> minimums = given;
    for (Size& m : minimums) {
        m.width = (std::max)(m.width, kUsable.width);
        m.height = (std::max)(m.height, kUsable.height);
    }
    if (kind == LayoutKind::Focus) return focusArrangements(count, area, minimums);
    if (kind == LayoutKind::Columns) {
        int preferred = (std::min)(count, 4);
        std::vector<Rects> out;
        for (int columns = preferred; columns >= 1; --columns)
            out.push_back(gridRects(count, columns, area.canvas, area.gap, minimums));
        return out;
    }
    int preferred = (int)std::ceil(std::sqrt((double)count));
    std::vector<int> candidates{preferred, preferred + 1, (std::max)(1, preferred - 1)};
    std::vector<Rects> out;
    for (int columns : candidates)
        if (columns <= count) out.push_back(gridRects(count, columns, area.canvas, area.gap, minimums));
    return out;
}

inline double overflow(const Rects& rects, const Rect& box) {
    double sum = 0;
    for (const Rect& r : rects) {
        sum += (std::max)(0, box.left - r.left) + (std::max)(0, r.right - box.right) +
               (std::max)(0, box.top - r.top) + (std::max)(0, r.bottom - box.bottom);
    }
    return sum;
}

inline bool works(const Rects& rects, const Rect& box) {
    if (overflow(rects, box) >= 1) return false;
    for (const Rect& r : rects)
        if (r.right - r.left < kUsable.width - 1 || r.bottom - r.top < kUsable.height - 1) return false;
    return true;
}

inline bool fits(int count, LayoutKind kind, Rect visible, double gap, const std::vector<Size>& minimums = {}) {
    if (count <= 0) return false;
    if (kind == LayoutKind::Auto || kind == LayoutKind::Stack || kind == LayoutKind::Custom ||
        kind == LayoutKind::Saved)
        return true;
    Area area = areaFor(visible, gap);
    for (const Rects& rects : arrangements(count, kind, area, padded(minimums, count)))
        if (works(rects, area.canvas)) return true;
    return false;
}

inline LayoutKind autoKind(int count, Rect visible, double gap, const std::vector<Size>& given = {}) {
    if (count <= 1) return LayoutKind::Focus;
    Area area = areaFor(visible, gap);
    std::vector<Size> minimums = padded(given, count);
    const LayoutKind order[3] = {count <= 4 ? LayoutKind::Focus : LayoutKind::Grid, LayoutKind::Columns,
                                 count <= 4 ? LayoutKind::Grid : LayoutKind::Focus};
    for (LayoutKind kind : order) {
        std::vector<Rects> options;
        for (auto& rects : arrangements(count, kind, area, minimums)) {
            if (kind == LayoutKind::Columns) {
                bool singleRow = true;
                for (size_t i = 1; i < rects.size(); ++i)
                    if (rects[i].top != rects[0].top) singleRow = false;
                if (!singleRow) continue;
            }
            options.push_back(std::move(rects));
        }
        const Rects* fit = nullptr;
        for (const Rects& rects : options)
            if (works(rects, area.canvas)) {
                fit = &rects;
                break;
            }
        if (!fit) continue;
        bool roomy = true;
        for (size_t i = 1; i < fit->size(); ++i) {
            const Rect& r = (*fit)[i];
            if (r.right - r.left < kComfortable.width - 1 || r.bottom - r.top < kComfortable.height - 1)
                roomy = false;
        }
        if (roomy) return kind;
    }
    return LayoutKind::Stack;
}

inline Rects frames(int count, LayoutKind kind, Rect visible, double gap, const std::vector<Size>& given = {}) {
    if (count <= 0) return {};
    Area area = areaFor(visible, gap);
    std::vector<Size> minimums = padded(given, count);
    if (kind == LayoutKind::Auto || kind == LayoutKind::Custom || kind == LayoutKind::Saved) {
        LayoutKind tidy = autoKind(count, visible, gap, minimums);
        return frames(count, tidy, visible, gap, minimums);
    }
    if (kind == LayoutKind::Stack) {
        Rects out = stackArrangement(count, area, minimums);
        for (Rect& r : out) r = windowlayout::clamped(r, area.canvas);
        return out;
    }
    std::vector<Rects> candidates = arrangements(count, kind, area, minimums);
    const Rects* best = nullptr;
    for (const Rects& rects : candidates)
        if (works(rects, area.canvas)) {
            best = &rects;
            break;
        }
    if (!best) {
        double least = 0;
        for (const Rects& rects : candidates) {
            double spill = overflow(rects, area.canvas);
            if (!best || spill < least) {
                best = &rects;
                least = spill;
            }
        }
    }
    Rects out = best ? *best : Rects{};
    for (Rect& r : out) r = windowlayout::clamped(r, area.canvas);
    return out;
}

inline bool isClean(const Rects& rects, const Rect& box) {
    if (overflow(rects, box) >= 1) return false;
    for (size_t i = 0; i < rects.size(); ++i)
        for (size_t j = i + 1; j < rects.size(); ++j) {
            Rect shared = windowlayout::intersect(rects[i], rects[j]);
            if (shared.right - shared.left > 1 && shared.bottom - shared.top > 1) return false;
        }
    return true;
}

// ---- The grid ----------------------------------------------------------------

constexpr int kGridUnits = 12;

inline bool gridValid(const std::vector<Cell>& cells) {
    for (const Cell& c : cells) {
        if (c.column < 0 || c.column >= kGridUnits || c.row < 0 || c.row >= kGridUnits) return false;
        if (c.columns <= 0 || c.columns > kGridUnits - c.column) return false;
        if (c.rows <= 0 || c.rows > kGridUnits - c.row) return false;
    }
    return true;
}

inline bool cellOverlaps(const Cell& lhs, const Cell& rhs) {
    return lhs.column < rhs.column + rhs.columns && rhs.column < lhs.column + lhs.columns &&
           lhs.row < rhs.row + rhs.rows && rhs.row < lhs.row + lhs.rows;
}

// Grows each window into empty grid space beside it, so no hole survives loose dragging.
inline std::vector<Cell> fillingHoles(std::vector<Cell> cells) {
    if (!gridValid(cells)) return cells;
    auto isFree = [&](int column, int row, size_t except) {
        if (column < 0 || column >= kGridUnits || row < 0 || row >= kGridUnits) return false;
        for (size_t other = 0; other < cells.size(); ++other) {
            if (other == except) continue;
            const Cell& c = cells[other];
            if (column >= c.column && column < c.column + c.columns && row >= c.row &&
                row < c.row + c.rows)
                return false;
        }
        return true;
    };
    bool grew = true;
    while (grew) {
        grew = false;
        for (size_t index = 0; index < cells.size(); ++index) {
            Cell cell = cells[index];
            bool left = true, right = true;
            for (int row = cell.row; row < cell.row + cell.rows; ++row) {
                if (!isFree(cell.column - 1, row, index)) left = false;
                if (!isFree(cell.column + cell.columns, row, index)) right = false;
            }
            if (left) {
                cells[index].column -= 1;
                cells[index].columns += 1;
                grew = true;
            }
            if (right) {
                cells[index].columns += 1;
                grew = true;
            }
            int columnStart = cells[index].column;
            int columnEnd = cells[index].column + cells[index].columns;
            bool up = true, down = true;
            for (int column = columnStart; column < columnEnd; ++column) {
                if (!isFree(column, cell.row - 1, index)) up = false;
                if (!isFree(column, cell.row + cell.rows, index)) down = false;
            }
            if (up) {
                cells[index].row -= 1;
                cells[index].rows += 1;
                grew = true;
            }
            if (down) {
                cells[index].rows += 1;
                grew = true;
            }
        }
    }
    return cells;
}

inline std::optional<std::vector<Cell>> cellsFor(const std::vector<Rect>& framesIn, Rect visible, double gap) {
    if (visible.right - visible.left <= 0 || visible.bottom - visible.top <= 0) return std::nullopt;
    Area area = areaFor(visible, gap);
    Rect box = area.canvas;
    double w = box.right - box.left, h = box.bottom - box.top;
    if (!std::isfinite(w) || !std::isfinite(h) || w <= 0 || h <= 0) return std::nullopt;
    auto snap = [&](double value, double origin, double length) {
        long long v = std::llround((value - origin) / length * kGridUnits);
        return (int)(std::max)(0LL, (std::min)((long long)kGridUnits, v));
    };
    std::vector<Cell> cells;
    for (const Rect& frame : framesIn) {
        int column = snap(frame.left, box.left, w), end = snap(frame.right, box.left, w);
        int row = snap(frame.top, box.top, h), bottom = snap(frame.bottom, box.top, h);
        if (end <= column || bottom <= row) return std::nullopt;
        cells.push_back({column, end - column, row, bottom - row});
    }
    for (size_t i = 0; i < cells.size(); ++i)
        for (size_t j = i + 1; j < cells.size(); ++j)
            if (cellOverlaps(cells[i], cells[j])) return std::nullopt;
    return fillingHoles(std::move(cells));
}

inline std::optional<std::vector<Rect>> gridFrames(const std::vector<Cell>& givenCells, Rect visible, double gap,
                                                   const std::vector<Size>& givenMinimums = {}) {
    if (!gridValid(givenCells)) return std::nullopt;
    Area area = areaFor(visible, gap);
    Rect box = area.canvas;
    std::vector<Size> minimums = givenMinimums.size() == givenCells.size()
                                     ? givenMinimums
                                     : std::vector<Size>(givenCells.size());
    std::vector<Cell> cells = fillingHoles(givenCells);
    double columnMinimums[kGridUnits] = {}, rowMinimums[kGridUnits] = {};
    for (size_t i = 0; i < cells.size(); ++i) {
        const Cell& c = cells[i];
        double perColumn = ((double)minimums[i].width - area.gap * (c.columns - 1)) / c.columns;
        for (int column = c.column; column < c.column + c.columns; ++column)
            columnMinimums[column] = (std::max)(columnMinimums[column], perColumn);
        double perRow = ((double)minimums[i].height - area.gap * (c.rows - 1)) / c.rows;
        for (int row = c.row; row < c.row + c.rows; ++row)
            rowMinimums[row] = (std::max)(rowMinimums[row], perRow);
    }
    std::vector<double> even(kGridUnits, 1.0);
    std::vector<double> colMins(columnMinimums, columnMinimums + kGridUnits);
    std::vector<double> rowMins(rowMinimums, rowMinimums + kGridUnits);
    std::vector<int> widths = distribute(box.right - box.left, area.gap, colMins, even);
    std::vector<int> heights = distribute(box.bottom - box.top, area.gap, rowMins, even);
    auto edge = [&](const std::vector<int>& sizes, double start, int index) {
        double value = start;
        for (int i = 0; i < index; ++i) value += sizes[(size_t)i];
        return value + area.gap * index;
    };
    std::vector<Rect> out;
    for (const Cell& cell : cells) {
        double left = edge(widths, box.left, cell.column);
        double right = edge(widths, box.left, cell.column + cell.columns) - area.gap;
        double top = edge(heights, box.top, cell.row);
        double bottom = edge(heights, box.top, cell.row + cell.rows) - area.gap;
        out.push_back(windowlayout::rounded(left, top, right, bottom));
    }
    return out;
}

// ---- The room record ---------------------------------------------------------

struct UnitFrame {
    double x = 0, y = 0, width = 1, height = 1;
    bool operator==(const UnitFrame&) const = default;
};

struct Window {
    std::wstring app, appId, appName, title;
    // shortcut: window handles are session-only, so rooms match by app and title after a restart.
    unsigned long long hwnd = 0;  // runtime only, never written to rooms.ini
    UnitFrame unitFrame;
    std::optional<Cell> cell;
    bool operator==(const Window&) const = default;
};

struct Room {
    std::wstring name;
    std::vector<Window> windows;
    LayoutKind layout = LayoutKind::Auto;
    std::map<std::wstring, LayoutKind> layoutsByDisplay;
    long long lastEntered = 0;  // unix seconds, 0 never

    LayoutKind layoutOn(const std::wstring& display) const {
        auto it = layoutsByDisplay.find(layouts::folded(display));
        return it == layoutsByDisplay.end() ? layout : it->second;
    }
    bool operator==(const Room&) const = default;
};

inline UnitFrame makeUnitFrame(Rect frame, Rect visible) {
    int w = visible.right - visible.left, h = visible.bottom - visible.top;
    if (w <= 0 || h <= 0) return {};
    auto fraction = [](double value) { return std::round(value * 10000.0) / 10000.0; };
    return {fraction((frame.left - visible.left) / (double)w),
            fraction((frame.top - visible.top) / (double)h), fraction((frame.right - frame.left) / (double)w),
            fraction((frame.bottom - frame.top) / (double)h)};
}

inline Rect frameIn(const UnitFrame& u, Rect visible) {
    double w = visible.right - visible.left, h = visible.bottom - visible.top;
    return windowlayout::rounded(visible.left + u.x * w, visible.top + u.y * h,
                                 visible.left + (u.x + u.width) * w, visible.top + (u.y + u.height) * h);
}

// ---- Reading and learning an arrangement ------------------------------------

struct Reading {
    LayoutKind kind = LayoutKind::Saved;
    std::vector<int> order;
    double distance = 0;
    std::optional<std::vector<Cell>> cells;
};

inline double rectDistance(Rect a, Rect b) {
    return (std::abs(a.left - b.left) + std::abs(a.top - b.top) + std::abs(a.right - b.right) +
            std::abs(a.bottom - b.bottom)) / 4.0;
}

inline constexpr double kArrangementTolerance = 40;

inline Reading readArrangement(const std::vector<Rect>& framesIn, Rect visible, double gap,
                               const std::vector<Size>& minimums = {}) {
    int count = (int)framesIn.size();
    Reading identity;
    identity.order.resize((size_t)count);
    for (int i = 0; i < count; ++i) identity.order[(size_t)i] = i;
    if (count <= 1) {
        identity.kind = count == 1 ? LayoutKind::Focus : LayoutKind::Saved;
        identity.distance = 0;
        return identity;
    }
    Reading best{LayoutKind::Saved, identity.order, std::numeric_limits<double>::infinity(), std::nullopt};
    for (LayoutKind kind : {LayoutKind::Focus, LayoutKind::Stack, LayoutKind::Columns, LayoutKind::Grid}) {
        Rects spots = frames(count, kind, visible, gap, minimums);
        std::vector<bool> used((size_t)count, false);
        std::vector<int> order;
        double worst = 0;
        for (const Rect& spot : spots) {
            int nearest = -1;
            double nearestDistance = std::numeric_limits<double>::infinity();
            for (int i = 0; i < count; ++i) {
                if (used[(size_t)i]) continue;
                double d = rectDistance(framesIn[(size_t)i], spot);
                if (d < nearestDistance) {
                    nearestDistance = d;
                    nearest = i;
                }
            }
            if (nearest < 0) break;
            used[(size_t)nearest] = true;
            order.push_back(nearest);
            worst = (std::max)(worst, nearestDistance);
        }
        if ((int)order.size() == count && worst < best.distance) {
            best.kind = kind;
            best.order = std::move(order);
            best.distance = worst;
            best.cells.reset();
        }
    }
    if (best.distance <= kArrangementTolerance) return best;
    if (auto cells = cellsFor(framesIn, visible, gap)) {
        return {LayoutKind::Custom, identity.order, best.distance, cells};
    }
    return {LayoutKind::Saved, identity.order, best.distance, std::nullopt};
}

struct LiveWindow {
    unsigned long long hwnd = 0;
    std::wstring app, appId, appName, title;
    Rect frame;
    bool minimized = false;
    bool maximized = false;
    bool operator==(const LiveWindow&) const = default;
};

// `room` rebuilt from open windows, then `kept`: members no open window filled.
inline std::pair<Room, Reading> learnRoom(const Room& room, const std::vector<LiveWindow>& windows,
                                          const std::vector<Window>& kept, const Display& screen,
                                          bool spansDisplays, double gap, const std::vector<Size>& minimums,
                                          bool keepsOrder) {
    std::vector<Rect> framesIn;
    framesIn.reserve(windows.size());
    for (const auto& w : windows) framesIn.push_back(w.frame);
    Reading reading = readArrangement(framesIn, screen.work, gap, minimums);
    if (spansDisplays || (keepsOrder && reading.kind == LayoutKind::Saved)) {
        reading.kind = LayoutKind::Auto;
        reading.order.resize(windows.size());
        for (size_t i = 0; i < windows.size(); ++i) reading.order[i] = (int)i;
        reading.cells.reset();
    }
    std::vector<size_t> ordered;
    if (keepsOrder) {
        for (size_t i = 0; i < windows.size(); ++i) ordered.push_back(i);
    } else {
        for (int index : reading.order)
            if (index >= 0 && index < (int)windows.size()) ordered.push_back((size_t)index);
        if (ordered.size() != windows.size()) {
            ordered.clear();
            for (size_t i = 0; i < windows.size(); ++i) ordered.push_back(i);
        }
    }
    std::vector<Window> learned;
    learned.reserve(ordered.size());
    for (size_t i : ordered) {
        const LiveWindow& live = windows[i];
        Window w;
        w.app = live.app;
        w.appId = live.appId;
        w.appName = live.appName;
        w.title = live.title;
        w.hwnd = live.hwnd;
        w.unitFrame = makeUnitFrame(live.frame, screen.work);
        learned.push_back(std::move(w));
    }
    if (reading.kind == LayoutKind::Custom && reading.cells && reading.cells->size() == learned.size())
        for (size_t i = 0; i < learned.size(); ++i) learned[i].cell = (*reading.cells)[i];
    Room updated = room;
    updated.windows = std::move(learned);
    for (const Window& w : kept) updated.windows.push_back(w);
    updated.layoutsByDisplay[layouts::folded(screen.device)] = reading.kind;
    return {std::move(updated), reading};
}

// ---- Matching ----------------------------------------------------------------

inline bool sameApp(const std::wstring& appA, const std::wstring& appIdA, const std::wstring& appB,
                    const std::wstring& appIdB) {
    return layouts::sameIdentity(appA, appIdA, appB, appIdB);
}

// An app picked from the launcher has no exe path yet; once launched, its window is found by name.
inline bool sameApp(const Window& saved, const LiveWindow& live) {
    if (layouts::sameIdentity(saved.app, saved.appId, live.app, live.appId)) return true;
    return saved.app.empty() && !saved.appName.empty() && !live.appName.empty() &&
           _wcsicmp(saved.appName.c_str(), live.appName.c_str()) == 0;
}

inline bool isClaimed(const LiveWindow& window, const std::set<unsigned long long>& claimed) {
    return window.hwnd != 0 && claimed.count(window.hwnd) != 0;
}

// Room window index -> open window index, or -1. `claimed` windows go last: other rooms hold them.
inline std::vector<int> matchWindows(const std::vector<Window>& saved, const std::vector<LiveWindow>& live,
                                     const std::set<unsigned long long>& claimed = {}) {
    std::vector<int> result(saved.size(), -1);
    std::vector<bool> used(live.size(), false);
    auto pass = [&](const std::function<bool(const Window&, const LiveWindow&)>& accepts) {
        for (size_t i = 0; i < saved.size(); ++i) {
            if (result[i] >= 0) continue;
            for (size_t j = 0; j < live.size(); ++j) {
                if (used[j] || !sameApp(saved[i], live[j]) || !accepts(saved[i], live[j]))
                    continue;
                result[i] = (int)j;
                used[j] = true;
                break;
            }
        }
    };
    pass([](const Window& s, const LiveWindow& l) { return s.hwnd != 0 && s.hwnd == l.hwnd; });
    pass([](const Window& s, const LiveWindow& l) { return !s.title.empty() && s.title == l.title; });
    pass([&](const Window& s, const LiveWindow& l) {
        return layouts::similarTitle(s.title, l.title) && !isClaimed(l, claimed);
    });
    pass([&](const Window&, const LiveWindow& l) { return !isClaimed(l, claimed); });
    pass([](const Window&, const LiveWindow&) { return true; });
    return result;
}

// ---- Parking -----------------------------------------------------------------

inline long long overlapArea(Rect a, Rect b) {
    Rect shared = windowlayout::intersect(a, b);
    return (long long)(shared.right - shared.left) * (shared.bottom - shared.top);
}

// A 1-px sliver stays on `visible`, so Windows keeps the window; no corner may spill onto a display.
inline Point parkingOrigin(Size size, Rect visible, const std::vector<Rect>& avoiding) {
    Point corners[4] = {
        {visible.right - 1, visible.bottom - 1},
        {visible.left + 1 - size.width, visible.bottom - 1},
        {visible.right - 1, visible.top + 1 - size.height},
        {visible.left + 1 - size.width, visible.top + 1 - size.height},
    };
    auto parkedRect = [&](Point p) { return Rect{p.x, p.y, p.x + size.width, p.y + size.height}; };
    auto spill = [&](Point p) {
        long long sum = 0;
        Rect parked = parkedRect(p);
        for (const Rect& other : avoiding) sum += overlapArea(other, parked);
        return sum;
    };
    for (const Point& p : corners)
        if (spill(p) == 0) return p;
    Point best = corners[0];
    long long least = spill(best);
    for (int i = 1; i < 4; ++i) {
        long long value = spill(corners[i]);
        if (value < least) {
            least = value;
            best = corners[i];
        }
    }
    return best;
}

// A way back on a connected display; one on a gone display comes to the first, fitted.
inline Rect returnFrame(Rect frame, const std::vector<Rect>& screens) {
    if (screens.empty()) return frame;
    for (const Rect& screen : screens)
        if (overlapArea(screen, frame) > 0) return frame;
    const Rect& first = screens[0];
    int w = (std::min)(frame.right - frame.left, first.right - first.left);
    int h = (std::min)(frame.bottom - frame.top, first.bottom - first.top);
    double cx = (first.left + first.right) / 2.0, cy = (first.top + first.bottom) / 2.0;
    return windowlayout::rounded(cx - w / 2.0, cy - h / 2.0, cx + w / 2.0, cy + h / 2.0);
}

// ---- The plan ----------------------------------------------------------------

struct Placement {
    int index = 0;
    unsigned long long hwnd = 0;
    Rect frame;
};

struct Plan {
    std::vector<Placement> placements;
    std::vector<int> missing;
    std::vector<unsigned long long> parks;
    std::set<std::wstring> keeps;
};

inline Size minimumFor(const std::map<std::wstring, Size>& minimums, const Window& w) {
    auto it = minimums.find(appKey(w.app, w.appId, w.appName));
    return it == minimums.end() ? Size{} : it->second;
}

inline Rects planFrames(const Room& room, const std::vector<int>& indices, LayoutKind kind, Rect visible,
                        double gap, const std::vector<Size>& minimums) {
    int count = (int)indices.size();
    auto automatic = [&] { return frames(count, LayoutKind::Auto, visible, gap, minimums); };
    if (kind == LayoutKind::Saved) {
        Rects rects;
        for (int index : indices) {
            if (index < 0 || index >= (int)room.windows.size()) continue;
            Rect home = returnFrame(frameIn(room.windows[(size_t)index].unitFrame, visible), {visible});
            rects.push_back(windowlayout::clamped(home, visible));
        }
        bool inside = (int)rects.size() == count && rects.size() == indices.size();
        for (const Rect& r : rects)
            if (r.left < visible.left || r.top < visible.top || r.right > visible.right || r.bottom > visible.bottom)
                inside = false;
        return inside ? rects : automatic();
    }
    if (kind == LayoutKind::Custom) {
        std::vector<Cell> cells;
        for (int index : indices)
            if (index >= 0 && index < (int)room.windows.size() && room.windows[(size_t)index].cell)
                cells.push_back(*room.windows[(size_t)index].cell);
        if ((int)cells.size() != count || count != (int)room.windows.size()) return automatic();
        auto rects = gridFrames(cells, visible, gap, minimums);
        if (!rects) return automatic();
        Rect box = areaFor(visible, gap).canvas;
        Rect expanded{box.left - 1, box.top - 1, box.right + 1, box.bottom + 1};
        return isClean(*rects, expanded) ? *rects : automatic();
    }
    if (kind == LayoutKind::Focus || kind == LayoutKind::Columns || kind == LayoutKind::Grid) {
        if (!fits(count, kind, visible, gap, minimums)) return automatic();
        return frames(count, kind, visible, gap, minimums);
    }
    return frames(count, kind, visible, gap, minimums);
}

inline Plan makePlan(const Room& room, const std::vector<LiveWindow>& live, const Display& screen, double gap,
                     const std::map<std::wstring, Size>& minimums,
                     const std::set<unsigned long long>& claimed = {}) {
    Plan plan;
    std::vector<int> assignment = matchWindows(room.windows, live, claimed);
    std::vector<int> found;
    for (int i = 0; i < (int)room.windows.size(); ++i) {
        if (assignment[(size_t)i] >= 0) found.push_back(i);
        else plan.missing.push_back(i);
    }
    std::vector<Size> sizes;
    for (int index : found) sizes.push_back(minimumFor(minimums, room.windows[(size_t)index]));
    Rects targetFrames =
        planFrames(room, found, room.layoutOn(screen.device), screen.work, gap, sizes);
    for (size_t i = 0; i < found.size() && i < targetFrames.size(); ++i) {
        int liveIndex = assignment[(size_t)found[i]];
        if (liveIndex < 0 || liveIndex >= (int)live.size()) continue;
        plan.placements.push_back({found[i], live[liveIndex].hwnd, targetFrames[i]});
    }
    std::set<unsigned long long> placed;
    std::set<std::wstring> roomApps;
    for (const Placement& p : plan.placements) {
        placed.insert(p.hwnd);
        const Window& w = room.windows[(size_t)p.index];
        roomApps.insert(appKey(w.app, w.appId, w.appName));
    }
    for (const LiveWindow& w : live) {
        if (placed.count(w.hwnd) || w.minimized) continue;
        if (roomApps.count(appKey(w.app, w.appId, w.appName))) plan.parks.push_back(w.hwnd);
    }
    for (const Window& w : room.windows) plan.keeps.insert(appKey(w.app, w.appId, w.appName));
    return plan;
}

// What Tab steps through here: every layout that fits and looks unlike the others.
inline std::vector<LayoutKind> layoutChoices(const Room& room, const std::vector<LiveWindow>& live,
                                             const Display& screen, double gap,
                                             const std::map<std::wstring, Size>& minimums,
                                             const std::set<unsigned long long>& claimed = {}) {
    Rect visible = screen.work;
    std::vector<int> assignment = matchWindows(room.windows, live, claimed);
    std::vector<int> present;
    for (int i = 0; i < (int)room.windows.size(); ++i)
        if (assignment[(size_t)i] >= 0) present.push_back(i);
    int count = (int)present.size();
    LayoutKind current = room.layoutOn(screen.device);
    if (count <= 1) return current == LayoutKind::Auto ? std::vector<LayoutKind>{LayoutKind::Auto}
                                                       : std::vector<LayoutKind>{LayoutKind::Auto, current};
    std::vector<Size> sizes;
    for (int index : present) sizes.push_back(minimumFor(minimums, room.windows[(size_t)index]));
    Rects autoFrames = frames(count, LayoutKind::Auto, visible, gap, sizes);
    std::vector<Rects> seen;
    std::vector<LayoutKind> choices;
    for (LayoutKind kind : allKinds()) {
        if (kind == LayoutKind::Custom) {
            bool complete = count == (int)room.windows.size();
            for (int index : present)
                if (!room.windows[(size_t)index].cell) complete = false;
            if (complete && planFrames(room, present, LayoutKind::Custom, visible, gap, sizes) != autoFrames)
                choices.push_back(kind);
        } else if (kind == LayoutKind::Saved) {
            if (current == LayoutKind::Saved) choices.push_back(kind);
        } else {
            if (!fits(count, kind, visible, gap, sizes)) continue;
            Rects rects = frames(count, kind, visible, gap, sizes);
            if (kind != LayoutKind::Auto &&
                std::find(seen.begin(), seen.end(), rects) != seen.end())
                continue;
            seen.push_back(std::move(rects));
            choices.push_back(kind);
        }
    }
    bool tidy = false;
    for (LayoutKind kind : choices)
        if (kind == LayoutKind::Focus || kind == LayoutKind::Columns || kind == LayoutKind::Grid) tidy = true;
    if (current != LayoutKind::Stack && tidy)
        choices.erase(std::remove(choices.begin(), choices.end(), LayoutKind::Stack), choices.end());
    return choices;
}

inline std::optional<LayoutKind> nextLayout(LayoutKind current, const std::vector<LayoutKind>& choices,
                                            bool backwards) {
    if (choices.size() <= 1) return std::nullopt;
    size_t index = 0;
    auto found = std::find(choices.begin(), choices.end(), current);
    if (found != choices.end()) index = (size_t)(found - choices.begin());
    size_t next = (index + (backwards ? choices.size() - 1 : 1)) % choices.size();
    return choices[next];
}

// ---- rooms.ini ---------------------------------------------------------------

inline bool parseUnitFrame(const std::wstring& text, UnitFrame& out) {
    auto parts = layouts::commaFields(text);
    if (parts.size() != 4) return false;
    double v[4];
    for (int i = 0; i < 4; ++i)
        if (!layouts::parseNumber(parts[(size_t)i], v[i])) return false;
    if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2]) || !std::isfinite(v[3]) ||
        v[2] <= 0 || v[3] <= 0)
        return false;
    out = {v[0], v[1], v[2], v[3]};
    return true;
}

inline bool parseCell(const std::wstring& text, Cell& out) {
    auto parts = layouts::commaFields(text);
    if (parts.size() != 4) return false;
    int v[4];
    for (int i = 0; i < 4; ++i)
        if (!layouts::parseInt(parts[(size_t)i], v[i])) return false;
    Cell c{v[0], v[1], v[2], v[3]};
    if (!gridValid({c})) return false;
    out = c;
    return true;
}

inline std::wstring formatUnitFrame(const UnitFrame& f) {
    return layouts::formatFraction(f.x) + L"," + layouts::formatFraction(f.y) + L"," +
           layouts::formatFraction(f.width) + L"," + layouts::formatFraction(f.height);
}

inline std::wstring writeRooms(const std::vector<Room>& all) {
    std::wstring out = L"; NanoCast window rooms. One room per [Name] section.\n"
                       L"; layout=auto|focus|stack|columns|grid|custom|saved; display.<device>=<layout>;\n"
                       L"; frame=x,y,width,height as fractions of the display's work area; cell=column,columns,row,rows.\n";
    for (const Room& room : all) {
        out += L"\n[" + layouts::oneLine(room.name) + L"]\n";
        out += std::wstring(L"layout=") + kindName(room.layout) + L"\n";
        if (room.lastEntered > 0) out += L"entered=" + std::to_wstring(room.lastEntered) + L"\n";
        for (const auto& [display, kind] : room.layoutsByDisplay)
            out += L"display." + layouts::oneLine(display) + L"=" + kindName(kind) + L"\n";
        for (size_t i = 0; i < room.windows.size(); ++i) {
            const Window& w = room.windows[i];
            std::wstring p = std::to_wstring(i + 1) + L".";
            if (!w.app.empty()) out += p + L"app=" + layouts::oneLine(w.app) + L"\n";
            if (!w.appId.empty()) out += p + L"appId=" + layouts::oneLine(w.appId) + L"\n";
            if (!w.appName.empty()) out += p + L"appName=" + layouts::oneLine(w.appName) + L"\n";
            if (!w.title.empty()) out += p + L"title=" + layouts::oneLine(w.title) + L"\n";
            out += p + L"frame=" + formatUnitFrame(w.unitFrame) + L"\n";
            if (w.cell)
                out += p + L"cell=" + std::to_wstring(w.cell->column) + L"," + std::to_wstring(w.cell->columns) +
                       L"," + std::to_wstring(w.cell->row) + L"," + std::to_wstring(w.cell->rows) + L"\n";
        }
    }
    return out;
}

inline std::vector<Room> parseRooms(const std::wstring& input) {
    struct Builder {
        std::wstring name;
        LayoutKind layout = LayoutKind::Auto;
        long long entered = 0;
        std::map<std::wstring, LayoutKind> layoutsByDisplay;
        std::map<int, Window> windows;
    };
    std::vector<Builder> raw;
    int current = -1;
    size_t pos = (!input.empty() && input[0] == 0xFEFF) ? 1 : 0;
    while (pos < input.size()) {
        size_t end = pos;
        while (end < input.size() && input[end] != L'\n' && input[end] != L'\r') ++end;
        std::wstring line = layouts::trim(input.substr(pos, end - pos));
        bool last = end >= input.size();
        pos = end;
        if (!last) {
            pos = end + 1;
            if (input[end] == L'\r' && pos < input.size() && input[pos] == L'\n') ++pos;
        }
        if (line.empty() || line[0] == L';' || line[0] == L'#') {
            if (last) break;
            continue;
        }
        if (line.size() >= 2 && line.front() == L'[' && line.back() == L']') {
            std::wstring name = layouts::trim(line.substr(1, line.size() - 2));
            if (!name.empty() && name.find(L'\0') == std::wstring::npos) {
                raw.push_back({name, LayoutKind::Auto, 0, {}, {}});
                current = (int)raw.size() - 1;
            } else {
                current = -1;
            }
            continue;
        }
        if (current < 0) continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring key = layouts::trim(line.substr(0, eq)), value = layouts::trim(line.substr(eq + 1));
        if (value.find(L'\0') != std::wstring::npos) continue;
        Builder& builder = raw[(size_t)current];
        if (_wcsicmp(key.c_str(), L"layout") == 0) {
            if (auto kind = parseKind(value)) builder.layout = *kind;
            continue;
        }
        if (_wcsicmp(key.c_str(), L"entered") == 0) {
            wchar_t* stop = nullptr;
            long long v = wcstoll(value.c_str(), &stop, 10);
            if (stop && *stop == L'\0' && v >= 0) builder.entered = v;
            continue;
        }
        if (key.size() > 8 && _wcsnicmp(key.c_str(), L"display.", 8) == 0) {
            std::wstring display = layouts::trim(key.substr(8));
            auto kind = parseKind(value);
            if (!display.empty() && kind) builder.layoutsByDisplay[layouts::folded(display)] = *kind;
            continue;
        }
        size_t dot = key.find(L'.');
        if (dot == std::wstring::npos) continue;
        int number = 0;
        if (!layouts::parseInt(key.substr(0, dot), number) || number < 1 || number > kMaxWindows) continue;
        std::wstring field = key.substr(dot + 1);
        Window& w = builder.windows[number];
        if (_wcsicmp(field.c_str(), L"app") == 0) w.app = value;
        else if (_wcsicmp(field.c_str(), L"appId") == 0 || _wcsicmp(field.c_str(), L"aumid") == 0) w.appId = value;
        else if (_wcsicmp(field.c_str(), L"appName") == 0) w.appName = value;
        else if (_wcsicmp(field.c_str(), L"title") == 0) w.title = value;
        else if (_wcsicmp(field.c_str(), L"frame") == 0 || _wcsicmp(field.c_str(), L"rect") == 0) {
            UnitFrame u;
            if (parseUnitFrame(value, u)) w.unitFrame = u;
        } else if (_wcsicmp(field.c_str(), L"cell") == 0) {
            Cell c;
            if (parseCell(value, c)) w.cell = c;
        }
    }
    std::vector<Room> cleaned;
    std::set<std::wstring> names;
    for (Builder& b : raw) {
        Room room;
        room.name = layouts::trim(b.name);
        room.layout = b.layout;
        room.lastEntered = b.entered;
        room.layoutsByDisplay = b.layoutsByDisplay;
        for (auto& [number, w] : b.windows) {
            (void)number;
            w.app = layouts::oneLine(w.app);
            w.appId = layouts::oneLine(w.appId);
            w.appName = layouts::oneLine(w.appName);
            w.title = layouts::oneLine(w.title);
            if (w.app.empty() && w.appId.empty()) continue;
            if (w.appName.empty()) w.appName = w.app.empty() ? w.appId : w.app;
            if (!std::isfinite(w.unitFrame.x) || !std::isfinite(w.unitFrame.y) ||
                !std::isfinite(w.unitFrame.width) || !std::isfinite(w.unitFrame.height) ||
                w.unitFrame.width <= 0 || w.unitFrame.height <= 0)
                w.unitFrame = {};
            if (w.cell && !gridValid({*w.cell})) w.cell.reset();
            room.windows.push_back(std::move(w));
            if ((int)room.windows.size() >= kMaxWindows) break;
        }
        if (room.name.empty() || room.name.find(L'\0') != std::wstring::npos || room.windows.empty()) continue;
        if (!names.insert(layouts::folded(room.name)).second) continue;
        cleaned.push_back(std::move(room));
    }
    std::stable_sort(cleaned.begin(), cleaned.end(),
                     [](const Room& a, const Room& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    if (cleaned.size() > kMaxRooms) cleaned.resize(kMaxRooms);
    return cleaned;
}

// shortcut: rooms.ini is capped at 1 MB by readTextFile; move to a streaming format if rooms get huge.
inline std::vector<Room> loadRooms(const std::wstring& path) { return parseRooms(layouts::readTextFile(path)); }

inline bool saveRooms(const std::vector<Room>& all, const std::wstring& path) {
    return layouts::writeTextFile(path, writeRooms(all));
}

// ---- Validation, lookup and ordering ----------------------------------------

inline Window sanitizeWindow(Window w) {
    w.app = layouts::trim(w.app);
    w.appId = layouts::trim(w.appId);
    w.appName = layouts::trim(w.appName);
    w.title = layouts::trim(w.title);
    if (w.appName.empty()) w.appName = w.app.empty() ? w.appId : w.app;
    if (!std::isfinite(w.unitFrame.x) || !std::isfinite(w.unitFrame.y) || !std::isfinite(w.unitFrame.width) ||
        !std::isfinite(w.unitFrame.height) || w.unitFrame.width <= 0 || w.unitFrame.height <= 0)
        w.unitFrame = {};
    if (w.cell && !gridValid({*w.cell})) w.cell.reset();
    return w;
}

enum class Validation { Ok, EmptyName, DuplicateName, NoWindows, InvalidCharacter };

inline Validation validateRoom(const std::vector<Room>& all, Room& draft,
                                const std::wstring& replacing = L"") {
    draft.name = layouts::trim(draft.name);
    std::vector<Window> windows;
    for (Window& w : draft.windows) {
        w = sanitizeWindow(std::move(w));
        if (!w.app.empty() || !w.appId.empty()) windows.push_back(std::move(w));
    }
    draft.windows = std::move(windows);
    if (draft.name.empty()) return Validation::EmptyName;
    if (draft.name.find(L'\0') != std::wstring::npos) return Validation::InvalidCharacter;
    if (draft.windows.empty()) return Validation::NoWindows;
    for (const Room& room : all) {
        if (!replacing.empty() && _wcsicmp(room.name.c_str(), replacing.c_str()) == 0) continue;
        if (_wcsicmp(room.name.c_str(), draft.name.c_str()) == 0) return Validation::DuplicateName;
    }
    return Validation::Ok;
}

inline std::wstring id(const std::wstring& name) { return L"room:" + name; }

inline int findByName(const std::vector<Room>& all, const std::wstring& name) {
    std::wstring trimmed = layouts::trim(name);
    for (int i = 0; i < (int)all.size(); ++i)
        if (_wcsicmp(all[i].name.c_str(), trimmed.c_str()) == 0) return i;
    return -1;
}

inline int findById(const std::vector<Room>& all, const std::wstring& commandId) {
    for (int i = 0; i < (int)all.size(); ++i)
        if (id(all[i].name) == commandId || _wcsicmp(id(all[i].name).c_str(), commandId.c_str()) == 0) return i;
    return -1;
}

inline std::wstring summary(const Room& room) { return std::to_wstring(room.windows.size()) + L" windows"; }

inline std::wstring appNames(const Room& room) {
    std::wstring out;
    std::vector<std::wstring> seen;
    for (const Window& w : room.windows) {
        std::wstring name = w.appName.empty() ? (w.app.empty() ? w.appId : w.app) : w.appName;
        if (name.empty()) continue;
        bool duplicate = false;
        for (const auto& s : seen)
            if (_wcsicmp(s.c_str(), name.c_str()) == 0) duplicate = true;
        if (duplicate) continue;
        seen.push_back(name);
        if (!out.empty()) out += L", ";
        out += name;
    }
    return out;
}

inline bool enteredMoreRecently(const Room& a, const Room& b) {
    if (a.lastEntered != b.lastEntered) return a.lastEntered > b.lastEntered;
    int order = _wcsicmp(a.name.c_str(), b.name.c_str());
    return order != 0 ? order < 0 : false;
}

// The room to go back to: the one entered last, other than `current`.
inline int previous(const std::vector<Room>& rooms, const std::wstring& currentName) {
    std::vector<int> candidates;
    for (int i = 0; i < (int)rooms.size(); ++i) {
        if (!currentName.empty() && _wcsicmp(rooms[(size_t)i].name.c_str(), currentName.c_str()) == 0) continue;
        if (rooms[(size_t)i].lastEntered != 0) candidates.push_back(i);
    }
    std::stable_sort(candidates.begin(), candidates.end(), [&](int a, int b) {
        return enteredMoreRecently(rooms[(size_t)a], rooms[(size_t)b]);
    });
    return candidates.empty() ? -1 : candidates[0];
}

inline std::vector<int> search(const std::vector<Room>& all, const std::wstring& query) {
    std::vector<int> recent((size_t)all.size());
    for (size_t i = 0; i < all.size(); ++i) recent[i] = (int)i;
    std::stable_sort(recent.begin(), recent.end(),
                     [&](int a, int b) { return enteredMoreRecently(all[(size_t)a], all[(size_t)b]); });
    std::wstring trimmed = layouts::trim(query);
    if (trimmed.empty()) return recent;
    auto q = match::text(trimmed);
    std::vector<std::pair<long long, int>> hits;
    for (size_t position = 0; position < recent.size(); ++position) {
        const Room& room = all[(size_t)recent[position]];
        long long best = LLONG_MIN;
        auto score = [&](const std::wstring& text) {
            auto o = match::match(q, match::text(text));
            if (o && match::accepts(*o, (int)q.units.size())) best = (std::max)(best, o->value());
        };
        score(room.name);
        std::vector<std::wstring> seen;
        for (const Window& w : room.windows) {
            std::wstring name = w.appName.empty() ? w.app : w.appName;
            bool duplicate = false;
            for (const auto& s : seen)
                if (_wcsicmp(s.c_str(), name.c_str()) == 0) duplicate = true;
            if (duplicate) continue;
            seen.push_back(name);
            score(name);
        }
        if (best != LLONG_MIN) hits.push_back({best, (int)position});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    std::vector<int> out;
    for (const auto& hit : hits) out.push_back(recent[(size_t)hit.second]);
    return out;
}

inline std::set<unsigned long long> claimedHwnds(const std::vector<Room>& all,
                                                 const std::wstring& excluding = L"") {
    std::set<unsigned long long> out;
    for (const Room& room : all) {
        if (!excluding.empty() && _wcsicmp(room.name.c_str(), excluding.c_str()) == 0) continue;
        for (const Window& w : room.windows)
            if (w.hwnd != 0) out.insert(w.hwnd);
    }
    return out;
}

// ---- Parking ledger ----------------------------------------------------------

struct LedgerEntry {
    unsigned long long hwnd = 0;
    bool hidden = false;
    int state = 0;  // 0 normal, 1 maximized, 2 minimized
    std::wstring app, appId, appName, title;
    Rect frame;
    bool operator==(const LedgerEntry&) const = default;
};

inline std::wstring writeLedger(const std::vector<LedgerEntry>& entriesIn) {
    std::vector<LedgerEntry> entries = entriesIn;
    std::stable_sort(entries.begin(), entries.end(), [](const LedgerEntry& a, const LedgerEntry& b) {
        return a.hwnd != b.hwnd ? a.hwnd < b.hwnd : a.hidden < b.hidden;
    });
    std::wstring out = L"; NanoCast room parking ledger. Written before a window moves or hides.\n"
                       L"; kind=parked|hidden; state=0 normal, 1 maximized, 2 minimized.\n";
    for (size_t i = 0; i < entries.size(); ++i) {
        const LedgerEntry& e = entries[i];
        out += L"\n[" + std::to_wstring(i + 1) + L"]\n";
        out += L"hwnd=" + std::to_wstring(e.hwnd) + L"\n";
        out += std::wstring(L"kind=") + (e.hidden ? L"hidden" : L"parked") + L"\n";
        out += L"state=" + std::to_wstring(e.state) + L"\n";
        if (!e.app.empty()) out += L"app=" + layouts::oneLine(e.app) + L"\n";
        if (!e.appId.empty()) out += L"appId=" + layouts::oneLine(e.appId) + L"\n";
        if (!e.appName.empty()) out += L"appName=" + layouts::oneLine(e.appName) + L"\n";
        if (!e.title.empty()) out += L"title=" + layouts::oneLine(e.title) + L"\n";
        out += L"frame=" + std::to_wstring(e.frame.left) + L"," + std::to_wstring(e.frame.top) + L"," +
               std::to_wstring(e.frame.right) + L"," + std::to_wstring(e.frame.bottom) + L"\n";
    }
    return out;
}

inline std::vector<LedgerEntry> parseLedger(const std::wstring& input) {
    struct Builder {
        LedgerEntry entry;
        bool hasFrame = false;
    };
    std::vector<Builder> raw;
    int current = -1;
    size_t pos = (!input.empty() && input[0] == 0xFEFF) ? 1 : 0;
    while (pos < input.size()) {
        size_t end = pos;
        while (end < input.size() && input[end] != L'\n' && input[end] != L'\r') ++end;
        std::wstring line = layouts::trim(input.substr(pos, end - pos));
        bool last = end >= input.size();
        pos = end;
        if (!last) {
            pos = end + 1;
            if (input[end] == L'\r' && pos < input.size() && input[pos] == L'\n') ++pos;
        }
        if (line.empty() || line[0] == L';' || line[0] == L'#') {
            if (last) break;
            continue;
        }
        if (line.size() >= 2 && line.front() == L'[' && line.back() == L']') {
            raw.push_back({});
            current = (int)raw.size() - 1;
            continue;
        }
        if (current < 0) continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring key = layouts::trim(line.substr(0, eq)), value = layouts::trim(line.substr(eq + 1));
        if (value.find(L'\0') != std::wstring::npos) continue;
        LedgerEntry& e = raw[(size_t)current].entry;
        if (_wcsicmp(key.c_str(), L"hwnd") == 0) {
            wchar_t* stop = nullptr;
            unsigned long long v = wcstoull(value.c_str(), &stop, 10);
            if (stop && *stop == L'\0') e.hwnd = v;
        } else if (_wcsicmp(key.c_str(), L"kind") == 0) {
            e.hidden = _wcsicmp(value.c_str(), L"hidden") == 0;
        } else if (_wcsicmp(key.c_str(), L"state") == 0) {
            int v = 0;
            if (layouts::parseInt(value, v) && v >= 0 && v <= 2) e.state = v;
        } else if (_wcsicmp(key.c_str(), L"app") == 0) e.app = value;
        else if (_wcsicmp(key.c_str(), L"appId") == 0) e.appId = value;
        else if (_wcsicmp(key.c_str(), L"appName") == 0) e.appName = value;
        else if (_wcsicmp(key.c_str(), L"title") == 0) e.title = value;
        else if (_wcsicmp(key.c_str(), L"frame") == 0) {
            auto parts = layouts::commaFields(value);
            int v[4];
            if (parts.size() == 4) {
                bool ok = true;
                for (int i = 0; i < 4; ++i)
                    if (!layouts::parseInt(parts[(size_t)i], v[i])) ok = false;
                if (ok) {
                    e.frame = {v[0], v[1], v[2], v[3]};
                    raw[(size_t)current].hasFrame = true;
                }
            }
        }
    }
    std::vector<LedgerEntry> out;
    std::set<std::pair<unsigned long long, bool>> seen;
    for (Builder& b : raw) {
        LedgerEntry& e = b.entry;
        if (e.hwnd == 0 || !seen.insert({e.hwnd, e.hidden}).second) continue;
        if (e.app.empty() && e.appId.empty()) continue;
        if (!e.hidden && (!b.hasFrame || e.frame.right <= e.frame.left || e.frame.bottom <= e.frame.top)) continue;
        e.app = layouts::oneLine(e.app);
        e.appId = layouts::oneLine(e.appId);
        e.appName = layouts::oneLine(e.appName);
        e.title = layouts::oneLine(e.title);
        if (e.appName.empty()) e.appName = e.app.empty() ? e.appId : e.app;
        out.push_back(std::move(e));
    }
    return out;
}

struct Ledger {
    std::vector<LedgerEntry> entries;

    const LedgerEntry* find(unsigned long long hwnd, bool hidden) const {
        for (const LedgerEntry& e : entries)
            if (e.hwnd == hwnd && e.hidden == hidden) return &e;
        return nullptr;
    }
    bool record(const LedgerEntry& entry, const std::wstring& path) {
        // Parking a parked window again keeps its first way back, not the parked frame.
        bool exists = false;
        for (const LedgerEntry& e : entries)
            if (e.hwnd == entry.hwnd && e.hidden == entry.hidden) exists = true;
        if (!exists) entries.push_back(entry);
        return save(path);
    }
    void forget(const std::vector<unsigned long long>& ids, const std::wstring& path) {
        size_t before = entries.size();
        entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const LedgerEntry& e) {
                          return std::find(ids.begin(), ids.end(), e.hwnd) != ids.end();
                      }),
                      entries.end());
        if (entries.size() != before) save(path);
    }
    bool save(const std::wstring& path) const { return layouts::writeTextFile(path, writeLedger(entries)); }
    static Ledger load(const std::wstring& path) {
        Ledger ledger;
        ledger.entries = parseLedger(layouts::readTextFile(path));
        return ledger;
    }
};

// ---- Learned minimum sizes ---------------------------------------------------

struct MinimumStore {
    std::map<std::wstring, Size> sizes;

    Size sizeFor(const std::wstring& key) const {
        auto it = sizes.find(key);
        return it == sizes.end() ? Size{} : it->second;
    }
    // True when `size` raised what was known: only then is laying the room out again worth it.
    bool learn(Size size, const std::wstring& key) {
        size.width = (std::max)(0, size.width);
        size.height = (std::max)(0, size.height);
        Size known = sizeFor(key);
        Size raised{(std::max)(known.width, size.width), (std::max)(known.height, size.height)};
        if (raised == known) return false;
        sizes[key] = raised;
        return true;
    }
    std::wstring serialize() const {
        std::wstring out = L"; NanoCast room minimum window sizes learned by trying.\n";
        int index = 1;
        for (const auto& [key, size] : sizes) {
            out += L"\n[" + std::to_wstring(index++) + L"]\n";
            out += L"key=" + layouts::oneLine(key) + L"\n";
            out += L"width=" + std::to_wstring(size.width) + L"\n";
            out += L"height=" + std::to_wstring(size.height) + L"\n";
        }
        return out;
    }
    static MinimumStore parse(const std::wstring& input) {
        MinimumStore store;
        std::wstring key;
        Size size;
        auto flush = [&] {
            if (!key.empty() && (size.width > 0 || size.height > 0)) store.sizes[key] = size;
            key.clear();
            size = {};
        };
        size_t pos = (!input.empty() && input[0] == 0xFEFF) ? 1 : 0;
        while (pos < input.size()) {
            size_t end = pos;
            while (end < input.size() && input[end] != L'\n' && input[end] != L'\r') ++end;
            std::wstring line = layouts::trim(input.substr(pos, end - pos));
            bool last = end >= input.size();
            pos = end;
            if (!last) {
                pos = end + 1;
                if (input[end] == L'\r' && pos < input.size() && input[pos] == L'\n') ++pos;
            }
            if (line.empty() || line[0] == L';' || line[0] == L'#') {
                if (last) break;
                continue;
            }
            if (line.size() >= 2 && line.front() == L'[' && line.back() == L']') {
                flush();
                continue;
            }
            size_t eq = line.find(L'=');
            if (eq == std::wstring::npos) continue;
            std::wstring k = layouts::trim(line.substr(0, eq)), v = layouts::trim(line.substr(eq + 1));
            if (_wcsicmp(k.c_str(), L"key") == 0) key = layouts::oneLine(v);
            else if (_wcsicmp(k.c_str(), L"width") == 0) layouts::parseInt(v, size.width);
            else if (_wcsicmp(k.c_str(), L"height") == 0) layouts::parseInt(v, size.height);
        }
        flush();
        return store;
    }
    bool save(const std::wstring& path) const { return layouts::writeTextFile(path, serialize()); }
    static MinimumStore load(const std::wstring& path) { return parse(layouts::readTextFile(path)); }
};

// ---- Win32 glue --------------------------------------------------------------

inline BOOL CALLBACK collectRoomDisplay(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    if (!GetMonitorInfoW(monitor, reinterpret_cast<MONITORINFO*>(&info))) return TRUE;
    reinterpret_cast<std::vector<Display>*>(data)->push_back(
        {info.szDevice, windowlayout::fromRECT(info.rcMonitor), windowlayout::fromRECT(info.rcWork)});
    return TRUE;
}

inline std::vector<Display> connectedDisplays() {
    std::vector<Display> out;
    EnumDisplayMonitors(nullptr, nullptr, collectRoomDisplay, (LPARAM)&out);
    return out;
}

inline std::optional<Display> displayAtPoint(POINT point) {
    HMONITOR monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    if (!monitor) return std::nullopt;
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    if (!GetMonitorInfoW(monitor, reinterpret_cast<MONITORINFO*>(&info))) return std::nullopt;
    return Display{info.szDevice, windowlayout::fromRECT(info.rcMonitor), windowlayout::fromRECT(info.rcWork)};
}

inline std::optional<Display> cursorDisplay() {
    POINT point;
    if (!GetCursorPos(&point)) return std::nullopt;
    return displayAtPoint(point);
}

inline int displayForRect(Rect frame, const std::vector<Display>& displays) {
    if (displays.empty()) return -1;
    int best = -1;
    long long bestArea = 0;
    for (int i = 0; i < (int)displays.size(); ++i) {
        long long area = overlapArea(displays[(size_t)i].frame, frame);
        if (area > bestArea) {
            best = i;
            bestArea = area;
        }
    }
    if (best >= 0) return best;
    long long cx = (long long)frame.left + frame.right;
    long long cy = (long long)frame.top + frame.bottom;
    long long nearest = LLONG_MAX;
    for (int i = 0; i < (int)displays.size(); ++i) {
        long long dx = cx - (displays[(size_t)i].frame.left + displays[(size_t)i].frame.right);
        long long dy = cy - (displays[(size_t)i].frame.top + displays[(size_t)i].frame.bottom);
        long long d = std::llabs(dx) + std::llabs(dy);
        if (d < nearest) {
            nearest = d;
            best = i;
        }
    }
    return best < 0 ? 0 : best;
}

inline std::wstring appDisplayName(const std::wstring& path) {
    std::wstring result;
    DWORD unused = 0;
    DWORD bytes = path.empty() ? 0 : GetFileVersionInfoSizeW(path.c_str(), &unused);
    if (bytes) {
        std::vector<BYTE> data(bytes);
        if (GetFileVersionInfoW(path.c_str(), 0, bytes, data.data())) {
            struct Translation {
                WORD language, codepage;
            }* translations = nullptr;
            UINT count = 0;
            if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", (void**)&translations, &count) &&
                count >= sizeof(Translation)) {
                wchar_t key[64];
                swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\FileDescription", translations->language,
                           translations->codepage);
                wchar_t* desc = nullptr;
                UINT descLen = 0;
                if (VerQueryValueW(data.data(), key, (void**)&desc, &descLen) && descLen && desc[0])
                    result = desc;
            }
        }
    }
    if (result.empty()) {
        size_t slash = path.find_last_of(L"\\/");
        size_t start = slash == std::wstring::npos ? 0 : slash + 1;
        size_t dot = path.rfind(L'.');
        if (dot == std::wstring::npos || dot < start) dot = path.size();
        result = path.substr(start, dot - start);
    }
    return result;
}

inline bool isFullScreenWindow(HWND hwnd, Rect frame) {
    if (IsIconic(hwnd) || IsZoomed(hwnd)) return false;
    HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof info};
    if (!monitor || !GetMonitorInfoW(monitor, &info)) return false;
    Rect screen = windowlayout::fromRECT(info.rcMonitor);
    return frame.left <= screen.left && frame.top <= screen.top && frame.right >= screen.right &&
           frame.bottom >= screen.bottom;
}

inline BOOL CALLBACK collectRoomWindow(HWND hwnd, LPARAM data) {
    windowlist::Facts facts;
    facts.visible = IsWindowVisible(hwnd) != 0;
    if (!facts.visible) return TRUE;
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof cloaked))) facts.cloaked = cloaked != 0;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    facts.toolWindow = (ex & WS_EX_TOOLWINDOW) != 0;
    facts.appWindow = (ex & WS_EX_APPWINDOW) != 0;
    facts.owned = layouts::ownedByAnother(hwnd);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    facts.self = pid == GetCurrentProcessId();
    int len = GetWindowTextLengthW(hwnd);
    facts.hasTitle = len > 0;
    if (!windowlist::eligible(facts)) return TRUE;
    if (windowlayout::isDesktopOrShell(hwnd)) return TRUE;
    wchar_t cls[64] = L"";
    GetClassNameW(hwnd, cls, (int)std::size(cls));
    if (_wcsicmp(cls, L"Windows.UI.Core.CoreWindow") == 0) return TRUE;
    std::wstring title(len + 1, L'\0');
    int n = GetWindowTextW(hwnd, title.data(), len + 1);
    if (n <= 0) return TRUE;
    title.resize((size_t)n);
    if (title.find_first_not_of(L" \t\r\n") == std::wstring::npos) return TRUE;
    LiveWindow window;
    window.hwnd = (unsigned long long)(uintptr_t)hwnd;
    window.app = layouts::processPath(pid);
    window.appId = layouts::appUserModelId(hwnd);
    window.appName = appDisplayName(window.app);
    if (window.appName.empty()) window.appName = window.appId;
    window.title = title;
    window.minimized = IsIconic(hwnd) != 0;
    window.maximized = IsZoomed(hwnd) != 0;
    window.frame = windowlayout::visibleBounds(hwnd);
    if (window.minimized || window.maximized) {
        WINDOWPLACEMENT wp{sizeof wp};
        if (GetWindowPlacement(hwnd, &wp)) {
            Rect normal = windowlayout::fromRECT(wp.rcNormalPosition);
            if (normal.right - normal.left > 0 && normal.bottom - normal.top > 0) window.frame = normal;
        }
    }
    if (window.frame.right - window.frame.left < 100 || window.frame.bottom - window.frame.top < 60) return TRUE;
    if (isFullScreenWindow(hwnd, window.frame)) return TRUE;
    reinterpret_cast<std::vector<LiveWindow>*>(data)->push_back(std::move(window));
    return TRUE;
}

inline std::vector<LiveWindow> snapshotWindows() {
    std::vector<LiveWindow> out;
    EnumWindows(collectRoomWindow, (LPARAM)&out);
    return out;
}

inline bool setVisibleFrame(HWND hwnd, Rect visibleTarget) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    RECT wr{}, ext{};
    if (!GetWindowRect(hwnd, &wr)) return false;
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof ext)) ||
        ext.right <= ext.left || ext.bottom <= ext.top)
        ext = wr;
    Rect target = windowlayout::windowRectFor(visibleTarget, windowlayout::fromRECT(wr), windowlayout::fromRECT(ext));
    RECT tr = windowlayout::toRECT(target);
    return SetWindowPos(hwnd, nullptr, tr.left, tr.top, target.right - target.left, target.bottom - target.top,
                        SWP_NOZORDER | SWP_NOACTIVATE) != 0;
}

inline void placeWindowInRoom(HWND hwnd, Rect target) {
    if (!hwnd || !IsWindow(hwnd)) return;
    if (IsIconic(hwnd) || IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    setVisibleFrame(hwnd, target);
}

inline bool launchWindow(const Window& w) {
    layouts::Entry entry;
    entry.app = w.app;
    entry.appId = w.appId;
    return layouts::launchEntry(entry);
}

inline bool processMatches(const LedgerEntry& entry, const std::wstring& app, const std::wstring& appId) {
    if (entry.app.empty() && entry.appId.empty()) return true;
    return sameApp(entry.app, entry.appId, app, appId);
}

inline int showStateCode(const LedgerEntry& entry) {
    return entry.state == 2 ? SW_SHOWMINIMIZED : entry.state == 1 ? SW_SHOWMAXIMIZED : SW_SHOW;
}

inline bool landsOn(Rect actual, Rect wanted, Size minimum) {
    int width = std::abs(actual.right - actual.left - (wanted.right - wanted.left));
    int height = std::abs(actual.bottom - actual.top - (wanted.bottom - wanted.top));
    int allowedW = (std::max)(wanted.right - wanted.left, minimum.width);
    int allowedH = (std::max)(wanted.bottom - wanted.top, minimum.height);
    bool okW = width <= 16 || (actual.right - actual.left) <= allowedW + 4;
    bool okH = height <= 16 || (actual.bottom - actual.top) <= allowedH + 4;
    return okW && okH && std::abs(actual.left - wanted.left) <= 4 && std::abs(actual.top - wanted.top) <= 4;
}

inline bool unparkEntry(Ledger& ledger, const LedgerEntry& entry, const std::wstring& ledgerPath,
                        const std::vector<Rect>& screens) {
    HWND hwnd = (HWND)(uintptr_t)entry.hwnd;
    if (!IsWindow(hwnd)) {  // its app quit, nothing left to bring home
        ledger.forget({entry.hwnd}, ledgerPath);
        return true;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    std::wstring app = layouts::processPath(pid);
    std::wstring appId = layouts::appUserModelId(hwnd);
    if (!processMatches(entry, app, appId)) {  // handle was reused by another app
        ledger.forget({entry.hwnd}, ledgerPath);
        return true;
    }
    Rect home = returnFrame(entry.frame, screens);
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    bool wasZoomed = entry.state == 1;
    if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    setVisibleFrame(hwnd, home);
    Rect now = windowlayout::visibleBounds(hwnd);
    bool landed = std::abs(now.left - home.left) <= 16 && std::abs(now.top - home.top) <= 16;
    if (landed && wasZoomed) ShowWindow(hwnd, SW_MAXIMIZE);
    if (landed) ledger.forget({entry.hwnd}, ledgerPath);
    return landed;
}

inline int restoreLedger(Ledger& ledger, const std::wstring& ledgerPath) {
    if (ledger.entries.empty()) return 0;
    std::vector<LedgerEntry> entries = ledger.entries;
    std::vector<unsigned long long> done;
    // Hidden windows first, so a just-unhidden app can be moved home right after.
    for (const LedgerEntry& e : entries) {
        if (!e.hidden) continue;
        HWND hwnd = (HWND)(uintptr_t)e.hwnd;
        if (IsWindow(hwnd)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (processMatches(e, layouts::processPath(pid), layouts::appUserModelId(hwnd)) &&
                !IsWindowVisible(hwnd))
                ShowWindow(hwnd, showStateCode(e));
        }
        done.push_back(e.hwnd);
    }
    ledger.forget(done, ledgerPath);
    std::vector<Rect> screens;
    for (const Display& d : connectedDisplays()) screens.push_back(d.frame);
    int returned = 0;
    for (const LedgerEntry& e : entries) {
        if (e.hidden) continue;
        if (unparkEntry(ledger, e, ledgerPath, screens)) ++returned;
    }
    return returned;
}

struct EnterContext {
    double gap = 0;
    Display target;
    Ledger* ledger = nullptr;
    std::wstring ledgerPath;
    MinimumStore* minimums = nullptr;
    std::wstring minimumsPath;
    std::set<unsigned long long> claimed;
};

struct Outcome {
    int placed = 0, parked = 0;
    std::vector<std::wstring> missing;
};

inline void waitUntil(ULONGLONG deadline, UINT interval, const std::function<bool()>& done) {
    while (!done() && GetTickCount64() < deadline) Sleep(interval);
}

// Walks into a room: its windows land on one display, everything else steps back.
// shortcut: entering waits synchronously (up to 10 s for a launched app) on the UI thread; move to a
// timer if a stub app that opens no window stalls it.
inline Outcome enter(const Room& room, EnterContext& ctx) {
    Outcome outcome;
    std::vector<Display> displays = connectedDisplays();
    if (displays.empty()) return outcome;
    Display target = ctx.target;
    bool foundTarget = false;
    for (const Display& d : displays)
        if (_wcsicmp(d.device.c_str(), target.device.c_str()) == 0) foundTarget = true;
    if (!foundTarget) target = displays[0];
    std::map<std::wstring, Size> minimums = ctx.minimums ? ctx.minimums->sizes : std::map<std::wstring, Size>{};

    std::set<std::wstring> roomAppKeys;
    for (const Window& w : room.windows) roomAppKeys.insert(appKey(w.app, w.appId, w.appName));

    // 1. Unhide the room's apps that were hidden, then launch apps that are not running.
    std::vector<unsigned long long> unhiddenKeysHwnd;
    std::set<std::wstring> unhiddenAppKeys;
    if (ctx.ledger) {
        std::vector<LedgerEntry> entries = ctx.ledger->entries;
        for (const LedgerEntry& e : entries) {
            if (!e.hidden) continue;
            if (!roomAppKeys.count(appKey(e.app, e.appId, e.appName))) continue;
            HWND hwnd = (HWND)(uintptr_t)e.hwnd;
            if (IsWindow(hwnd)) {
                DWORD pid = 0;
                GetWindowThreadProcessId(hwnd, &pid);
                if (processMatches(e, layouts::processPath(pid), layouts::appUserModelId(hwnd))) {
                    if (!IsWindowVisible(hwnd)) ShowWindow(hwnd, showStateCode(e));
                    unhiddenAppKeys.insert(appKey(e.app, e.appId, e.appName));
                }
            }
            unhiddenKeysHwnd.push_back(e.hwnd);
        }
        if (!unhiddenKeysHwnd.empty()) ctx.ledger->forget(unhiddenKeysHwnd, ctx.ledgerPath);
    }

    std::vector<LiveWindow> live = snapshotWindows();
    std::set<std::wstring> launched;
    for (const Window& w : room.windows) {
        std::wstring key = appKey(w.app, w.appId, w.appName);
        if (launched.count(key)) continue;
        bool running = false;
        for (const LiveWindow& l : live)
            if (sameApp(w, l)) running = true;
        if (running) continue;
        if (launchWindow(w)) launched.insert(key);
    }
    if (!launched.empty() || !unhiddenAppKeys.empty()) {
        ULONGLONG deadline = GetTickCount64() + (launched.empty() ? 600 : 10000);
        UINT interval = launched.empty() ? 20 : 200;
        waitUntil(deadline, interval, [&] {
            auto snapshot = snapshotWindows();
            Plan plan = makePlan(room, snapshot, target, ctx.gap, minimums, ctx.claimed);
            for (int index : plan.missing) {
                if (index < 0 || index >= (int)room.windows.size()) continue;
                const Window& w = room.windows[(size_t)index];
                std::wstring key = appKey(w.app, w.appId, w.appName);
                if (launched.count(key) || unhiddenAppKeys.count(key)) return false;
            }
            return true;
        });
    }

    // 2. Plan and place every window in one step.
    live = snapshotWindows();
    Plan plan = makePlan(room, live, target, ctx.gap, minimums, ctx.claimed);
    for (int index : plan.missing) {
        if (index < 0 || index >= (int)room.windows.size()) continue;
        const Window& w = room.windows[(size_t)index];
        std::wstring name = w.appName.empty() ? (w.app.empty() ? w.appId : w.app) : w.appName;
        if (!name.empty()) outcome.missing.push_back(name);
    }
    if (plan.placements.empty()) return outcome;

    for (const Placement& p : plan.placements) placeWindowInRoom((HWND)(uintptr_t)p.hwnd, p.frame);

    // Minimum sizes: ask a refusing window once more, learn what it keeps, re-plan at most twice.
    for (int pass = 0; pass < 2; ++pass) {
        Sleep(150);
        struct Refusal {
            Placement placement;
            std::wstring key;
            Size wanted;
        };
        std::vector<Refusal> refusing;
        for (const Placement& p : plan.placements) {
            HWND hwnd = (HWND)(uintptr_t)p.hwnd;
            if (!IsWindow(hwnd)) continue;
            Rect actual = windowlayout::visibleBounds(hwnd);
            Size wanted{p.frame.right - p.frame.left, p.frame.bottom - p.frame.top};
            int aw = actual.right - actual.left, ah = actual.bottom - actual.top;
            if (aw > wanted.width + 4 || ah > wanted.height + 4) {
                const Window& w = room.windows[(size_t)p.index];
                refusing.push_back({p, appKey(w.app, w.appId, w.appName), wanted});
            }
        }
        if (refusing.empty()) break;
        for (const Refusal& r : refusing) placeWindowInRoom((HWND)(uintptr_t)r.placement.hwnd, r.placement.frame);
        Sleep(150);
        bool learned = false;
        for (const Refusal& r : refusing) {
            HWND hwnd = (HWND)(uintptr_t)r.placement.hwnd;
            if (!IsWindow(hwnd)) continue;
            Rect actual = windowlayout::visibleBounds(hwnd);
            int aw = actual.right - actual.left, ah = actual.bottom - actual.top;
            Size refused{aw > r.wanted.width + 4 ? aw : 0, ah > r.wanted.height + 4 ? ah : 0};
            if (ctx.minimums && ctx.minimums->learn(refused, r.key)) learned = true;
        }
        if (!ctx.minimums || !learned) break;
        if (!ctx.minimumsPath.empty()) ctx.minimums->save(ctx.minimumsPath);
        minimums = ctx.minimums->sizes;
        live = snapshotWindows();
        Plan replanned = makePlan(room, live, target, ctx.gap, minimums, ctx.claimed);
        if (replanned.placements.empty()) break;
        plan = std::move(replanned);
        for (const Placement& p : plan.placements) placeWindowInRoom((HWND)(uintptr_t)p.hwnd, p.frame);
    }

    // 3. Park the other windows of the room's apps, writing each way back before it moves.
    live = snapshotWindows();
    plan = makePlan(room, live, target, ctx.gap, minimums, ctx.claimed);
    for (unsigned long long hwndValue : plan.parks) {
        const LiveWindow* window = nullptr;
        for (const LiveWindow& l : live)
            if (l.hwnd == hwndValue) window = &l;
        HWND hwnd = (HWND)(uintptr_t)hwndValue;
        if (!window || !IsWindow(hwnd) || !ctx.ledger) continue;
        int host = displayForRect(window->frame, displays);
        Display hostDisplay = displays[(size_t)(host < 0 ? 0 : host)];
        std::vector<Rect> avoiding;
        for (const Display& d : displays)
            if (d.device != hostDisplay.device) avoiding.push_back(d.frame);
        LedgerEntry entry;
        entry.hwnd = hwndValue;
        entry.hidden = false;
        entry.state = window->maximized ? 1 : 0;
        entry.app = window->app;
        entry.appId = window->appId;
        entry.appName = window->appName;
        entry.title = window->title;
        entry.frame = window->frame;
        if (!entry.app.empty() || !entry.appId.empty()) {
            if (!ctx.ledger->record(entry, ctx.ledgerPath)) continue;  // no way back on disk: do not move
            if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
            Size size{window->frame.right - window->frame.left, window->frame.bottom - window->frame.top};
            Point origin = parkingOrigin(size, hostDisplay.work, avoiding);
            Rect parked{origin.x, origin.y, origin.x + size.width, origin.y + size.height};
            if (setVisibleFrame(hwnd, parked)) ++outcome.parked;
            else ctx.ledger->forget({hwndValue}, ctx.ledgerPath);
        }
    }

    // 4. Return any parked window whose app this room is about to hide.
    if (ctx.ledger) {
        std::vector<Rect> frames;
        for (const Display& d : displays) frames.push_back(d.frame);
        std::set<unsigned long long> staying;
        for (const Placement& p : plan.placements) staying.insert(p.hwnd);
        for (unsigned long long hwndValue : plan.parks) staying.insert(hwndValue);
        std::vector<LedgerEntry> parked = ctx.ledger->entries;
        for (const LedgerEntry& e : parked)
            if (!e.hidden && !staying.count(e.hwnd)) unparkEntry(*ctx.ledger, e, ctx.ledgerPath, frames);
    }

    // 5. Raise back to front, so the main window ends frontmost and focused.
    for (size_t i = plan.placements.size(); i-- > 1;) {
        HWND hwnd = (HWND)(uintptr_t)plan.placements[i].hwnd;
        if (IsWindow(hwnd))
            SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    HWND mainWindow = (HWND)(uintptr_t)plan.placements[0].hwnd;
    if (IsWindow(mainWindow)) {
        SetWindowPos(mainWindow, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetForegroundWindow(mainWindow);
    }

    // 6. Hide windows of every other app, writing them to the ledger first so a crash cannot strand them.
    auto afterPlace = snapshotWindows();
    for (const LiveWindow& w : afterPlace) {
        if (plan.keeps.count(appKey(w.app, w.appId, w.appName))) continue;
        HWND hwnd = (HWND)(uintptr_t)w.hwnd;
        if (!IsWindow(hwnd) || !IsWindowVisible(hwnd)) continue;
        if (!ctx.ledger) continue;
        LedgerEntry entry;
        entry.hwnd = w.hwnd;
        entry.hidden = true;
        entry.state = w.minimized ? 2 : w.maximized ? 1 : 0;
        entry.app = w.app;
        entry.appId = w.appId;
        entry.appName = w.appName;
        entry.title = w.title;
        entry.frame = w.frame;
        if (entry.app.empty() && entry.appId.empty()) continue;
        if (!ctx.ledger->record(entry, ctx.ledgerPath)) continue;
        ShowWindow(hwnd, SW_HIDE);
        if (IsWindowVisible(hwnd)) ctx.ledger->forget({w.hwnd}, ctx.ledgerPath);
    }

    // 7. One correction for a window that applied its frame late or bounced, then settle the ledger.
    Sleep(250);
    for (const Placement& p : plan.placements) {
        HWND hwnd = (HWND)(uintptr_t)p.hwnd;
        if (!IsWindow(hwnd)) continue;
        const Window& placedWindow = room.windows[(size_t)p.index];
        Size minimum = ctx.minimums
                           ? ctx.minimums->sizeFor(appKey(placedWindow.app, placedWindow.appId, placedWindow.appName))
                           : Size{};
        if (!landsOn(windowlayout::visibleBounds(hwnd), p.frame, minimum)) placeWindowInRoom(hwnd, p.frame);
    }
    if (ctx.ledger) {
        for (const Placement& p : plan.placements) {
            if (!ctx.ledger->find(p.hwnd, false)) continue;
            HWND hwnd = (HWND)(uintptr_t)p.hwnd;
            if (!IsWindow(hwnd)) continue;
            Rect actual = windowlayout::visibleBounds(hwnd);
            Rect shared = windowlayout::intersect(actual, p.frame);
            long long area = (long long)(p.frame.right - p.frame.left) * (p.frame.bottom - p.frame.top);
            long long sharedArea = (long long)(shared.right - shared.left) * (shared.bottom - shared.top);
            if (area > 0 && sharedArea >= area / 2) ctx.ledger->forget({p.hwnd}, ctx.ledgerPath);
        }
    }
    outcome.placed = (int)plan.placements.size();
    return outcome;
}

}  // namespace rooms
