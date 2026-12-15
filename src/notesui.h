// Notes window: a floating dark RichEdit editor with in-place Markdown styling.
// Created on first use and destroyed on close (msftedit.dll is loaded with it and freed after).
// AGPL-3.0, as Tinycast. Logic and storage live in notes.h; state lives for the window's lifetime only.
#pragma once
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <richedit.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <string>
#include <vector>
#include "idletrim.h"
#include "notes.h"
#include "theme.h"
#include "ui.h"
#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "shell32")
#pragma comment(lib, "comctl32")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "shcore")

namespace notesui {

inline constexpr COLORREF kBg = theme::kBg, kText = theme::kText, kSub = theme::kSub,
                          kMarker = RGB(100, 100, 110), kLink = RGB(122, 162, 247),
                          kCodeBg = theme::kFieldBg;
inline constexpr const wchar_t* kWindowClass = L"NanoCastNotes";
inline constexpr UINT_PTR kSaveTimer = 1;
inline constexpr UINT kDebounceMs = 300;

inline constexpr int kFmtBold = 101, kFmtItalic = 102, kFmtHeading = 103, kFmtList = 104,
                     kFmtChecklist = 105, kFmtCode = 106, kFmtLink = 107;
inline constexpr int kFmtCount = 7;
inline constexpr int kFmtIds[kFmtCount] = {kFmtBold, kFmtItalic, kFmtHeading, kFmtList,
                                           kFmtChecklist, kFmtCode, kFmtLink};
inline constexpr const wchar_t* kFmtLabels[kFmtCount] = {L"B", L"I", L"H", L"List", L"Checklist",
                                                         L"Code", L"Link"};
inline constexpr int kFmtWidths[kFmtCount] = {28, 28, 28, 46, 74, 50, 44};
inline constexpr int kFindEdit = 108, kFindPrev = 109, kFindNext = 110, kFindClose = 111, kFindLabel = 112;
inline constexpr int kRenameEdit = 113, kRenameOk = 114, kRenameCancel = 115;

struct State {
    HWND hwnd = nullptr, edit = nullptr;
    HWND fmt[kFmtCount]{};
    HWND findEdit = nullptr, findPrev = nullptr, findNext = nullptr, findClose = nullptr, findLabel = nullptr;
    HWND renameEdit = nullptr, renameOk = nullptr, renameCancel = nullptr;
    HMODULE richLib = nullptr;
    HBRUSH bgBrush = nullptr, fieldBrush = nullptr, markerBrush = nullptr;
    HPEN markerPen = nullptr, checkPen = nullptr;
    HFONT uiFont = nullptr;
    UINT dpi = 96;
    std::wstring id, source, styledSource;
    notes::Markdown md;
    std::vector<char> revealed;
    std::wstring findQuery;
    std::vector<notes::Range> findMatches;
    int findIndex = -1;
    bool findVisible = false, renameVisible = false;
    bool dirty = false, loading = false, styling = false, suppress = false, swallowChar = false;
};

inline State* g = nullptr;
inline bool g_classRegistered = false;
inline std::wstring g_dir, g_lastPath;
inline void (*g_searchHook)() = nullptr;

inline void configure(const std::wstring& dir, const std::wstring& lastPath) {
    g_dir = dir;
    g_lastPath = lastPath;
}

inline void setSearchHook(void (*hook)()) { g_searchHook = hook; }

inline int S(int v) { return MulDiv(v, (int)(g ? g->dpi : 96), 96); }

// ---- Text helpers --------------------------------------------------------

inline std::wstring normalizeNewlines(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\r') {
            out += L'\n';
            if (i + 1 < s.size() && s[i + 1] == L'\n') ++i;
        } else {
            out += s[i];
        }
    }
    return out;
}

// RichEdit stores paragraph marks as CR, one code unit each, so ranges line up with notes::parse.
inline std::wstring toEditText(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) out += c == L'\n' ? L'\r' : c;
    return out;
}

inline std::wstring editText() {
    if (!g || !g->edit) return L"";
    GETTEXTLENGTHEX tl{};
    tl.flags = GTL_DEFAULT;
    tl.codepage = 1200;
    int len = (int)SendMessageW(g->edit, EM_GETTEXTLENGTHEX, (WPARAM)&tl, 0);
    if (len < 0) len = 0;
    std::wstring buf((size_t)len + 1, L'\0');
    GETTEXTEX gt{};
    gt.cb = (DWORD)(buf.size() * sizeof(wchar_t));
    gt.flags = GT_DEFAULT;
    gt.codepage = 1200;
    int got = (int)SendMessageW(g->edit, EM_GETTEXTEX, (WPARAM)&gt, (LPARAM)buf.data());
    if (got < 0) got = 0;
    if ((size_t)got > buf.size()) got = (int)buf.size();
    buf.resize((size_t)got);
    return normalizeNewlines(buf);
}

inline void setEditText(const std::wstring& source) {
    std::wstring text = toEditText(source);
    SETTEXTEX st{};
    st.flags = ST_DEFAULT;
    st.codepage = 1200;
    SendMessageW(g->edit, EM_SETTEXTEX, (WPARAM)&st, (LPARAM)text.c_str());
}

inline notes::Range currentSelection() {
    CHARRANGE cr{0, 0};
    if (g && g->edit) SendMessageW(g->edit, EM_EXGETSEL, 0, (LPARAM)&cr);
    int a = (std::min)(cr.cpMin, cr.cpMax), b = (std::max)(cr.cpMin, cr.cpMax);
    return notes::rangeOf(a, b);
}

inline void selectRange(int start, int end) {
    CHARRANGE cr{(LONG)start, (LONG)end};
    SendMessageW(g->edit, EM_EXSETSEL, 0, (LPARAM)&cr);
}

// ---- Styling -------------------------------------------------------------

struct TextStyle {
    int dip = 15;
    bool bold = false, italic = false, strike = false, underline = false, mono = false;
    COLORREF color = kText, back = kBg;
};

inline TextStyle hiddenStyle() {
    TextStyle s;
    s.dip = 1;
    s.color = kBg;
    s.back = kBg;
    return s;
}

