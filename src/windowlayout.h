// Window management: pure rect math ported from Tinycast's WindowPlacementEngine, plus the Win32
// movement glue and bounded per-window restore memory. AGPL-3.0, as Tinycast.
// shortcut: no gap setting, repeat cycling, fullscreen toggle or spaces; add them with
// the matching WindowPlacementEngine / WindowActionMemory features when the launcher exposes settings for them.
#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <utility>
#include <vector>
#pragma comment(lib, "user32")
#pragma comment(lib, "dwmapi")

namespace windowlayout {

struct Rect {
    int left = 0, top = 0, right = 0, bottom = 0;
    bool operator==(const Rect&) const = default;
};

inline int width(const Rect& r) { return r.right - r.left; }
inline int height(const Rect& r) { return r.bottom - r.top; }

inline Rect intersect(const Rect& a, const Rect& b) {
    Rect r{(std::max)(a.left, b.left), (std::max)(a.top, b.top), (std::min)(a.right, b.right),
           (std::min)(a.bottom, b.bottom)};
    return r.right > r.left && r.bottom > r.top ? r : Rect{};
}

inline bool contains(const Rect& r, int x, int y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

// Keeps `frame` inside `box` unresized; an oversized window pins its leading edge.
inline Rect clamped(const Rect& frame, const Rect& box) {
    int maxX = (std::max)(box.left, box.right - width(frame));
    int maxY = (std::max)(box.top, box.bottom - height(frame));
    int x = (std::min)((std::max)(frame.left, box.left), maxX);
    int y = (std::min)((std::max)(frame.top, box.top), maxY);
    return {x, y, x + width(frame), y + height(frame)};
}

inline Rect rounded(double left, double top, double right, double bottom) {
    int l = (int)std::llround(left), t = (int)std::llround(top);
    int r = (int)std::llround(right), b = (int)std::llround(bottom);
    return {l, t, (std::max)(l, r), (std::max)(t, b)};
}

// Gap between tiled windows: finite and positive, capped at a tenth of the shorter side.
inline double sanitizedGap(double gap, const Rect& visible) {
    if (!std::isfinite(gap) || gap <= 0 || width(visible) <= 0 || height(visible) <= 0) return 0;
    return (std::min)(gap, (std::min)(width(visible), height(visible)) / 10.0);
}

inline Rect canvas(const Rect& visible, double gap) {
    double g = sanitizedGap(gap, visible);
    return rounded(visible.left + g, visible.top + g, visible.right - g, visible.bottom - g);
}

struct Screen {
    std::uintptr_t id = 0;
    Rect frame;  // full display bounds, for orientation and overlap
    Rect work;   // work area
};

enum class Command {
    LeftHalf, RightHalf, TopHalf, BottomHalf,
    TopLeftQuarter, TopRightQuarter, BottomLeftQuarter, BottomRightQuarter,
    FirstThird, CenterThird, LastThird,
    Maximize, AlmostMaximize, Center, ReasonableSize,
    NextDisplay, PreviousDisplay, Restore,
};

struct Placement {
    Rect rect;
    std::uintptr_t screenId = 0;
    std::optional<Command> tile;  // the tile it landed as, for re-deriving on another display
};

struct Input {
    Command command;
    Rect frame;  // window's visible frame (extended frame bounds)
    const std::vector<Screen>& screens;
    std::optional<Rect> restore;
    std::optional<Command> lastTile;
};

// The display a window lives on: most overlapping area wins, else the one holding its centre.
inline const Screen* screenContaining(const Rect& frame, const std::vector<Screen>& screens) {
    if (screens.empty()) return nullptr;
    const Screen* best = nullptr;
    long long bestArea = 0;
    for (const Screen& s : screens) {
        Rect o = intersect(s.frame, frame);
        long long area = (long long)width(o) * height(o);
        if (area > bestArea) best = &s, bestArea = area;
    }
    if (best) return best;
    int cx = frame.left + width(frame) / 2, cy = frame.top + height(frame) / 2;
    for (const Screen& s : screens)
        if (contains(s.frame, cx, cy)) return &s;
    return &screens.front();
}

struct Fractions {
    double x0 = 0, x1 = 1, y0 = 0, y1 = 1;
};

inline Fractions transposed(Fractions f) {
    return {f.y0, f.y1, f.x0, f.x1};
}

// Upstream names thirds by order rather than side, so a portrait display stacks them top to bottom.
inline bool followsLongSide(Command c) {
    return c == Command::FirstThird || c == Command::CenterThird || c == Command::LastThird;
}

inline std::optional<Fractions> tileFractions(Command c) {
    constexpr double third = 1.0 / 3.0, twoThirds = 2.0 / 3.0;
    switch (c) {
    case Command::LeftHalf: return Fractions{0, 0.5, 0, 1};
    case Command::RightHalf: return Fractions{0.5, 1, 0, 1};
    case Command::TopHalf: return Fractions{0, 1, 0, 0.5};
    case Command::BottomHalf: return Fractions{0, 1, 0.5, 1};
    case Command::TopLeftQuarter: return Fractions{0, 0.5, 0, 0.5};
    case Command::TopRightQuarter: return Fractions{0.5, 1, 0, 0.5};
    case Command::BottomLeftQuarter: return Fractions{0, 0.5, 0.5, 1};
    case Command::BottomRightQuarter: return Fractions{0.5, 1, 0.5, 1};
    case Command::FirstThird: return Fractions{0, third, 0, 1};
    case Command::CenterThird: return Fractions{third, twoThirds, 0, 1};
    case Command::LastThird: return Fractions{twoThirds, 1, 0, 1};
    default: return std::nullopt;
    }
}

inline bool isTile(Command c) { return tileFractions(c).has_value(); }

inline Rect tile(Rect work, Fractions f) {
    double left = work.left + f.x0 * width(work);
    double right = work.left + f.x1 * width(work);
    double top = work.top + f.y0 * height(work);
    double bottom = work.top + f.y1 * height(work);
    return rounded(left, top, right, bottom);
}

// Centres a size in `box`, clamped unresized so an oversized window pins its leading edge.
inline Rect centered(Rect box, double w, double h) {
    double left = box.left + (width(box) - w) / 2.0;
    double top = box.top + (height(box) - h) / 2.0;
    double maxLeft = (std::max)((double)box.left, (double)box.right - w);
    double maxTop = (std::max)((double)box.top, (double)box.bottom - h);
    left = (std::min)((std::max)(left, (double)box.left), maxLeft);
    top = (std::min)((std::max)(top, (double)box.top), maxTop);
    return rounded(left, top, left + w, top + h);
}

inline std::vector<Screen> ordered(const std::vector<Screen>& screens) {
    std::vector<Screen> out = screens;
    std::sort(out.begin(), out.end(), [](const Screen& a, const Screen& b) {
        return a.frame.left != b.frame.left ? a.frame.left < b.frame.left : a.frame.top < b.frame.top;
    });
    return out;
}

inline Placement moved(const Input& in, const Screen& host, const Screen& destination) {
    if (in.lastTile && isTile(*in.lastTile)) {
        Fractions f = *tileFractions(*in.lastTile);
        if (destination.frame.bottom - destination.frame.top > destination.frame.right - destination.frame.left)
            f = transposed(f);
        return {tile(destination.work, f), destination.id, in.lastTile};
    }
    if (width(host.work) <= 0 || height(host.work) <= 0) return {in.frame, destination.id, std::nullopt};
    double sw = width(host.work), sh = height(host.work);
    double tw = width(destination.work), th = height(destination.work);
    double relativeX = (in.frame.left - host.work.left) / sw;
    double relativeY = (in.frame.top - host.work.top) / sh;
    double w = (std::min)(tw, width(in.frame) / sw * tw);
    double h = (std::min)(th, height(in.frame) / sh * th);
    double left = destination.work.left + relativeX * tw;
    double top = destination.work.top + relativeY * th;
    double maxLeft = (std::max)((double)destination.work.left, (double)destination.work.right - w);
    double maxTop = (std::max)((double)destination.work.top, (double)destination.work.bottom - h);
    left = (std::min)((std::max)(left, (double)destination.work.left), maxLeft);
    top = (std::min)((std::max)(top, (double)destination.work.top), maxTop);
    return {rounded(left, top, left + w, top + h), destination.id, std::nullopt};
}

inline std::optional<Placement> placement(const Input& in) {
    if (in.screens.empty()) return std::nullopt;
    if (in.command == Command::Restore) {
        if (!in.restore) return std::nullopt;
        const Screen* host = screenContaining(*in.restore, in.screens);
        if (!host) return std::nullopt;
        Rect overlap = intersect(host->work, *in.restore);
        bool stranded = width(overlap) < 40 || height(overlap) < 40;
        Rect frame = *in.restore;
        if (stranded) frame = centered(host->work, width(frame), height(frame));
        return Placement{frame, host->id, std::nullopt};
    }
    const Screen* host = screenContaining(in.frame, in.screens);
    if (!host || width(host->work) <= 0 || height(host->work) <= 0) return std::nullopt;
    if (in.command == Command::NextDisplay || in.command == Command::PreviousDisplay) {
        std::vector<Screen> strip = ordered(in.screens);
        if (strip.size() <= 1) return std::nullopt;
        auto found = std::find_if(strip.begin(), strip.end(),
                                  [&](const Screen& s) { return s.id == host->id; });
        if (found == strip.end()) return std::nullopt;
        size_t index = (size_t)(found - strip.begin());
        size_t next = in.command == Command::NextDisplay ? (index + 1) % strip.size()
                                                         : (index + strip.size() - 1) % strip.size();
        return moved(in, *host, strip[next]);
    }
    if (auto base = tileFractions(in.command)) {
        Fractions f = *base;
        if (followsLongSide(in.command) &&
            height(host->frame) > width(host->frame))
            f = transposed(f);
        return Placement{tile(host->work, f), host->id, in.command};
    }
    switch (in.command) {
    case Command::Maximize:
        return Placement{host->work, host->id, std::nullopt};
    case Command::AlmostMaximize:
        return Placement{centered(host->work, width(host->work) * 0.9, height(host->work) * 0.9),
                         host->id, std::nullopt};
    case Command::ReasonableSize:
        return Placement{
            centered(host->work, (std::min)(width(host->work) * 0.6, 1025.0),
                     (std::min)(height(host->work) * 0.6, 900.0)),
            host->id, std::nullopt};
    case Command::Center:
        return Placement{
            centered(host->work, (std::min)(width(in.frame), width(host->work)),
                     (std::min)(height(in.frame), height(host->work))),
            host->id, std::nullopt};
    default:
        return std::nullopt;
    }
}

// DwmGetWindowAttribute's extended frame bounds omit the invisible resize borders GetWindowRect
// includes; shift the target by those margins so the visible window lines up flush.
inline Rect windowRectFor(Rect visibleTarget, Rect windowRect, Rect extendedBounds) {
    int marginLeft = extendedBounds.left - windowRect.left;
    int marginTop = extendedBounds.top - windowRect.top;
    int marginRight = windowRect.right - extendedBounds.right;
    int marginBottom = windowRect.bottom - extendedBounds.bottom;
    return {visibleTarget.left - marginLeft, visibleTarget.top - marginTop,
            visibleTarget.right + marginRight, visibleTarget.bottom + marginBottom};
}

constexpr int kDriftTolerance = 2;

inline bool approximatelyEqual(const Rect& a, const Rect& b, int tolerance = kDriftTolerance) {
    return std::abs(a.left - b.left) <= tolerance && std::abs(a.top - b.top) <= tolerance &&
           std::abs(a.right - b.right) <= tolerance && std::abs(a.bottom - b.bottom) <= tolerance;
}

// Per-window restore point and last tile. Bounded LRU, oldest evicted first.
template <class Key>
class Memory {
public:
    struct Record {
        Rect restore;
        Rect applied;
        std::optional<Command> tile;
    };

    explicit Memory(size_t capacity = 64) : capacity_(capacity) {}

    const Record* find(const Key& key) const {
        for (const auto& [k, record] : entries_)
            if (k == key) return &record;
        return nullptr;
    }

    void commit(const Key& key, Rect restore, Rect applied, std::optional<Command> tile) {
        for (size_t i = 0; i < entries_.size(); ++i)
            if (entries_[i].first == key) {
                entries_.erase(entries_.begin() + (ptrdiff_t)i);
                break;
            }
        entries_.push_back({key, Record{restore, applied, tile}});
        if (entries_.size() > capacity_) entries_.erase(entries_.begin());
    }

    void forget(const Key& key) {
        for (size_t i = 0; i < entries_.size(); ++i)
            if (entries_[i].first == key) {
                entries_.erase(entries_.begin() + (ptrdiff_t)i);
                return;
            }
    }

    size_t size() const { return entries_.size(); }

private:
    size_t capacity_;
    std::vector<std::pair<Key, Record>> entries_;  // oldest first
};

// --- Win32 glue -------------------------------------------------------------

inline Rect fromRECT(const RECT& r) { return {r.left, r.top, r.right, r.bottom}; }
inline RECT toRECT(const Rect& r) { return {r.left, r.top, r.right, r.bottom}; }

inline Rect visibleBounds(HWND hwnd) {
    RECT window{}, extended{};
    GetWindowRect(hwnd, &window);
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &extended, sizeof extended)) &&
        extended.right > extended.left && extended.bottom > extended.top)
        return fromRECT(extended);
    return fromRECT(window);
}

