// Port of Tinycast's Features/Launcher/Model/LauncherRankingStore.swift and the parts of LauncherOrder.swift
// an app list needs (no subtitles, keywords, boosts or kind priority). AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace ranking {

// Each visit adds 100 to a score that halves every ten days and never drops below 1.
constexpr double kHalfLife = 10 * 86400.0, kVisitWeight = 100;
// Past this since the last open, an entry's search terms stop steering the ranking.
constexpr double kTermWindow = 408 * 3600.0;
constexpr int kTermLimit = 3, kQueryLimit = 64;
// How far a query may run past a stored term and still be read as it, and how long a term must be to count.
constexpr int kOverboundsReach = 3, kOverboundsFloor = 3;
inline const double kDecay = std::log(2.0) / kHalfLife;

// Times are seconds since the Unix epoch. `anchor` is when the decayed score falls back to 1.
struct Visit {
    double anchor = 0, openedAt = 0;
    std::vector<std::wstring> terms;  // folded, distinct, most recent last
};
using Table = std::unordered_map<std::wstring, Visit>;

inline double frecency(double anchor, double now) {
    return (std::max)(1.0, std::exp((std::min)(kDecay * (anchor - now), 709.78)));  // exp overflows past 709.78
}

// `term` is the query as match::text folds it; empty when the open was no search.
inline void visit(Table& table, const std::wstring& key, const std::wstring& term, double now) {
    if (key.empty()) return;
    Visit& v = table[key];
    double score = v.anchor ? frecency(v.anchor, now) : 1;
    // shortcut: a term with a tab or newline is not stored, since the file is tab-separated lines.
    if (!term.empty() && term.size() <= kQueryLimit && term.find_first_of(L"\t\r\n") == std::wstring::npos) {
        std::erase(v.terms, term);
        v.terms.push_back(term);
        if (v.terms.size() > kTermLimit) v.terms.erase(v.terms.begin());
    }
    v.anchor = now + std::log(score + kVisitWeight) / kDecay;
    v.openedAt = now;
}

// The terms only count for an entry opened recently enough; a passed anchor counts as never opened.
inline const std::vector<std::wstring>* recentTerms(const Visit& v, double now) {
    return frecency(v.anchor, now) > 1 && now - v.openedAt < kTermWindow ? &v.terms : nullptr;
}

// Every opened key, most recently opened first, for the empty-query home view.
inline std::vector<const std::wstring*> mostRecent(const Table& table) {
    std::vector<std::pair<double, const std::wstring*>> opened;
    for (const auto& [key, visit] : table)
        if (visit.openedAt > 0) opened.push_back({visit.openedAt, &key});
    std::sort(opened.begin(), opened.end(),
              [](auto& a, auto& b) { return a.first != b.first ? a.first > b.first : *a.second < *b.second; });
    std::vector<const std::wstring*> keys;
    keys.reserve(opened.size());
    for (auto& entry : opened) keys.push_back(entry.second);
    return keys;
}

// One line per entry: anchor, openedAt, key, then its terms, tab-separated. Unreadable lines are dropped.
inline Table load(const std::wstring& path, double now) {
    Table table;
    FILE* f;
    if (_wfopen_s(&f, path.c_str(), L"r, ccs=UTF-8")) return table;
    wchar_t line[4096];
    while (fgetws(line, 4096, f)) {
        std::vector<std::wstring> fields;
        std::wstring field;
        for (wchar_t* c = line; *c && *c != L'\n'; ++c) {
            if (*c == L'\t') fields.push_back(std::move(field)), field.clear();
            else field += *c;
        }
        fields.push_back(field);
        if (fields.size() < 3 || fields[2].empty()) continue;
        Visit v{wcstod(fields[0].c_str(), nullptr), wcstod(fields[1].c_str(), nullptr)};
        if (!(v.anchor > now)) continue;  // passed, or not a number
        for (size_t i = 3; i < fields.size() && v.terms.size() < kTermLimit; ++i)
            if (!fields[i].empty()) v.terms.push_back(fields[i]);
        table[fields[2]] = std::move(v);
    }
    fclose(f);
    return table;
}

