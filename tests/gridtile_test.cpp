#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include "../tinygui/gridtile.h"

static bool is(SIZE s, int w, int h) { return s.cx == w && s.cy == h; }
static bool rectIs(const RECT& r, int l, int t, int rr, int b) {
    return r.left == l && r.top == t && r.right == rr && r.bottom == b;
}

static HBITMAP solidBitmap(int w, int h, COLORREF color) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!bmp || !bits) return nullptr;
    int stride = (w * 3 + 3) & ~3;
    for (int y = 0; y < h; ++y) {
        BYTE* row = (BYTE*)bits + (size_t)y * stride;
        for (int x = 0; x < w; ++x) {
            row[x * 3] = GetBValue(color);
            row[x * 3 + 1] = GetGValue(color);
            row[x * 3 + 2] = GetRValue(color);
        }
    }
    return bmp;
}

int main() {
    using gridtile::contentBox;
    using gridtile::contentSize;
    using gridtile::fitImage;
    using gridtile::Inset;
    using gridtile::Fit;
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

    // Grid aspectRatio changes cell height; labels and the subtitle slot still follow.
    assert(is(tileSize(680, 5, 96, false, 16.0 / 9.0), 120, 92));   // cell 68, labels 24
    assert(is(tileSize(680, 5, 96, true, 16.0 / 9.0), 120, 108));
    assert(is(tileSize(680, 5, 96, false, 9.0 / 16.0), 120, 237));  // cell 213
    assert(is(tileSize(680, 5, 96, false, 4.0 / 3.0), 120, 114));   // cell 90
    assert(is(tileSize(680, 5, 96, false, 3.0 / 2.0), 120, 104));   // cell 80
    assert(is(tileSize(680, 5, 96, false, 2.0 / 3.0), 120, 204));   // cell 180
    assert(is(tileSize(680, 5, 96, false, 3.0 / 4.0), 120, 184));   // cell 160
    assert(is(tileSize(680, 5, 96, false, 0.0), 120, 144));         // invalid ratio falls back to square
    assert(is(tileSize(680, 5, 96, false, -2.0), 120, 144));
    assert(is(tileSize(1020, 5, 144, false, 16.0 / 9.0), 180, 137));  // 150%: cell 101, gap 9, title 27

    // Grid inset pads the tile content by a share of tile width; zero is the upstream default.
    assert(is(contentSize(120, 120, Inset::Zero), 120, 120));
    assert(is(contentSize(120, 120, Inset::Small), 100, 100));
    assert(is(contentSize(120, 120, Inset::Medium), 82, 82));
    assert(is(contentSize(120, 120, Inset::Large), 62, 62));
    assert(is(contentSize(120, 68, Inset::Small), 100, 48));
    assert(is(contentSize(120, 68, Inset::Medium), 82, 30));
    assert(is(contentSize(120, 68, Inset::Large), 62, 10));
    assert(rectIs(contentBox(RECT{100, 50, 220, 170}, Inset::Small), 110, 60, 210, 160));
    assert(rectIs(contentBox(RECT{100, 50, 220, 170}, Inset::Zero), 100, 50, 220, 170));

    // fit=contain letterboxes inside the content box; fit=fill covers it, centred and clipped.
    RECT box{0, 0, 100, 100};
    auto contain = fitImage(box, 200, 100, Fit::Contain);
    assert(contain.valid && rectIs(contain.src, 0, 0, 200, 100) && rectIs(contain.dst, 0, 25, 100, 75));
    auto cover = fitImage(box, 200, 100, Fit::Fill);
    assert(cover.valid && rectIs(cover.src, 0, 0, 200, 100) && rectIs(cover.dst, -50, 0, 150, 100));
    RECT wideBox{0, 0, 120, 68};
    auto containSquare = fitImage(wideBox, 100, 100, Fit::Contain);
    assert(rectIs(containSquare.dst, 26, 0, 94, 68));
    auto coverSquare = fitImage(wideBox, 100, 100, Fit::Fill);
    assert(rectIs(coverSquare.dst, 0, -26, 120, 94));
    assert(coverSquare.dst.left <= wideBox.left && coverSquare.dst.top <= wideBox.top &&
           coverSquare.dst.right >= wideBox.right && coverSquare.dst.bottom >= wideBox.bottom);
    assert(!fitImage(RECT{0, 0, 0, 10}, 100, 100, Fit::Contain).valid);
    assert(!fitImage(box, 0, 100, Fit::Fill).valid);

    // The selected tile carries a ring at its edge; an idle one is plain fill there.
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, 300, 340);
    HGDIOBJ old = SelectObject(mem, bmp);
    HFONT f = theme::font(14), g = theme::iconFont(28);
    gridtile::Fonts fonts{f, f, g};
    SIZE s = tileSize(680, 5, 96);
    gridtile::paintGridTile(mem, RECT{0, 0, s.cx, s.cy}, nullptr, L"Title", L"Sub", false, false, 96, fonts);
    gridtile::paintGridTile(mem, RECT{150, 0, 150 + s.cx, s.cy}, nullptr, L"Title", nullptr, true, false, 96, fonts);
    assert(GetPixel(mem, 0, 60) == gridtile::kCellFill);
    assert(GetPixel(mem, 150, 60) == gridtile::kRingColor);
    assert(GetPixel(mem, 150 + 4, 60) == theme::kSel);

    // Image fit, inset and rounded clipping, including a tile whose canvas origin is offset.
    const COLORREF green = RGB(0, 200, 0);
    HBITMAP img = solidBitmap(4, 4, green);
    assert(img);
    SIZE wide = tileSize(680, 5, 96, false, 16.0 / 9.0);
    gridtile::paintGridTile(mem, RECT{0, 100, wide.cx, 100 + wide.cy}, img, nullptr, nullptr, false, false, 96, fonts,
                            nullptr, 16.0 / 9.0, Fit::Contain, Inset::Zero);
    assert(GetPixel(mem, 10, 134) == gridtile::kCellFill);  // square image letterboxed in a wide cell
    assert(GetPixel(mem, 60, 134) == green);

    gridtile::paintGridTile(mem, RECT{0, 100, wide.cx, 100 + wide.cy}, img, nullptr, nullptr, false, false, 96, fonts,
                            nullptr, 16.0 / 9.0, Fit::Fill, Inset::Zero);
    assert(GetPixel(mem, 10, 134) == green);  // cover fills the whole wide content box
    assert(GetPixel(mem, 60, 134) == green);
    assert(GetPixel(mem, 0, 100) != green);   // rounded content clip keeps the cell corner clean

    gridtile::paintGridTile(mem, RECT{150, 100, 270, 100 + wide.cy}, img, nullptr, nullptr, false, false, 96, fonts,
                            nullptr, 16.0 / 9.0, Fit::Fill, Inset::Zero);
    assert(GetPixel(mem, 160, 134) == green);  // clip region follows the tile's canvas offset
    assert(GetPixel(mem, 150, 100) != green);

    gridtile::paintGridTile(mem, RECT{150, 200, 270, 320}, img, nullptr, nullptr, false, false, 96, fonts,
                            nullptr, 1.0, Fit::Fill, Inset::Small);
    assert(GetPixel(mem, 152, 260) == gridtile::kCellFill);  // 8% inset keeps the image off the cell edge
    assert(GetPixel(mem, 210, 260) == green);
    DeleteObject(img);

    SelectObject(mem, old);
    DeleteObject(f);
    DeleteObject(g);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    std::puts("gridtile tests passed");
    return 0;
}
