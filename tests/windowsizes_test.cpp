#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/windowsizes.h"

using namespace windowsizes;

int main() {
    double number = 0;
    assert(parseNumber(L"42", number) && number == 42);
    assert(parseNumber(L"33.5", number) && number == 33.5);
    assert(parseNumber(L"0.25", number) && number == 0.25);
    assert(!parseNumber(L"", number));
    assert(!parseNumber(L"-1", number));
    assert(!parseNumber(L"1e3", number));
    assert(parseNumber(L"1.", number) && number == 1);
    assert(parseNumber(L".5", number) && number == 0.5);
    assert(!parseNumber(L"12abc", number));
    assert(!parseNumber(L"100001", number));

    Value value;
    assert(parseValue(L" 50% ", value) && value.percent && value.amount == 50);
    assert(parseValue(L"800", value) && !value.percent && value.amount == 800);
    assert(!parseValue(L"101%", value));
    assert(!parseValue(L"100001", value));
    assert(!parseValue(L"%", value));
    assert(!parseValue(L"", value));

    const wchar_t raw[] = L"Left=0%,0%,50%,100%\0"
                          L"Editor=10%, 10%, 80%, 80%\0"
                          L"Small=640,480\0"
                          L"Fraction=33.3%,50%\0"
                          L"; comment\0"
                          L"# comment\0"
                          L"Bad=1,2,3\0"
                          L"Zero=0,100\0"
                          L"TooBig=101%,50%\0"
                          L"Junk=10px,20\0"
                          L"Missing=50%\0"
                          L"=no name\0"
                          L"editor=duplicate ignored\0";
    auto presets = parseSection(std::wstring(raw, sizeof raw / sizeof raw[0] - 1));
    assert(presets.size() == 4);
    assert(presets[0].name == L"Left" && presets[0].id == L"windowsize:Left" && presets[0].hasPosition);
    assert(presets[0].x.amount == 0 && presets[0].width.amount == 50 && presets[0].width.percent);
    assert(presets[1].name == L"Editor" && presets[1].x.amount == 10 && presets[1].height.amount == 80);
    assert(presets[2].name == L"Small" && !presets[2].hasPosition && presets[2].width.amount == 640 &&
           !presets[2].width.percent);
    assert(presets[3].width.amount > 33.29 && presets[3].width.amount < 33.31 && presets[3].height.amount == 50);
    assert(parseSection(L"").empty());

    // Newline form works too.
    auto lines = parseSection(L"Full=0,0,100%,100%\nCentered=800,600\n");
    assert(lines.size() == 2 && lines[0].hasPosition && !lines[1].hasPosition);

    windowlayout::Rect work{100, 50, 1100, 650};  // 1000 x 600
    assert(resolve(presets[0], work) ==
           (windowlayout::Rect{100, 50, 600, 650}));
    assert(resolve(presets[1], work) ==
           (windowlayout::Rect{200, 110, 1000, 590}));
    assert(resolve(presets[2], work) ==
           (windowlayout::Rect{280, 110, 920, 590}));
    // Oversized pixel size clamps to the work area; off-edge positions slide inside.
    auto oversized = parseSection(L"Big=0,0,5000,5000")[0];
    assert(resolve(oversized, work) == work);
    auto edge = parseSection(L"Edge=90%,90%,50%,50%")[0];
    assert(resolve(edge, work) ==
           (windowlayout::Rect{600, 350, 1100, 650}));
    windowlayout::Rect empty{10, 10, 10, 20};
    assert(resolve(presets[0], empty) == empty);

    std::puts("windowsizes_test: all passed");
}