// Written whole and swapped in, so a crash mid-write keeps the old file.
inline bool save(const Table& table, const std::wstring& path) {
    std::wstring tmp = path + L".tmp";
    FILE* f;
    if (_wfopen_s(&f, tmp.c_str(), L"w, ccs=UTF-8")) return false;
    bool ok = true;
    for (auto& [key, v] : table) {
        ok &= fwprintf(f, L"%.3f\t%.3f\t%s", v.anchor, v.openedAt, key.c_str()) >= 0;
        for (auto& t : v.terms) ok &= fwprintf(f, L"\t%s", t.c_str()) >= 0;
        ok &= fputwc(L'\n', f) != WEOF;
    }
    ok &= fclose(f) == 0;
    return ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

// How a past search term relates to the query; `length` is the stored term's.
struct TermHit {
    enum Kind { None, Overbounds, Prefix, Exact } kind = None;  // in order of strength
    int length = 0;
    bool longOverbounds() const { return kind == Overbounds && length >= kOverboundsFloor; }
};

// Newest term first: an exact one wins outright, then the newest prefix.
inline TermHit termHit(const std::vector<std::wstring>* terms, const std::wstring& q) {
    TermHit best;
    if (!terms) return best;
    for (auto it = terms->rbegin(); it != terms->rend(); ++it) {
        const std::wstring& s = *it;
        if (s.empty()) continue;
        if (s.size() > q.size()) {
            if (s.compare(0, q.size(), q) != 0) continue;
            if (best.kind != TermHit::Prefix) best = {TermHit::Prefix, (int)s.size()};
        } else if (s.size() == q.size()) {
            if (s == q) return {TermHit::Exact, (int)s.size()};
        } else if (q.compare(0, s.size(), s) == 0 && (int)(q.size() - s.size()) <= kOverboundsReach) {
            if (best.kind == TermHit::None || (best.kind == TermHit::Overbounds && (int)s.size() > best.length))
                best = {TermHit::Overbounds, (int)s.size()};
        }
    }
    return best;
}

// How a user alias relates to the query, both folded. A prefix hit leaves some of the alias untyped.
enum class AliasHit { None, Prefix, Exact };

inline AliasHit aliasHit(const std::wstring& alias, const std::wstring& query) {
    if (alias.size() > query.size()) return alias.starts_with(query) ? AliasHit::Prefix : AliasHit::None;
    return alias == query ? AliasHit::Exact : AliasHit::None;
}

struct Candidate {
    long long title;  // match::Outcome::value(), exact is LLONG_MAX
    bool titleExact, titlePrefix;
    TermHit term;
    double frecency;
    const std::wstring* name;
    AliasHit alias = AliasHit::None;
    bool hasAlias = false;
};

template <class T> int descending(T a, T b) { return a == b ? 0 : (a > b ? -1 : 1); }

// Numeric and case-blind: "Item 2" before "Item 10".
inline int collate(const Candidate& a, const Candidate& b) {
    int r = CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE | SORT_DIGITSASNUMBERS, a.name->c_str(),
                            -1, b.name->c_str(), -1, nullptr, nullptr, 0);
    return r ? r - CSTR_EQUAL : 0;
}

inline int tiebreak(const Candidate& a, const Candidate& b) {
    if (int o = descending(a.frecency, b.frecency)) return o;
    if (int o = descending(a.hasAlias, b.hasAlias)) return o;
    return collate(a, b);
}

// Negative puts `x` first; the first rule that separates the two decides. `length` is the query's.
inline int compare(const Candidate& x, const Candidate& y, size_t length) {
    using K = TermHit::Kind;
    if (x.alias != y.alias && (x.alias == AliasHit::Exact || y.alias == AliasHit::Exact))
        return x.alias == AliasHit::Exact ? -1 : 1;
    if (length > 3 && (x.titleExact || y.titleExact)) {
        if (x.titleExact != y.titleExact) return x.titleExact ? -1 : 1;
        if (int o = descending(x.term.kind, y.term.kind)) return o;
        if (x.term.kind == K::Overbounds && y.term.kind == K::Overbounds)
            if (int o = descending(x.term.length, y.term.length)) return o;
        return tiebreak(x, y);
    }
    if (x.term.kind == K::Exact || y.term.kind == K::Exact) {
        if (x.term.kind != y.term.kind) return x.term.kind == K::Exact ? -1 : 1;
        return tiebreak(x, y);
    }
    if ((x.alias == AliasHit::Prefix) != (y.alias == AliasHit::Prefix))
        return x.alias == AliasHit::Prefix ? -1 : 1;
    if ((x.term.kind == K::Prefix) != (y.term.kind == K::Prefix)) return x.term.kind == K::Prefix ? -1 : 1;
    if (x.term.kind != K::None && y.term.kind != K::None) {
        if (x.term.kind == K::Prefix && y.term.kind == K::Prefix)
            if (int o = descending(x.frecency, y.frecency)) return o;
        int left = x.term.length, right = y.term.length;
        if (x.term.kind == K::Overbounds && y.term.kind == K::Overbounds && left != right &&
            (left >= kOverboundsFloor || right >= kOverboundsFloor))
            return descending(left, right);
        if (x.term.longOverbounds() != y.term.longOverbounds()) return x.term.longOverbounds() ? -1 : 1;
    }
    if (x.term.longOverbounds() && y.term.kind == K::None) return -1;
    if (y.term.longOverbounds() && x.term.kind == K::None) return 1;
    if (int o = descending(x.title, y.title)) return o;
    if (int o = descending(x.frecency, y.frecency)) return o;
    if (int o = descending(x.titlePrefix, y.titlePrefix)) return o;
    return collate(x, y);
}

}  // namespace ranking
