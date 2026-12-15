// One tile of an extension's <Grid>, drawn in the palette's style. Layout and keyboard movement live with
// the caller; this file only sizes and paints a tile. All numbers are at 96 dpi and scale with the monitor:
//
//   inset 16   palette edge to the first and last column (leftover pixels from the division go here too,
//              so a row is centred: x = (paletteWidth - (cols*w + (cols-1)*gap)) / 2 + col * (w + gap))
//   gap 12     between columns and between tile rows
//   columns    Grid `columns`, default 5, clamped to Raycast's 1..8. At 680 wide: 8 -> 70, 5 -> 120,
//              4 -> 153, 3 -> 208
//   cell       width above, height = width / Grid `aspectRatio` (square by default), radius 10, fill
//              RGB(34,34,38); hover fill kSel; selected fill kSel + 2 px ring kSub
//   content    Grid `inset` zero/sm/md/lg pads the cell by 0/8/16/24% of tile width; Grid `fit` contain
//              (default) letterboxes the image inside that box, fill scales to cover and centre-crops it
//   image      decode near the actual content box, since AlphaBlend/StretchBlt scaling is coarse
//   no image   the theme icon font's Picture glyph (U+E8B9) in kFaint, centred, until one loads
//   labels     6 below the cell; title one line (18 high, subFont 14 px, kText), optional subtitle one line
//              (16 high, smallFont 12 px, kSub), both left-aligned with an end ellipsis
//   sections   a header slot of kHeader (28) above each grid section, as in the list; the first tile row
//              starts right under it, and a header after a tile row follows that row's gap
//   empty      the palette's existing empty panel (kEmpty 112, glyph and hint from emptyState())
// Slate header: extracted from NanoCast for Windows, licensed under the GNU AGPL-3.0 (see LICENSE).
#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
#include "theme.h"
#include "ui.h"
#pragma comment(lib, "msimg32")

