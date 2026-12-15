// Window layouts: saved arrangements of windows on displays. Pure model, geometry, matching and
// layouts.ini format, ported from Tinycast's Features/WindowManagement Model (WindowLayout*,
// WindowLayoutPlan, WindowLayoutGeometry, RoomWindowMatcher). AGPL-3.0, as Tinycast.
// shortcut: at most 64 windows per layout and 128 layouts; raise if anyone needs more.
#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <propsys.h>
#include <propkey.h>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cwctype>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "match.h"
#include "windowlayout.h"
#include "windowlist.h"
#pragma comment(lib, "shell32")
#pragma comment(lib, "propsys")
#pragma comment(lib, "ole32")

namespace layouts {

using windowlayout::Rect;

constexpr int kMaxEntries = 64;
constexpr size_t kMaxLayouts = 128;
constexpr UINT kLaunchPollMs = 200;
constexpr ULONGLONG kLaunchDeadlineMs = 10000;

enum class WindowState { Normal, Maximized, Minimized };

inline const wchar_t* stateName(WindowState s) {
    switch (s) {
    case WindowState::Maximized: return L"maximized";
    case WindowState::Minimized: return L"minimized";
    default: return L"normal";
    }
}

inline WindowState parseState(const std::wstring& text) {
    if (_wcsicmp(text.c_str(), L"maximized") == 0) return WindowState::Maximized;
    if (_wcsicmp(text.c_str(), L"minimized") == 0) return WindowState::Minimized;
    return WindowState::Normal;
}

inline std::wstring trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

inline std::wstring folded(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

// Rect relative to a work area, as fractions of its width and height.
struct NormRect {
    double x0 = 0, y0 = 0, x1 = 1, y1 = 1;
    bool operator==(const NormRect&) const = default;
};

inline NormRect sanitize(const NormRect& n) {
    auto clamp = [](double v, double fallback) {
        if (!std::isfinite(v)) return fallback;
        return (std::min)(1.0, (std::max)(0.0, v));
    };
    NormRect r{clamp(n.x0, 0), clamp(n.y0, 0), clamp(n.x1, 1), clamp(n.y1, 1)};
    if (r.x1 < r.x0) std::swap(r.x0, r.x1);
    if (r.y1 < r.y0) std::swap(r.y0, r.y1);
    return r;
}

inline NormRect normalize(Rect r, Rect work) {
    if (windowlayout::width(work) <= 0 || windowlayout::height(work) <= 0) return {};
    double w = windowlayout::width(work), h = windowlayout::height(work);
    return sanitize({(r.left - work.left) / w, (r.top - work.top) / h,
                     (r.right - work.left) / w, (r.bottom - work.top) / h});
}

inline Rect denormalize(const NormRect& n, Rect work) {
    if (windowlayout::width(work) <= 0 || windowlayout::height(work) <= 0) return {};
    NormRect f = sanitize(n);
    double w = windowlayout::width(work), h = windowlayout::height(work);
    Rect r = windowlayout::rounded(work.left + f.x0 * w, work.top + f.y0 * h,
                                   work.left + f.x1 * w, work.top + f.y1 * h);
    if (r.right <= r.left) r.right = r.left + 1;
    if (r.bottom <= r.top) r.bottom = r.top + 1;
    return windowlayout::clamped(r, work);
}

struct Entry {
    std::wstring app;      // executable path
    std::wstring appId;    // AppUserModelID, when the window exposes one
    std::wstring title;
    std::wstring display;  // monitor device name, such as \\.\DISPLAY1
    Rect work;             // work area when saved
    double x0 = 0, y0 = 0, x1 = 1, y1 = 1;
    WindowState state = WindowState::Normal;

    NormRect rect() const { return sanitize({x0, y0, x1, y1}); }
    void setRect(const NormRect& n) {
        NormRect r = sanitize(n);
        x0 = r.x0; y0 = r.y0; x1 = r.x1; y1 = r.y1;
    }
};

struct Layout {
    std::wstring name;
    std::vector<Entry> entries;
};

struct Display {
    std::wstring device;
    Rect work;
    bool operator==(const Display&) const = default;
};

// A connected display: exact identity, then same device at a new resolution, then same work
// area, then the nearest display by centre; -1 when nothing is connected.
inline int matchDisplay(const Entry& entry, const std::vector<Display>& displays) {
    if (displays.empty()) return -1;
    if (!entry.display.empty()) {
        for (int i = 0; i < (int)displays.size(); ++i)
            if (_wcsicmp(displays[i].device.c_str(), entry.display.c_str()) == 0 && displays[i].work == entry.work)
                return i;
        for (int i = 0; i < (int)displays.size(); ++i)
            if (_wcsicmp(displays[i].device.c_str(), entry.display.c_str()) == 0) return i;
    }
    for (int i = 0; i < (int)displays.size(); ++i)
        if (displays[i].work == entry.work) return i;
    long long ex = (long long)entry.work.left + entry.work.right;
    long long ey = (long long)entry.work.top + entry.work.bottom;
    long long best = LLONG_MAX;
    int bestIndex = 0;
    for (int i = 0; i < (int)displays.size(); ++i) {
        long long dx = ex - ((long long)displays[i].work.left + displays[i].work.right);
        long long dy = ey - ((long long)displays[i].work.top + displays[i].work.bottom);
        long long distance = std::llabs(dx) + std::llabs(dy);
        if (distance < best) best = distance, bestIndex = i;
    }
    return bestIndex;
}

inline int displayForRect(Rect r, const std::vector<Display>& displays) {
    if (displays.empty()) return -1;
    int best = -1;
    long long bestArea = 0;
    for (int i = 0; i < (int)displays.size(); ++i) {
        Rect o = windowlayout::intersect(displays[i].work, r);
        long long area = (long long)windowlayout::width(o) * windowlayout::height(o);
        if (area > bestArea) best = i, bestArea = area;
    }
    if (best >= 0) return best;
    int cx = r.left + windowlayout::width(r) / 2, cy = r.top + windowlayout::height(r) / 2;
    for (int i = 0; i < (int)displays.size(); ++i)
        if (windowlayout::contains(displays[i].work, cx, cy)) return i;
    long long ex = (long long)cx * 2, ey = (long long)cy * 2;
    long long nearest = LLONG_MAX;
    int index = 0;
    for (int i = 0; i < (int)displays.size(); ++i) {
        long long dx = ex - ((long long)displays[i].work.left + displays[i].work.right);
        long long dy = ey - ((long long)displays[i].work.top + displays[i].work.bottom);
        long long d = std::llabs(dx) + std::llabs(dy);
        if (d < nearest) nearest = d, index = i;
    }
    return index;
}

inline bool sameIdentity(const std::wstring& appA, const std::wstring& appIdA,
                         const std::wstring& appB, const std::wstring& appIdB) {
    if (!appIdA.empty() && !appIdB.empty() && _wcsicmp(appIdA.c_str(), appIdB.c_str()) == 0) return true;
    return !appA.empty() && !appB.empty() && _wcsicmp(appA.c_str(), appB.c_str()) == 0;
}

inline bool sameApp(const Entry& entry, const Entry& other) {
    return sameIdentity(entry.app, entry.appId, other.app, other.appId);
}

struct LiveWindow {
    int handle = 0;  // opaque to the pure layer, such as a Win32 HWND cast to intptr_t
    std::wstring app, appId, title;
};

inline bool sameApp(const Entry& entry, const LiveWindow& window) {
    return sameIdentity(entry.app, entry.appId, window.app, window.appId);
}

// Port of RoomWindowMatcher.isSimilar: titles sharing a meaningful part, folded for case,
// diacritics and width.
inline bool similarTitle(const std::wstring& lhs, const std::wstring& rhs) {
    std::wstring left = match::normalized(lhs), right = match::normalized(rhs);
    if (left.size() < 4 || right.size() < 4) return false;
    if (left.find(right) != std::wstring::npos || right.find(left) != std::wstring::npos) return true;
    size_t common = 0;
    while (common < left.size() && common < right.size() && left[common] == right[common]) ++common;
    return common >= (std::min)((size_t)12, (std::min)(left.size(), right.size()) * 2 / 3);
}

// Greedy multi-pass assignment: exact title, then similar title, then any window of the app.
// Every entry and every live window is used at most once. `used` pre-claims live windows.
inline std::vector<int> matchAll(const std::vector<Entry>& entries, const std::vector<LiveWindow>& live,
                                 const std::vector<bool>& preclaimed = {}) {
    std::vector<int> result(entries.size(), -1);
    std::vector<bool> used(live.size(), false);
    for (size_t i = 0; i < live.size() && i < preclaimed.size(); ++i) used[i] = preclaimed[i];
    auto pass = [&](auto accepts) {
        for (size_t e = 0; e < entries.size(); ++e) {
            if (result[e] >= 0) continue;
            for (size_t l = 0; l < live.size(); ++l) {
                if (used[l] || !sameApp(entries[e], live[l]) || !accepts(entries[e], live[l])) continue;
                result[e] = (int)l;
                used[l] = true;
                break;
            }
        }
    };
    pass([](const Entry& entry, const LiveWindow& live) {
        return !entry.title.empty() && entry.title == live.title;
    });
    pass([](const Entry& entry, const LiveWindow& live) {
        return similarTitle(entry.title, live.title);
    });
    pass([](const Entry&, const LiveWindow&) { return true; });
    return result;
}

// Single entry lookup against unclaimed live windows, same pass order as matchAll.
inline int findWindow(const Entry& entry, const std::vector<LiveWindow>& live,
                      const std::vector<bool>& used = {}) {
    auto isUsed = [&](size_t l) { return l < used.size() && used[l]; };
    for (int pass = 0; pass < 3; ++pass) {
        for (size_t l = 0; l < live.size(); ++l) {
            if (isUsed(l) || !sameApp(entry, live[l])) continue;
            bool ok = pass == 0   ? (!entry.title.empty() && entry.title == live[l].title)
                      : pass == 1 ? similarTitle(entry.title, live[l].title)
                                  : true;
            if (ok) return (int)l;
        }
    }
    return -1;
}

struct PlanItem {
    int entry = -1;
    int display = -1;
    Rect target;
    WindowState state = WindowState::Normal;
    int live = -1;  // index into the live vector; -1: launch the app
};

// Decides every write before any Win32 call. Missing displays map to the closest one.
inline std::vector<PlanItem> plan(const Layout& layout, const std::vector<Display>& displays,
                                  const std::vector<LiveWindow>& live) {
    std::vector<PlanItem> out;
    if (displays.empty()) return out;
    std::vector<int> matched = matchAll(layout.entries, live);
    out.reserve(layout.entries.size());
    for (int i = 0; i < (int)layout.entries.size(); ++i) {
        const Entry& entry = layout.entries[i];
        int d = matchDisplay(entry, displays);
        if (d < 0) continue;
        out.push_back({i, d, denormalize(entry.rect(), displays[d].work), entry.state, matched[i]});
    }
    return out;
}

// ---- layouts.ini -------------------------------------------------------------

inline std::wstring oneLine(std::wstring s) {
    s.erase(std::remove(s.begin(), s.end(), L'\0'), s.end());
    for (auto& c : s)
        if (c == L'\r' || c == L'\n') c = L' ';
    return trim(s);
}

inline bool parseNumber(const std::wstring& text, double& out) {
    std::wstring s = trim(text);
    if (s.empty()) return false;
    wchar_t* end = nullptr;
    double v = wcstod(s.c_str(), &end);
    if (end == s.c_str() || *end != L'\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

inline bool parseInt(const std::wstring& text, int& out) {
    std::wstring s = trim(text);
    if (s.empty()) return false;
    wchar_t* end = nullptr;
    long v = wcstol(s.c_str(), &end, 10);
    if (end == s.c_str() || *end != L'\0' || v < INT_MIN || v > INT_MAX) return false;
    out = (int)v;
    return true;
}

inline std::vector<std::wstring> commaFields(const std::wstring& text) {
    std::vector<std::wstring> parts;
    size_t start = 0;
    while (start <= text.size()) {
        size_t comma = text.find(L',', start);
        if (comma == std::wstring::npos) comma = text.size();
        parts.push_back(trim(text.substr(start, comma - start)));
        if (comma == text.size()) break;
        start = comma + 1;
    }
    return parts;
}

inline bool parseRect(const std::wstring& text, double& x0, double& y0, double& x1, double& y1) {
    auto parts = commaFields(text);
    if (parts.size() != 4) return false;
    double v[4];
    for (int i = 0; i < 4; ++i)
        if (!parseNumber(parts[i], v[i])) return false;
    x0 = v[0]; y0 = v[1]; x1 = v[2]; y1 = v[3];
    return true;
}

inline bool parseWork(const std::wstring& text, Rect& work) {
    auto parts = commaFields(text);
    if (parts.size() != 4) return false;
    int v[4];
    for (int i = 0; i < 4; ++i)
        if (!parseInt(parts[i], v[i])) return false;
    work = {v[0], v[1], v[2], v[3]};
    return windowlayout::width(work) > 0 && windowlayout::height(work) > 0;
}

inline std::wstring formatFraction(double v) {
    if (!std::isfinite(v)) return L"0";
    if (v == 0) v = 0;
    wchar_t buf[64];
    swprintf_s(buf, L"%.6f", v);
    std::wstring s = buf;
    while (s.size() > 1 && s.back() == L'0' && s[s.size() - 2] != L'.') s.pop_back();
    if (!s.empty() && s.back() == L'.') s.pop_back();
    return s;
}

inline std::wstring write(const std::vector<Layout>& all) {
    std::wstring out = L"; NanoCast window layouts. One layout per [Name] section.\n"
                       L"; Each window has app (exe path) and/or appId, optional title, display,\n"
                       L"; work=left,top,right,bottom, rect=x0,y0,x1,y1 (fractions of the work area)\n"
                       L"; and state=normal|maximized|minimized.\n";
    for (const Layout& layout : all) {
        out += L"\n[" + oneLine(layout.name) + L"]\n";
        for (int i = 0; i < (int)layout.entries.size(); ++i) {
            const Entry& e = layout.entries[i];
            NormRect r = sanitize(e.rect());
            std::wstring p = std::to_wstring(i + 1) + L".";
            if (!e.app.empty()) out += p + L"app=" + oneLine(e.app) + L"\n";
            if (!e.appId.empty()) out += p + L"appId=" + oneLine(e.appId) + L"\n";
            if (!e.title.empty()) out += p + L"title=" + oneLine(e.title) + L"\n";
            if (!e.display.empty()) out += p + L"display=" + oneLine(e.display) + L"\n";
            out += p + L"work=" + std::to_wstring(e.work.left) + L"," + std::to_wstring(e.work.top) + L"," +
                   std::to_wstring(e.work.right) + L"," + std::to_wstring(e.work.bottom) + L"\n";
            out += p + L"rect=" + formatFraction(r.x0) + L"," + formatFraction(r.y0) + L"," +
                   formatFraction(r.x1) + L"," + formatFraction(r.y1) + L"\n";
            out += p + L"state=" + stateName(e.state) + L"\n";
        }
    }
    return out;
}

inline std::vector<Layout> parse(const std::wstring& input) {
    struct Builder {
        std::wstring name;
        std::map<int, Entry> entries;
    };
    std::vector<Builder> raw;
    int current = -1;
    size_t pos = (!input.empty() && input[0] == 0xFEFF) ? 1 : 0;
    while (pos < input.size()) {
        size_t end = pos;
        while (end < input.size() && input[end] != L'\n' && input[end] != L'\r') ++end;
        std::wstring line = trim(input.substr(pos, end - pos));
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
            std::wstring name = trim(line.substr(1, line.size() - 2));
            if (!name.empty() && name.find(L'\0') == std::wstring::npos) {
                raw.push_back({name, {}});
                current = (int)raw.size() - 1;
            } else {
                current = -1;
            }
            continue;
        }
        if (current < 0) continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (value.find(L'\0') != std::wstring::npos) continue;
        size_t dot = key.find(L'.');
        if (dot == std::wstring::npos) continue;
        std::wstring numberText = key.substr(0, dot), field = key.substr(dot + 1);
        int number = 0;
        if (!parseInt(numberText, number) || number < 1 || number > kMaxEntries) continue;
        Entry& entry = raw[(size_t)current].entries[number];
        if (_wcsicmp(field.c_str(), L"app") == 0) entry.app = value;
        else if (_wcsicmp(field.c_str(), L"appId") == 0 || _wcsicmp(field.c_str(), L"aumid") == 0) entry.appId = value;
        else if (_wcsicmp(field.c_str(), L"title") == 0) entry.title = value;
        else if (_wcsicmp(field.c_str(), L"display") == 0) entry.display = value;
        else if (_wcsicmp(field.c_str(), L"work") == 0) {
            Rect work;
            if (parseWork(value, work)) entry.work = work;
        } else if (_wcsicmp(field.c_str(), L"rect") == 0) {
            double x0, y0, x1, y1;
            if (parseRect(value, x0, y0, x1, y1)) entry.setRect({x0, y0, x1, y1});
        } else if (_wcsicmp(field.c_str(), L"state") == 0) entry.state = parseState(value);
    }

    std::vector<Layout> cleaned;
    std::set<std::wstring> names;
    for (Builder& b : raw) {
        Layout layout;
        layout.name = trim(b.name);
        for (auto& [number, entry] : b.entries) {
            (void)number;
            entry.app = oneLine(entry.app);
            entry.appId = oneLine(entry.appId);
            entry.title = oneLine(entry.title);
            entry.display = oneLine(entry.display);
            if (entry.app.empty() && entry.appId.empty()) continue;
            if (windowlayout::width(entry.work) <= 0 || windowlayout::height(entry.work) <= 0) continue;
            entry.setRect(entry.rect());
            layout.entries.push_back(std::move(entry));
        }
        if (layout.name.empty() || layout.name.find(L'\0') != std::wstring::npos || layout.entries.empty()) continue;
        if (!names.insert(folded(layout.name)).second) continue;
        cleaned.push_back(std::move(layout));
    }
    std::stable_sort(cleaned.begin(), cleaned.end(), [](const Layout& a, const Layout& b) {
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    if (cleaned.size() > kMaxLayouts) cleaned.resize(kMaxLayouts);
    return cleaned;
}

inline std::wstring summary(const Layout& layout) {
    std::set<std::wstring> displays;
    for (const Entry& entry : layout.entries) displays.insert(folded(entry.display));
    std::wstring text = std::to_wstring(layout.entries.size()) + L" windows";
    if (displays.size() > 1) text += L" \u00B7 " + std::to_wstring(displays.size()) + L" displays";
    return text;
}

inline std::wstring id(const std::wstring& name) { return L"layout:" + name; }

inline int findByName(const std::vector<Layout>& all, const std::wstring& name) {
    for (int i = 0; i < (int)all.size(); ++i)
        if (_wcsicmp(all[i].name.c_str(), name.c_str()) == 0) return i;
    return -1;
}

inline int findById(const std::vector<Layout>& all, const std::wstring& commandId) {
    for (int i = 0; i < (int)all.size(); ++i)
        if (id(all[i].name) == commandId || _wcsicmp(id(all[i].name).c_str(), commandId.c_str()) == 0) return i;
    return -1;
}

inline std::vector<int> search(const std::vector<Layout>& all, const std::wstring& query) {
    std::vector<int> out;
    if (trim(query).empty()) {
        for (int i = 0; i < (int)all.size(); ++i) out.push_back(i);
        return out;
    }
    auto q = match::text(query);
    std::vector<std::pair<long long, int>> hits;
    for (int i = 0; i < (int)all.size(); ++i) {
        auto o = match::match(q, match::text(all[i].name));
        if (o && match::accepts(*o, (int)q.units.size())) hits.push_back({o->value(), i});
    }
    std::stable_sort(hits.begin(), hits.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (auto& hit : hits) out.push_back(hit.second);
    return out;
}

// ---- Win32 glue -------------------------------------------------------------

// UTF-8 text files with an optional BOM, capped so a stray huge file cannot cost memory.
inline std::wstring readTextFile(const std::wstring& path, size_t maxBytes = 1u << 20) {
    if (path.empty()) return L"";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return L"";
    LARGE_INTEGER size{};
    std::string bytes;
    DWORD read = 0;
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && (unsigned long long)size.QuadPart <= maxBytes) {
        bytes.resize((size_t)size.QuadPart);
        if (!ReadFile(f, bytes.data(), (DWORD)bytes.size(), &read, nullptr)) read = 0;
    }
    CloseHandle(f);
    if (!read) return L"";
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), (int)read, nullptr, 0);
    UINT flags = MB_ERR_INVALID_CHARS;
    if (n <= 0) {
        flags = 0;
        n = MultiByteToWideChar(CP_UTF8, flags, bytes.data(), (int)read, nullptr, 0);
    }
    if (n <= 0) return L"";
    std::wstring text((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, flags, bytes.data(), (int)read, text.data(), n);
    if (!text.empty() && text[0] == 0xFEFF) text.erase(text.begin());
    return text;
}

inline bool writeTextFile(const std::wstring& path, const std::wstring& text) {
    if (path.empty()) return false;
    int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    if (bytes < 0) return false;
    std::string utf8((size_t)bytes, '\0');
    if (bytes > 0)
        WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), utf8.data(), bytes, nullptr, nullptr);
    std::wstring tmp = path + L".tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"wb") != 0 || !f) return false;
    static const unsigned char bom[] = {0xEF, 0xBB, 0xBF};
    bool ok = fwrite(bom, 1, sizeof bom, f) == sizeof bom;
    if (ok && bytes > 0) ok = fwrite(utf8.data(), 1, utf8.size(), f) == utf8.size();
    ok = fclose(f) == 0 && ok;
    if (ok) ok = MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileW(tmp.c_str());
    return ok;
}

// shortcut: layouts.ini is capped at 1 MB; move to a streaming format if layouts ever get huge.
inline std::vector<Layout> load(const std::wstring& path) {
    return parse(readTextFile(path));
}

inline bool save(const std::vector<Layout>& all, const std::wstring& path) {
    return writeTextFile(path, write(all));
}

inline BOOL CALLBACK collectDisplay(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    if (!GetMonitorInfoW(monitor, reinterpret_cast<MONITORINFO*>(&info))) return TRUE;
    reinterpret_cast<std::vector<Display>*>(data)->push_back(
        {info.szDevice, windowlayout::fromRECT(info.rcWork)});
    return TRUE;
}

inline std::vector<Display> connectedDisplays() {
    std::vector<Display> out;
    EnumDisplayMonitors(nullptr, nullptr, collectDisplay, (LPARAM)&out);
    return out;
}

inline std::wstring processPath(DWORD pid) {
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return L"";
    wchar_t path[2048];  // shortcut: longer exe paths fall back to an empty path, as windowlist does
    DWORD size = (DWORD)std::size(path);
    bool ok = QueryFullProcessImageNameW(proc, 0, path, &size) != 0;
    CloseHandle(proc);
    return ok ? std::wstring(path, size) : L"";
}

inline std::wstring appUserModelId(HWND hwnd) {
    IPropertyStore* store = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&store))) && store) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
            result = value.pwszVal;
        PropVariantClear(&value);
        store->Release();
    }
    return result;
}

