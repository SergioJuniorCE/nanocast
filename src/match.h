// Port of Tinycast's Features/Launcher/Model/LauncherMatch.swift and FuzzyMatch.normalized.
// Tinycast is AGPL-3.0; so is this port. Pure: no UI, no I/O.
#pragma once
#ifdef _WIN32
#include <windows.h>
#else
#include <glib.h>
#endif
#include <cwctype>
#include <algorithm>
#include <climits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace match {

// The one fold every search shares: case, diacritics and width, locale-independent.
inline std::wstring normalized(const std::wstring& s) {
    if (std::all_of(s.begin(), s.end(), [](wchar_t c) { return c < 0xAD; })) {
        std::wstring r = s;
        for (auto& c : r) c = (wchar_t)towlower(c);
        return r;
    }
    // KD decomposes accents off their letters and folds fullwidth forms.
#ifdef _WIN32
    std::wstring d(NormalizeString(NormalizationKD, s.c_str(), (int)s.size(), nullptr, 0) + 1, L'\0');
    int n = NormalizeString(NormalizationKD, s.c_str(), (int)s.size(), d.data(), (int)d.size());
    if (n <= 0) d = s; else d.resize(n);
    std::vector<WORD> types(d.size());
    GetStringTypeW(CT_CTYPE3, d.c_str(), (int)d.size(), types.data());
    std::wstring kept;
    for (size_t i = 0; i < d.size(); ++i) {
        wchar_t c = d[i];
        bool format = c == 0xAD || (c >= 0x200B && c <= 0x200F) || (c >= 0x2060 && c <= 0x2064) || c == 0xFEFF;
        if (!(types[i] & C3_NONSPACING) && !format) kept += c;
    }
    std::wstring out(kept.size() * 2 + 1, L'\0');
    n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, kept.c_str(), (int)kept.size(), out.data(),
                      (int)out.size(), nullptr, nullptr, 0);
    out.resize(n > 0 ? n : 0);
#else
    static_assert(sizeof(wchar_t) == sizeof(gunichar));
    std::wstring out;
    gunichar parts[G_UNICHAR_MAX_DECOMPOSITION_LENGTH];
    for (wchar_t ch : s) {
        auto n = g_unichar_fully_decompose(ch, true, parts, G_N_ELEMENTS(parts));
        for (size_t i = 0; i < n; ++i) {
            auto type = g_unichar_type(parts[i]);
            if (type != G_UNICODE_NON_SPACING_MARK && type != G_UNICODE_FORMAT)
                out += static_cast<wchar_t>(g_unichar_tolower(parts[i]));
        }
    }
#endif
    return out;
}

// Folded once per index change, never per keystroke.
struct SearchText {
    std::wstring units;
    std::vector<int> humps;  // word starts no separator marks, such as a capital after a lowercase letter
};

// ASCII only: its fold keeps every index, where a non-ASCII fold can shift them.
inline std::vector<int> humpsIn(const std::wstring& raw) {
    auto lower = [](wchar_t c) { return c >= 'a' && c <= 'z'; };
    auto upper = [](wchar_t c) { return c >= 'A' && c <= 'Z'; };
    auto digit = [](wchar_t c) { return c >= '0' && c <= '9'; };
    std::vector<int> humps;
    wchar_t before = 0, prev = 0;
    for (int i = 0; i < (int)raw.size(); ++i) {
        wchar_t c = raw[i];
        if (c >= 0x80) return {};
        if ((lower(prev) && upper(c)) || (digit(prev) && (lower(c) || upper(c)))) humps.push_back(i);
        else if (upper(before) && upper(prev) && lower(c)) humps.push_back(i - 1);
        before = prev;
        prev = c;
    }
    return humps;
}

// shortcut: no transliteration (Tinycast reads 微信 as "wei xin"); add when CJK names matter.
inline SearchText text(const std::wstring& raw) { return {normalized(raw), humpsIn(raw)}; }

struct Outcome {
    bool exact = false;
    int score = 0;
    int skipped = 0;  // query separators with nothing to land on
    long long value() const { return exact ? LLONG_MAX : score; }
};

inline bool isSeparator(wchar_t u) {
    switch (u) {
    case 0x09: case 0x0A: case 0x20: case 0x28: case 0x29: case 0x2D: case 0x2E: case 0x2F: case 0x5B: case 0x5D:
        return true;
    default:
        return false;
    }
}

