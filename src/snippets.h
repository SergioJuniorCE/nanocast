// Snippets: snippets.ini parsing, fuzzy search, placeholder expansion and keyword matching.
// Port of Tinycast's Features/Snippets/Model (SnippetTemplateEngine, SnippetKeywordPolicy).
// AGPL-3.0, as Tinycast. Pure logic plus file load; UI, hook and paste live in main.cpp.
#pragma once
#include <windows.h>
#include <algorithm>
#include <climits>
#include <cwctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "match.h"

namespace snippets {

inline bool isSpace(wchar_t c) {
    if (c == L' ' || c == L'\t' || c == L'\n' || c == L'\r' || c == L'\f' || c == L'\v') return true;
    return c >= 0x80 && std::iswspace((wint_t)c) != 0;
}

inline std::wstring trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && isSpace(s[a])) ++a;
    while (b > a && isSpace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

inline std::wstring lowered(std::wstring s) {
    for (auto& c : s) {
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
        else if (c >= 0x80) c = (wchar_t)towlower(c);
    }
    return s;
}

struct Snippet {
    std::wstring name, keyword, text;
};

// snippets.ini: each snippet is a [Name] line, an optional keyword= line, a --- line, the body, and a === line.
// Comments outside bodies start with ';' or '#'. A body is kept verbatim except for the line break before ===.
inline std::vector<Snippet> parse(const std::wstring& input) {
    std::vector<Snippet> out;
    size_t pos = (!input.empty() && input[0] == 0xFEFF) ? 1 : 0;
    enum class State { Outside, Header, Body } state = State::Outside;
    Snippet cur;
    size_t bodyStart = 0;

    auto lineAt = [&](size_t start, size_t& end, size_t& next) {
        end = start;
        while (end < input.size() && input[end] != L'\n' && input[end] != L'\r') ++end;
        next = end;
        if (next < input.size()) {
            if (input[next] == L'\r' && next + 1 < input.size() && input[next + 1] == L'\n') next += 2;
            else next += 1;
        }
    };
    auto finishBody = [&](size_t bodyEnd) {
        std::wstring text = bodyEnd >= bodyStart ? input.substr(bodyStart, bodyEnd - bodyStart) : L"";
        if (text.size() >= 2 && text[text.size() - 2] == L'\r' && text.back() == L'\n') text.resize(text.size() - 2);
        else if (!text.empty() && (text.back() == L'\n' || text.back() == L'\r')) text.pop_back();
        cur.text = std::move(text);
        out.push_back(std::move(cur));
        cur = Snippet{};
        state = State::Outside;
    };

    while (pos < input.size()) {
        size_t end = 0, next = 0;
        lineAt(pos, end, next);
        std::wstring raw = input.substr(pos, end - pos);
        std::wstring line = trim(raw);
        size_t lineStart = pos;
        pos = next;

        if (state == State::Outside) {
            if (line.size() >= 2 && line.front() == L'[' && line.back() == L']') {
                std::wstring name = trim(line.substr(1, line.size() - 2));
                if (!name.empty()) {
                    cur = Snippet{};
                    cur.name = std::move(name);
                    state = State::Header;
                }
            }
            continue;
        }
        if (state == State::Header) {
            if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
            if (line == L"---") {
                state = State::Body;
                bodyStart = pos;
                continue;
            }
            if (line.size() >= 2 && line.front() == L'[' && line.back() == L']') {
                cur = Snippet{};  // a new section before --- abandons the malformed one
                std::wstring name = trim(line.substr(1, line.size() - 2));
                if (!name.empty()) {
                    cur.name = std::move(name);
                } else state = State::Outside;
                continue;
            }
            size_t eq = line.find(L'=');
            if (eq != std::wstring::npos && _wcsicmp(trim(line.substr(0, eq)).c_str(), L"keyword") == 0)
                cur.keyword = trim(line.substr(eq + 1));
            continue;
        }
        if (line == L"===") finishBody(lineStart);
    }
    if (state == State::Body) finishBody(input.size());
    return out;
}

// shortcut: snippets.ini is capped at 4 MB; stream or split the library if snippets ever get that large.
// `ok` is false when the file is there but could not be read, so an empty list does not mean there are no snippets.
inline std::vector<Snippet> load(const std::wstring& path, bool* ok = nullptr) {
    if (ok) *ok = false;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (ok) *ok = err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
        return {};
    }
    LARGE_INTEGER size{};
    std::string bytes;
    DWORD read = 0;
    bool sized = GetFileSizeEx(f, &size);
    if (sized && size.QuadPart > 0 && size.QuadPart <= 4 << 20) {
        bytes.resize((size_t)size.QuadPart);
        if (!ReadFile(f, bytes.data(), (DWORD)bytes.size(), &read, nullptr)) read = 0;
    }
    if (ok) *ok = sized && read == (unsigned long long)size.QuadPart;
    CloseHandle(f);
    if (!read) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), (int)read, nullptr, 0);
    UINT flags = MB_ERR_INVALID_CHARS;
    if (n <= 0) {
        flags = 0;
        n = MultiByteToWideChar(CP_UTF8, flags, bytes.data(), (int)read, nullptr, 0);
    }
    if (n <= 0) return {};
    std::wstring text((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, flags, bytes.data(), (int)read, text.data(), n);
    if (!text.empty() && text[0] == 0xFEFF) text.erase(text.begin());
    return parse(text);
}