inline bool ownedByAnother(HWND hwnd) {
    HWND walk = GetAncestor(hwnd, GA_ROOTOWNER);
    if (!walk) return true;
    for (HWND popup; (popup = GetLastActivePopup(walk)) != walk;) {
        if (IsWindowVisible(popup)) break;
        walk = popup;
    }
    return walk != hwnd;
}

struct WinWindow {
    HWND hwnd = nullptr;
    LiveWindow live;
    Rect frame;  // normal frame in virtual-screen coordinates
    WindowState state = WindowState::Normal;
};

inline BOOL CALLBACK collectLayoutWindow(HWND hwnd, LPARAM data) {
    windowlist::Facts facts;
    facts.visible = IsWindowVisible(hwnd) != 0;
    if (!facts.visible) return TRUE;
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof cloaked))) facts.cloaked = cloaked != 0;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    facts.toolWindow = (ex & WS_EX_TOOLWINDOW) != 0;
    facts.appWindow = (ex & WS_EX_APPWINDOW) != 0;
    facts.owned = ownedByAnother(hwnd);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    facts.self = pid == GetCurrentProcessId();
    int len = GetWindowTextLengthW(hwnd);
    facts.hasTitle = len > 0;
    if (!windowlist::eligible(facts)) return TRUE;
    std::wstring title(len + 1, L'\0');
    int n = GetWindowTextW(hwnd, title.data(), len + 1);
    if (n <= 0) return TRUE;
    title.resize(n);
    if (title.find_first_not_of(L" \t\r\n") == std::wstring::npos) return TRUE;
    auto* out = reinterpret_cast<std::vector<WinWindow>*>(data);
    WinWindow window;
    window.hwnd = hwnd;
    window.live.handle = (int)out->size();
    window.live.app = processPath(pid);
    window.live.appId = appUserModelId(hwnd);
    window.live.title = title;
    bool iconic = IsIconic(hwnd) != 0, zoomed = IsZoomed(hwnd) != 0;
    window.state = iconic ? WindowState::Minimized : zoomed ? WindowState::Maximized : WindowState::Normal;
    window.frame = windowlayout::visibleBounds(hwnd);
    if ((iconic || zoomed)) {
        WINDOWPLACEMENT wp{sizeof wp};
        if (GetWindowPlacement(hwnd, &wp)) {
            Rect normal = windowlayout::fromRECT(wp.rcNormalPosition);
            if (windowlayout::width(normal) > 0 && windowlayout::height(normal) > 0) window.frame = normal;
        }
    }
    out->push_back(std::move(window));
    return TRUE;
}

