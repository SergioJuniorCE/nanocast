#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../src/ranking.h"

using namespace ranking;

static bool approx(double a, double b) { return std::fabs(a - b) < 1e-6 * (std::max)(1.0, b); }

static Candidate cand(long long title, const std::wstring* name, double fre = 1, TermHit term = {}) {
    return {title, false, false, term, fre, name};
}

static Candidate aliased(Candidate c, AliasHit hit, bool has = true) {
    c.alias = hit;
    c.hasAlias = has;
    return c;
}

int main() {
    const double t0 = 1'700'000'000;
    Table table;

    // One visit scores 101; it halves every ten days and never drops below 1.
    visit(table, L"app", L"co", t0);
    assert(approx(frecency(table[L"app"].anchor, t0), 101));
    assert(approx(frecency(table[L"app"].anchor, t0 + kHalfLife), 50.5));
    assert(frecency(table[L"app"].anchor, t0 + 1000 * kHalfLife) == 1);
    visit(table, L"app", L"co", t0);
    assert(approx(frecency(table[L"app"].anchor, t0), 201));

    // Terms: distinct, most recent last, at most three, and over-long ones ignored.
    for (auto t : {L"a", L"b", L"c", L"a"}) visit(table, L"app", t, t0);
    assert((table[L"app"].terms == std::vector<std::wstring>{L"b", L"c", L"a"}));
    visit(table, L"app", std::wstring(65, L'x'), t0);
    assert(table[L"app"].terms.back() == L"a");

    // Terms stop counting after the window.
    assert(recentTerms(table[L"app"], t0 + 1));
    assert(!recentTerms(table[L"app"], t0 + kTermWindow));

    // Round trip; an expired entry is dropped on load.
    visit(table, L"old", L"", t0 - 10000 * kHalfLife);
    wchar_t dir[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    std::wstring path = std::wstring(dir) + L"nanocast_ranking_test.tsv";
    assert(save(table, path));
    Table loaded = load(path, t0);
    DeleteFileW(path.c_str());
    assert(loaded.size() == 1 && loaded[L"app"].terms == table[L"app"].terms);
    assert(approx(loaded[L"app"].anchor, table[L"app"].anchor));

    // Term hits against the query.
    std::vector<std::wstring> terms{L"vis", L"code"};
    assert(termHit(&terms, L"code").kind == TermHit::Exact);
    assert(termHit(&terms, L"co").kind == TermHit::Prefix);
    assert(termHit(&terms, L"visual").kind == TermHit::Overbounds);
    assert(termHit(&terms, L"visualstudio").kind == TermHit::None);  // ran too far past "vis"
    assert(termHit(nullptr, L"code").kind == TermHit::None);

    std::wstring a = L"Alpha", b = L"Beta", i2 = L"Item 2", i10 = L"Item 10";
    // A better title match wins over usage...
    assert(compare(cand(9, &a), cand(6, &b, 500), 2) < 0);
    // ...but usage breaks a tie in the title score,
    assert(compare(cand(6, &a), cand(6, &b, 500), 2) > 0);
    // and the app last opened by exactly this query comes first.
    assert(compare(cand(6, &a, 101, {TermHit::Exact, 2}), cand(9, &b), 2) < 0);
    // Names collate numerically.
    assert(compare(cand(6, &i2), cand(6, &i10), 2) < 0);

    // Alias hits are measured on the folded alias.
    assert(aliasHit(L"vs", L"vs") == AliasHit::Exact);
    assert(aliasHit(L"vs", L"v") == AliasHit::Prefix);
    assert(aliasHit(L"vs", L"vscode") == AliasHit::None);
    assert(aliasHit(L"visual studio code", L"visual") == AliasHit::Prefix);

    // An exact alias outranks everything, even an exact title and an exact past term.
    Candidate strong = cand(LLONG_MAX, &b, 1000, {TermHit::Exact, 2});
    strong.titleExact = true;
    assert(compare(aliased(cand(6, &a), AliasHit::Exact), strong, 5) < 0);
    assert(compare(strong, aliased(cand(6, &a), AliasHit::Exact), 5) > 0);

    // An alias prefix sits after exact title/past term and before past-term prefixes and scores.
    Candidate prefix = aliased(cand(1, &a), AliasHit::Prefix);
    assert(compare(prefix, cand(9, &b, 500), 2) < 0);
    assert(compare(prefix, cand(9, &b, 500, {TermHit::Prefix, 4}), 2) < 0);
    assert(compare(prefix, cand(9, &b, 1, {TermHit::Exact, 2}), 2) > 0);
    Candidate exactTitle = cand(LLONG_MAX, &b);
    exactTitle.titleExact = true;
    assert(compare(prefix, exactTitle, 4) > 0);
    assert(compare(prefix, exactTitle, 3) < 0);  // the exact-title rule only applies past three characters

    // An entry with an alias wins a full tie, after frecency.
    assert(compare(aliased(cand(6, &a), AliasHit::None), cand(6, &b), 2) < 0);
    assert(compare(aliased(cand(6, &a), AliasHit::None), cand(6, &b, 2), 2) > 0);


    // The home view's Recent: opened keys newest first, never-opened ones left out.
    Table recent;
    recent[L"a"].openedAt = 10;
    recent[L"b"].openedAt = 30;
    recent[L"c"].openedAt = 20;
    recent[L"never"].anchor = 5;
    auto keys = mostRecent(recent);
    assert(keys.size() == 3 && *keys[0] == L"b" && *keys[1] == L"c" && *keys[2] == L"a");
    std::puts("ranking_test: all passed");
}
