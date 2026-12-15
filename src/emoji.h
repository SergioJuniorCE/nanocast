// Emoji catalog and search: port of Tinycast's Features/Emoji catalog and EmojiIndex search.
// AGPL-3.0, as Tinycast. Pure logic over the generated read-only table; UI lives in main.cpp.
// shortcut: English CLDR names/keywords only and no skin tones yet, add keyword packs and tone picks when needed.
#pragma once
#include <windows.h>
#include <algorithm>
#include <climits>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "emoji_data.h"
#include "match.h"
#include "ranking.h"

namespace emoji {

struct Entry {
    const wchar_t* glyph;
    const wchar_t* name;
    const wchar_t* keywords;  // comma-separated, may be empty
};

inline uint32_t count() { return emoji_data::kCount; }

inline Entry at(uint32_t i) {
    const wchar_t* p = emoji_data::kBlob + emoji_data::kOffsets[i];
    Entry e{p, nullptr, nullptr};
    p += wcslen(p) + 1;
    e.name = p;
    p += wcslen(p) + 1;
    e.keywords = p;
    return e;
}

inline std::wstring displayName(uint32_t i) {
    std::wstring s = at(i).name;
    if (!s.empty()) s[0] = (wchar_t)towupper(s[0]);
    return s;
}

// Stable id for ranking/visits: `emoji:<lowercase hex codepoints joined by ->`.
inline std::wstring id(uint32_t i) {
    std::wstring out = L"emoji:";
    const wchar_t* g = at(i).glyph;
    bool first = true;
    for (size_t k = 0; g[k];) {
        uint32_t cp = (uint32_t)g[k++];
        if (cp >= 0xD800 && cp <= 0xDBFF && g[k]) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + ((uint32_t)g[k++] - 0xDC00);
        }
        wchar_t buf[16];
        swprintf(buf, 16, first ? L"%x" : L"-%x", cp);
        out += buf;
        first = false;
    }
    return out;
}

inline std::wstring glyphFromId(const std::wstring& text) {
    const std::wstring prefix = L"emoji:";
    if (!text.starts_with(prefix)) return L"";
    std::wstring out;
    size_t pos = prefix.size();
    while (pos < text.size()) {
        uint32_t cp = 0;
        size_t start = pos;
        while (pos < text.size() && text[pos] != L'-') {
            wchar_t c = text[pos++];
            uint32_t d = c >= L'0' && c <= L'9' ? (uint32_t)(c - L'0')
                       : c >= L'a' && c <= L'f' ? (uint32_t)(c - L'a' + 10)
                       : c >= L'A' && c <= L'F' ? (uint32_t)(c - L'A' + 10)
                       : 16;
            if (d > 15) return L"";
            cp = (cp << 4) | d;
        }
        if (pos == start) return L"";
        if (cp > 0x10FFFF) return L"";
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out += (wchar_t)(0xD800 + (cp >> 10));
            out += (wchar_t)(0xDC00 + (cp & 0x3FF));
        } else {
            out += (wchar_t)cp;
        }
        if (pos < text.size()) ++pos;
    }
    return out;
}