inline std::vector<WinWindow> snapshotWindows() {
    std::vector<WinWindow> out;
    EnumWindows(collectLayoutWindow, (LPARAM)&out);
    return out;
}

inline Layout captureLayout(const std::wstring& name) {
    Layout layout;
    layout.name = name;
    std::vector<Display> displays = connectedDisplays();
    if (displays.empty()) return layout;
    for (WinWindow& window : snapshotWindows()) {
        if ((int)layout.entries.size() >= kMaxEntries) break;
        if (window.live.app.empty() && window.live.appId.empty()) continue;
        int d = displayForRect(window.frame, displays);
        if (d < 0) continue;
        Entry entry;
        entry.app = oneLine(window.live.app);
        entry.appId = oneLine(window.live.appId);
        entry.title = oneLine(window.live.title);
        entry.display = displays[d].device;
        entry.work = displays[d].work;
        entry.setRect(normalize(window.frame, displays[d].work));
        entry.state = window.state;
        layout.entries.push_back(std::move(entry));
    }
    return layout;
}

// ShellExecute target for a missing app: packaged AppUserModelIDs open through AppsFolder, classic
// apps by path with an AppsFolder fallback.
inline std::wstring launchTarget(const Entry& entry) {
    if (!entry.appId.empty() && entry.appId.find(L'!') != std::wstring::npos)
        return L"shell:AppsFolder\\" + entry.appId;
    if (!entry.app.empty()) return entry.app;
    if (!entry.appId.empty()) return L"shell:AppsFolder\\" + entry.appId;
    return L"";
}