namespace detail {
// A query separator may skip ahead, so this only rules out a letter the text lacks.
inline bool isRoughSubsequence(std::wstring_view q, std::wstring_view t) {
    if (q.size() == 1 && !isSeparator(q[0])) return t.find(q[0]) != std::wstring_view::npos;
    size_t pos = 0;
    for (wchar_t u : q) {
        if (isSeparator(u)) {
            if (pos < t.size() && isSeparator(t[pos])) ++pos;
            continue;
        }
        size_t found = t.find(u, pos);
        if (found == std::wstring_view::npos) return false;
        pos = found + 1;
    }
    return true;
}

inline int wordPoints(std::wstring_view t, int column, const int* humps, size_t humpCount) {
    if (isSeparator(t[column - 1]) && !isSeparator(t[column])) return 3;
    for (size_t i = 0; i < humpCount; ++i)
        if (humps[i] == column) return 3;
    return 2;
}

// One row per query character; a running maximum keeps a row linear in the text.
inline std::optional<Outcome> align(std::wstring_view q, std::wstring_view t, const int* humps, size_t humpCount,
                                    int letters) {
    const int width = (int)t.size();
    constexpr int kStackWidth = 256;
    int prevStack[kStackWidth], currStack[kStackWidth];
    std::vector<int> prevHeap, currHeap;
    int *previous = prevStack, *current = currStack;
    if (width <= kStackWidth) {
        std::fill_n(previous, width, INT_MIN);
        std::fill_n(current, width, INT_MIN);
    } else {
        prevHeap.assign((size_t)width, INT_MIN);
        currHeap.assign((size_t)width, INT_MIN);
        previous = prevHeap.data();
        current = currHeap.data();
    }
    int anchor = -1, rowStart = 0, rowEnd = 0, matched = 0, skipped = 0;
    for (wchar_t unit : q) {
        bool unitIsSeparator = isSeparator(unit);
        int lower = anchor + 1;
        int upper = (std::min)(width, width - (letters - 1 - matched));
        int first = -1;
        int gapBest = INT_MIN;
        for (int column = lower; column < upper; ++column) {
            if (anchor >= 0 && column - 2 >= anchor) gapBest = (std::max)(gapBest, previous[column - 2]);
            wchar_t candidate = t[column];
            bool same = candidate == unit;
            bool bothSeparators = !same && unitIsSeparator && isSeparator(candidate);
            if (!same && !bothSeparators) {
                current[column] = INT_MIN;
                continue;
            }
            int points = bothSeparators ? 1 : (anchor < 0 && column == 0 ? 4 : wordPoints(t, column, humps, humpCount));
            if (anchor < 0) {
                current[column] = points;
            } else {
                int best = INT_MIN;
                if (previous[column - 1] != INT_MIN) best = previous[column - 1] + points;
                if (gapBest != INT_MIN) best = (std::max)(best, gapBest + points - 1);
                current[column] = best;
            }
            if (first < 0) first = column;
        }
        if (first >= 0) {
            anchor = first;
            ++matched;
            rowStart = lower;
            rowEnd = upper;
            std::swap(previous, current);
        } else if (unitIsSeparator) {
            ++skipped;
        } else {
            return std::nullopt;
        }
    }
    if (anchor < 0) return std::nullopt;
    int best = INT_MIN;
    for (int i = rowStart; i < rowEnd; ++i) best = (std::max)(best, previous[i]);
    if (best == INT_MIN) return std::nullopt;
    return Outcome{false, best, skipped};
}
}  // namespace detail

inline int countLetters(std::wstring_view q) {
    int letters = 0;
    for (wchar_t u : q)
        if (!isSeparator(u)) ++letters;
    return letters;
}

// View-based match so read-only tables (such as emoji_data) can match without heap allocations.
inline std::optional<Outcome> matchView(std::wstring_view q, int letters, std::wstring_view t,
                                        const int* humps = nullptr, size_t humpCount = 0) {
    if (q.empty()) return std::nullopt;
    if (q == t) return Outcome{true};
    if (letters > (int)t.size()) return std::nullopt;
    if (letters >= 1 && !detail::isRoughSubsequence(q, t)) return std::nullopt;
    return detail::align(q, t, humps, humpCount, letters);
}

// The best alignment of a query over a text, where a word start outscores any other letter.
inline std::optional<Outcome> match(const SearchText& query, const SearchText& target) {
    if (query.units.empty()) return std::nullopt;
    return matchView(query.units, countLetters(query.units), target.units, target.humps.data(), target.humps.size());
}

// SearchSensitivity.medium, Tinycast's default.
inline bool accepts(const Outcome& o, int queryLength) {
    if (o.exact) return true;
    int length = queryLength - o.skipped;
    return o.score >= 1.5 * (length - 2) + 4;
}

}  // namespace match
