#pragma once
#include <optional>
#include <string>
#include <string_view>
#include "quicklinks.h"

namespace weather {

struct Query {
    std::wstring location;  // empty: approximate location from the public IP
};

inline std::wstring_view trimView(std::wstring_view text) {
    while (!text.empty() && (text.front() == L' ' || text.front() == L'\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == L' ' || text.back() == L'\t')) text.remove_suffix(1);
    return text;
}

inline wchar_t lowerAscii(wchar_t c) { return c >= L'A' && c <= L'Z' ? (wchar_t)(c - L'A' + L'a') : c; }

inline bool equalsWord(std::wstring_view text, std::wstring_view word) {
    if (text.size() != word.size()) return false;
    for (size_t i = 0; i < word.size(); ++i)
        if (lowerAscii(text[i]) != word[i]) return false;
    return true;
}

inline bool hasWordPrefix(std::wstring_view text, std::wstring_view word) {
    if (text.size() <= word.size() || !equalsWord(text.substr(0, word.size()), word)) return false;
    return text[word.size()] == L' ' || text[word.size()] == L'\t';
}

inline std::wstring_view skipWord(std::wstring_view text, std::wstring_view word) {
    return trimView(text.substr(word.size()));
}

// Accepts weather/clima [in|at|for|en|de|del] [city], keeping the city's original spelling.
inline std::optional<Query> parseQuery(std::wstring_view query) {
    std::wstring_view text = trimView(query);
    for (std::wstring_view article : {L"the", L"el"}) {
        if (hasWordPrefix(text, article)) {
            text = skipWord(text, article);
            break;
        }
    }
    if (equalsWord(text, L"weather") || equalsWord(text, L"clima")) return Query{};
    bool keyword = false;
    for (std::wstring_view word : {L"weather", L"clima"}) {
        if (hasWordPrefix(text, word)) {
            keyword = true;
            text = skipWord(text, word);
            break;
        }
    }
    if (!keyword) return std::nullopt;
    for (std::wstring_view connector : {L"in", L"at", L"for", L"en", L"de", L"del"}) {
        if (equalsWord(text, connector)) return std::nullopt;
        if (hasWordPrefix(text, connector)) {
            text = skipWord(text, connector);
            break;
        }
    }
    if (text.empty()) return std::nullopt;
    return Query{std::wstring(text)};
}

inline bool matches(std::wstring_view query) { return parseQuery(query).has_value(); }

inline std::wstring url(const Query& query, bool fahrenheit) {
    std::wstring target = query.location.empty() ? L"" : quicklinks::percentEncode(query.location);
    std::wstring out = L"https://wttr.in/" + target + L"?format=%25l%7C%25C%7C%25t&";
    out += fahrenheit ? L"u" : L"m";
    return out;
}

struct Current {
    std::wstring location, conditions;
};

// wttr.in custom format %l|%C|%t (location, description, signed temperature).
inline Current parse(std::wstring body) {
    while (!body.empty() && (body.back() == L'\r' || body.back() == L'\n')) body.pop_back();
    if (body.find_first_of(L"\r\n<>") != body.npos || body.find(L'\0') != body.npos) return {};
    auto first = body.find(L'|');
    if (!first || first == body.npos) return {};
    auto second = body.find(L'|', first + 1);
    if (second == body.npos || second == first + 1) return {};
    auto temp = body.substr(second + 1);
    if (!temp.ends_with(L"°C") && !temp.ends_with(L"°F")) return {};
    if (temp.front() == L'+') temp.erase(0, 1);
    size_t start = temp.front() == L'-' ? 1 : 0;
    if (temp.size() <= start + 2 || temp.find_first_not_of(L"0123456789", start) != temp.size() - 2)
        return {};
    return {body.substr(0, first), temp + L" " + body.substr(first + 1, second - first - 1)};
}

} // namespace weather