inline bool launchEntry(const Entry& entry) {
    std::wstring target = launchTarget(entry);
    if (target.empty()) return false;
    if ((INT_PTR)ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32) return true;
    if (target != entry.appId && !entry.appId.empty()) {
        std::wstring fallback = L"shell:AppsFolder\\" + entry.appId;
        if ((INT_PTR)ShellExecuteW(nullptr, L"open", fallback.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32) return true;
    }
    return false;
}

// Moves a window to `visibleTarget` using windowlayout's invisible-border compensation, then
// restores its maximized or minimized state.
inline void placeWindow(HWND hwnd, Rect visibleTarget, WindowState state) {
    if (!hwnd || !IsWindow(hwnd)) return;
    if (IsIconic(hwnd) || IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    RECT windowRect{}, extended{};
    if (!GetWindowRect(hwnd, &windowRect)) return;
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &extended, sizeof extended)) ||
        extended.right <= extended.left || extended.bottom <= extended.top)
        extended = windowRect;
    Rect target = windowlayout::windowRectFor(visibleTarget, windowlayout::fromRECT(windowRect),
                                              windowlayout::fromRECT(extended));
    SetWindowPos(hwnd, nullptr, target.left, target.top, windowlayout::width(target), windowlayout::height(target),
                 SWP_NOZORDER | SWP_NOACTIVATE);
    if (state == WindowState::Maximized) ShowWindow(hwnd, SW_MAXIMIZE);
    else if (state == WindowState::Minimized) ShowWindow(hwnd, SW_MINIMIZE);
}

}  // namespace layouts