inline BOOL CALLBACK collectMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
    MONITORINFO info{sizeof info};
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    auto* screens = reinterpret_cast<std::vector<Screen>*>(data);
    screens->push_back({reinterpret_cast<std::uintptr_t>(monitor), fromRECT(info.rcMonitor),
                        fromRECT(info.rcWork)});
    return TRUE;
}

inline bool isDesktopOrShell(HWND hwnd) {
    if (hwnd == GetDesktopWindow() || hwnd == GetShellWindow()) return true;
    wchar_t name[64] = L"";
    GetClassNameW(hwnd, name, 64);
    for (const wchar_t* shell : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"})
        if (_wcsicmp(name, shell) == 0) return true;
    return false;
}

inline void performImpl(Command command, const Rect* explicitTarget) {
    static Memory<HWND> memory;
    HWND foreground = GetForegroundWindow();
    if (!foreground) return;
    HWND hwnd = GetAncestor(foreground, GA_ROOT);
    if (!hwnd) hwnd = foreground;
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || isDesktopOrShell(hwnd)) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId()) return;
    if ((GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_THICKFRAME) == 0) return;

    // A maximized window's rect is the monitor; un-maximize first so layouts start from its normal frame.
    if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);

    MONITORINFO hostInfo{sizeof hostInfo};
    HMONITOR hostMonitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!hostMonitor || !GetMonitorInfoW(hostMonitor, &hostInfo)) return;
    std::vector<Screen> screens;
    EnumDisplayMonitors(nullptr, nullptr, collectMonitor, (LPARAM)&screens);
    if (screens.empty())
        screens.push_back({reinterpret_cast<std::uintptr_t>(hostMonitor), fromRECT(hostInfo.rcMonitor),
                           fromRECT(hostInfo.rcWork)});

    Rect current = visibleBounds(hwnd);
    const Memory<HWND>::Record* record = memory.find(hwnd);
    bool drifted = record && !approximatelyEqual(current, record->applied);
    std::optional<Rect> restore;
    if (record && !drifted) restore = record->restore;
    else restore = current;
    if (command == Command::Restore && !record) return;
    std::optional<Command> lastTile = record && !drifted ? record->tile : std::nullopt;
    Rect targetVisible;
    std::optional<Command> tile;
    if (explicitTarget) {
        targetVisible = *explicitTarget;
    } else {
        auto result = placement({command, current, screens, restore, lastTile});
        if (!result) return;
        targetVisible = result->rect;
        tile = result->tile;
    }

    RECT windowRect{}, extended{};
    GetWindowRect(hwnd, &windowRect);
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &extended, sizeof extended)) ||
        extended.right <= extended.left || extended.bottom <= extended.top)
        extended = windowRect;
    Rect target = windowRectFor(targetVisible, fromRECT(windowRect), fromRECT(extended));
    RECT targetRect = toRECT(target);
    if (!SetWindowPos(hwnd, nullptr, targetRect.left, targetRect.top, width(target), height(target),
                      SWP_NOZORDER | SWP_NOACTIVATE))
        return;
    memory.commit(hwnd, *restore, visibleBounds(hwnd), tile);
}

inline void perform(Command command) { performImpl(command, nullptr); }

// Moves the foreground window to a visible-frame rect (used by custom [WindowSizes] presets).
inline void performRect(const Rect& target) { performImpl(Command::Center, &target); }

}  // namespace windowlayout
