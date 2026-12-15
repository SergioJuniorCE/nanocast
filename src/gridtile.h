// One tile of an extension's <Grid>, drawn in the palette's style. Layout and keyboard movement live with
// the caller; this file only sizes and paints a tile. All numbers are at 96 dpi and scale with the monitor:
//
//   inset 16   palette edge to the first and last column (leftover pixels from the division go here too,
//              so a row is centred: x = (paletteWidth - (cols*w + (cols-1)*gap)) / 2 + col * (w + gap))
//   gap 12     between columns and between tile rows
//   columns    Grid `columns`, default 5, clamped to Raycast's 1..8. At 680 wide: 8 -> 70, 5 -> 120,
//              4 -> 153, 3 -> 208
//   cell       square, radius 10, fill RGB(34,34,38); hover fill kSel; selected fill kSel + 2 px ring kSub
//   image      fitted inside the cell minus 8% a side (at least 6), aspect kept, centred, never cropped;
//              decode it near the cell size, since AlphaBlend/StretchBlt scaling is coarse
//   no image   the theme icon font's Picture glyph (U+E8B9) in kFaint, centred, until one loads
//   labels     6 below the cell; title one line (18 high, subFont 14 px, kText), optional subtitle one line
//              (16 high, smallFont 12 px, kSub), both left-aligned with an end ellipsis
//   sections   a header slot of kHeader (28) above each grid section, as in the list; the first tile row
//              starts right under it, and a header after a tile row follows that row's gap
//   empty      the palette's existing empty panel (kEmpty 112, glyph and hint from emptyState())
#pragma once
#include <windows.h>
#include <algorithm>
#include "theme.h"
#include "ui.h"
#pragma comment(lib, "msimg32")

namespace gridtile {

inline constexpr int kInset = 16, kGap = 12, kDefaultColumns = 5, kMaxColumns = 8, kRadius = 10, kRing = 2,
                     kLabelGap = 6, kTitleH = 18, kSubtitleH = 16;
inline constexpr COLORREF kCellFill = theme::kFieldBg, kRingColor = theme::kSub;
inline constexpr wchar_t kPlaceholder = 0xE8B9;  // Picture, same code point in Fluent Icons and MDL2 Assets

// The palette's own fonts: subFont, smallFont and emptyIconFont, so a paint creates no font.
struct Fonts {
    HFONT title, subtitle, glyph, lead = nullptr;
};

inline int px(int v, int dpi) { return MulDiv(v, dpi, 96); }

// Width and height of one tile (cell plus labels). Rows of a section share the height, so pass
// subtitles = true when any tile in the section has one.
inline SIZE tileSize(int paletteWidth, int columns, int dpi, bool subtitles = false) {
    if (columns <= 0) columns = kDefaultColumns;
    columns = (std::min)(columns, kMaxColumns);
    int w = (paletteWidth - 2 * px(kInset, dpi) - (columns - 1) * px(kGap, dpi)) / columns;
    w = (std::max)(w, 0);
    int h = w + px(kLabelGap, dpi) + px(kTitleH, dpi) + (subtitles ? px(kSubtitleH, dpi) : 0);
    return {w, h};
}

// `tile` is the whole tile from tileSize(); the cell is its top square. Draws over the palette background.
inline void paintGridTile(HDC dc, const RECT& tile, HBITMAP image, const wchar_t* title, const wchar_t* subtitle,
                          bool selected, bool hover, int dpi, const Fonts& fonts,
                          const wchar_t* lead = nullptr /* text icon (often an emoji) drawn instead of the placeholder */) {
    int w = tile.right - tile.left;
    if (w <= 0) return;
    RECT cell{tile.left, tile.top, tile.right, tile.top + w};
    {
        ui::Canvas c(dc, cell, theme::kBg);
        COLORREF fill = selected || hover ? theme::kSel : kCellFill;
        c.shape(cell, px(kRadius, dpi), fill, kRingColor, selected ? px(kRing, dpi) : 0);
        int pad = (std::max)(px(6, dpi), w * 8 / 100);
        RECT box{cell.left + pad, cell.top + pad, cell.right - pad, cell.bottom - pad};
        int bw = box.right - box.left, bh = box.bottom - box.top;
        BITMAP bm{};
        HDC mem = image && GetObjectW(image, sizeof bm, &bm) && bm.bmWidth > 0 && bm.bmHeight > 0 && bw > 0
                      ? CreateCompatibleDC(c.dc)
                      : nullptr;
        if (mem) {
            int dw = bw, dh = bh;
            if ((long long)bm.bmWidth * bh > (long long)bm.bmHeight * bw)
                dh = (int)((long long)bm.bmHeight * bw / bm.bmWidth);
            else
                dw = (int)((long long)bm.bmWidth * bh / bm.bmHeight);
            int x = box.left + (bw - dw) / 2, y = box.top + (bh - dh) / 2;
            HGDIOBJ old = SelectObject(mem, image);
            if (bm.bmBitsPixel == 32) {  // premultiplied BGRA, as the palette's WIC decoder makes
                BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
                AlphaBlend(c.dc, x, y, dw, dh, mem, 0, 0, bm.bmWidth, bm.bmHeight, blend);
            } else {
                SetStretchBltMode(c.dc, HALFTONE);
                SetBrushOrgEx(c.dc, 0, 0, nullptr);
                StretchBlt(c.dc, x, y, dw, dh, mem, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
            }
            SelectObject(mem, old);
            DeleteDC(mem);
        } else {
            bool text = lead && *lead && fonts.lead;
            HGDIOBJ of = SelectObject(c.dc, text ? fonts.lead : fonts.glyph);
            SetTextColor(c.dc, text ? theme::kText : theme::kFaint);
            RECT g = cell;
            DrawTextW(c.dc, text ? lead : &kPlaceholder, text ? -1 : 1, &g, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
            SelectObject(c.dc, of);
        }
    }
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ of = SelectObject(dc, fonts.title);
    int y = cell.bottom + px(kLabelGap, dpi);
    if (title && *title) {
        SetTextColor(dc, theme::kText);
        RECT t{tile.left, y, tile.right, y + px(kTitleH, dpi)};
        DrawTextW(dc, title, -1, &t, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    y += px(kTitleH, dpi);
    if (subtitle && *subtitle && y < tile.bottom) {
        SelectObject(dc, fonts.subtitle);
        SetTextColor(dc, theme::kSub);
        RECT s{tile.left, y, tile.right, (std::min)(y + px(kSubtitleH, dpi), (int)tile.bottom)};
        DrawTextW(dc, subtitle, -1, &s, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    SelectObject(dc, of);
}

}  // namespace gridtile
