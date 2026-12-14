#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../src/calc.h"

static std::wstring display(const wchar_t* q) {
    auto r = calc::evaluate(q);
    return r ? r->display : L"<none>";
}

static void expect(const wchar_t* q, const wchar_t* want) {
    std::wstring got = display(q);
    if (got != want) {
        fwprintf(stderr, L"calc_test: %ls -> %ls, want %ls\n", q, got.c_str(), want);
        assert(false);
    }
}

int main() {
    // Upstream's CalcTests.arithmeticReadsEveryOperatorSpelling, the rows without units, bases or comparisons.
    expect(L"2+2", L"4");
    expect(L"5*7", L"35");
    expect(L"100/4", L"25");
    expect(L"2^10", L"1,024");
    expect(L"2^3^2", L"512");
    expect(L"2 + 2", L"4");
    expect(L"2**2", L"4");
    expect(L"2**3**2", L"512");
    expect(L"(5+2)*3", L"21");
    expect(L"5!", L"120");
    expect(L"3!!", L"720");
    expect(L"-5+3", L"-2");
    expect(L"-2^2", L"-4");
    expect(L"10/4", L"2.5");
    expect(L"1/3", L"0.3333333333");
    expect(L"2.5 * 4", L"10");
    expect(L"1,000 + 234", L"1,234");
    assert(calc::evaluate(L"-9007199254740992 + 0")->copy == L"-9007199254740992");
    assert(calc::evaluate(L"-0 * 1234")->copy == L"0");

    // Percent, remainder, spoken operators and implicit multiplication.
    expect(L"100 + 10%", L"110");
    expect(L"100 - 10%", L"90");
    expect(L"20% of 50", L"10");
    expect(L"12 % 5", L"2");
    expect(L"7 mod 4", L"3");
    expect(L"3 times 4 plus 1", L"13");
    expect(L"5 squared", L"25");
    expect(L"2x3", L"6");
    expect(L"2 x 3", L"6");
    expect(L"2(3+4)", L"14");
    expect(L"2pi", L"6.283185307");

    // Functions.
    expect(L"sqrt 16", L"4");
    expect(L"sqrt(16) + 1", L"5");
    expect(L"log2(8)", L"3");
    expect(L"max(3, 9, 4)", L"9");
    expect(L"round(3.14159, 2)", L"3.14");
    expect(L"gcd(12, 18)", L"6");
    expect(L"stddev(2, 4, 4, 4, 5, 5, 7, 9)", L"2.138089935");
    expect(L"1e3 + 1", L"1,001");
    expect(L"1000000 * 1000", L"1,000,000,000");

    // Not a calculation: these stay app searches.
    expect(L"42", L"<none>");
    expect(L"pi", L"<none>");
    expect(L"code", L"<none>");
    expect(L"7zip", L"<none>");
    expect(L"2+", L"<none>");
    expect(L"1/0", L"<none>");
    expect(L"x", L"<none>");
    expect(L"Steps Recorder", L"<none>");

    std::puts("calc_test: all passed");
}
