#pragma once
#include <string>
#include <string_view>

namespace weather {

inline bool matches(std::wstring_view folded) { return folded == L"weather"; }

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
