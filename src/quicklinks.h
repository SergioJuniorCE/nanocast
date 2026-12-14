// Quicklinks: user-defined URL/path templates from settings.ini [Quicklinks], with placeholder expansion.
// Pure: no UI or settings I/O. AGPL-3.0, as Tinycast.
// shortcut: no {selection}, {uuid}, {clipboard offset=N}, {date offset=...} or {argument options=...};
// add them when launcher quicklinks need more than {query}, {clipboard} and date tokens.
#pragma once
#include <windows.h>
#include <cwctype>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "userlists.h"

namespace quicklinks {

using Entry = userlists::Pair;  // name, target

// [Quicklinks] lines: "Name=url-or-path". Blank and comment lines are skipped, as in [Aliases].
inline std::vector<Entry> parse(const std::wstring& section) { return userlists::parse(section); }

inline std::wstring lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

inline std::wstring upper(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towupper(c);
    return s;
}

// Values in http(s) targets are percent-encoded; local paths and other schemes are passed raw.
inline bool isWebTarget(const std::wstring& target) {
    std::wstring t = userlists::trim(target);
    return (t.size() >= 7 && _wcsnicmp(t.c_str(), L"http://", 7) == 0) ||
           (t.size() >= 8 && _wcsnicmp(t.c_str(), L"https://", 8) == 0);
}

// UTF-8 percent-encoding with space as %20; RFC 3986 unreserved characters stay literal.
inline std::wstring percentEncode(const std::wstring& s) {
    if (s.empty()) return L"";
    int bytes = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return L"";
    std::string utf8((size_t)bytes, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), utf8.data(), bytes, nullptr, nullptr);
    static const wchar_t* hex = L"0123456789ABCDEF";
    std::wstring out;
    out.reserve(s.size() * 2);
    for (unsigned char c : utf8) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_' || c == '.' || c == '~')
            out += (wchar_t)c;
        else {
            out += L'%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

// Splits a launcher query of the form "name argument" against one quicklink name.
// nullopt when the query is neither the name nor the name followed by whitespace.
inline std::optional<std::wstring> argumentFor(const std::wstring& query, const std::wstring& name) {
    std::wstring q = userlists::trim(query), n = userlists::trim(name);
    if (n.empty() || q.size() < n.size()) return std::nullopt;
    if (_wcsnicmp(q.c_str(), n.c_str(), n.size()) != 0) return std::nullopt;
    if (q.size() == n.size()) return std::wstring();
    if (!iswspace(q[n.size()])) return std::nullopt;
    return userlists::trim(q.substr(n.size()));
}

struct Token {
    std::wstring command;
    std::vector<std::pair<std::wstring, std::wstring>> params;
    std::vector<std::wstring> modifiers;
    bool valid = false;
};

inline std::vector<std::wstring> splitPipes(const std::wstring& body) {
    std::vector<std::wstring> parts(1);
    bool quoted = false;
    for (wchar_t c : body) {
        if (c == L'"') quoted = !quoted;
        if (c == L'|' && !quoted) parts.emplace_back();
        else parts.back() += c;
    }
    return parts;
}

inline bool paramAllowed(const std::wstring& command, const std::wstring& key) {
    if (command == L"argument" || command == L"query")
        return key == L"name" || key == L"default" || key == L"options";
    if (command == L"clipboard") return key == L"offset";
    if (command == L"date" || command == L"time" || command == L"datetime" || command == L"day")
        return key == L"offset" || key == L"format" || key == L"locale";
    return false;
}

inline Token parseToken(const std::wstring& body) {
    Token token;
    auto parts = splitPipes(body);
    std::wstring head = userlists::trim(parts[0]);
    if (head.empty()) return token;
    size_t i = 0;
    while (i < head.size() && !iswspace(head[i])) ++i;
    token.command = lower(head.substr(0, i));
    if (token.command != L"argument" && token.command != L"query" && token.command != L"clipboard" &&
        token.command != L"date" && token.command != L"time" && token.command != L"datetime" && token.command != L"day")
        return token;
    while (i < head.size()) {
        while (i < head.size() && iswspace(head[i])) ++i;
        if (i >= head.size()) break;
        size_t keyStart = i;
        while (i < head.size() && head[i] != L'=' && !iswspace(head[i])) ++i;
        std::wstring key = lower(head.substr(keyStart, i - keyStart));
        if (i >= head.size() || head[i] != L'=') return token;
        ++i;
        std::wstring value;
        if (i < head.size() && head[i] == L'"') {
            size_t close = head.find(L'"', i + 1);
            if (close == std::wstring::npos) return token;
            value = head.substr(i + 1, close - i - 1);
            i = close + 1;
            if (i < head.size() && !iswspace(head[i])) return token;
        } else {
            size_t valueStart = i;
            while (i < head.size() && !iswspace(head[i])) ++i;
            value = head.substr(valueStart, i - valueStart);
        }
        if (!paramAllowed(token.command, key)) return token;
        token.params.push_back({key, value});
    }
    for (size_t p = 1; p < parts.size(); ++p) {
        std::wstring m = lower(userlists::trim(parts[p]));
        if (m != L"raw" && m != L"percent-encode" && m != L"uppercase" && m != L"lowercase" && m != L"trim")
            return token;
        token.modifiers.push_back(m);
    }
    token.valid = true;
    return token;
}

inline std::wstring param(const Token& token, const std::wstring& key) {
    for (auto& [k, v] : token.params)
        if (k == key) return v;
    return L"";
}

inline bool hasParam(const Token& token, const std::wstring& key) {
    for (auto& [k, v] : token.params)
        if (k == key) return true;
    return false;
}

inline std::wstring zeroPad(int v, int width) {
    std::wstring s = std::to_wstring(v);
    if ((int)s.size() < width) s.insert(0, (size_t)(width - (int)s.size()), L'0');
    return s;
}

inline std::wstring localeName(int constant) {
    wchar_t buf[64]{};
    GetLocaleInfoW(LOCALE_USER_DEFAULT, (LCTYPE)constant, buf, 64);
    return buf;
}

inline std::wstring monthName(int month, bool abbreviated) {
    if (month < 1 || month > 12) return L"";
    return localeName((abbreviated ? LOCALE_SABBREVMONTHNAME1 : LOCALE_SMONTHNAME1) + month - 1);
}

inline std::wstring weekdayName(int weekday, bool abbreviated) {
    return localeName((abbreviated ? LOCALE_SABBREVDAYNAME1 : LOCALE_SDAYNAME1) + (weekday + 6) % 7);
}

// Windows-style picture strings: yyyy, yy, MMMM, MMM, MM, M, dd, d, HH, H, hh, h, mm, m, ss, s.
inline std::wstring formatDate(const std::wstring& command, const std::wstring& pattern, const SYSTEMTIME& now) {
    if (pattern.empty()) {
        if (command == L"day") return weekdayName(now.wDayOfWeek, false);
        if (command == L"time") return formatDate(command, L"HH:mm", now);
        if (command == L"datetime") return formatDate(command, L"yyyy-MM-dd HH:mm", now);
        return formatDate(command, L"yyyy-MM-dd", now);
    }
    std::wstring out;
    for (size_t i = 0; i < pattern.size();) {
        wchar_t c = pattern[i];
        size_t run = 1;
        while (i + run < pattern.size() && pattern[i + run] == c) ++run;
        switch (c) {
        case L'y': out += run == 2 ? zeroPad(now.wYear % 100, 2) : zeroPad(now.wYear, 4); break;
        case L'M':
            if (run >= 4) out += monthName(now.wMonth, false);
            else if (run == 3) out += monthName(now.wMonth, true);
            else out += run == 2 ? zeroPad(now.wMonth, 2) : std::to_wstring(now.wMonth);
            break;
        case L'd':
            if (run >= 4) out += weekdayName(now.wDayOfWeek, false);
            else if (run == 3) out += weekdayName(now.wDayOfWeek, true);
            else out += run == 2 ? zeroPad(now.wDay, 2) : std::to_wstring(now.wDay);
            break;
        case L'H': out += run == 2 ? zeroPad(now.wHour, 2) : std::to_wstring(now.wHour); break;
        case L'h': {
            int hour = now.wHour % 12;
            if (!hour) hour = 12;
            out += run == 2 ? zeroPad(hour, 2) : std::to_wstring(hour);
            break;
        }
        case L'm': out += run == 2 ? zeroPad(now.wMinute, 2) : std::to_wstring(now.wMinute); break;
        case L's': out += run == 2 ? zeroPad(now.wSecond, 2) : std::to_wstring(now.wSecond); break;
        default: out.append(run, c); break;
        }
        i += run;
    }
    return out;
}

struct Context {
    std::wstring argument;
    std::wstring clipboard;
    SYSTEMTIME now{};
};

// Replaces the known {token} placeholders; unknown or malformed tokens stay literal, as upstream does.
inline std::wstring expand(const std::wstring& target, const Context& ctx) {
    bool web = isWebTarget(target);
    std::wstring out;
    size_t i = 0;
    while (i < target.size()) {
        if (target[i] != L'{') {
            out += target[i++];
            continue;
        }
        size_t close = target.find(L'}', i + 1);
        if (close == std::wstring::npos) {
            out.append(target, i, std::wstring::npos);
            break;
        }
        std::wstring body = target.substr(i + 1, close - i - 1);
        Token token = parseToken(body);
        if (!token.valid) {
            out.append(target, i, close - i + 1);
            i = close + 1;
            continue;
        }
        std::wstring value;
        if (token.command == L"query" || token.command == L"argument") {
            value = ctx.argument;
            if (value.empty() && hasParam(token, L"default")) value = param(token, L"default");
        } else if (token.command == L"clipboard") {
            value = ctx.clipboard;
        } else {
            value = formatDate(token.command, param(token, L"format"), ctx.now);
        }
        bool raw = false, alreadyEncoded = false;
        for (auto& m : token.modifiers) {
            if (m == L"uppercase") value = upper(value);
            else if (m == L"lowercase") value = lower(value);
            else if (m == L"trim") value = userlists::trim(value);
            else if (m == L"percent-encode") {
                value = percentEncode(value);
                alreadyEncoded = true;
            } else if (m == L"raw") raw = true;
        }
        if (web && !raw && !alreadyEncoded) value = percentEncode(value);
        out += value;
        i = close + 1;
    }
    return out;
}

inline bool usesToken(const std::wstring& target, const std::wstring& command) {
    size_t i = 0;
    while (i < target.size()) {
        size_t open = target.find(L'{', i);
        if (open == std::wstring::npos) return false;
        size_t close = target.find(L'}', open + 1);
        if (close == std::wstring::npos) return false;
        Token token = parseToken(target.substr(open + 1, close - open - 1));
        if (token.valid && token.command == command) return true;
        i = close + 1;
    }
    return false;
}

// True when the target still needs a {query}/{argument} value before it can open.
inline bool hasQuery(const std::wstring& target) {
    return usesToken(target, L"query") || usesToken(target, L"argument");
}

// True when expansion reads the clipboard, so the caller only opens it when needed.
inline bool hasClipboard(const std::wstring& target) { return usesToken(target, L"clipboard"); }

}  // namespace quicklinks
