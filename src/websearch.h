// Trailing !g on a palette query opens Google for the text before it.
#pragma once
#include <optional>
#include <string>
#include "quicklinks.h"

namespace websearch {

inline std::optional<std::wstring> googleTerm(const std::wstring& query) {
    std::wstring q = userlists::trim(query);
    if (q.size() <= 2 || q[q.size() - 2] != L'!') return std::nullopt;
    const wchar_t last = q.back();
    if (last != L'g' && last != L'G') return std::nullopt;
    std::wstring term = userlists::trim(q.substr(0, q.size() - 2));
    if (term.empty()) return std::nullopt;
    return term;
}

inline std::wstring googleUrl(const std::wstring& term) {
    return L"https://www.google.com/search?q=" + quicklinks::percentEncode(term);
}

}  // namespace websearch