inline void applyCharFormat(int start, int end, const TextStyle& s) {
    if (end <= start || !g || !g->edit) return;
    selectRange(start, end);
    CHARFORMAT2W cf{};
    cf.cbSize = sizeof cf;
    cf.dwMask = CFM_FACE | CFM_SIZE | CFM_BOLD | CFM_ITALIC | CFM_STRIKEOUT | CFM_UNDERLINE | CFM_COLOR |
                CFM_BACKCOLOR;
    cf.dwEffects = (s.bold ? CFE_BOLD : 0) | (s.italic ? CFE_ITALIC : 0) | (s.strike ? CFE_STRIKEOUT : 0) |
                   (s.underline ? CFE_UNDERLINE : 0);
    cf.yHeight = (LONG)s.dip * 15;  // twips: 1 dip = 1/96 inch = 15 twips
    cf.crTextColor = s.color;
    cf.crBackColor = s.back;
    wcscpy_s(cf.szFaceName, LF_FACESIZE, s.mono ? L"Consolas" : theme::uiFace());
    SendMessageW(g->edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}

inline void applyParagraphIndent(int lineStart, int lineEnd, int indentDip) {
    if (!g || !g->edit || lineEnd <= lineStart) return;
    selectRange(lineStart, (std::min)(lineEnd, lineStart + 1));
    PARAFORMAT2 pf{};
    pf.cbSize = sizeof pf;
    pf.dwMask = PFM_STARTINDENT | PFM_OFFSET;
    pf.dxStartIndent = (LONG)indentDip * 15;
    pf.dxOffset = 0;
    SendMessageW(g->edit, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
}

inline void styleLine(int index) {
    const notes::Markdown& md = g->md;
    if (index < 0 || index >= (int)md.lines.size()) return;
    const notes::Line& line = md.lines[index];
    if (line.range.length <= 0) return;
    bool rev = index < (int)g->revealed.size() && g->revealed[index] != 0;

    int indent = 0;
    if (line.kind.isList()) indent = (line.level + 1) * 18;
    else if (line.kind.type == notes::LineKind::Type::Quote) indent = line.kind.quoteDepth * 16;
    applyParagraphIndent(line.range.location, line.range.end(), indent);

    TextStyle base;
    TextStyle marker = rev ? base : hiddenStyle();
    if (rev) marker.color = kMarker;
    std::vector<std::pair<notes::Range, TextStyle>> runs;

    switch (line.kind.type) {
    case notes::LineKind::Type::Heading: {
        int level = line.kind.headingLevel;
        base.dip = level <= 1 ? 26 : level == 2 ? 21 : 17;
        base.bold = true;
        if (line.markerRange) {
            TextStyle ms = rev ? base : hiddenStyle();
            if (rev) ms.color = kMarker;
            runs.push_back({*line.markerRange, ms});
        }
        break;
    }
    case notes::LineKind::Type::Quote:
        base.color = kSub;
        if (line.markerRange) {
            TextStyle ms = rev ? base : hiddenStyle();
            if (rev) ms.color = kMarker;
            runs.push_back({*line.markerRange, ms});
        }
        break;
    case notes::LineKind::Type::Bullet:
    case notes::LineKind::Type::Ordered:
    case notes::LineKind::Type::Task:
        if (line.markerRange) {
            TextStyle ms = base;
            if (line.kind.type == notes::LineKind::Type::Ordered) {
                ms.color = kSub;
            } else {
                // Keep the Markdown marker in place for layout, but paint the decoration over it.
                ms.color = kBg;
                ms.back = kBg;
            }
            runs.push_back({*line.markerRange, ms});
        }
        if (line.kind.type == notes::LineKind::Type::Task && line.kind.checked) {
            TextStyle cs = base;
            cs.color = kSub;
            cs.strike = true;
            runs.push_back({line.contentRange, cs});
        }
        break;
    case notes::LineKind::Type::Rule:
        if (!rev) base = hiddenStyle();
        else base.color = kSub;
        break;
    case notes::LineKind::Type::Table:
        base.mono = true;
        base.dip = 14;
        base.back = kCodeBg;
        break;
    case notes::LineKind::Type::FenceOpen:
    case notes::LineKind::Type::FenceClose:
        base.mono = true;
        base.dip = rev ? 13 : 1;
        base.back = kCodeBg;
        base.color = rev ? kSub : kBg;
        break;
    case notes::LineKind::Type::Code:
        base.mono = true;
        base.dip = 13;
        base.back = kCodeBg;
        break;
    default:
        break;
    }

    applyCharFormat(line.range.location, line.range.end(), base);
    for (auto& run : runs) applyCharFormat(run.first.location, run.first.end(), run.second);

    auto inlines = md.inlinesOf(line);
    for (size_t i = 0; i < inlines.size(); ++i) {
        const notes::Inline& span = inlines[i];
        bool bold = base.bold, italic = base.italic;
        for (auto& outer : inlines) {
            if (outer.range.location <= span.range.location && span.range.end() <= outer.range.end()) {
                if (outer.type == notes::Inline::Type::Strong ||
                    outer.type == notes::Inline::Type::StrongEmphasis)
                    bold = true;
                if (outer.type == notes::Inline::Type::Emphasis ||
                    outer.type == notes::Inline::Type::StrongEmphasis)
                    italic = true;
            }
        }
        TextStyle content = base;
        content.bold = bold;
        content.italic = italic;
        TextStyle markerStyle = hiddenStyle();
        if (rev) {
            markerStyle = content;
            markerStyle.color = kMarker;
            markerStyle.underline = false;
        }
        switch (span.type) {
        case notes::Inline::Type::Strong:
        case notes::Inline::Type::Emphasis:
        case notes::Inline::Type::StrongEmphasis:
            applyCharFormat(span.contentRange.location, span.contentRange.end(), content);
            break;
        case notes::Inline::Type::Strikethrough:
            content.strike = true;
            applyCharFormat(span.contentRange.location, span.contentRange.end(), content);
            break;
        case notes::Inline::Type::Code:
            content.mono = true;
            content.dip = base.mono ? base.dip : (std::min)(base.dip, 14);
            content.back = kCodeBg;
            applyCharFormat(span.contentRange.location, span.contentRange.end(), content);
            break;
        case notes::Inline::Type::Link:
        case notes::Inline::Type::Autolink:
            content.color = kLink;
            content.underline = true;
            applyCharFormat(span.contentRange.location, span.contentRange.end(), content);
            break;
        }
        for (auto& m : span.markerRanges) applyCharFormat(m.location, m.end(), markerStyle);
    }
}

inline void styleLines(const std::vector<char>& dirty) {
    if (!g || !g->edit) return;
    CHARRANGE saved{0, 0};
    SendMessageW(g->edit, EM_EXGETSEL, 0, (LPARAM)&saved);
    g->styling = true;
    SendMessageW(g->edit, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g->edit, EM_HIDESELECTION, TRUE, TRUE);
    for (size_t i = 0; i < dirty.size() && i < g->md.lines.size(); ++i)
        if (dirty[i]) styleLine((int)i);
    selectRange(saved.cpMin, saved.cpMax);
    SendMessageW(g->edit, EM_HIDESELECTION, FALSE, FALSE);
    SendMessageW(g->edit, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g->edit, nullptr, TRUE);
    g->styling = false;
}

inline std::vector<char> fullDirty() {
    return std::vector<char>(g ? g->md.lines.size() : 0, 1);
}

// ---- List decoration -----------------------------------------------------

inline int charPosX(int index) {
    LRESULT pos = SendMessageW(g->edit, EM_POSFROMCHAR, (WPARAM)index, 0);
    return (short)LOWORD(pos);
}

inline int charPosY(int index) {
    LRESULT pos = SendMessageW(g->edit, EM_POSFROMCHAR, (WPARAM)index, 0);
    return (short)HIWORD(pos);
}

inline bool checkboxRect(const notes::Line& line, RECT& out) {
    if (!g || !g->edit || !line.checkboxRange) return false;
    int x = charPosX(line.checkboxRange->location);
    int y = charPosY(line.range.location);
    int box = S(13), lineH = S(20);
    out = {x, y + (lineH - box) / 2, x + box, y + (lineH + box) / 2};
    return true;
}

inline void paintDecorations(HWND h) {
    if (!g || !g->edit || h != g->edit || g->styling || g->md.lines.empty()) return;
    RECT rc{};
    GetClientRect(h, &rc);
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    POINTL top{0, 0}, bottom{rc.right - 1, rc.bottom - 1};
    int firstChar = (int)SendMessageW(h, EM_CHARFROMPOS, 0, (LPARAM)&top);
    int lastChar = (int)SendMessageW(h, EM_CHARFROMPOS, 0, (LPARAM)&bottom);
    auto first = g->md.lineIndex(firstChar);
    auto last = g->md.lineIndex(lastChar);
    if (!first || !last) return;
    HDC dc = GetDC(h);
    if (!dc) return;
    int saved = SaveDC(dc);
    SetBkMode(dc, TRANSPARENT);
    int lineH = S(20);
    for (int i = *first; i <= *last && i < (int)g->md.lines.size(); ++i) {
        const notes::Line& line = g->md.lines[(size_t)i];
        if (line.kind.type == notes::LineKind::Type::Bullet) {
            int y = charPosY(line.range.location);
            int indent = line.range.location;
            while (indent < line.contentRange.location && notes::isSpaceOrTab(g->source[(size_t)indent])) ++indent;
            int x = charPosX(indent) + S(3);
            int radius = (std::max)(2, S(2));
            int cy = y + lineH / 2;
            HBRUSH oldBrush = (HBRUSH)SelectObject(dc, g->markerBrush);
            HPEN oldPen = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
            Ellipse(dc, x - radius, cy - radius, x + radius + 1, cy + radius + 1);
            SelectObject(dc, oldPen);
            SelectObject(dc, oldBrush);
        } else if (line.kind.type == notes::LineKind::Type::Task) {
            RECT box{};
            if (!checkboxRect(line, box)) continue;
            HBRUSH oldBrush = (HBRUSH)SelectObject(dc, line.kind.checked ? g->markerBrush : g->bgBrush);
            HPEN oldPen = (HPEN)SelectObject(dc, g->markerPen);
            RoundRect(dc, box.left, box.top, box.right, box.bottom, S(3), S(3));
            if (line.kind.checked) {
                SelectObject(dc, g->checkPen);
                POINT points[3] = {
                    {box.left + (box.right - box.left) / 4, box.top + (box.bottom - box.top) * 5 / 10},
                    {box.left + (box.right - box.left) * 4 / 10, box.top + (box.bottom - box.top) * 7 / 10},
                    {box.left + (box.right - box.left) * 3 / 4, box.top + (box.bottom - box.top) / 3},
                };
                Polyline(dc, points, 3);
            }
            SelectObject(dc, oldPen);
            SelectObject(dc, oldBrush);
        }
    }
    RestoreDC(dc, saved);
    ReleaseDC(h, dc);
}

// The edited lines and one on each side, widened over later lines whose kind or depth changed.
inline std::vector<char> dirtyScope(const std::wstring& oldSource, const notes::Markdown& oldMd,
                                    const std::wstring& newSource, const notes::Markdown& newMd) {
    int n = (int)newMd.lines.size();
    std::vector<char> dirty((size_t)n, 0);
    if (n == 0) return dirty;
    int oldLen = (int)oldSource.size(), newLen = (int)newSource.size();
    int prefix = 0, minLen = (std::min)(oldLen, newLen);
    while (prefix < minLen && oldSource[prefix] == newSource[prefix]) ++prefix;
    int suffix = 0;
    while (suffix < oldLen - prefix && suffix < newLen - prefix &&
           oldSource[oldLen - 1 - suffix] == newSource[newLen - 1 - suffix])
        ++suffix;
    notes::Range oldEdit = notes::rangeOf(prefix, oldLen - suffix);
    notes::Range newEdit = notes::rangeOf(prefix, newLen - suffix);
    auto oldLines = oldMd.lineIndexes(oldEdit);
    auto newLines = newMd.lineIndexes(newEdit);
    int lower = (std::max)(0, newLines.first - 1);
    int upper = (std::min)(n, (std::max)(newLines.second, newLines.first + 1) + 1);
    for (int i = lower; i < upper; ++i) dirty[(size_t)i] = 1;
    int delta = (newLines.second - newLines.first) - (oldLines.second - oldLines.first);

    bool fencesChanged = oldMd.fenceBlocks.size() != newMd.fenceBlocks.size();
    if (!fencesChanged) {
        for (size_t i = 0; i < oldMd.fenceBlocks.size(); ++i) {
            auto block = oldMd.fenceBlocks[i];
            if (block.first >= oldLines.second) {
                block.first += delta;
                block.second += delta;
            }
            if (block != newMd.fenceBlocks[i]) {
                fencesChanged = true;
                break;
            }
        }
    }
    if (fencesChanged) {
        for (int i = lower; i < n; ++i) dirty[(size_t)i] = 1;
        return dirty;
    }
    for (int index = upper; index < n; ++index) {
        int oldIndex = index - delta;
        bool same = oldIndex >= 0 && oldIndex < (int)oldMd.lines.size() &&
                    oldMd.lines[(size_t)oldIndex].kind == newMd.lines[(size_t)index].kind &&
                    oldMd.lines[(size_t)oldIndex].level == newMd.lines[(size_t)index].level;
        if (!same) {
            dirty[(size_t)index] = 1;
        } else if (!(newMd.lines[(size_t)index].kind.isList() ||
                     newMd.lines[(size_t)index].kind.type == notes::LineKind::Type::Blank)) {
            break;
        }
    }
    return dirty;
}

inline std::wstring activeTitle() {
    if (!g) return L"";
    std::wstring title = g->id.size() > 3 ? g->id.substr(0, g->id.size() - 3) : g->id;
    if (!notes::isUnnamed(title)) return title;
    auto first = notes::firstLine(g->source);
    return first ? *first : notes::displayName(title);
}

inline void updateTitle() {
    if (!g || !g->hwnd) return;
    SetWindowTextW(g->hwnd, activeTitle().c_str());
}

inline void refreshReveal() {
    if (!g || !g->edit || g->styling || g->loading) return;
    auto next = notes::revealedLines(currentSelection(), g->md, GetFocus() == g->edit);
    size_t n = (std::max)(g->revealed.size(), next.size());
    std::vector<char> dirty(g->md.lines.size(), 0);
    bool changed = false;
    for (size_t i = 0; i < n; ++i) {
        bool a = i < g->revealed.size() && g->revealed[i];
        bool b = i < next.size() && next[i];
        if (a != b) {
            changed = true;
            if (i < dirty.size()) dirty[i] = 1;
        }
    }
    if (!changed) return;
    g->revealed = std::move(next);
    styleLines(dirty);
}

inline void syncFromEdit() {
    if (!g || !g->edit || g->styling || g->loading || g->suppress) return;
    std::wstring text = editText();
    if (text == g->source) {
        refreshReveal();
        return;
    }
    notes::Markdown nextMd = notes::parse(text);
    auto nextRevealed = notes::revealedLines(currentSelection(), nextMd, GetFocus() == g->edit);
    auto dirty = dirtyScope(g->styledSource, g->md, text, nextMd);
    for (size_t i = 0; i < dirty.size(); ++i) {
        bool a = i < g->revealed.size() && g->revealed[i];
        bool b = i < nextRevealed.size() && nextRevealed[i];
        if (a != b) dirty[i] = 1;
    }
    g->source = text;
    g->md = std::move(nextMd);
    g->revealed = std::move(nextRevealed);
    styleLines(dirty);
    g->styledSource = g->source;
    g->dirty = true;
    SetTimer(g->hwnd, kSaveTimer, kDebounceMs, nullptr);
    updateTitle();
}

// ---- Persistence ---------------------------------------------------------

inline bool flush() {
    if (!g || !g->dirty) return true;
    if (g->id.empty()) return true;
    if (!notes::saveNote(g_dir, g->id, g->source)) return false;
    g->dirty = false;
    if (g->hwnd) KillTimer(g->hwnd, kSaveTimer);
    return true;
}

inline void saveLastId(const std::wstring& id) {
    if (g_lastPath.empty()) return;
    HANDLE file = CreateFileW(g_lastPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    std::string bytes;
    if (notes::wideToUtf8(id, bytes)) {
        DWORD wrote = 0;
        WriteFile(file, bytes.data(), (DWORD)bytes.size(), &wrote, nullptr);
    }
    CloseHandle(file);
}

inline std::wstring readLastId() {
    if (g_lastPath.empty()) return L"";
    std::string bytes;
    if (!notes::readBytes(g_lastPath, bytes, 1024)) return L"";
    std::wstring id;
    if (!notes::utf8ToWide(bytes, id) || !notes::validNoteId(id)) return L"";
    return id;
}

inline bool loadId(const std::wstring& id) {
    auto text = notes::readNote(g_dir, id);
    if (!text) return false;
    g->id = id;
    g->source = normalizeNewlines(*text);
    g->loading = true;
    setEditText(g->source);
    g->loading = false;
    g->md = notes::parse(g->source);
    g->styledSource = g->source;
    g->revealed.assign(g->md.lines.size(), 0);
    g->dirty = false;
    if (g->hwnd) KillTimer(g->hwnd, kSaveTimer);
    selectRange(0, 0);
    // Styling computes the revealed set for the caret line.
    auto revealed = notes::revealedLines({0, 0}, g->md, GetFocus() == g->edit);
    g->revealed = std::move(revealed);
    styleLines(fullDirty());
    saveLastId(id);
    updateTitle();
    return true;
}

// ---- Window lifecycle ----------------------------------------------------

inline std::wstring openableURL(const std::wstring& url) {
    std::wstring lower;
    lower.reserve(url.size());
    for (wchar_t c : url) lower += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    if (lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0 || lower.rfind(L"mailto:", 0) == 0)
        return url;
    return L"";
}

inline bool openLinkAt(int charIndex) {
    if (!g || charIndex < 0 || charIndex > (int)g->source.size()) return false;
    auto lineIndex = g->md.lineIndex(charIndex);
    if (!lineIndex) return false;
    const notes::Line& line = g->md.lines[(size_t)*lineIndex];
    for (auto& span : g->md.inlinesOf(line)) {
        std::wstring url;
        if (span.type == notes::Inline::Type::Link && span.contentRange.location <= charIndex &&
            charIndex < span.contentRange.end())
            url = span.destination;
        else if (span.type == notes::Inline::Type::Autolink && span.range.location <= charIndex &&
                 charIndex < span.range.end())
            url = g->md.units.substr((size_t)span.range.location, (size_t)span.range.length);
        else
            continue;
        url = openableURL(url);
        if (!url.empty()) {
            ShellExecuteW(g->hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return true;
        }
    }
    return false;
}

inline bool toggleTaskAt(int charIndex) {
    if (!g) return false;
    auto lineIndex = g->md.lineIndex(charIndex);
    if (!lineIndex) return false;
    const notes::Line& line = g->md.lines[(size_t)*lineIndex];
    if (line.kind.type != notes::LineKind::Type::Task || !line.checkboxRange) return false;
    if (charIndex < line.checkboxRange->location || charIndex >= line.checkboxRange->end()) return false;
    auto plan = notes::planToggleTask(g->source, *lineIndex, currentSelection());
    if (!plan) return false;
    g->suppress = true;
    selectRange(plan.range.location, plan.range.end());
    std::wstring replacement = toEditText(plan.replacement);
    SendMessageW(g->edit, EM_REPLACESEL, TRUE, (LPARAM)replacement.c_str());
    selectRange(plan.selection.location, plan.selection.end());
    g->suppress = false;
    syncFromEdit();
    return true;
}

inline bool applyPlan(const notes::EditPlan& plan) {
    if (!plan || !g || !g->edit) return false;
    g->suppress = true;
    selectRange(plan.range.location, plan.range.end());
    std::wstring replacement = toEditText(plan.replacement);
    SendMessageW(g->edit, EM_REPLACESEL, TRUE, (LPARAM)replacement.c_str());
    selectRange(plan.selection.location, plan.selection.end());
    g->suppress = false;
    syncFromEdit();
    return true;
}

inline void runFormatCommand(int id) {
    if (!g || !g->edit) return;
    SetFocus(g->edit);
    notes::Range sel = currentSelection();
    switch (id) {
    case kFmtBold: applyPlan(notes::planToggleInline(g->source, sel, notes::InlineStyle::Bold)); break;
    case kFmtItalic: applyPlan(notes::planToggleInline(g->source, sel, notes::InlineStyle::Italic)); break;
    case kFmtHeading: applyPlan(notes::planSetHeading(g->source, sel, 1)); break;
    case kFmtList: applyPlan(notes::planToggleList(g->source, sel, notes::ListStyle::Bullet)); break;
    case kFmtChecklist: applyPlan(notes::planToggleList(g->source, sel, notes::ListStyle::Task)); break;
    case kFmtCode: applyPlan(notes::planToggleInline(g->source, sel, notes::InlineStyle::Code)); break;
    case kFmtLink: applyPlan(notes::planToggleLink(g->source, sel)); break;
    default: break;
    }
}

// ---- Find bar ------------------------------------------------------------

inline void layoutEdit();
inline void cancelRename();

inline std::wstring controlText(HWND control) {
    if (!control) return L"";
    int n = GetWindowTextLengthW(control);
    if (n <= 0) return L"";
    std::wstring text((size_t)n + 1, L'\0');
    int got = GetWindowTextW(control, text.data(), n + 1);
    text.resize(got > 0 ? (size_t)got : 0);
    return text;
}

inline void updateFindLabel() {
    if (!g || !g->findLabel) return;
    std::wstring label;
    if (!g->findQuery.empty()) {
        size_t total = g->findMatches.size();
        if (total > 0 && g->findIndex >= 0 && g->findIndex < (int)total)
            label = std::to_wstring(g->findIndex + 1) + L"/" + std::to_wstring(total);
        else
            label = L"0/" + std::to_wstring(total);
    }
    SetWindowTextW(g->findLabel, label.c_str());
}

inline void selectFindMatch() {
    if (!g || g->findIndex < 0 || g->findIndex >= (int)g->findMatches.size()) return;
    notes::Range r = g->findMatches[(size_t)g->findIndex];
    selectRange(r.location, r.end());
    SendMessageW(g->edit, EM_SCROLLCARET, 0, 0);
    updateFindLabel();
}

inline void onFindChanged() {
    if (!g || !g->findEdit) return;
    g->findQuery = controlText(g->findEdit);
    g->findMatches = notes::findMatches(g->source, g->findQuery);
    if (g->findMatches.empty()) {
        g->findIndex = -1;
        updateFindLabel();
        return;
    }
    g->findIndex = notes::findNextIndex(g->findMatches, currentSelection().location, false);
    selectFindMatch();
}

inline void stepFind(bool backward) {
    if (!g || !g->findEdit) return;
    g->findQuery = controlText(g->findEdit);
    g->findMatches = notes::findMatches(g->source, g->findQuery);
    if (g->findMatches.empty()) {
        g->findIndex = -1;
        updateFindLabel();
        return;
    }
    int count = (int)g->findMatches.size();
    if (g->findIndex >= 0 && g->findIndex < count) {
        g->findIndex = backward ? (g->findIndex + count - 1) % count : (g->findIndex + 1) % count;
    } else {
        g->findIndex = notes::findNextIndex(g->findMatches, currentSelection().location, backward);
    }
    selectFindMatch();
}

inline void openFind() {
    if (!g || !g->findEdit) return;
    if (g->renameVisible) cancelRename();
    if (!g->findVisible) {
        g->findVisible = true;
        ShowWindow(g->findEdit, SW_SHOW);
        ShowWindow(g->findLabel, SW_SHOW);
        ShowWindow(g->findPrev, SW_SHOW);
        ShowWindow(g->findNext, SW_SHOW);
        ShowWindow(g->findClose, SW_SHOW);
        notes::Range sel = currentSelection();
        if (sel.length > 0 && sel.length <= 100) {
            std::wstring picked = g->source.substr((size_t)sel.location, (size_t)sel.length);
            if (picked.find(L'\n') == std::wstring::npos) SetWindowTextW(g->findEdit, picked.c_str());
        } else if (!g->findQuery.empty()) {
            SetWindowTextW(g->findEdit, g->findQuery.c_str());
        }
        layoutEdit();
    }
    SetFocus(g->findEdit);
    SendMessageW(g->findEdit, EM_SETSEL, 0, -1);
    onFindChanged();
}

inline void closeFind() {
    if (!g || !g->findVisible) return;
    g->findVisible = false;
    ShowWindow(g->findEdit, SW_HIDE);
    ShowWindow(g->findLabel, SW_HIDE);
    ShowWindow(g->findPrev, SW_HIDE);
    ShowWindow(g->findNext, SW_HIDE);
    ShowWindow(g->findClose, SW_HIDE);
    SetFocus(g->edit);
    layoutEdit();
}

// ---- Rename bar ----------------------------------------------------------

inline void confirmRename();
inline void cancelRename();

inline void openRename() {
    if (!g || !g->renameEdit) return;
    if (g->findVisible) closeFind();
    if (!g->renameVisible) {
        g->renameVisible = true;
        ShowWindow(g->renameEdit, SW_SHOW);
        ShowWindow(g->renameOk, SW_SHOW);
        ShowWindow(g->renameCancel, SW_SHOW);
        std::wstring title = g->id.size() > 3 ? g->id.substr(0, g->id.size() - 3) : g->id;
        SetWindowTextW(g->renameEdit, title.c_str());
        layoutEdit();
    }
    SetFocus(g->renameEdit);
    SendMessageW(g->renameEdit, EM_SETSEL, 0, -1);
}

inline void cancelRename() {
    if (!g || !g->renameVisible) return;
    g->renameVisible = false;
    ShowWindow(g->renameEdit, SW_HIDE);
    ShowWindow(g->renameOk, SW_HIDE);
    ShowWindow(g->renameCancel, SW_HIDE);
    SetFocus(g->edit);
    layoutEdit();
}

inline void confirmRename() {
    if (!g || !g->renameVisible) return;
    auto renamed = notes::renameNote(g_dir, g->id, controlText(g->renameEdit));
    if (!renamed) {
        MessageBoxW(g->hwnd, L"That title cannot be used, or the note could not be renamed.", L"NanoCast Notes",
                    MB_ICONWARNING | MB_OK);
        return;
    }
    if (*renamed != g->id) {
        g->id = *renamed;
        saveLastId(g->id);
        updateTitle();
    }
    cancelRename();
}

inline LRESULT CALLBACK renameProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (!g) return DefSubclassProc(h, m, w, l);
    if (m == WM_KEYDOWN) {
        if (w == VK_RETURN) {
            confirmRename();
            return 0;
        }
        if (w == VK_ESCAPE) {
            cancelRename();
            return 0;
        }
    } else if (m == WM_CHAR) {
        if (w == VK_RETURN || w == VK_ESCAPE) return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

inline void pastePlainText() {
    if (!g || !g->edit) return;
    std::wstring text;
    if (OpenClipboard(g->edit)) {
        if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
            if (auto p = (const wchar_t*)GlobalLock(data)) {
                text.assign(p, wcsnlen(p, GlobalSize(data) / sizeof(wchar_t)));
                GlobalUnlock(data);
            }
        }
        CloseClipboard();
    }
    if (text.empty()) return;
    text = normalizeNewlines(text);
    notes::Range sel = currentSelection();
    if (sel.length > 0) {
        auto link = notes::planPasteURL(g->source, sel, text);
        if (link && applyPlan(link)) return;
    }
    g->suppress = true;
    std::wstring edited = toEditText(text);
    SendMessageW(g->edit, EM_REPLACESEL, TRUE, (LPARAM)edited.c_str());
    g->suppress = false;
    syncFromEdit();
}

inline void openNotesFolder() {
    notes::ensureDirectory(g_dir);
    ShellExecuteW(nullptr, L"open", g_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

inline void closeRequested();
inline void newNote();

inline LRESULT CALLBACK findProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (!g) return DefSubclassProc(h, m, w, l);
    if (m == WM_KEYDOWN) {
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (w == VK_RETURN || w == VK_F3) {
            stepFind(shift);
            return 0;
        }
        if (w == VK_ESCAPE) {
            closeFind();
            return 0;
        }
    } else if (m == WM_CHAR) {
        if (w == VK_RETURN || w == VK_ESCAPE) return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

inline LRESULT CALLBACK editProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (!g) return DefSubclassProc(h, m, w, l);
    switch (m) {
    case WM_SETFOCUS:
    case WM_KILLFOCUS: {
        LRESULT result = DefSubclassProc(h, m, w, l);
        refreshReveal();
        return result;
    }
    case WM_CHAR:
        if (g->swallowChar) {
            g->swallowChar = false;
            if (w == VK_RETURN || w == VK_BACK || w == VK_TAB) return 0;
        }
        if (w == VK_ESCAPE) return 0;
        if (w < 0x20 && w != L'\t' && w != L'\r' && w != L'\n' && w != L'\b') return 0;
        if (w == L' ' && !(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) {
            notes::Range sel = currentSelection();
            if (sel.length == 0) {
                auto plan = notes::planTypedSpace(g->source, sel.location);
                if (plan && applyPlan(plan)) return 0;
            }
        }
        return DefSubclassProc(h, m, w, l);
    case WM_PAINT: {
        LRESULT result = DefSubclassProc(h, m, w, l);
        paintDecorations(h);
        return result;
    }
    case WM_PASTE:
        pastePlainText();
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        POINTL ptl{pt.x, pt.y};
        int index = (int)SendMessageW(h, EM_CHARFROMPOS, 0, (LPARAM)&ptl);
        if (index >= 0 && g) {
            auto lineIndex = g->md.lineIndex(index);
            if (lineIndex && g->md.lines[(size_t)*lineIndex].kind.type == notes::LineKind::Type::Task) {
                RECT box{};
                if (checkboxRect(g->md.lines[(size_t)*lineIndex], box) && PtInRect(&box, pt) &&
                    toggleTaskAt(g->md.lines[(size_t)*lineIndex].checkboxRange->location))
                    return 0;
            }
            if (toggleTaskAt(index)) return 0;
            if (openLinkAt(index)) return 0;
        }
        return DefSubclassProc(h, m, w, l);
    }
    case WM_KEYDOWN: {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        UINT vk = (UINT)w;
        auto selection = [&] { return currentSelection(); };
        if (ctrl && !shift && !alt) {
            switch (vk) {
            case 'N':
                newNote();
                return 0;
            case 'F':
                openFind();
                return 0;
            case 'P':
                if (g_searchHook) g_searchHook();
                return 0;
            case 'O':
                openNotesFolder();
                return 0;
            case 'W':
                closeRequested();
                return 0;
            case 'B':
                applyPlan(notes::planToggleInline(g->source, selection(), notes::InlineStyle::Bold));
                return 0;
            case 'I':
                applyPlan(notes::planToggleInline(g->source, selection(), notes::InlineStyle::Italic));
                return 0;
            case 'E':
                applyPlan(notes::planToggleInline(g->source, selection(), notes::InlineStyle::Code));
                return 0;
            case 'K':
                applyPlan(notes::planToggleLink(g->source, selection()));
                return 0;
            case 'Z':
                SendMessageW(h, WM_UNDO, 0, 0);
                syncFromEdit();
                return 0;
            case 'Y':
                SendMessageW(h, EM_REDO, 0, 0);
                syncFromEdit();
                return 0;
            default: break;
            }
        } else if (ctrl && shift && !alt) {
            switch (vk) {
            case 'R':
                openRename();
                return 0;
            case 'Z':
                SendMessageW(h, EM_REDO, 0, 0);
                syncFromEdit();
                return 0;
            case 'X':
                applyPlan(notes::planToggleInline(g->source, selection(), notes::InlineStyle::Strikethrough));
                return 0;
            case 'B':
                applyPlan(notes::planToggleQuote(g->source, selection()));
                return 0;
            case '7':
                applyPlan(notes::planToggleList(g->source, selection(), notes::ListStyle::Ordered));
                return 0;
            case '8':
                applyPlan(notes::planToggleList(g->source, selection(), notes::ListStyle::Bullet));
                return 0;
            case '9':
                applyPlan(notes::planToggleList(g->source, selection(), notes::ListStyle::Task));
                return 0;
            default: break;
            }
        } else if (ctrl && alt && !shift) {
            switch (vk) {
            case '1': applyPlan(notes::planSetHeading(g->source, selection(), 1)); return 0;
            case '2': applyPlan(notes::planSetHeading(g->source, selection(), 2)); return 0;
            case '3': applyPlan(notes::planSetHeading(g->source, selection(), 3)); return 0;
            case '0': applyPlan(notes::planSetHeading(g->source, selection(), 0)); return 0;
            case 'C': applyPlan(notes::planToggleCodeBlock(g->source, selection())); return 0;
            default: break;
            }
        }
        if (vk == VK_ESCAPE && !ctrl && !alt) {
            if (g->findVisible) closeFind();
            else closeRequested();
            return 0;
        }
        if (vk == VK_F3 && !ctrl && !alt && g->findVisible) {
            stepFind(shift);
            return 0;
        }
        if (vk == VK_TAB && !ctrl && !alt) {
            auto sel = selection();
            auto plan = shift ? notes::planOutdent(g->source, sel) : notes::planIndent(g->source, sel);
            if (plan) applyPlan(plan);
            g->swallowChar = true;
            return 0;
        }
        if (vk == VK_RETURN && !ctrl && !alt && !shift) {
            notes::Range sel = selection();
            if (sel.length == 0) {
                auto plan = notes::planNewline(g->source, sel.location);
                if (plan) {
                    applyPlan(plan);
                    g->swallowChar = true;
                    return 0;
                }
            }
        }
        if (vk == VK_BACK && !ctrl && !alt && !shift) {
            notes::Range sel = selection();
            if (sel.length == 0) {
                auto plan = notes::planDeleteBackward(g->source, sel.location);
                if (plan) {
                    applyPlan(plan);
                    g->swallowChar = true;
                    return 0;
                }
            }
        }
        return DefSubclassProc(h, m, w, l);
    }
    default:
        return DefSubclassProc(h, m, w, l);
    }
}

inline void layoutEdit() {
    if (!g || !g->hwnd || !g->edit) return;
    RECT rc{};
    GetClientRect(g->hwnd, &rc);
    int mx = S(16), my = S(8), mb = S(14), barH = S(24), gap = S(4);
    int x = mx;
    for (int i = 0; i < kFmtCount; ++i) {
        if (g->fmt[i]) MoveWindow(g->fmt[i], x, my, S(kFmtWidths[i]), barH, TRUE);
        x += S(kFmtWidths[i]) + gap;
    }
    int w = (std::max)(0, (int)(rc.right - rc.left) - mx * 2);
    int top = my + barH + S(8);
    if (g->findVisible) {
        int findY = my + barH + gap;
        int countW = S(46), prevW = S(44), nextW = S(44), closeW = S(28);
        int editW = (std::max)(S(60), w - countW - prevW - nextW - closeW - gap * 4);
        int fx = mx;
        if (g->findEdit) MoveWindow(g->findEdit, fx, findY, editW, barH, TRUE);
        fx += editW + gap;
        if (g->findLabel) MoveWindow(g->findLabel, fx, findY, countW, barH, TRUE);
        fx += countW + gap;
        if (g->findPrev) MoveWindow(g->findPrev, fx, findY, prevW, barH, TRUE);
        fx += prevW + gap;
        if (g->findNext) MoveWindow(g->findNext, fx, findY, nextW, barH, TRUE);
        fx += nextW + gap;
        if (g->findClose) MoveWindow(g->findClose, fx, findY, closeW, barH, TRUE);
        top = findY + barH + S(8);
    } else if (g->renameVisible) {
        int renameY = my + barH + gap;
        int okW = S(44), cancelW = S(56);
        int editW = (std::max)(S(60), w - okW - cancelW - gap * 2);
        int rx = mx;
        if (g->renameEdit) MoveWindow(g->renameEdit, rx, renameY, editW, barH, TRUE);
        rx += editW + gap;
        if (g->renameOk) MoveWindow(g->renameOk, rx, renameY, okW, barH, TRUE);
        rx += okW + gap;
        if (g->renameCancel) MoveWindow(g->renameCancel, rx, renameY, cancelW, barH, TRUE);
        top = renameY + barH + S(8);
    }
    int h = (std::max)(0, (int)(rc.bottom - rc.top) - top - mb);
    MoveWindow(g->edit, mx, top, w, h, TRUE);
}

inline void unregisterIfClosed() {
    if (!g && g_classRegistered) {
        UnregisterClassW(kWindowClass, GetModuleHandleW(nullptr));
        g_classRegistered = false;
    }
}

inline void closeRequested() {
    if (!g || !g->hwnd) return;
    if (!flush()) {
        if (MessageBoxW(g->hwnd, L"This note could not be saved. Close anyway and lose the last changes?",
                        L"NanoCast Notes", MB_OKCANCEL | MB_ICONWARNING) != IDOK)
            return;
    }
    HWND h = g->hwnd;
    DestroyWindow(h);
    unregisterIfClosed();
    idletrim::release();
}

inline LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE:
        layoutEdit();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = (MINMAXINFO*)l;
        info->ptMinTrackSize.x = S(360);
        info->ptMinTrackSize.y = S(180);
        return 0;
    }
    case WM_DPICHANGED: {
        if (g) g->dpi = HIWORD(w);
        RECT* suggested = (RECT*)l;
        if (suggested) SetWindowPos(h, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                                    suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        layoutEdit();
        return 0;
    }
    case WM_TIMER:
        if (w == kSaveTimer) {
            KillTimer(h, kSaveTimer);
            if (!flush()) {
                // Keep it dirty for the next edit or the close prompt.
                g->dirty = true;
            }
        }
        return 0;
    case WM_CTLCOLORBTN: {
        HDC dc = (HDC)w;
        if (g) {
            SetTextColor(dc, kText);
            SetBkColor(dc, kBg);
            return (LRESULT)g->bgBrush;
        }
        break;
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)w;
        if (g) {
            SetTextColor(dc, kText);
            SetBkColor(dc, theme::kFieldBg);
            if (g->fieldBrush) return (LRESULT)g->fieldBrush;
        }
        break;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)w;
        if (g) {
            SetTextColor(dc, kSub);
            SetBkColor(dc, kBg);
            return (LRESULT)g->bgBrush;
        }
        break;
    }
    case WM_COMMAND:
        if (HIWORD(w) == EN_CHANGE && LOWORD(w) == kFindEdit && g) {
            onFindChanged();
            return 0;
        }
        if (HIWORD(w) == BN_CLICKED) {
            int id = LOWORD(w);
            if (id == kFindPrev) {
                stepFind(true);
                return 0;
            }
            if (id == kFindNext) {
                stepFind(false);
                return 0;
            }
            if (id == kFindClose) {
                closeFind();
                return 0;
            }
            if (id == kRenameOk) {
                confirmRename();
                return 0;
            }
            if (id == kRenameCancel) {
                cancelRename();
                return 0;
            }
            for (int fmtId : kFmtIds)
                if (id == fmtId) {
                    runFormatCommand(id);
                    return 0;
                }
        }
        if (LOWORD(w) == 1 && HIWORD(w) == EN_CHANGE && g && !g->styling && !g->loading && !g->suppress)
            syncFromEdit();
        if (LOWORD(w) == 1 && HIWORD(w) == EN_SELCHANGE && g && !g->styling && !g->loading) refreshReveal();
        return 0;
    case WM_NOTIFY: {
        auto* hdr = (NMHDR*)l;
        if (hdr && hdr->idFrom == 1 && hdr->code == EN_SELCHANGE && g && !g->styling && !g->loading)
            refreshReveal();
        return 0;
    }
    case WM_SETFOCUS:
        if (g && g->edit) SetFocus(g->edit);
        return 0;
    case WM_CLOSE:
        closeRequested();
        return 0;
    case WM_ENDSESSION:
        if (w) flush();
        return 0;
    case WM_DESTROY: {
        if (!g) return 0;
        if (g->hwnd) KillTimer(g->hwnd, kSaveTimer);
        flush();
        State* state = g;
        g = nullptr;
        if (state->edit && IsWindow(state->edit)) DestroyWindow(state->edit);
        if (state->richLib) FreeLibrary(state->richLib);
        if (state->bgBrush) DeleteObject(state->bgBrush);
        if (state->fieldBrush) DeleteObject(state->fieldBrush);
        if (state->markerBrush) DeleteObject(state->markerBrush);
        if (state->markerPen) DeleteObject(state->markerPen);
        if (state->checkPen) DeleteObject(state->checkPen);
        if (state->uiFont) DeleteObject(state->uiFont);
        delete state;
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

inline bool ensureWindow() {
    if (g) return true;
    auto* state = new State;
    state->richLib = LoadLibraryW(L"msftedit.dll");
    if (!state->richLib) {
        delete state;
        return false;
    }
    state->bgBrush = CreateSolidBrush(kBg);
    state->fieldBrush = CreateSolidBrush(theme::kFieldBg);
    state->markerBrush = CreateSolidBrush(kSub);
    state->markerPen = CreatePen(PS_SOLID, 1, kSub);
    state->checkPen = CreatePen(PS_SOLID, (std::max)(1, S(2)), kBg);
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!g_classRegistered) {
        WNDCLASSEXW wc{sizeof wc};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = wndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = state->bgBrush;
        wc.lpszClassName = kWindowClass;
        wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
        wc.hIconSm = wc.hIcon;
        if (!RegisterClassExW(&wc)) {
            DeleteObject(state->bgBrush);
            FreeLibrary(state->richLib);
            delete state;
            return false;
        }
        g_classRegistered = true;
    }
    g = state;
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    state->dpi = dpiX;
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(monitor, &mi);
    int width = S(440), height = S(240);
    int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2;
    int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - height) / 2;
    state->hwnd = CreateWindowExW(WS_EX_TOPMOST, kWindowClass, L"NanoCast Notes", WS_OVERLAPPEDWINDOW, x, y, width,
                                  height, nullptr, nullptr, inst, nullptr);
    if (!state->hwnd) {
        if (g_classRegistered) {
            UnregisterClassW(kWindowClass, inst);
            g_classRegistered = false;
        }
        DeleteObject(state->bgBrush);
        FreeLibrary(state->richLib);
        delete state;
        g = nullptr;
        return false;
    }
    ui::frame(state->hwnd);
    state->edit = CreateWindowExW(0, MSFTEDIT_CLASS, L"",
                                  WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_NOHIDESEL |
                                      ES_AUTOVSCROLL | ES_WANTRETURN,
                                  0, 0, 10, 10, state->hwnd, (HMENU)1, inst, nullptr);
    if (!state->edit) {
        DestroyWindow(state->hwnd);
        return false;
    }
    state->uiFont = theme::font((int)S(12));
    for (int i = 0; i < kFmtCount; ++i) {
        state->fmt[i] = CreateWindowExW(0, L"BUTTON", kFmtLabels[i],
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10, state->hwnd,
                                        (HMENU)(INT_PTR)kFmtIds[i], inst, nullptr);
        if (state->fmt[i] && state->uiFont) SendMessageW(state->fmt[i], WM_SETFONT, (WPARAM)state->uiFont, FALSE);
    }
    state->findEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                      WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 10, 10, state->hwnd,
                                      (HMENU)(INT_PTR)kFindEdit, inst, nullptr);
    state->findLabel = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_LEFT | SS_CENTERIMAGE, 0, 0, 10, 10,
                                       state->hwnd, (HMENU)(INT_PTR)kFindLabel, inst, nullptr);
    state->findPrev = CreateWindowExW(0, L"BUTTON", L"Prev", WS_CHILD | BS_PUSHBUTTON, 0, 0, 10, 10, state->hwnd,
                                      (HMENU)(INT_PTR)kFindPrev, inst, nullptr);
    state->findNext = CreateWindowExW(0, L"BUTTON", L"Next", WS_CHILD | BS_PUSHBUTTON, 0, 0, 10, 10, state->hwnd,
                                      (HMENU)(INT_PTR)kFindNext, inst, nullptr);
    state->findClose = CreateWindowExW(0, L"BUTTON", L"x", WS_CHILD | BS_PUSHBUTTON, 0, 0, 10, 10, state->hwnd,
                                       (HMENU)(INT_PTR)kFindClose, inst, nullptr);
    state->renameEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                        WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 10, 10, state->hwnd,
                                        (HMENU)(INT_PTR)kRenameEdit, inst, nullptr);
    state->renameOk = CreateWindowExW(0, L"BUTTON", L"Rename", WS_CHILD | BS_PUSHBUTTON, 0, 0, 10, 10, state->hwnd,
                                      (HMENU)(INT_PTR)kRenameOk, inst, nullptr);
    state->renameCancel = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | BS_PUSHBUTTON, 0, 0, 10, 10,
                                          state->hwnd, (HMENU)(INT_PTR)kRenameCancel, inst, nullptr);
    for (HWND control : {state->findEdit, state->findLabel, state->findPrev, state->findNext, state->findClose,
                         state->renameEdit, state->renameOk, state->renameCancel})
        if (control && state->uiFont) SendMessageW(control, WM_SETFONT, (WPARAM)state->uiFont, FALSE);
    if (state->findEdit) SetWindowSubclass(state->findEdit, findProc, 2, 0);
    if (state->renameEdit) SetWindowSubclass(state->renameEdit, renameProc, 3, 0);
    SetWindowSubclass(state->edit, editProc, 1, 0);
    ui::darkScrollbars(state->edit);
    SendMessageW(state->edit, EM_SETBKGNDCOLOR, 0, (LPARAM)kBg);
    SendMessageW(state->edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
    TextStyle base;
    CHARFORMAT2W cf{};
    cf.cbSize = sizeof cf;
    cf.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_BACKCOLOR;
    cf.yHeight = (LONG)base.dip * 15;
    cf.crTextColor = kText;
    cf.crBackColor = kBg;
    wcscpy_s(cf.szFaceName, LF_FACESIZE, theme::uiFace());
    SendMessageW(state->edit, EM_SETCHARFORMAT, SCF_DEFAULT, (LPARAM)&cf);
    layoutEdit();
    return true;
}

