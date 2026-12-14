#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../src/userlists.h"

using namespace userlists;

static std::wstring section(std::initializer_list<std::wstring> lines) {
    std::wstring s;
    for (auto& line : lines) {
        s += line;
        s += L'\0';
    }
    return s;
}

int main() {
    // INI sections arrive NUL-separated from GetPrivateProfileSection; newline text also works.
    auto entries = parse(L" vs = Visual Studio Code \n; comment\n# comment\nbroken\nempty=\n=blank\n= \nkey=a=b\n");
    assert(entries.size() == 2);
    assert(entries[0].first == L"vs" && entries[0].second == L"Visual Studio Code");
    assert(entries[1].first == L"key" && entries[1].second == L"a=b");
    assert(parse(L"").empty());

    auto aliases = parseAliases(section({L"vs=Visual Studio Code", L"calc = Calculator"}));
    assert(aliases.size() == 2);
    assert(aliases[0].name == L"vs" && aliases[0].target == L"Visual Studio Code");
    assert(aliases[1].name == L"calc" && aliases[1].target == L"Calculator");

    // Favorites keep numeric key order, not file order.
    auto favorites = parseFavorites(section({L"10=Calculator", L"nope=Ignored", L"0=Ignored", L"2=Visual Studio Code",
                                             L"1=Terminal"}));
    assert((favorites == std::vector<std::wstring>{L"Terminal", L"Visual Studio Code", L"Calculator"}));
    assert(parseFavorites(L"").empty());

    struct TestApp {
        std::wstring name, id;
    };
    std::vector<TestApp> apps{{L"Visual Studio Code", L"code.id"}, {L"Calculator", L"calc.id"}};
    assert(resolve(apps, L"CODE.ID") == 0);
    assert(resolve(apps, L"visual studio code") == 0);
    assert(resolve(apps, L"Calculator") == 1);
    assert(resolve(apps, L"missing") == -1);
    assert(matches(apps[0], L"code.id"));
    assert(matches(apps[0], L"Visual Studio Code"));
    assert(!matches(apps[0], L"Calculator"));

    std::puts("userlists_test: all passed");
}
