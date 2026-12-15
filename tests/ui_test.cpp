#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../tinygui/ui.h"

using K = std::vector<std::wstring>;

int main() {
    assert(ui::splitKeys(L"Ctrl+Alt+Space") == (K{L"Ctrl", L"Alt", L"Space"}));
    assert(ui::splitKeys(L"Delete") == (K{L"Delete"}));
    assert(ui::splitKeys(L"") == K{});
    assert(ui::splitKeys(L"Ctrl++") == (K{L"Ctrl", L"+"}));  // the plus key itself

    assert(ui::mix(RGB(0, 0, 0), RGB(200, 100, 50), 0.5) == RGB(100, 50, 25));
    assert(ui::packSurface(RGB(1, 2, 3), 144) >> 32 == 144);
    assert(ui::surfaceOf(ui::packSurface(RGB(1, 2, 3), 144)) == RGB(1, 2, 3));

    // The canvas fills a shape's inside exactly, leaves outside untouched and blends the rim.
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, 40, 40);
    HGDIOBJ old = SelectObject(mem, bmp);
    {
        ui::Canvas c(mem, RECT{0, 0, 40, 40}, RGB(0, 0, 0));
        c.shape(RECT{10, 10, 30, 30}, 10, RGB(255, 255, 255), RGB(255, 255, 255), 0);
    }
    assert(GetPixel(mem, 20, 20) == RGB(255, 255, 255));
    assert(GetPixel(mem, 2, 2) == RGB(0, 0, 0));
    assert(GetPixel(mem, 10, 10) == RGB(0, 0, 0));  // a circle leaves its bounding box's corner empty
    COLORREF rim = GetPixel(mem, 12, 13);
    assert(GetRValue(rim) > 0 && GetRValue(rim) < 255);  // anti-aliased, not stair-stepped
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    std::puts("ui tests passed");
    return 0;
}