namespace gridtile {

inline constexpr int kInset = 16, kGap = 12, kDefaultColumns = 5, kMaxColumns = 8, kRadius = 10, kRing = 2,
                     kLabelGap = 6, kTitleH = 18, kSubtitleH = 16;
inline constexpr COLORREF kCellFill = theme::kFieldBg, kRingColor = theme::kSub;
inline constexpr wchar_t kPlaceholder = 0xE8B9;  // Picture, same code point in Fluent Icons and MDL2 Assets

// Raycast's Grid layout props, after upstream ExtensionGridLayout: aspectRatio is one ratio for the whole
// grid; fit=fill covers and centre-crops; inset pads the tile content by a share of its width.
enum class Fit { Contain, Fill };
enum class Inset { Zero, Small, Medium, Large };

inline double insetFraction(Inset inset) {
    switch (inset) {
    case Inset::Small: return 0.08;
    case Inset::Medium: return 0.16;
    case Inset::Large: return 0.24;
    case Inset::Zero: return 0.0;
    }
    return 0.0;
}

// The palette's own fonts: subFont, smallFont and emptyIconFont, so a paint creates no font.
struct Fonts {
    HFONT title, subtitle, glyph, lead = nullptr;
};

inline int px(int v, int dpi) { return MulDiv(v, dpi, 96); }

inline int cellHeight(int width, double aspectRatio) {
    if (!(aspectRatio > 0.0) || !std::isfinite(aspectRatio)) aspectRatio = 1.0;
    if (width <= 0) return 0;
    double height = width / aspectRatio;
    if (!(height > 0.0)) return 1;
    if (height > 1000000.0) height = 1000000.0;  // a near-zero ratio must not overflow the int rect
    return (std::max)(1, (int)std::lround(height));
}

// Width and height of one tile (cell plus labels). Rows of a section share the height, so pass
// subtitles = true when any tile in the section has one.
inline SIZE tileSize(int paletteWidth, int columns, int dpi, bool subtitles = false, double aspectRatio = 1.0) {
    if (columns <= 0) columns = kDefaultColumns;
    columns = (std::min)(columns, kMaxColumns);
    int w = (paletteWidth - 2 * px(kInset, dpi) - (columns - 1) * px(kGap, dpi)) / columns;
    w = (std::max)(w, 0);
    int h = cellHeight(w, aspectRatio) + px(kLabelGap, dpi) + px(kTitleH, dpi) + (subtitles ? px(kSubtitleH, dpi) : 0);
    return {w, h};
}

// The box an image sits in inside a cell: inset fraction of the width off every side.
inline RECT contentBox(const RECT& cell, Inset inset) {
    int w = (std::max)(0, (int)(cell.right - cell.left));
    int h = (std::max)(0, (int)(cell.bottom - cell.top));
    int pad = (int)std::lround(w * insetFraction(inset));
    pad = (std::min)(pad, (std::min)(w, h) / 2);
    return {cell.left + pad, cell.top + pad, cell.right - pad, cell.bottom - pad};
}

inline SIZE contentSize(int width, int height, Inset inset) {
    RECT box = contentBox(RECT{0, 0, width, height}, inset);
    return {box.right - box.left, box.bottom - box.top};
}

struct FitRects {
    bool valid = false;
    RECT src{};  // image pixels, 0,0..imageWidth,imageHeight for both fits
    RECT dst{};  // destination in cell coordinates; contain stays in the box, fill may overhang and clip
};

// Destination rect for contain (aspect fit inside box) or fill (aspect cover, clipped by the caller).
inline FitRects fitImage(const RECT& box, int imageWidth, int imageHeight, Fit fit) {
    FitRects out;
    int bw = box.right - box.left, bh = box.bottom - box.top;
    if (bw <= 0 || bh <= 0 || imageWidth <= 0 || imageHeight <= 0) return out;
    out.src = RECT{0, 0, imageWidth, imageHeight};
    bool wider = (long long)imageWidth * bh > (long long)imageHeight * bw;
    int dw = bw, dh = bh;
    if (fit == Fit::Fill) {
        if (wider)
            dw = (std::max)(1, (int)((long long)imageWidth * bh / imageHeight));
        else
            dh = (std::max)(1, (int)((long long)imageHeight * bw / imageWidth));
    } else {
        if (wider)
            dh = (std::max)(1, (int)((long long)imageHeight * bw / imageWidth));
        else
            dw = (std::max)(1, (int)((long long)imageWidth * bh / imageHeight));
    }
    int x = box.left + (bw - dw) / 2, y = box.top + (bh - dh) / 2;
    out.dst = RECT{x, y, x + dw, y + dh};
    out.valid = true;
    return out;
}

// `tile` is the whole tile from tileSize(); the cell is its top, height from aspectRatio. Draws over
// the palette background.
inline void paintGridTile(HDC dc, const RECT& tile, HBITMAP image, const wchar_t* title, const wchar_t* subtitle,
                          bool selected, bool hover, int dpi, const Fonts& fonts,
                          const wchar_t* lead = nullptr /* text icon (often an emoji) drawn instead of the placeholder */,
                          double aspectRatio = 1.0, Fit fit = Fit::Contain, Inset inset = Inset::Zero) {
    int w = tile.right - tile.left;
    if (w <= 0) return;
    RECT cell{tile.left, tile.top, tile.right, tile.top + cellHeight(w, aspectRatio)};
    {
        ui::Canvas c(dc, cell, theme::kBg);
        COLORREF fill = selected || hover ? theme::kSel : kCellFill;
        c.shape(cell, px(kRadius, dpi), fill, kRingColor, selected ? px(kRing, dpi) : 0);
        RECT box = contentBox(cell, inset);
        int bw = box.right - box.left, bh = box.bottom - box.top;
        BITMAP bm{};
        HDC mem = image && GetObjectW(image, sizeof bm, &bm) && bm.bmWidth > 0 && bm.bmHeight > 0 && bw > 0 && bh > 0
                      ? CreateCompatibleDC(c.dc)
                      : nullptr;
        if (mem) {
            FitRects rects = fitImage(box, bm.bmWidth, bm.bmHeight, fit);
            if (rects.valid) {
                int saved = SaveDC(c.dc);
                int radius = px(inset == Inset::Zero ? kRadius : 6, dpi);
                radius = (std::min)(radius, (std::min)(bw, bh) / 2);
                POINT org{};
                GetViewportOrgEx(c.dc, &org);
                HRGN clip = CreateRoundRectRgn(box.left + org.x, box.top + org.y, box.right + 1 + org.x,
                                               box.bottom + 1 + org.y, radius * 2, radius * 2);
                if (clip) SelectClipRgn(c.dc, clip);
                HGDIOBJ old = SelectObject(mem, image);
                int x = rects.dst.left, y = rects.dst.top, dw = rects.dst.right - rects.dst.left,
                    dh = rects.dst.bottom - rects.dst.top;
                if (bm.bmBitsPixel == 32) {  // premultiplied BGRA, as the palette's WIC decoder makes
                    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
                    AlphaBlend(c.dc, x, y, dw, dh, mem, 0, 0, bm.bmWidth, bm.bmHeight, blend);
                } else {
                    SetStretchBltMode(c.dc, HALFTONE);
                    SetBrushOrgEx(c.dc, 0, 0, nullptr);
                    StretchBlt(c.dc, x, y, dw, dh, mem, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
                }
                SelectObject(mem, old);
                if (clip) {
                    SelectClipRgn(c.dc, nullptr);
                    DeleteObject(clip);
                }
                RestoreDC(c.dc, saved);
            }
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
