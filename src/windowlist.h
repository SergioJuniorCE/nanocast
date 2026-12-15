// Which open windows the switcher offers, and how they are searched.
// AGPL-3.0, as Tinycast. Windows are snapshot by main.cpp; the rules stay pure here.
#pragma once
#include <algorithm>
#include <climits>
#include <string>
#include <utility>
#include <vector>
#include "match.h"

namespace windowlist {

// The facts Alt+Tab and the taskbar use to decide whether a top-level window belongs in the list.
struct Facts {
    bool visible = false;
    bool cloaked = false;     // on another virtual desktop, or a suspended UWP frame
    bool toolWindow = false;  // WS_EX_TOOLWINDOW
    bool appWindow = false;   // WS_EX_APPWINDOW overrides toolWindow
    bool owned = false;       // an owned dialog or popup, or not the root owner's last active popup
    bool hasTitle = false;
    bool self = false;        // NanoCast's own window
};

inline bool eligible(const Facts& f) {
    return f.visible && !f.cloaked && (!f.toolWindow || f.appWindow) && !f.owned && f.hasTitle && !f.self;
}

struct Item {
    std::wstring title, app;
    match::SearchText titleText, appText;
};

inline Item makeItem(std::wstring title, std::wstring app) {
    Item item;
    item.title = std::move(title);
    item.app = std::move(app);
    item.titleText = match::text(item.title);
    item.appText = match::text(item.app);
    return item;
}

// Upstream's resultLimit, and ties keep the incoming (Z-order) position.
constexpr size_t kMaxResults = 200;

// Items must expose titleText and appText; an empty query keeps the snapshot's recency order.
template <class T>
inline std::vector<int> search(const std::vector<T>& items, const match::SearchText& query) {
    std::vector<int> found;
    if (query.units.empty()) {
        for (int i = 0; i < (int)items.size() && found.size() < kMaxResults; ++i) found.push_back(i);
        return found;
    }
    int length = (int)query.units.size();
    std::vector<std::pair<long long, int>> scored;
    for (int i = 0; i < (int)items.size(); ++i) {
        auto title = match::match(query, items[i].titleText);
        auto app = match::match(query, items[i].appText);
        long long score = LLONG_MIN;
        bool hit = false;
        if (title && match::accepts(*title, length)) {
            hit = true;
            score = (std::max)(score, title->value());
        }
        if (app && match::accepts(*app, length)) {
            hit = true;
            score = (std::max)(score, app->value());
        }
        if (hit) scored.push_back({score, i});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (int i = 0; i < (int)scored.size() && found.size() < kMaxResults; ++i) found.push_back(scored[i].second);
    return found;
}

}  // namespace windowlist
