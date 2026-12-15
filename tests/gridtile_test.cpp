#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../src/gridtile.h"

static bool is(SIZE s, int w, int h) { return s.cx == w && s.cy == h; }

int main() {
    using gridtile::tileSize;
    assert(is(tileSize(680, 5, 96), 120, 144));  // cell + 6 gap + 18 title
    assert(is(tileSize(680, 5, 96, true), 120, 160));
    assert(is(tileSize(680, 3, 96), 208, 232));
    assert(is(tileSize(680, 4, 96), 153, 177));
    assert(tileSize(680, 0, 96).cx == 120);   // unset columns mean Raycast's default of 5
    assert(tileSize(680, 20, 96).cx == 70);   // clamped to 8
    assert(tileSize(680, 1, 96).cx == 648);
    assert(is(tileSize(1020, 5, 144), 180, 216));  // 150%: every number scales
    assert(tileSize(10, 8, 96).cx == 0);      // too narrow never goes negative

    // The selected tile carries a ring at its edge; an idle one is plain fill there.
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, 300, 200);
    HGDIOBJ old = SelectObject(mem, bmp);
    HFONT f = theme::font(14), g = theme::iconFont(28);
    gridtile::Fonts fonts{f, f, g};
    SIZE s = tileSize(680, 5, 96);
    gridtile::paintGridTile(mem, RECT{0, 0, s.cx, s.cy}, nullptr, L"Title", L"Sub", false, false, 96, fonts);
    gridtile::paintGridTile(mem, RECT{150, 0, 150 + s.cx, s.cy}, nullptr, L"Title", nullptr, true, false, 96, fonts);
    assert(GetPixel(mem, 0, 60) == gridtile::kCellFill);
    assert(GetPixel(mem, 150, 60) == gridtile::kRingColor);
    assert(GetPixel(mem, 150 + 4, 60) == theme::kSel);
    SelectObject(mem, old);
    DeleteObject(f);
    DeleteObject(g);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    std::puts("gridtile tests passed");
    return 0;
}