inline void showWindow() {
    if (!g) return;
    ShowWindow(g->hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(g->hwnd);
    SetFocus(g->edit);
}

inline void newNote() {
    bool wasOpen = g != nullptr;
    if (!ensureWindow()) return;
    if (!flush()) {
        MessageBoxW(g->hwnd, L"This note could not be saved. Check that the notes folder is writable.",
                    L"NanoCast Notes", MB_ICONWARNING | MB_OK);
        return;
    }
    auto doc = notes::createNote(g_dir);
    if (!doc || !loadId(doc->id)) {
        if (!wasOpen && g && g->hwnd) {
            DestroyWindow(g->hwnd);
            unregisterIfClosed();
        }
        return;
    }
    showWindow();
    // New notes start in the editor at the top.
    selectRange(0, 0);
    refreshReveal();
}

inline void openLast() {
    if (g) {
        if (g->hwnd) {
            ShowWindow(g->hwnd, SW_SHOW);
            SetForegroundWindow(g->hwnd);
            SetFocus(g->edit);
        }
        return;
    }
    auto summaries = notes::list(g_dir);
    std::wstring last = readLastId(), id;
    for (auto& summary : summaries)
        if (summary.id == last) {
            id = summary.id;
            break;
        }
    if (id.empty() && !summaries.empty()) id = summaries.front().id;
    if (!ensureWindow()) return;
    if (id.empty()) {
        auto doc = notes::createNote(g_dir);
        if (!doc) {
            if (g && g->hwnd) {
                DestroyWindow(g->hwnd);
                unregisterIfClosed();
            }
            return;
        }
        id = doc->id;
    }
    if (!loadId(id)) {
        if (g && g->hwnd) {
            DestroyWindow(g->hwnd);
            unregisterIfClosed();
        }
        return;
    }
    showWindow();
}

inline void openNote(const std::wstring& id) {
    if (!notes::validNoteId(id)) return;
    bool wasOpen = g != nullptr;
    if (!ensureWindow()) return;
    if (g->id == id) {
        flush();
        showWindow();
        return;
    }
    if (!flush()) {
        MessageBoxW(g->hwnd, L"This note could not be saved. Check that the notes folder is writable.",
                    L"NanoCast Notes", MB_ICONWARNING | MB_OK);
        if (!wasOpen && g && g->hwnd) {
            DestroyWindow(g->hwnd);
            unregisterIfClosed();
        }
        return;
    }
    if (!loadId(id)) {
        if (!wasOpen && g && g->hwnd) {
            DestroyWindow(g->hwnd);
            unregisterIfClosed();
        }
        return;
    }
    showWindow();
}

}  // namespace notesui