// Recently used entries, most frecent first.
inline std::vector<uint32_t> recent(const ranking::Table& visits, double now) {
    std::vector<std::pair<double, uint32_t>> found;
    for (const auto& [key, visit] : visits) {
        if (!key.starts_with(L"emoji:")) continue;
        double f = ranking::frecency(visit.anchor, now);
        if (f <= 1) continue;
        std::wstring glyph = glyphFromId(key);
        if (glyph.empty()) continue;
        for (uint32_t i = 0; i < count(); ++i) {
            if (glyph == (emoji_data::kBlob + emoji_data::kOffsets[i])) {
                found.push_back({f, i});
                break;
            }
        }
    }
    std::sort(found.begin(), found.end(), [](auto& a, auto& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    std::vector<uint32_t> out;
    out.reserve(found.size());
    for (auto& [f, i] : found) out.push_back(i);
    return out;
}

struct Hit {
    uint32_t index;
    long long score;
};

namespace detail {
// True when match::text(s) produces `s` verbatim with no camel/digit humps.
inline bool isPlainLowerAscii(std::wstring_view s) {
    for (wchar_t c : s) {
        if (c >= 0x80 || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9')) return false;
    }
    return true;
}
}  // namespace detail

// Fuzzy matches the name and each keyword separately, as upstream's EmojiIndex does.
// Tiers: exact name > complete leading name word > exact keyword > other match; usage breaks ties.
// Folding happens on the fly to keep the catalog out of the heap.
inline std::vector<Hit> search(const std::wstring& trimmed, const match::SearchText& query,
                               const ranking::Table* visits = nullptr, double now = 0) {
    std::wstring q = trimmed;
    if (q.size() > 2 && q.front() == L':' && q.back() == L':') q = q.substr(1, q.size() - 2);
    match::SearchText ownedQt;
    const match::SearchText& qt = q == trimmed ? query : (ownedQt = match::text(q));
    if (qt.units.empty()) return {};
    const std::wstring_view qv = qt.units;
    const int qLetters = match::countLetters(qv);

    // Index only the few emoji visits once up front so matched rows do not format hex ids per hit.
    std::vector<std::wstring> visitGlyphs;
    std::unordered_map<std::wstring_view, double> visitFrecency;
    if (visits && !visits->empty()) {
        for (const auto& [key, visit] : *visits) {
            if (!key.starts_with(L"emoji:")) continue;
            std::wstring g = glyphFromId(key);
            if (!g.empty()) visitGlyphs.push_back(std::move(g));
        }
        if (!visitGlyphs.empty()) {
            visitFrecency.reserve(visitGlyphs.size());
            size_t gi = 0;
            for (const auto& [key, visit] : *visits) {
                if (!key.starts_with(L"emoji:")) continue;
                if (glyphFromId(key).empty()) continue;
                visitFrecency[visitGlyphs[gi++]] = ranking::frecency(visit.anchor, now) - 1;
            }
        }
    }

    constexpr long long kLeadingWord = 2000000000000000LL, kExactKeyword = 1000000000000000LL;
    struct Scored {
        Hit hit;
        double frecency;
    };
    std::vector<Scored> scored;
    for (uint32_t i = 0; i < count(); ++i) {
        const wchar_t* glyphPtr = emoji_data::kBlob + emoji_data::kOffsets[i];
        const size_t glyphLen = wcslen(glyphPtr);
        const wchar_t* namePtr = glyphPtr + glyphLen + 1;
        const size_t nameLen = wcslen(namePtr);
        const wchar_t* kwPtr = namePtr + nameLen + 1;
        std::wstring_view nameView(namePtr, nameLen);

        long long best = LLONG_MIN;
        if (detail::isPlainLowerAscii(nameView)) {
            if (auto m = match::matchView(qv, qLetters, nameView)) {
                if (m->exact) {
                    best = LLONG_MAX;
                } else if (nameView.starts_with(qv) &&
                           (nameView.size() == qv.size() || !iswalnum((wint_t)nameView[qv.size()]))) {
                    best = kLeadingWord + m->value();
                } else {
                    best = m->value();
                }
            }
        } else {
            match::SearchText name = match::text(std::wstring(nameView));
            if (auto m = match::matchView(qv, qLetters, name.units, name.humps.data(), name.humps.size())) {
                if (m->exact) {
                    best = LLONG_MAX;
                } else if (name.units.starts_with(qv) &&
                           (name.units.size() == qv.size() || !iswalnum((wint_t)name.units[qv.size()]))) {
                    best = kLeadingWord + m->value();
                } else {
                    best = m->value();
                }
            }
        }

        if (best != LLONG_MAX) {  // exact name already hits the top possible score
            const wchar_t* p = kwPtr;
            while (*p) {
                const wchar_t* end = p;
                while (*end && *end != L',') ++end;
                if (end != p) {
                    std::wstring_view kw(p, (size_t)(end - p));
                    std::optional<match::Outcome> m;
                    if (detail::isPlainLowerAscii(kw)) {
                        m = match::matchView(qv, qLetters, kw);
                    } else {
                        match::SearchText kt = match::text(std::wstring(kw));
                        m = match::matchView(qv, qLetters, kt.units, kt.humps.data(), kt.humps.size());
                    }
                    if (m) {
                        long long v = m->exact ? kExactKeyword : m->value() - 1;
                        if (v > best) best = v;
                    }
                }
                p = *end ? end + 1 : end;
            }
        }
        if (best == LLONG_MIN) continue;
        double f = 0;
        if (!visitFrecency.empty()) {
            if (auto v = visitFrecency.find(std::wstring_view(glyphPtr, glyphLen)); v != visitFrecency.end())
                f = v->second;
        }
        scored.push_back({{i, best}, f});
    }
    std::sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) {
        if (a.hit.score != b.hit.score) return a.hit.score > b.hit.score;
        if (a.frecency != b.frecency) return a.frecency > b.frecency;
        return a.hit.index < b.hit.index;
    });
    std::vector<Hit> out;
    out.reserve(scored.size());
    for (auto& s : scored) out.push_back(s.hit);
    return out;
}

}  // namespace emoji
