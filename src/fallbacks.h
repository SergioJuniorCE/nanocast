// Root-search fallback commands: [Fallbacks] items parsing and fixed-order resolution.
// Pure: no UI or settings I/O. AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <algorithm>
#include <string>
#include <vector>

namespace fallbacks {

inline constexpr wchar_t kQuickAIId[] = L"tinycast:quick-ai";
inline constexpr wchar_t kSnippetsId[] = L"tinycast:snippets";
inline constexpr wchar_t kFilesId[] = L"tinycast:files";

enum class Kind { QuickAI, Snippets, Files, Quicklink };

struct Entry {
    Kind kind;
    int quicklink = -1;  // index into the caller's quicklink list
    std::wstring id;
};

struct Quicklink {
    std::wstring id;  // "quicklink:<name>"
    bool takesArgument = false;
};

inline std::wstring trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

inline bool same(const std::wstring& a, const wchar_t* b) { return _wcsicmp(a.c_str(), b) == 0; }
inline bool same(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

// Comma-separated custom command IDs; blank entries are skipped and the first mention wins.
inline std::vector<std::wstring> parseItems(const std::wstring& text) {
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start <= text.size()) {
        size_t comma = text.find(L',', start);
        std::wstring item = trim(text.substr(start, comma == std::wstring::npos ? std::wstring::npos : comma - start));
        start = comma == std::wstring::npos ? text.size() + 1 : comma + 1;
        if (item.empty()) continue;
        if (std::any_of(out.begin(), out.end(), [&](const std::wstring& id) { return same(id, item); })) continue;
        out.push_back(std::move(item));
    }
    return out;
}

// The section header above fallback rows.
inline std::wstring sectionTitle(const std::wstring& query) { return L"Use \"" + query + L"\" with..."; }

// Resolves [Fallbacks] items, or the defaults when empty: Ask Quick AI when AI is on,
// Search Snippets, Search Files, then quicklinks that take an argument, in settings order.
inline std::vector<Entry> resolve(const std::wstring& items, bool aiEnabled, const std::vector<Quicklink>& quicklinks) {
    std::vector<std::wstring> ids = parseItems(items);
    if (ids.empty()) {
        if (aiEnabled) ids.push_back(kQuickAIId);
        ids.push_back(kSnippetsId);
        ids.push_back(kFilesId);
        for (const Quicklink& q : quicklinks)
            if (q.takesArgument) ids.push_back(q.id);
    }
    std::vector<Entry> out;
    auto seen = [&](Kind kind, int quicklink) {
        return std::any_of(out.begin(), out.end(), [&](const Entry& e) {
            return e.kind == kind && (kind != Kind::Quicklink || e.quicklink == quicklink);
        });
    };
    for (const std::wstring& id : ids) {
        if (same(id, kQuickAIId)) {
            if (aiEnabled && !seen(Kind::QuickAI, -1)) out.push_back({Kind::QuickAI, -1, id});
        } else if (same(id, kSnippetsId)) {
            if (!seen(Kind::Snippets, -1)) out.push_back({Kind::Snippets, -1, id});
        } else if (same(id, kFilesId)) {
            if (!seen(Kind::Files, -1)) out.push_back({Kind::Files, -1, id});
        } else {
            for (int i = 0; i < (int)quicklinks.size(); ++i) {
                if (quicklinks[(size_t)i].takesArgument && same(id, quicklinks[(size_t)i].id)) {
                    if (!seen(Kind::Quicklink, i)) out.push_back({Kind::Quicklink, i, quicklinks[(size_t)i].id});
                    break;
                }
            }
        }
    }
    return out;
}

// Appends fallback rows after real results; callers group by section after this.
template <class Row, class MakeRow>
inline void appendRows(std::vector<Row>& rows, const std::vector<Entry>& entries, MakeRow makeRow) {
    rows.reserve(rows.size() + entries.size());
    for (const Entry& entry : entries) rows.push_back(makeRow(entry));
}

}  // namespace fallbacks
