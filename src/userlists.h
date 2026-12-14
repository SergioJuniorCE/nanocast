// [Aliases] and [Favorites] from settings.ini: section parsing and app name/ID resolution.
// Pure: no UI or settings I/O. AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace userlists {

using Pair = std::pair<std::wstring, std::wstring>;

inline std::wstring trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

// "key=value" entries, separated by NUL (GetPrivateProfileSection) or newlines. Blank and comment lines are skipped.
inline std::vector<Pair> parse(const std::wstring& text) {
    std::vector<Pair> entries;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = start;
        while (end < text.size() && text[end] != L'\0' && text[end] != L'\n') ++end;
        std::wstring line = trim(text.substr(start, end - start));
        start = end + 1;
        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (!key.empty() && !value.empty()) entries.push_back({key, value});
    }
    return entries;
}

struct Alias {
    std::wstring name, target;  // target: app name or app ID
};

// `alias=app name or app ID`. The first alias listed for an entry is the one used.
inline std::vector<Alias> parseAliases(const std::wstring& text) {
    std::vector<Alias> aliases;
    for (auto& [name, target] : parse(text)) aliases.push_back({name, target});
    return aliases;
}

// `1=name or ID`, `2=...` in numeric key order; keys that are not positive numbers are ignored.
inline std::vector<std::wstring> parseFavorites(const std::wstring& text) {
    std::vector<std::pair<int, std::wstring>> numbered;
    for (auto& [key, value] : parse(text)) {
        if (key.empty() || key.size() > 9 || !std::all_of(key.begin(), key.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
            continue;
        int n = _wtoi(key.c_str());
        if (n > 0) numbered.push_back({n, value});
    }
    std::stable_sort(numbered.begin(), numbered.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<std::wstring> favorites;
    for (auto& entry : numbered) favorites.push_back(std::move(entry.second));
    return favorites;
}

// Case-insensitive match on app ID or display name.
template <class T>
inline bool matches(const T& item, const std::wstring& target) {
    return _wcsicmp(item.id.c_str(), target.c_str()) == 0 || _wcsicmp(item.name.c_str(), target.c_str()) == 0;
}

// Resolves by exact ID first, then display name, case-insensitive; -1 when nothing matches.
template <class T>
inline int resolve(const std::vector<T>& items, const std::wstring& target) {
    for (int i = 0; i < (int)items.size(); ++i)
        if (_wcsicmp(items[i].id.c_str(), target.c_str()) == 0) return i;
    for (int i = 0; i < (int)items.size(); ++i)
        if (_wcsicmp(items[i].name.c_str(), target.c_str()) == 0) return i;
    return -1;
}

}  // namespace userlists
