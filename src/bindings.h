// [Hotkeys] parsing and target resolution for per-command hotkeys. AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <cwctype>
#include <string>
#include <vector>
#include "hotkey.h"

namespace bindings {

struct Binding {
    std::wstring hotkeyText;  // trimmed, as written in settings.ini
    std::wstring target;      // trimmed app name, app ID or command ID
    hotkey::Hotkey key;
};

struct Parsed {
    std::vector<Binding> bindings;
    std::vector<std::wstring> invalid;  // trimmed offending lines
};

inline std::wstring trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

// `section` is GetPrivateProfileSectionW's output: NUL-separated "key=value" entries.
inline Parsed parseSection(const std::wstring& section) {
    Parsed out;
    size_t start = 0;
    while (start < section.size()) {
        size_t end = section.find(L'\0', start);
        if (end == std::wstring::npos) end = section.size();
        std::wstring line = trim(section.substr(start, end - start));
        start = end + 1;
        if (line.empty() || line[0] == L';') continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) {
            out.invalid.push_back(line);
            continue;
        }
        std::wstring hotkeyText = trim(line.substr(0, eq)), target = trim(line.substr(eq + 1));
        auto key = hotkey::parse(hotkeyText);
        if (!key || hotkeyText.empty() || target.empty()) {
            out.invalid.push_back(line);
            continue;
        }
        out.bindings.push_back({hotkeyText, target, *key});
    }
    return out;
}

struct Resolved {
    enum class Kind { None, App, Command };
    Kind kind = Kind::None;
    int app = -1;
    std::wstring command;
};

// App ID, then command ID, then app name case-blind.
template <class Apps>
inline Resolved resolve(const std::wstring& target, const Apps& apps, const std::vector<std::wstring>& commands) {
    for (int i = 0; i < (int)apps.size(); ++i)
        if (apps[i].id == target) return {Resolved::Kind::App, i, {}};
    for (const auto& id : commands)
        if (id == target) return {Resolved::Kind::Command, -1, id};
    for (int i = 0; i < (int)apps.size(); ++i)
        if (_wcsicmp(apps[i].name.c_str(), target.c_str()) == 0) return {Resolved::Kind::App, i, {}};
    return {};
}

}  // namespace bindings
