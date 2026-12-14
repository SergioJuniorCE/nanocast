// Menu search: paths, labels, snapshot policy and ranking of an app's menu items.
// AGPL-3.0, as Tinycast. Ported from Features/MenuSearch/Model.
#pragma once
#include <windows.h>
#include <algorithm>
#include <climits>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>
#include "match.h"
#pragma comment(lib, "user32")

namespace menusearch {

inline std::wstring trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

struct Label {
    std::wstring title, shortcut;
};

// Win32 menu text is "&Save\tCtrl+S": & marks the access key, && is a literal &, and the shortcut follows a tab.
inline Label parseLabel(const std::wstring& raw) {
    size_t tab = raw.find(L'\t');
    std::wstring head = tab == std::wstring::npos ? raw : raw.substr(0, tab);
    std::wstring tail = tab == std::wstring::npos ? L"" : raw.substr(tab + 1);
    std::wstring title;
    title.reserve(head.size());
    for (size_t i = 0; i < head.size(); ++i) {
        wchar_t c = head[i];
        if (c == L'&') {
            if (i + 1 < head.size() && head[i + 1] == L'&') {
                title += L'&';
                ++i;
            }
        } else {
            title += c;
        }
    }
    return {trim(title), trim(tail)};
}

struct Item {
    std::wstring title, shortcut, path;
    std::vector<std::wstring> parents;
    UINT commandId = 0;
    bool systemMenu = false;
    bool uia = false;
    match::SearchText titleText, pathText;

    std::wstring joined(wchar_t separator) const {
        std::wstring out;
        for (const auto& p : parents) {
            out += p;
            out += separator;
        }
        out += title;
        return out;
    }

    std::wstring id() const { return joined(L'\x1f'); }
    std::wstring menu() const { return parents.empty() ? L"" : parents.front(); }
    std::wstring menuPath() const {
        std::wstring out;
        for (const auto& p : parents) {
            if (!out.empty()) out += L" > ";
            out += p;
        }
        return out;
    }
    std::wstring submenuPath() const {
        std::wstring out;
        for (size_t i = 1; i < parents.size(); ++i) {
            if (!out.empty()) out += L" > ";
            out += parents[i];
        }
        return out;
    }

    void build() {
        path.clear();
        for (const auto& p : parents) {
            path += p;
            path += L" > ";
        }
        path += title;
        titleText = match::text(title);
        pathText = match::text(path);
    }
};

inline Item makeItem(std::wstring title, std::vector<std::wstring> parents = {}, std::wstring shortcut = {}) {
    Item item;
    item.title = std::move(title);
    item.parents = std::move(parents);
    item.shortcut = std::move(shortcut);
    item.build();
    return item;
}

// Upstream MenuSearchItem.isEligible.
inline bool isEligible(const std::wstring& title, bool isEnabled, bool isHidden, bool isSeparator, bool canPress) {
    return isEnabled && !isHidden && !isSeparator && canPress && !trim(title).empty();
}

struct Node {
    std::wstring title, shortcut;
    bool enabled = true, hidden = false, separator = false, canPress = true, hasSubmenu = false;
    UINT commandId = 0;
    bool systemMenu = false, uia = false;
    std::vector<Node> children;
};

// Upstream MenuSnapshotPolicy. The task's budget caps the snapshot at ~2000 items instead of upstream's 4000.
constexpr int kMaxDepth = 20;
constexpr size_t kItemLimit = 2000;  // shortcut: upstream keeps 4000 leaves; raise if huge menus must be whole
constexpr size_t kPerSubmenuLimit = 200;
constexpr size_t kResultLimit = 200;  // upstream MenuSearchQuery.resultLimit

namespace detail {

template <class Cancelled>
inline void collectNodes(const std::vector<Node>& nodes, std::vector<std::wstring>& trail, int depth,
                         Cancelled& cancelled, std::vector<Item>& items, std::unordered_set<std::wstring>& seen) {
    if (depth >= kMaxDepth) return;
    size_t directLeaves = 0;
    for (const Node& node : nodes) {
        if (cancelled() || items.size() >= kItemLimit) return;
        if (node.children.empty()) {
            if (depth > 0 && directLeaves >= kPerSubmenuLimit) continue;
            if (!node.hasSubmenu &&
                isEligible(node.title, node.enabled, node.hidden, node.separator, node.canPress)) {
                Item item = makeItem(node.title, trail, node.shortcut);
                item.commandId = node.commandId;
                item.systemMenu = node.systemMenu;
                item.uia = node.uia;
                if (seen.insert(item.id()).second) {
                    items.push_back(std::move(item));
                    ++directLeaves;
                }
            }
            continue;
        }
        bool named = !trim(node.title).empty();
        if (named) trail.push_back(node.title);
        collectNodes(node.children, trail, depth + 1, cancelled, items, seen);
        if (named) trail.pop_back();
    }
}

}  // namespace detail

template <class Cancelled>
inline std::vector<Item> collect(const std::vector<Node>& roots, Cancelled cancelled) {
    std::vector<Item> items;
    std::vector<std::wstring> trail;
    std::unordered_set<std::wstring> seen;
    detail::collectNodes(roots, trail, 0, cancelled, items, seen);
    return items;
}

inline std::vector<Item> collect(const std::vector<Node>& roots) {
    auto never = [] { return false; };
    return collect(roots, never);
}

namespace detail {

inline std::wstring menuText(HMENU menu, UINT index) {
    UINT length = GetMenuStringW(menu, index, nullptr, 0, MF_BYPOSITION);
    if (!length) return L"";
    std::wstring text((size_t)length + 1, L'\0');
    UINT copied = GetMenuStringW(menu, index, text.data(), (int)text.size(), MF_BYPOSITION);
    text.resize(wcsnlen(text.c_str(), (std::min)(text.size(), (size_t)copied)));
    return text;
}

inline void walkMenu(HMENU menu, int depth, bool system, std::vector<Node>& out) {
    if (!menu || depth >= kMaxDepth) return;
    int count = GetMenuItemCount(menu);
    for (int i = 0; i < count; ++i) {
        MENUITEMINFOW info{sizeof info};
        info.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU;
        if (!GetMenuItemInfoW(menu, (UINT)i, TRUE, &info)) continue;
        if (info.fType & MFT_SEPARATOR) continue;
        Label label = parseLabel(menuText(menu, (UINT)i));
        Node node;
        node.title = std::move(label.title);
        node.shortcut = std::move(label.shortcut);
        node.enabled = (info.fState & MFS_DISABLED) == 0;
        node.canPress = node.enabled;
        node.commandId = info.wID;
        node.systemMenu = system;
        node.hasSubmenu = info.hSubMenu != nullptr;
        if (info.hSubMenu) walkMenu(info.hSubMenu, depth + 1, system, node.children);
        out.push_back(std::move(node));
    }
}

}  // namespace detail

// Classic Win32 menus of a window: GetMenu, plus its system menu as "System" when there is a real menu bar.
// Submenus filled lazily in WM_INITMENUPOPUP look empty here; UIA handles apps whose menu bar is not an HMENU.
// shortcut: lazy-popup menus are only listed when the app fills them without opening the menu; raise with a
// WM_INITMENUPOPUP probe if classic apps need their dynamic entries.
inline std::vector<Item> walkWin32(HWND hwnd, bool* hasMenuBar = nullptr) {
    if (hasMenuBar) *hasMenuBar = false;
    if (!hwnd || !IsWindow(hwnd)) return {};
    HMENU menu = GetMenu(hwnd);
    if (!menu || GetMenuItemCount(menu) <= 0) return {};
    std::vector<Node> roots;
    detail::walkMenu(menu, 0, false, roots);
    if (HMENU system = GetSystemMenu(hwnd, FALSE)) {
        std::vector<Node> children;
        detail::walkMenu(system, 0, true, children);
        if (!children.empty()) {
            Node root;
            root.title = L"System";
            root.hasSubmenu = true;
            root.children = std::move(children);
            roots.push_back(std::move(root));
        }
    }
    if (hasMenuBar) *hasMenuBar = true;
    return collect(roots);
}

inline bool invokeWin32(HWND hwnd, const Item& item) {
    if (!hwnd || !IsWindow(hwnd) || item.uia) return false;
    if (item.systemMenu) return PostMessageW(hwnd, WM_SYSCOMMAND, (WPARAM)item.commandId, 0) != 0;
    return PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(item.commandId, 0), 0) != 0;
}

