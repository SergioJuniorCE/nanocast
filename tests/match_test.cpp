#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../src/match.h"

using namespace match;

static long long score(const wchar_t* q, const wchar_t* t) {
    auto o = match::match(text(q), text(t));
    return o ? o->value() : -1;
}

int main() {
    assert(normalized(L"Café") == L"cafe");
    assert(normalized(L"ＡＢＣ") == L"abc");
    assert(normalized(L"Ünïcödé") == L"unicode");

    assert(score(L"chrome", L"Chrome") == LLONG_MAX);
    assert(score(L"xyz", L"Google Chrome") == -1);
    assert(score(L"gc", L"Google Chrome") == 6);  // g at 0 (4) + word-start c (3) - gap (1)

    // A word start outscores the same letters mid-word.
    assert(score(L"code", L"Visual Studio Code") > score(L"code", L"Barcode"));
    // Camel humps count as word starts.
    assert(score(L"vsc", L"VisualStudioCode") == 8);
    assert(score(L"vsc", L"visualstudiocode") == 6);

    // A query separator with nothing to land on is skipped, not a miss.
    auto o = match::match(text(L"vs code"), text(L"VSCode"));
    assert(o && o->skipped == 1);

    assert(accepts(*match::match(text(L"gc"), text(L"Google Chrome")), 2));
    assert(!accepts(Outcome{false, 5, 0}, 6));

    std::puts("match_test: all passed");
}
