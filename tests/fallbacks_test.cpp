#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/fallbacks.h"
#include "../tinygui/listview.h"

using namespace fallbacks;

static std::vector<std::wstring> ids(const std::vector<Entry>& entries) {
    std::vector<std::wstring> out;
    for (const Entry& entry : entries) out.push_back(entry.id);
    return out;
}

int main() {
    // [Fallbacks] items: comma list, trimmed, blanks dropped, duplicates ignored.
    assert(parseItems(L"").empty());
    assert(parseItems(L"  , , ").empty());
    auto parsed = parseItems(L" nanocast:files , , NANOCAST:SNIPPETS, nanocast:files ");
    assert((parsed == std::vector<std::wstring>{L"nanocast:files", L"NANOCAST:SNIPPETS"}));

    std::vector<Quicklink> links{{L"quicklink:Search Google", true},
                                 {L"quicklink:Notes", false},
                                 {L"quicklink:Maps", true}};

    // Defaults: Ask Quick AI (only with AI on), Snippets, Files, then argument quicklinks in order.
    auto defaults = resolve(L"", true, links);
    assert((ids(defaults) == std::vector<std::wstring>{L"nanocast:quick-ai", L"nanocast:snippets",
                                                       L"nanocast:files", L"quicklink:Search Google",
                                                       L"quicklink:Maps"}));
    assert(defaults[0].kind == Kind::QuickAI);
    assert(defaults[1].kind == Kind::Snippets && defaults[2].kind == Kind::Files);
    assert(defaults[3].kind == Kind::Quicklink && defaults[3].quicklink == 0);
    assert(defaults[4].kind == Kind::Quicklink && defaults[4].quicklink == 2);
    assert((ids(resolve(L"   ", false, links)) ==
            std::vector<std::wstring>{L"nanocast:snippets", L"nanocast:files", L"quicklink:Search Google",
                                      L"quicklink:Maps"}));

    // Explicit list keeps its order; unknown, disabled and non-argument quicklinks are skipped.
    auto custom = resolve(L"nanocast:files, quicklink:Search Google, nanocast:quick-ai, nanocast:nope, quicklink:Notes",
                          true, links);
    assert((ids(custom) == std::vector<std::wstring>{L"nanocast:files", L"quicklink:Search Google",
                                                     L"nanocast:quick-ai"}));
    assert((ids(resolve(L"nanocast:quick-ai, nanocast:files", false, links)) ==
            std::vector<std::wstring>{L"nanocast:files"}));
    assert((ids(resolve(L"quicklink:Search Google, nanocast:files", true, links)) ==
            std::vector<std::wstring>{L"quicklink:Search Google", L"nanocast:files"}));

    assert(sectionTitle(L"cats") == L"Use \"cats\" with...");

    // Fallback rows follow real results in fixed order and groupBySection keeps them last.
    struct Row {
        std::wstring label, id;
    };
    std::vector<Row> rows{{L"Applications", L"app:chrome"},
                          {L"Commands", L"nanocast:files"},
                          {L"Applications", L"app:code"}};
    const std::wstring section = sectionTitle(L"cats");
    appendRows(rows, defaults, [&](const Entry& entry) { return Row{section, entry.id}; });
    assert(rows.size() == 3 + defaults.size());
    assert(rows.back().id == L"quicklink:Maps");
    listview::groupBySection(rows, [](const Row& a, const Row& b) { return a.label == b.label; });
    assert((rows[0].id == L"app:chrome" && rows[1].id == L"app:code" && rows[2].id == L"nanocast:files"));
    assert(rows[3].label == section && rows[3].id == L"nanocast:quick-ai");
    assert(rows.back().label == section && rows.back().id == L"quicklink:Maps");
    for (size_t i = 3; i < rows.size(); ++i) assert(rows[i].label == section);

    std::vector<Row> empty;
    appendRows(empty, defaults, [&](const Entry& entry) { return Row{section, entry.id}; });
    assert((ids(defaults).size() == empty.size()));
    listview::groupBySection(empty, [](const Row& a, const Row& b) { return a.label == b.label; });
    assert(empty.front().id == L"nanocast:quick-ai" && empty.back().id == L"quicklink:Maps");

    std::puts("fallbacks_test: all passed");
}