inline std::vector<std::wstring> queryTerms(const std::wstring& units) {
    std::vector<std::wstring> terms;
    std::wstring current;
    for (wchar_t c : units) {
        if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n') {
            if (!current.empty()) {
                terms.push_back(std::move(current));
                current.clear();
            }
        } else {
            current += c;
        }
    }
    if (!current.empty()) terms.push_back(std::move(current));
    return terms;
}

// Port of MenuSearchQuery.rank over match.h: whole-query hits on title or path lead; otherwise every
// whitespace term must match the title. Ties order by path then title, case-insensitively.
inline std::vector<int> rank(const std::vector<Item>& items, const match::SearchText& query) {
    if (query.units.empty()) return {};
    struct Hit {
        bool hasQuality = false;
        long long quality = LLONG_MIN;
        int termScore = 0;
        int index = 0;
    };
    int length = (int)query.units.size();
    auto terms = queryTerms(query.units);
    std::vector<Hit> hits;
    for (int i = 0; i < (int)items.size(); ++i) {
        const Item& item = items[i];
        Hit hit;
        hit.index = i;
        auto title = match::match(query, item.titleText);
        auto path = match::match(query, item.pathText);
        if (title && match::accepts(*title, length)) {
            hit.hasQuality = true;
            hit.quality = (std::max)(hit.quality, title->value());
        }
        if (path && match::accepts(*path, length)) {
            hit.hasQuality = true;
            hit.quality = (std::max)(hit.quality, path->value());
        }
        if (!hit.hasQuality) {
            if (terms.size() < 2) continue;
            bool all = true;
            long long sum = 0;
            for (const auto& term : terms) {
                match::SearchText termQuery{term, {}};
                auto o = match::match(termQuery, item.titleText);
                if (!o || !match::accepts(*o, (int)term.size())) {
                    all = false;
                    break;
                }
                sum += (std::min)(o->value(), (long long)INT_MAX);
            }
            if (!all) continue;
            hit.termScore = (int)(std::min)(sum, (long long)INT_MAX);
        }
        hits.push_back(hit);
    }
    std::stable_sort(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b) {
        if (a.hasQuality != b.hasQuality) return a.hasQuality;
        if (a.hasQuality) {
            if (a.quality != b.quality) return a.quality > b.quality;
        } else if (a.termScore != b.termScore) {
            return a.termScore > b.termScore;
        }
        const Item& ia = items[a.index];
        const Item& ib = items[b.index];
        int c = _wcsicmp(ia.path.c_str(), ib.path.c_str());
        if (c != 0) return c < 0;
        c = _wcsicmp(ia.title.c_str(), ib.title.c_str());
        if (c != 0) return c < 0;
        return a.index < b.index;
    });
    std::vector<int> found;
    for (size_t i = 0; i < hits.size() && found.size() < kResultLimit; ++i) found.push_back(hits[i].index);
    return found;
}

}  // namespace menusearch
