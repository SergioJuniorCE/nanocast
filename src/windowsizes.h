// Custom window sizes and positions from settings.ini [WindowSizes]: pure parsing and placement math.
// Moving the foreground window lives in windowlayout.h and main.cpp. AGPL-3.0, as Tinycast.
#pragma once
#include <cmath>
#include <string>
#include <vector>
#include "windowlayout.h"

namespace windowsizes {

struct Value {
    double amount = 0;
    bool percent = false;
};

struct Preset {
    std::wstring name, id;  // id: "windowsize:<name>"
    bool hasPosition = false;
    Value x, y, width, height;
};

inline std::wstring trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

inline std::wstring idOf(const std::wstring& name) { return L"windowsize:" + name; }

// Plain non-negative decimal (no sign, exponent or locale punctuation).
inline bool parseNumber(const std::wstring& s, double& out) {
    if (s.empty()) return false;
    size_t i = 0;
    bool digit = false;
    double value = 0;
    while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') {
        value = value * 10 + (s[i] - L'0');
        digit = true;
        if (value > 100000) return false;
        ++i;
    }
    if (i < s.size() && s[i] == L'.') {
        ++i;
        double place = 0.1;
        while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') {
            value += (s[i] - L'0') * place;
            place *= 0.1;
            digit = true;
            ++i;
        }
    }
    if (!digit || i != s.size()) return false;
    out = value;
    return true;
}

// "800" is pixels; "50%" (or "33.3%") is a percentage of the work area's matching dimension.
inline bool parseValue(const std::wstring& raw, Value& out) {
    std::wstring s = trim(raw);
    if (s.empty()) return false;
    bool percent = false;
    if (s.back() == L'%') {
        percent = true;
        s.pop_back();
    }
    double amount = 0;
    if (!parseNumber(s, amount)) return false;
    if (percent && amount > 100) return false;
    if (!percent && amount > 100000) return false;
    out = {amount, percent};
    return true;
}

// NUL-separated (GetPrivateProfileSection) or newline text of "Name=left,top,width,height" or
// "Name=width,height" (centered). Each value is pixels or a percentage. Duplicate names are dropped,
// case-insensitively, keeping the first; malformed lines are skipped.
inline std::vector<Preset> parseSection(const std::wstring& section) {
    std::vector<Preset> out;
    size_t start = 0;
    while (start <= section.size()) {
        size_t end = start;
        while (end < section.size() && section[end] != L'\0' && section[end] != L'\n') ++end;
        std::wstring line = trim(section.substr(start, end - start));
        start = end + 1;
        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring name = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (name.empty() || value.empty()) continue;
        bool duplicate = false;
        for (auto& p : out)
            if (_wcsicmp(p.name.c_str(), name.c_str()) == 0) duplicate = true;
        if (duplicate) continue;
        std::vector<std::wstring> parts;
        size_t pos = 0;
        while (pos <= value.size()) {
            size_t comma = value.find(L',', pos);
            if (comma == std::wstring::npos) comma = value.size();
            parts.push_back(value.substr(pos, comma - pos));
            pos = comma + 1;
        }
        if (parts.size() != 2 && parts.size() != 4) continue;
        Preset p;
        p.name = name;
        p.id = idOf(name);
        bool ok = false;
        if (parts.size() == 4) {
            p.hasPosition = true;
            ok = parseValue(parts[0], p.x) && parseValue(parts[1], p.y) &&
                 parseValue(parts[2], p.width) && parseValue(parts[3], p.height);
        } else {
            ok = parseValue(parts[0], p.width) && parseValue(parts[1], p.height);
        }
        if (!ok || p.width.amount <= 0 || p.height.amount <= 0) continue;
        out.push_back(std::move(p));
    }
    return out;
}

// Maps a preset onto a work area and keeps it inside it.
inline windowlayout::Rect resolve(const Preset& p, windowlayout::Rect work) {
    int workW = windowlayout::width(work), workH = windowlayout::height(work);
    if (workW <= 0 || workH <= 0) return work;
    auto extent = [](const Value& v, int base) { return v.percent ? base * v.amount / 100.0 : v.amount; };
    int w = (int)std::llround(extent(p.width, workW));
    int h = (int)std::llround(extent(p.height, workH));
    w = (std::min)((std::max)(w, 1), workW);
    h = (std::min)((std::max)(h, 1), workH);
    int x = p.hasPosition ? work.left + (int)std::llround(extent(p.x, workW))
                          : work.left + (workW - w) / 2;
    int y = p.hasPosition ? work.top + (int)std::llround(extent(p.y, workH))
                          : work.top + (workH - h) / 2;
    x = (std::min)((std::max)(x, work.left), work.right - w);
    y = (std::min)((std::max)(y, work.top), work.bottom - h);
    return {x, y, x + w, y + h};
}

}  // namespace windowsizes
