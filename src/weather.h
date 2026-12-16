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

// Accepts the folded (lowercase, accent-free) palette query: weather/clima [in|en|de|...] [city].
inline std::optional<Query> parseQuery(std::wstring_view folded) {
    std::wstring_view text = trimView(folded);
    if (text.starts_with(L"the ")) text = trimView(text.substr(4));
    else if (text.starts_with(L"el ")) text = trimView(text.substr(3));
    bool keyword = false;
    if (text == L"weather" || text == L"clima") return Query{};
    if (text.starts_with(L"weather ")) {
        keyword = true;
        text = trimView(text.substr(8));
    } else if (text.starts_with(L"clima ")) {
        keyword = true;
        text = trimView(text.substr(6));
    }
    if (!keyword) return std::nullopt;
    for (std::wstring_view connector : {L"in", L"at", L"for", L"en", L"de", L"del"}) {
        if (text == connector) return std::nullopt;
        if (text.size() > connector.size() && text.starts_with(connector) && text[connector.size()] == L' ') {
            text = trimView(text.substr(connector.size()));
            break;
        }
    }
    if (text.empty()) return std::nullopt;
    return Query{std::wstring(text)};
}

inline bool matches(std::wstring_view folded) { return parseQuery(folded).has_value(); }

inline std::wstring url(const Query& query, wchar_t unit) {
    std::wstring target = query.location.empty() ? L"" : quicklinks::percentEncode(query.location);
    std::wstring out = L"https://wttr.in/" + target + L"?format=%25l%7C%25C%7C%25t&";
    out += unit == L'u' ? L"u" : L"m";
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