inline std::wstring preview(const std::wstring& text, size_t max = 200) {
    std::wstring out;
    bool space = false;
    for (wchar_t c : text) {
        if (out.size() >= max) break;
        if (isSpace(c)) { space = !out.empty(); continue; }
        if (space) out += L' ';
        space = false;
        out += c;
    }
    return out;
}

// Fuzzy match on name or keyword, best score first; an empty query lists everything in file order.
inline std::vector<int> search(const std::vector<Snippet>& all, const std::wstring& query) {
    std::vector<int> out;
    if (trim(query).empty()) {
        for (int i = 0; i < (int)all.size(); ++i) out.push_back(i);
        return out;
    }
    auto q = match::text(query);
    std::vector<std::pair<long long, int>> hits;
    for (int i = 0; i < (int)all.size(); ++i) {
        long long best = LLONG_MIN;
        auto consider = [&](const std::wstring& field) {
            if (field.empty()) return;
            auto o = match::match(q, match::text(field));
            if (o && match::accepts(*o, (int)q.units.size()) && o->value() > best) best = o->value();
        };
        consider(all[i].name);
        consider(all[i].keyword);
        if (best != LLONG_MIN) hits.push_back({best, i});
    }
    std::stable_sort(hits.begin(), hits.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (auto& hit : hits) out.push_back(hit.second);
    return out;
}

// ---- Template expansion ----

struct Context {
    std::vector<std::wstring_view> clipboardHistory;  // newest first: {clipboard} is offset 0
    SYSTEMTIME now{};
    std::wstring locale;  // empty: the user's default locale
    std::wstring (*makeUUID)() = nullptr;
};

struct Expansion {
    std::wstring text;
    std::optional<size_t> cursorOffsetFromEnd;  // in code points, {cursor} is removed
};

namespace detail {

enum class Modifier { Uppercase, Lowercase, Trim, PercentEncode, JsonStringify, Raw };
enum class DateKind { Date, Time, DateTime, Weekday };

struct Offset {
    wchar_t unit;
    int value;
};

struct Segment {
    enum class Kind { Literal, Clipboard, DateTime, Uuid, Cursor } kind = Kind::Literal;
    std::wstring literal;
    int clipboardOffset = 0;
    DateKind dateKind = DateKind::Date;
    std::vector<Offset> offsets;
    std::wstring format, locale;
    std::vector<Modifier> modifiers;
};

inline wchar_t closingQuote(wchar_t opening) {
    if (opening == L'"') return L'"';
    if (opening == 0x201C) return 0x201D;
    return 0;
}

inline std::optional<std::vector<std::wstring>> splitOnPipes(const std::wstring& body) {
    std::vector<std::wstring> parts;
    std::wstring current;
    wchar_t quoteEnd = 0;
    bool escaped = false;
    for (wchar_t c : body) {
        if (escaped) escaped = false;
        else if (quoteEnd) {
            if (c == L'\\') escaped = true;
            else if (c == quoteEnd) quoteEnd = 0;
        } else if (c == L'|') {
            parts.push_back(trim(current));
            current.clear();
            continue;
        } else quoteEnd = closingQuote(c);
        current += c;
    }
    if (quoteEnd || escaped) return std::nullopt;
    parts.push_back(trim(current));
    for (auto& part : parts)
        if (part.empty()) return std::nullopt;
    return parts;
}

struct ParsedToken {
    std::wstring command;
    std::vector<std::pair<std::wstring, std::wstring>> params;

    const std::wstring* get(const wchar_t* key) const {
        for (auto& p : params)
            if (p.first == key) return &p.second;
        return nullptr;
    }
    bool hasOnly(std::initializer_list<const wchar_t*> allowed) const {
        for (auto& p : params) {
            bool ok = false;
            for (auto a : allowed)
                if (p.first == a) ok = true;
            if (!ok) return false;
        }
        return true;
    }
};

inline bool startsParameterAt(const std::wstring& s, size_t i) {
    size_t start = i;
    while (i < s.size() && !isSpace(s[i]) && s[i] != L'=') ++i;
    if (i == start) return false;
    while (i < s.size() && isSpace(s[i])) ++i;
    return i < s.size() && s[i] == L'=';
}

inline std::optional<ParsedToken> parseToken(const std::wstring& head) {
    size_t i = 0;
    auto skipWs = [&] {
        while (i < head.size() && isSpace(head[i])) ++i;
    };
    skipWs();
    size_t start = i;
    while (i < head.size() && !isSpace(head[i]) && head[i] != L'=') ++i;
    if (i == start) return std::nullopt;
    ParsedToken token;
    token.command = lowered(head.substr(start, i - start));
    for (;;) {
        skipWs();
        if (i >= head.size()) break;
        size_t keyStart = i;
        while (i < head.size() && !isSpace(head[i]) && head[i] != L'=') ++i;
        if (i == keyStart) return std::nullopt;
        std::wstring key = head.substr(keyStart, i - keyStart);
        skipWs();
        if (i >= head.size() || head[i] != L'=') return std::nullopt;
        ++i;
        skipWs();
        for (auto& p : token.params)
            if (p.first == key) return std::nullopt;
        std::wstring value;
        if (i < head.size() && closingQuote(head[i])) {
            wchar_t close = closingQuote(head[i]);
            ++i;
            std::wstring decoded;
            bool escaped = false, closed = false;
            while (i < head.size()) {
                wchar_t c = head[i++];
                if (escaped) {
                    switch (c) {
                    case L'\\': decoded += L'\\'; break;
                    case L'"': decoded += L'"'; break;
                    case L'n': decoded += L'\n'; break;
                    case L'r': decoded += L'\r'; break;
                    case L't': decoded += L'\t'; break;
                    default: return std::nullopt;
                    }
                    escaped = false;
                } else if (c == L'\\') escaped = true;
                else if (c == close) { closed = true; break; }
                else decoded += c;
            }
            if (!closed) return std::nullopt;
            value = std::move(decoded);
        } else {
            size_t j = i, end = i;
            while (j < head.size()) {
                if (isSpace(head[j])) {
                    while (j < head.size() && isSpace(head[j])) ++j;
                    if (startsParameterAt(head, j)) break;
                } else {
                    ++j;
                    end = j;
                }
            }
            if (end <= i) return std::nullopt;
            value = head.substr(i, end - i);
            i = end;
        }
        token.params.push_back({std::move(key), std::move(value)});
    }
    return token;
}

inline std::optional<int> parseIntStrict(const std::wstring& s) {
    if (s.empty()) return std::nullopt;
    size_t i = 0;
    bool neg = false;
    if (s[i] == L'+' || s[i] == L'-') {
        neg = s[i] == L'-';
        ++i;
    }
    if (i >= s.size()) return std::nullopt;
    long long value = 0;
    for (; i < s.size(); ++i) {
        if (s[i] < L'0' || s[i] > L'9') return std::nullopt;
        value = value * 10 + (s[i] - L'0');
        if (value > 1000000000LL) return std::nullopt;
    }
    return (int)(neg ? -value : value);
}

inline std::optional<std::vector<Offset>> parseOffsets(const std::wstring& raw) {
    std::vector<Offset> out;
    size_t i = 0;
    while (i < raw.size()) {
        while (i < raw.size() && isSpace(raw[i])) ++i;
        if (i >= raw.size()) break;
        size_t start = i;
        while (i < raw.size() && !isSpace(raw[i])) ++i;
        std::wstring piece = raw.substr(start, i - start);
        if (piece.size() < 2) return std::nullopt;
        wchar_t unit = piece.back();
        if (unit != L'm' && unit != L'h' && unit != L'd' && unit != L'M' && unit != L'y') return std::nullopt;
        auto value = parseIntStrict(piece.substr(0, piece.size() - 1));
        if (!value || *value < -100000 || *value > 100000) return std::nullopt;
        out.push_back({unit, *value});
    }
    if (out.empty()) return std::nullopt;
    return out;
}

inline bool isLeap(int year) {
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

inline int daysInMonth(int year, int month) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month == 2 && isLeap(year) ? 29 : days[month - 1];
}

inline void adjustMonths(SYSTEMTIME& st, long long totalMonths) {
    long long m = (long long)st.wYear * 12 + (st.wMonth - 1) + totalMonths;
    long long y = m / 12, mm = m % 12;
    if (mm < 0) {
        mm += 12;
        --y;
    }
    if (y < 1 || y > 9999) return;
    st.wYear = (WORD)y;
    st.wMonth = (WORD)(mm + 1);
    int dim = daysInMonth((int)y, (int)mm + 1);
    if (st.wDay > (WORD)dim) st.wDay = (WORD)dim;
}

inline bool normalizeTime(SYSTEMTIME& st) {
    FILETIME ft;
    if (!SystemTimeToFileTime(&st, &ft)) return false;
    SYSTEMTIME norm;
    if (!FileTimeToSystemTime(&ft, &norm)) return false;
    st = norm;
    return true;
}

inline void applyOffset(SYSTEMTIME& st, const Offset& o) {
    if (o.unit == L'y') adjustMonths(st, (long long)o.value * 12);
    else if (o.unit == L'M') adjustMonths(st, o.value);
    else {
        FILETIME ft;
        if (!SystemTimeToFileTime(&st, &ft)) return;
        ULARGE_INTEGER u;
        u.LowPart = ft.dwLowDateTime;
        u.HighPart = ft.dwHighDateTime;
        constexpr long long perMinute = 60LL * 10000000LL;
        long long ticks = 0;
        if (o.unit == L'm') ticks = (long long)o.value * perMinute;
        else if (o.unit == L'h') ticks = (long long)o.value * 60 * perMinute;
        else if (o.unit == L'd') ticks = (long long)o.value * 24 * 60 * perMinute;
        long long total = (long long)u.QuadPart + ticks;
        if (total < 0) return;
        u.QuadPart = (ULONGLONG)total;
        ft.dwLowDateTime = u.LowPart;
        ft.dwHighDateTime = u.HighPart;
        SYSTEMTIME shifted;
        if (!FileTimeToSystemTime(&ft, &shifted)) return;
        st = shifted;
        return;
    }
    normalizeTime(st);
}

inline std::wstring dateName(const SYSTEMTIME& st, LPCWSTR locale, const wchar_t* format) {
    wchar_t buf[128];
    int n = GetDateFormatEx(locale, 0, &st, format, buf, 128, nullptr);
    return n > 0 ? std::wstring(buf, (size_t)(n - 1)) : std::wstring();
}

inline std::wstring timeName(const SYSTEMTIME& st, LPCWSTR locale, const wchar_t* format, DWORD flags) {
    wchar_t buf[128];
    int n = GetTimeFormatEx(locale, flags, &st, format, buf, 128);
    return n > 0 ? std::wstring(buf, (size_t)(n - 1)) : std::wstring();
}

inline void appendNumber(std::wstring& out, int value, int width) {
    std::wstring digits = std::to_wstring(value);
    if (width > (int)digits.size()) out.append((size_t)(width - (int)digits.size()), L'0');
    out += digits;
}

// Covers the date/time picture tokens used by templates; names and AM/PM come from the locale.
inline std::wstring formatPattern(const SYSTEMTIME& st, const std::wstring& pattern, const std::wstring& locale) {
    LPCWSTR loc = locale.empty() ? LOCALE_NAME_USER_DEFAULT : locale.c_str();
    std::wstring out;
    for (size_t i = 0; i < pattern.size();) {
        wchar_t c = pattern[i];
        if (c == L'\'') {
            ++i;
            while (i < pattern.size() && pattern[i] != L'\'') out += pattern[i++];
            if (i < pattern.size()) ++i;
            continue;
        }
        if (c == L'\\' && i + 1 < pattern.size()) {
            out += pattern[i + 1];
            i += 2;
            continue;
        }
        if (c == L'y' || c == L'M' || c == L'd' || c == L'H' || c == L'h' || c == L'm' || c == L's' ||
            c == L'a' || c == L't') {
            size_t j = i;
            while (j < pattern.size() && pattern[j] == c) ++j;
            int count = (int)(j - i);
            int width = count >= 2 ? 2 : 0;
            switch (c) {
            case L'y':
                if (count == 2) appendNumber(out, st.wYear % 100, 2);
                else appendNumber(out, st.wYear, count >= 4 ? 4 : 0);
                break;
            case L'M':
                if (count >= 4) out += dateName(st, loc, L"MMMM");
                else if (count == 3) out += dateName(st, loc, L"MMM");
                else appendNumber(out, st.wMonth, width);
                break;
            case L'd':
                if (count >= 4) out += dateName(st, loc, L"dddd");
                else if (count == 3) out += dateName(st, loc, L"ddd");
                else appendNumber(out, st.wDay, width);
                break;
            case L'H': appendNumber(out, st.wHour, width); break;
            case L'h': {
                int hour = st.wHour % 12;
                appendNumber(out, hour == 0 ? 12 : hour, width);
                break;
            }
            case L'm': appendNumber(out, st.wMinute, width); break;
            case L's': appendNumber(out, st.wSecond, width); break;
            case L'a':
            case L't': out += timeName(st, loc, L"tt", 0); break;
            }
            i = j;
            continue;
        }
        out += c;
        ++i;
    }
    return out;
}

inline std::wstring formatDateTime(const Context& ctx, DateKind kind, const std::vector<Offset>& offsets,
                                   const std::wstring& format, const std::wstring& localeOverride) {
    SYSTEMTIME st = ctx.now;
    for (auto& o : offsets) applyOffset(st, o);
    std::wstring locale = localeOverride.empty() ? ctx.locale : localeOverride;
    LPCWSTR loc = locale.empty() ? LOCALE_NAME_USER_DEFAULT : locale.c_str();
    if (!format.empty()) return formatPattern(st, format, locale);
    switch (kind) {
    case DateKind::Date: return dateName(st, loc, L"MMM d, yyyy");
    case DateKind::Time: return timeName(st, loc, nullptr, TIME_NOSECONDS);
    case DateKind::DateTime: return dateName(st, loc, L"MMM d, yyyy") + L" " + timeName(st, loc, nullptr, TIME_NOSECONDS);
    case DateKind::Weekday: return dateName(st, loc, L"dddd");
    }
    return L"";
}

inline std::optional<Segment> segmentFor(const std::wstring& body, const std::wstring& source) {
    auto parts = splitOnPipes(body);
    if (!parts || parts->empty()) return std::nullopt;
    const std::wstring& head = (*parts)[0];
    Segment seg;
    for (size_t i = 1; i < parts->size(); ++i) {
        const std::wstring& raw = (*parts)[i];
        if (raw == L"uppercase") seg.modifiers.push_back(Modifier::Uppercase);
        else if (raw == L"lowercase") seg.modifiers.push_back(Modifier::Lowercase);
        else if (raw == L"trim") seg.modifiers.push_back(Modifier::Trim);
        else if (raw == L"percent-encode") seg.modifiers.push_back(Modifier::PercentEncode);
        else if (raw == L"json-stringify") seg.modifiers.push_back(Modifier::JsonStringify);
        else if (raw == L"raw") seg.modifiers.push_back(Modifier::Raw);
        else return std::nullopt;
    }
    if (head == L"cursor") {
        if (!seg.modifiers.empty()) return std::nullopt;
        seg.kind = Segment::Kind::Cursor;
        return seg;
    }
    auto token = parseToken(head);
    if (!token) return std::nullopt;
    if (token->command == L"clipboard") {
        if (!token->hasOnly({L"offset"})) return std::nullopt;
        int offset = 0;
        if (auto raw = token->get(L"offset")) {
            auto parsed = parseIntStrict(*raw);
            if (!parsed || *parsed < 0) return std::nullopt;
            offset = *parsed;
        }
        seg.kind = Segment::Kind::Clipboard;
        seg.clipboardOffset = offset;
        return seg;
    }
    if (token->command == L"uuid") {
        if (!token->params.empty()) return std::nullopt;
        seg.kind = Segment::Kind::Uuid;
        return seg;
    }
    if (token->command == L"date" || token->command == L"time" || token->command == L"datetime" ||
        token->command == L"day") {
        if (!token->hasOnly({L"offset", L"format", L"locale"})) return std::nullopt;
        auto format = token->get(L"format");
        auto locale = token->get(L"locale");
        if (format && locale) return std::nullopt;
        if (format && format->empty()) return std::nullopt;
        if (locale && locale->empty()) return std::nullopt;
        if (auto raw = token->get(L"offset")) {
            auto parsed = parseOffsets(*raw);
            if (!parsed) return std::nullopt;
            seg.offsets = std::move(*parsed);
        }
        if (format) seg.format = *format;
        if (locale) seg.locale = *locale;
        if (token->command == L"date") seg.dateKind = DateKind::Date;
        else if (token->command == L"time") seg.dateKind = DateKind::Time;
        else if (token->command == L"datetime") seg.dateKind = DateKind::DateTime;
        else seg.dateKind = DateKind::Weekday;
        seg.kind = Segment::Kind::DateTime;
        return seg;
    }
    (void)source;
    return std::nullopt;
}

inline std::wstring percentEncode(const std::wstring& s) {
    if (s.empty()) return L"";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return s;
    std::string bytes((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), bytes.data(), n, nullptr, nullptr);
    static const wchar_t hex[] = L"0123456789ABCDEF";
    std::wstring out;
    out.reserve(bytes.size() * 3);
    for (unsigned char b : bytes) {
        if ((b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || (b >= '0' && b <= '9') || b == '-' || b == '.' ||
            b == '_' || b == '~')
            out += (wchar_t)b;
        else {
            out += L'%';
            out += hex[b >> 4];
            out += hex[b & 15];
        }
    }
    return out;
}

inline std::wstring jsonStringify(const std::wstring& s) {
    static const wchar_t hex[] = L"0123456789abcdef";
    std::wstring out;
    for (wchar_t c : s) {
        switch (c) {
        case L'"': out += L"\\\""; break;
        case L'\\': out += L"\\\\"; break;
        case L'\n': out += L"\\n"; break;
        case L'\r': out += L"\\r"; break;
        case L'\t': out += L"\\t"; break;
        default:
            if (c < 0x20) {
                out += L"\\u00";
                out += hex[(c >> 4) & 15];
                out += hex[c & 15];
            } else out += c;
        }
    }
    return out;
}

inline std::wstring applyModifiers(const std::wstring& value, const std::vector<Modifier>& modifiers) {
    std::wstring result = value;
    for (Modifier m : modifiers) {
        switch (m) {
        case Modifier::Uppercase:
            for (auto& c : result) c = (wchar_t)towupper(c);
            break;
        case Modifier::Lowercase:
            for (auto& c : result) c = (wchar_t)towlower(c);
            break;
        case Modifier::Trim: result = trim(result); break;
        case Modifier::PercentEncode: result = percentEncode(result); break;
        case Modifier::JsonStringify: result = jsonStringify(result); break;
        case Modifier::Raw: break;
        }
    }
    return result;
}

}  // namespace detail

inline Expansion expandText(const std::wstring& source, const Context& ctx) {
    Expansion result;
    std::optional<size_t> cursorPos;
    size_t position = 0;
    while (position < source.size()) {
        size_t opening = source.find(L'{', position);
        if (opening == std::wstring::npos) {
            result.text.append(source, position, std::wstring::npos);
            break;
        }
        if (position < opening) result.text.append(source, position, opening - position);
        size_t closing = source.find(L'}', opening + 1);
        if (closing == std::wstring::npos) {
            result.text.append(source, opening, std::wstring::npos);
            break;
        }
        std::wstring body = source.substr(opening + 1, closing - opening - 1);
        std::wstring raw = source.substr(opening, closing - opening + 1);
        auto seg = detail::segmentFor(body, raw);
        if (!seg) {
            result.text += L'{';
            position = opening + 1;
            continue;
        }
        position = closing + 1;
        switch (seg->kind) {
        case detail::Segment::Kind::Literal: result.text += seg->literal; break;
        case detail::Segment::Kind::Clipboard: {
            std::wstring value;
            if (seg->clipboardOffset >= 0 && (size_t)seg->clipboardOffset < ctx.clipboardHistory.size())
                value.assign(ctx.clipboardHistory[(size_t)seg->clipboardOffset]);
            result.text += detail::applyModifiers(value, seg->modifiers);
            break;
        }
        case detail::Segment::Kind::DateTime:
            result.text += detail::applyModifiers(
                detail::formatDateTime(ctx, seg->dateKind, seg->offsets, seg->format, seg->locale), seg->modifiers);
            break;
        case detail::Segment::Kind::Uuid: {
            std::wstring id = ctx.makeUUID ? ctx.makeUUID() : L"";
            result.text += detail::applyModifiers(id, seg->modifiers);
            break;
        }
        case detail::Segment::Kind::Cursor:
            if (!cursorPos) cursorPos = result.text.size();
            break;
        }
    }
    if (cursorPos) {
        size_t count = 0;
        for (size_t i = *cursorPos; i < result.text.size(); ++i) {
            wchar_t c = result.text[i];
            if (c >= 0xDC00 && c <= 0xDFFF) continue;  // low surrogate belongs to the previous code point
            if (c == L'\n' && i > *cursorPos && result.text[i - 1] == L'\r') continue;  // one line break
            ++count;
        }
        result.cursorOffsetFromEnd = count;
    }
    return result;
}

inline Expansion expand(const Snippet& snippet, const Context& ctx) { return expandText(snippet.text, ctx); }

// ---- Keyword expansion ----

// Port of SnippetKeywordPolicy: a rolling buffer matched case-insensitively by longest suffix.
struct KeywordMatcher {
    struct Keyword {
        int snippet = -1;
        std::wstring value;
        size_t deletionCount = 0;
        Keyword() = default;
        Keyword(int index, std::wstring keyword) : snippet(index), value(std::move(keyword)) {}
    };
    struct Match {
        int snippet = -1;
        std::wstring keyword;
        size_t deletionCount = 0;
    };
    enum class InputKind { Text, DeleteBackward, Reset, Ignored };
    struct Input {
        InputKind kind = InputKind::Ignored;
        std::wstring text;
    };

    static constexpr double timeout = 15.0;
    static constexpr size_t maximumBufferLength = 256;
    std::vector<Keyword> keywords;
    std::wstring buffer;
    bool hasLastInput = false;
    double lastInputAt = 0;

    KeywordMatcher() = default;
    explicit KeywordMatcher(std::vector<Keyword> list) { update(std::move(list)); }

    void update(std::vector<Keyword> list) {
        keywords.clear();
        for (auto& k : list) {
            std::wstring trimmed = trim(k.value);
            if (trimmed.empty() || trimmed.size() > maximumBufferLength) continue;
            k.value = lowered(trimmed);
            k.deletionCount = trimmed.size();
            keywords.push_back(std::move(k));
        }
        std::stable_sort(keywords.begin(), keywords.end(), [](const Keyword& a, const Keyword& b) {
            if (a.value.size() != b.value.size()) return a.value.size() > b.value.size();
            return a.snippet < b.snippet;
        });
        reset();
    }

    static Input textInput(const std::wstring& text) { return {InputKind::Text, text}; }
    static Input deleteInput() { return {InputKind::DeleteBackward, {}}; }
    static Input resetInput() { return {InputKind::Reset, {}}; }
    static Input ignoredInput() { return {InputKind::Ignored, {}}; }

    std::optional<Match> process(const Input& input, double now) {
        if (input.kind == InputKind::Ignored) return std::nullopt;
        if (hasLastInput && now - lastInputAt > timeout) reset();
        switch (input.kind) {
        case InputKind::Ignored:
            return std::nullopt;
        case InputKind::Reset:
            reset();
            return std::nullopt;
        case InputKind::DeleteBackward:
            hasLastInput = true;
            lastInputAt = now;
            if (!buffer.empty()) {
                buffer.pop_back();
                if (!buffer.empty() && buffer.back() >= 0xD800 && buffer.back() <= 0xDBFF) buffer.pop_back();
            }
            return std::nullopt;
        case InputKind::Text:
            hasLastInput = true;
            lastInputAt = now;
            buffer += input.text;
            if (buffer.size() > maximumBufferLength) buffer.erase(0, buffer.size() - maximumBufferLength);
            break;
        }
        std::wstring folded = lowered(buffer);
        for (const Keyword& k : keywords) {
            if (folded.size() >= k.value.size() &&
                folded.compare(folded.size() - k.value.size(), k.value.size(), k.value) == 0) {
                Match match{k.snippet, k.value, k.deletionCount};
                reset();
                return match;
            }
        }
        return std::nullopt;
    }

    void reset() {
        buffer.clear();
        hasLastInput = false;
        lastInputAt = 0;
    }
};

inline bool isModifierKey(UINT vk) {
    switch (vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU: case VK_LWIN: case VK_RWIN: case VK_CAPITAL: case VK_NUMLOCK:
    case VK_SCROLL: return true;
    default: return false;
    }
}

inline bool isKeywordResetKey(UINT vk) {
    switch (vk) {
    case VK_RETURN: case VK_TAB: case VK_ESCAPE: case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
    case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT: case VK_DELETE: return true;
    default: return false;
    }
}

}  // namespace snippets
