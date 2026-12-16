#pragma once

#include <gio/gio.h>
#include <memory>
#include "../match.h"

namespace apps {

inline std::wstring wide(const char* utf8) {
    std::wstring result;
    for (auto p = utf8; *p; p = g_utf8_next_char(p))
        result += static_cast<wchar_t>(g_utf8_get_char(p));
    return result;
}

struct App {
    std::unique_ptr<GAppInfo, decltype(&g_object_unref)> info;
    match::SearchText name;

    const char* label() const { return g_app_info_get_display_name(info.get()); }
};

using Catalog = std::vector<App>;

inline Catalog discover() {
    Catalog apps;
    GList* all = g_app_info_get_all();
    for (auto* node = all; node; node = node->next) {
        App app{{G_APP_INFO(node->data), g_object_unref}, {}};
        if (!g_app_info_should_show(app.info.get()) || !*app.label()) continue;
        app.name = match::text(wide(app.label()));
        apps.push_back(std::move(app));
    }
    g_list_free(all);  // Each App took ownership of its GAppInfo reference.
    std::sort(apps.begin(), apps.end(), [](const App& a, const App& b) {
        return g_utf8_collate(a.label(), b.label()) < 0;
    });
    return apps;
}

inline std::vector<const App*> search(const Catalog& catalog, const char* input) {
    auto query = match::text(wide(input));
    std::vector<std::pair<long long, const App*>> hits;
    for (const auto& app : catalog) {
        if (query.units.empty()) {
            hits.emplace_back(0, &app);
        } else if (auto m = match::match(query, app.name); m && match::accepts(*m, query.units.size())) {
            hits.emplace_back(m->value(), &app);
        }
    }
    std::stable_sort(hits.begin(), hits.end(), [](auto a, auto b) { return a.first > b.first; });
    std::vector<const App*> results;
    for (auto& hit : hits) results.push_back(hit.second);
    return results;
}

}  // namespace apps
