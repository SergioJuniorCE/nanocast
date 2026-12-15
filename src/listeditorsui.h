// Aliases and Quicklinks editor window: two tabs, report ListView, inline fields, validation.
// Created when opened and destroyed on close. AGPL-3.0, as Tinycast. Logic lives in listeditors.h.
#pragma once
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <string>
#include <vector>
#include "listeditors.h"
#include "quicklinks.h"
#include "theme.h"
#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "shell32")
#pragma comment(lib, "comctl32")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "shcore")

namespace listeditorsui {

inline constexpr const wchar_t* kWindowClass = L"TinycastListEditors";
inline constexpr int kIdTab = 1000, kIdList = 1001, kIdAdd = 1002, kIdEdit = 1003, kIdRemove = 1004,
                     kIdOpen = 1005, kIdNameLabel = 1006, kIdName = 1007, kIdTargetLabel = 1008,
                     kIdTargetEdit = 1009, kIdTargetCombo = 1010, kIdHint = 1011, kIdStatus = 1012,
                     kIdSave = 1013, kIdCancel = 1014;

using ApplyHook = void (*)();
using TargetsHook = std::vector<std::wstring> (*)();

struct State {
    HWND hwnd = nullptr, tab = nullptr, list = nullptr;
    HWND addBtn = nullptr, editBtn = nullptr, removeBtn = nullptr, openBtn = nullptr;
    HWND nameLabel = nullptr, nameEdit = nullptr, targetLabel = nullptr, targetEdit = nullptr, targetCombo = nullptr;
    HWND hint = nullptr, status = nullptr, saveBtn = nullptr, cancelBtn = nullptr;
    HFONT font = nullptr;
    HHOOK hook = nullptr;
    UINT dpi = 96;
    listeditors::Tab active = listeditors::Tab::Aliases;
    std::vector<listeditors::Entry> aliases, quicklinks;
    std::vector<std::wstring> known;
    int editIndex = -1;
    int statusKind = 0;  // 0 normal, 1 error, 2 warning
    bool draftActive = false;
};

inline State* g = nullptr;
inline bool g_classRegistered = false;
inline std::wstring g_settingsPath;
inline ApplyHook g_apply = nullptr;
inline TargetsHook g_targets = nullptr;

inline void configure(const std::wstring& settingsPath, ApplyHook apply, TargetsHook targets) {
    g_settingsPath = settingsPath;
    g_apply = apply;
    g_targets = targets;
}

inline int S(int v) { return MulDiv(v, (int)(g ? g->dpi : 96), 96); }

inline std::wstring windowText(HWND h) {
    if (!h) return L"";
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return L"";
    std::wstring out((size_t)len + 1, L'\0');
    int got = GetWindowTextW(h, out.data(), len + 1);
    out.resize(got > 0 ? (size_t)got : 0);
    return out;
}

inline std::vector<listeditors::Entry>& activeEntries() {
    return g->active == listeditors::Tab::Aliases ? g->aliases : g->quicklinks;
}

inline const wchar_t* activeSection() {
    return g->active == listeditors::Tab::Aliases ? L"Aliases" : L"Quicklinks";
}

inline HWND activeTargetControl() {
    return g->active == listeditors::Tab::Aliases ? g->targetCombo : g->targetEdit;
}

inline void setStatus(const std::wstring& text, int kind) {
    if (!g || !g->status) return;
    g->statusKind = kind;
    SetWindowTextW(g->status, text.c_str());
    InvalidateRect(g->status, nullptr, TRUE);
}

inline void setDraftControls(bool active) {
    EnableWindow(g->nameEdit, active);
    EnableWindow(g->targetEdit, active);
    EnableWindow(g->targetCombo, active);
    EnableWindow(g->saveBtn, active);
    EnableWindow(g->cancelBtn, active);
}

inline int selectedIndex() {
    if (!g || !g->list) return -1;
    return ListView_GetNextItem(g->list, -1, LVNI_SELECTED);
}

inline void selectIndex(int index) {
    if (!g || !g->list || index < 0) return;
    ListView_SetItemState(g->list, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(g->list, index, FALSE);
}

inline void refreshList() {
    if (!g || !g->list) return;
    ListView_DeleteAllItems(g->list);
    auto& entries = activeEntries();
    for (int i = 0; i < (int)entries.size(); ++i) {
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = i;
        item.pszText = const_cast<wchar_t*>(entries[(size_t)i].first.c_str());
        ListView_InsertItem(g->list, &item);
        ListView_SetItemText(g->list, i, 1, const_cast<wchar_t*>(entries[(size_t)i].second.c_str()));
    }
}

inline void loadKnownTargets() {
    g->known.clear();
    if (g_targets) g->known = g_targets();
    std::sort(g->known.begin(), g->known.end(), [](const std::wstring& a, const std::wstring& b) {
        int c = _wcsicmp(a.c_str(), b.c_str());
        return c ? c < 0 : a < b;
    });
    g->known.erase(std::unique(g->known.begin(), g->known.end(),
                              [](const std::wstring& a, const std::wstring& b) {
                                  return _wcsicmp(a.c_str(), b.c_str()) == 0;
                              }),
                   g->known.end());
    SendMessageW(g->targetCombo, CB_RESETCONTENT, 0, 0);
    for (const auto& s : g->known) SendMessageW(g->targetCombo, CB_ADDSTRING, 0, (LPARAM)s.c_str());
}

inline void updateValidation() {
    if (!g || !g->draftActive) return;
    auto& entries = activeEntries();
    std::wstring name = windowText(g->nameEdit);
    std::wstring target = windowText(activeTargetControl());
    std::wstring err = listeditors::validateName(name, entries, g->editIndex >= 0 ? g->editIndex : -1);
    if (err.empty())
        err = g->active == listeditors::Tab::Aliases ? listeditors::validateAliasTarget(target)
                                                     : listeditors::validateQuicklinkTarget(target);
    if (!err.empty()) {
        setStatus(err, 1);
        return;
    }
    std::wstring warn;
    if (g->active == listeditors::Tab::Aliases) {
        if (!g->known.empty() && !listeditors::targetKnown(target, g->known))
            warn = L"Warning: no installed app or command matches this target. You can still save.";
    } else if (!listeditors::looksLikeQuicklinkTarget(target)) {
        warn = L"Warning: this doesn't look like a URL, path, or placeholder. You can still save.";
    }
    setStatus(warn, warn.empty() ? 0 : 2);
}

inline void layout();

inline void startDraft(int index) {
    auto& entries = activeEntries();
    g->draftActive = true;
    g->editIndex = index;
    std::wstring name, target;
    if (index >= 0 && index < (int)entries.size()) {
        name = entries[(size_t)index].first;
        target = entries[(size_t)index].second;
    }
    SetWindowTextW(g->nameEdit, name.c_str());
    if (g->active == listeditors::Tab::Aliases) {
        loadKnownTargets();
        SetWindowTextW(g->targetCombo, target.c_str());
    } else {
        SetWindowTextW(g->targetEdit, target.c_str());
    }
    setDraftControls(true);
    updateValidation();
    SetFocus(g->nameEdit);
    SendMessageW(g->nameEdit, EM_SETSEL, 0, -1);
}

inline void cancelDraft() {
    if (!g) return;
    g->draftActive = false;
    g->editIndex = -1;
    SetWindowTextW(g->nameEdit, L"");
    SetWindowTextW(g->targetEdit, L"");
    SetWindowTextW(g->targetCombo, L"");
    setDraftControls(false);
    setStatus(L"", 0);
    if (g->list) SetFocus(g->list);
}

inline bool saveDraft() {
    if (!g || !g->draftActive) return false;
    auto& entries = activeEntries();
    std::wstring name = userlists::trim(windowText(g->nameEdit));
    std::wstring target = userlists::trim(windowText(activeTargetControl()));
    std::wstring err = listeditors::validateName(name, entries, g->editIndex >= 0 ? g->editIndex : -1);
    if (!err.empty()) {
        setStatus(err, 1);
        SetFocus(g->nameEdit);
        return false;
    }
    err = g->active == listeditors::Tab::Aliases ? listeditors::validateAliasTarget(target)
                                                 : listeditors::validateQuicklinkTarget(target);
    if (!err.empty()) {
        setStatus(err, 1);
        SetFocus(activeTargetControl());
        return false;
    }
    std::wstring warn;
    if (g->active == listeditors::Tab::Aliases) {
        if (!g->known.empty() && !listeditors::targetKnown(target, g->known))
            warn = L"Warning: no installed app or command matches this target.";
    } else if (!listeditors::looksLikeQuicklinkTarget(target)) {
        warn = L"Warning: this doesn't look like a URL, path, or placeholder.";
    }
    auto next = entries;
    int savedIndex = g->editIndex;
    if (savedIndex >= 0 && savedIndex < (int)next.size()) {
        next[(size_t)savedIndex] = {name, target};
    } else {
        next.push_back({name, target});
        savedIndex = (int)next.size() - 1;
    }
    if (!listeditors::saveSection(g_settingsPath, activeSection(), next)) {
        setStatus(L"Could not save settings.ini. Check that the file is writable.", 1);
        return false;
    }
    entries = std::move(next);
    if (g_apply) g_apply();
    g->draftActive = false;
    g->editIndex = -1;
    SetWindowTextW(g->nameEdit, L"");
    SetWindowTextW(g->targetEdit, L"");
    SetWindowTextW(g->targetCombo, L"");
    setDraftControls(false);
    refreshList();
    selectIndex(savedIndex);
    if (warn.empty()) setStatus(L"Saved.", 0);
    else setStatus(warn, 2);
    SetFocus(g->list);
    return true;
}

inline void removeSelected() {
    if (!g) return;
    int index = selectedIndex();
    if (index < 0) {
        setStatus(L"Select a row to remove.", 0);
        return;
    }
    auto next = activeEntries();
    next.erase(next.begin() + index);
    if (!listeditors::saveSection(g_settingsPath, activeSection(), next)) {
        setStatus(L"Could not save settings.ini. Check that the file is writable.", 1);
        return;
    }
    activeEntries() = std::move(next);
    if (g_apply) g_apply();
    if (g->draftActive) {
        cancelDraft();
    }
    refreshList();
    int count = (int)activeEntries().size();
    if (count > 0) selectIndex((std::min)(index, count - 1));
    setStatus(L"Removed.", 0);
    SetFocus(g->list);
}

inline void openSelected() {
    if (!g) return;
    std::wstring target;
    if (g->draftActive && g->active == listeditors::Tab::Quicklinks) {
        target = userlists::trim(windowText(g->targetEdit));
    } else {
        int index = selectedIndex();
        auto& entries = activeEntries();
        if (index >= 0 && index < (int)entries.size()) target = entries[(size_t)index].second;
    }
    if (target.empty()) {
        setStatus(L"Select a quicklink to open.", 1);
        return;
    }
    quicklinks::Context ctx;
    GetLocalTime(&ctx.now);
    std::wstring expanded = quicklinks::expand(target, ctx);
    if (expanded.empty()) {
        setStatus(L"Nothing to open.", 1);
        return;
    }
    INT_PTR result = (INT_PTR)ShellExecuteW(g->hwnd, L"open", expanded.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (result <= 32) setStatus(L"Could not open the target.", 1);
}

inline void editSelected() {
    int index = selectedIndex();
    if (index >= 0) startDraft(index);
}

inline void applyTab() {
    if (!g) return;
    bool aliases = g->active == listeditors::Tab::Aliases;
    LVCOLUMNW col{};
    col.mask = LVCF_TEXT;
    col.pszText = const_cast<wchar_t*>(aliases ? L"Alias" : L"Name");
    ListView_SetColumn(g->list, 0, &col);
    col.pszText = const_cast<wchar_t*>(aliases ? L"Target" : L"URL or path");
    ListView_SetColumn(g->list, 1, &col);
    SetWindowTextW(g->nameLabel, aliases ? L"&Alias:" : L"&Name:");
    SetWindowTextW(g->targetLabel, aliases ? L"&Target:" : L"&URL or path:");
    SetWindowTextW(g->hint, aliases ? L"Target: app name, app ID, or command ID (for example tinycast:clipboard)."
                                    : L"{query}: typed text, {clipboard}: clipboard, {date}: today's date.");
    ShowWindow(g->targetEdit, aliases ? SW_HIDE : SW_SHOW);
    ShowWindow(g->targetCombo, aliases ? SW_SHOW : SW_HIDE);
    ShowWindow(g->openBtn, aliases ? SW_HIDE : SW_SHOW);
    cancelDraft();
    refreshList();
    layout();
}

inline void layout() {
    if (!g || !g->hwnd || !g->tab || !g->list) return;
    RECT rc{};
    GetClientRect(g->hwnd, &rc);
    int m = S(10);
    int tabW = (std::max)(0, (int)(rc.right - rc.left) - m * 2);
    int tabH = (std::max)(0, (int)(rc.bottom - rc.top) - m * 2);
    MoveWindow(g->tab, m, m, tabW, tabH, TRUE);
    RECT page{0, 0, tabW, tabH};
    TabCtrl_AdjustRect(g->tab, FALSE, &page);
    int pad = S(8);
    int pageX = m + page.left + pad;
    int pageY = m + page.top + pad;
    int pageW = (std::max)(0, (int)(page.right - page.left) - pad * 2);
    int pageH = (std::max)(0, (int)(page.bottom - page.top) - pad * 2);
    int btnH = S(26);
    int gap = S(6);
    int rowH = S(24);
    int editorH = rowH + gap + rowH + gap + S(18) + S(4) + S(18) + S(8) + btnH;
    int listH = (std::max)(S(80), pageH - btnH - S(8) - editorH);
    int listW = pageW;
    MoveWindow(g->list, pageX, pageY, listW, listH, TRUE);
    int firstCol = S(170);
    ListView_SetColumnWidth(g->list, 0, firstCol);
    ListView_SetColumnWidth(g->list, 1, (std::max)(S(160), listW - firstCol - S(24)));

    int bx = pageX;
    int by = pageY + listH + S(8);
    MoveWindow(g->addBtn, bx, by, S(76), btnH, TRUE);
    bx += S(76) + gap;
    MoveWindow(g->editBtn, bx, by, S(76), btnH, TRUE);
    bx += S(76) + gap;
    MoveWindow(g->removeBtn, bx, by, S(88), btnH, TRUE);
    bx += S(88) + gap;
    MoveWindow(g->openBtn, bx, by, S(100), btnH, TRUE);

    int labelW = S(88);
    int fieldX = pageX + labelW + gap;
    int fieldW = (std::max)(S(120), pageW - labelW - gap);
    int ey = by + btnH + S(8);
    MoveWindow(g->nameLabel, pageX, ey + S(3), labelW, S(20), TRUE);
    MoveWindow(g->nameEdit, fieldX, ey, fieldW, rowH, TRUE);
    int ty = ey + rowH + gap;
    MoveWindow(g->targetLabel, pageX, ty + S(3), labelW, S(20), TRUE);
    MoveWindow(g->targetEdit, fieldX, ty, fieldW, rowH, TRUE);
    MoveWindow(g->targetCombo, fieldX, ty, fieldW, S(220), TRUE);
    int hintY = ty + rowH + gap;
    MoveWindow(g->hint, pageX, hintY, pageW, S(18), TRUE);
    int statusY = hintY + S(18) + S(4);
    MoveWindow(g->status, pageX, statusY, pageW, S(18), TRUE);
    int saveY = statusY + S(18) + S(8);
    int saveW = S(84);
    int cancelX = pageX + pageW - saveW * 2 - gap;
    MoveWindow(g->cancelBtn, cancelX, saveY, saveW, btnH, TRUE);
    MoveWindow(g->saveBtn, cancelX + saveW + gap, saveY, saveW, btnH, TRUE);
}

inline void applyFont() {
    HFONT next = CreateFontW(-MulDiv(9, (int)g->dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, theme::uiFace());
    for (HWND child : {g->tab, g->list, g->addBtn, g->editBtn, g->removeBtn, g->openBtn, g->nameLabel,
                       g->nameEdit, g->targetLabel, g->targetEdit, g->targetCombo, g->hint, g->status,
                       g->saveBtn, g->cancelBtn})
        if (child) SendMessageW(child, WM_SETFONT, (WPARAM)next, TRUE);
    if (g->font) DeleteObject(g->font);
    g->font = next;
}

inline HWND makeButton(HWND parent, HINSTANCE inst, int id, const wchar_t* text, bool defaultPush) {
    return CreateWindowExW(0, L"BUTTON", text,
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | (defaultPush ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON), 0, 0,
                           10, 10, parent, (HMENU)(INT_PTR)id, inst, nullptr);
}

inline void createControls(HINSTANCE inst) {
    HWND h = g->hwnd;
    g->tab = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | TCS_TABS, 0, 0, 10, 10, h,
                             (HMENU)(INT_PTR)kIdTab, inst, nullptr);
    TCITEMW ti{};
    ti.mask = TCIF_TEXT;
    ti.pszText = const_cast<wchar_t*>(L"Aliases");
    TabCtrl_InsertItem(g->tab, 0, &ti);
    ti.pszText = const_cast<wchar_t*>(L"Quicklinks");
    TabCtrl_InsertItem(g->tab, 1, &ti);
    TabCtrl_SetCurSel(g->tab, g->active == listeditors::Tab::Aliases ? 0 : 1);

    g->list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 0,
                              0, 10, 10, h, (HMENU)(INT_PTR)kIdList, inst, nullptr);
    ListView_SetExtendedListViewStyle(g->list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    LVCOLUMNW col{};
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    col.pszText = const_cast<wchar_t*>(L"Alias");
    col.cx = 170;
    col.iSubItem = 0;
    ListView_InsertColumn(g->list, 0, &col);
    col.pszText = const_cast<wchar_t*>(L"Target");
    col.cx = 320;
    col.iSubItem = 1;
    ListView_InsertColumn(g->list, 1, &col);

    g->addBtn = makeButton(h, inst, kIdAdd, L"&Add", false);
    g->editBtn = makeButton(h, inst, kIdEdit, L"&Edit", false);
    g->removeBtn = makeButton(h, inst, kIdRemove, L"&Remove", false);
    g->openBtn = makeButton(h, inst, kIdOpen, L"&Test/Open", false);

    bool aliases = g->active == listeditors::Tab::Aliases;
    g->nameLabel = CreateWindowExW(0, L"STATIC", L"&Alias:", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, h,
                                   (HMENU)(INT_PTR)kIdNameLabel, inst, nullptr);
    g->nameEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                  0, 0, 10, 10, h, (HMENU)(INT_PTR)kIdName, inst, nullptr);
    g->targetLabel = CreateWindowExW(0, L"STATIC", L"&Target:", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, h,
                                     (HMENU)(INT_PTR)kIdTargetLabel, inst, nullptr);
    g->targetEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                    aliases ? WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL
                                            : WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                    0, 0, 10, 10, h, (HMENU)(INT_PTR)kIdTargetEdit, inst, nullptr);
    g->targetCombo = CreateWindowExW(0, WC_COMBOBOXW, L"",
                                     (aliases ? WS_CHILD | WS_VISIBLE | WS_TABSTOP
                                              : WS_CHILD | WS_TABSTOP) | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL,
                                     0, 0, 10, 220, h, (HMENU)(INT_PTR)kIdTargetCombo, inst, nullptr);
    g->saveBtn = makeButton(h, inst, kIdSave, L"&Save", true);
    g->cancelBtn = makeButton(h, inst, kIdCancel, L"&Cancel", false);
    g->hint = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, h,
                              (HMENU)(INT_PTR)kIdHint, inst, nullptr);
    g->status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, h,
                                (HMENU)(INT_PTR)kIdStatus, inst, nullptr);

    SendMessageW(g->nameEdit, EM_LIMITTEXT, 256, 0);
    SendMessageW(g->targetEdit, EM_LIMITTEXT, 2048, 0);
    SendMessageW(g->targetCombo, CB_LIMITTEXT, 512, 0);
    applyFont();
    setDraftControls(false);
}

inline void closeWindow() {
    if (!g || !g->hwnd) return;
    HWND h = g->hwnd;
    DestroyWindow(h);
    if (!g && g_classRegistered) {
        UnregisterClassW(kWindowClass, GetModuleHandleW(nullptr));
        g_classRegistered = false;
    }
}

inline LRESULT CALLBACK msgHook(int code, WPARAM w, LPARAM l) {
    if (code >= 0 && g && g->hwnd) {
        MSG* msg = (MSG*)l;
        if (msg->hwnd == g->hwnd || IsChild(g->hwnd, msg->hwnd)) {
            if (msg->message == WM_KEYDOWN && msg->wParam == VK_ESCAPE) {
                PostMessageW(g->hwnd, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
                return 1;
            }
            if (msg->message == WM_KEYDOWN && msg->wParam == VK_RETURN) {
                HWND focus = GetFocus();
                if (focus == g->nameEdit || focus == g->targetEdit || focus == g->targetCombo) {
                    if (g->draftActive) PostMessageW(g->hwnd, WM_COMMAND, MAKEWPARAM(kIdSave, BN_CLICKED), 0);
                    return 1;
                }
            }
            if (IsDialogMessageW(g->hwnd, msg)) return 1;
        }
    }
    return CallNextHookEx(g ? g->hook : nullptr, code, w, l);
}

inline LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE:
        layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = (MINMAXINFO*)l;
        info->ptMinTrackSize.x = S(540);
        info->ptMinTrackSize.y = S(380);
        return 0;
    }
    case WM_DPICHANGED: {
        if (g) {
            g->dpi = HIWORD(w);
            applyFont();
        }
        RECT* suggested = (RECT*)l;
        if (suggested)
            SetWindowPos(h, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                         suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_COMMAND:
        if (!g) return 0;
        switch (LOWORD(w)) {
        case kIdAdd:
            if (HIWORD(w) == BN_CLICKED) startDraft(-1);
            return 0;
        case kIdEdit:
            if (HIWORD(w) == BN_CLICKED) editSelected();
            return 0;
        case kIdRemove:
            if (HIWORD(w) == BN_CLICKED) removeSelected();
            return 0;
        case kIdOpen:
            if (HIWORD(w) == BN_CLICKED) openSelected();
            return 0;
        case kIdSave:
            if (HIWORD(w) == BN_CLICKED) saveDraft();
            return 0;
        case kIdCancel:
            if (HIWORD(w) == BN_CLICKED) cancelDraft();
            return 0;
        case IDOK:
            saveDraft();
            return 0;
        case IDCANCEL:
            closeWindow();
            return 0;
        case kIdName:
            if (HIWORD(w) == EN_CHANGE && g->draftActive) updateValidation();
            return 0;
        case kIdTargetEdit:
            if (HIWORD(w) == EN_CHANGE && g->draftActive) updateValidation();
            return 0;
        case kIdTargetCombo:
            if (HIWORD(w) == CBN_EDITCHANGE && g->draftActive) updateValidation();
            return 0;
        default:
            break;
        }
        return 0;
    case WM_NOTIFY: {
        auto* hdr = (NMHDR*)l;
        if (!g || !hdr) return 0;
        if (hdr->idFrom == kIdTab && hdr->code == TCN_SELCHANGE) {
            listeditors::Tab next =
                TabCtrl_GetCurSel(g->tab) == 1 ? listeditors::Tab::Quicklinks : listeditors::Tab::Aliases;
            if (next != g->active) {
                g->active = next;
                applyTab();
            }
            return 0;
        }
        if (hdr->idFrom == kIdList && hdr->code == LVN_KEYDOWN) {
            auto* key = (NMLVKEYDOWN*)l;
            if (key->wVKey == VK_DELETE) {
                removeSelected();
                return 0;
            }
            if (key->wVKey == VK_RETURN) {
                editSelected();
                return 0;
            }
        }
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)w;
        SetBkMode(dc, TRANSPARENT);
        SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
        if (g && (HWND)l == g->status) {
            COLORREF color = g->statusKind == 1   ? RGB(180, 0, 0)
                             : g->statusKind == 2 ? RGB(160, 80, 0)
                                                  : GetSysColor(COLOR_WINDOWTEXT);
            SetTextColor(dc, color);
        } else if (g && (HWND)l == g->hint) {
            SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
        }
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    }
    case WM_CLOSE:
        closeWindow();
        return 0;
    case WM_DESTROY: {
        if (!g) return 0;
        State* st = g;
        g = nullptr;
        if (st->hook) UnhookWindowsHookEx(st->hook);
        if (st->font) DeleteObject(st->font);
        delete st;
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

inline bool ensureWindow(HWND owner, listeditors::Tab tab) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    auto* st = new State;
    st->active = tab;
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    if (owner && IsWindow(owner)) monitor = MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST);
    UINT dpiX = 96, dpiY = 96;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) dpiX = 96;
    st->dpi = dpiX;
    if (!g_classRegistered) {
        WNDCLASSEXW wc{sizeof wc};
        wc.lpfnWndProc = wndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = kWindowClass;
        wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
        wc.hIconSm = wc.hIcon;
        if (!RegisterClassExW(&wc)) {
            delete st;
            return false;
        }
        g_classRegistered = true;
    }
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    g = st;
    RECT area{};
    if (owner && IsWindow(owner) && IsWindowVisible(owner) && GetWindowRect(owner, &area)) {
        // center on the owner when it is visible (for example the settings window)
    } else {
        MONITORINFO mi{sizeof mi};
        GetMonitorInfoW(monitor, &mi);
        area = mi.rcWork;
    }
    int width = S(720), height = S(520);
    int x = area.left + (area.right - area.left - width) / 2;
    int y = area.top + (area.bottom - area.top - height) / 2;
    st->hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, kWindowClass, L"Tinycast Aliases and Quicklinks",
                               WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, width, height, owner, nullptr, inst,
                               nullptr);
    if (!st->hwnd) {
        g = nullptr;
        delete st;
        if (g_classRegistered) {
            UnregisterClassW(kWindowClass, inst);
            g_classRegistered = false;
        }
        return false;
    }
    BOOL dark = TRUE;
    DwmSetWindowAttribute(st->hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    createControls(inst);
    std::wstring loadedText;
    bool loaded = listeditors::readSettingsText(g_settingsPath, loadedText);
    if (!loaded) loadedText.clear();
    g->aliases = listeditors::readSection(loadedText, L"Aliases");
    g->quicklinks = listeditors::readSection(loadedText, L"Quicklinks");
    applyTab();
    if (!loaded) setStatus(L"Could not read settings.ini.", 1);
    g->hook = SetWindowsHookExW(WH_GETMESSAGE, msgHook, nullptr, GetCurrentThreadId());
    return true;
}

inline void open(HWND owner, listeditors::Tab tab) {
    if (g && g->hwnd) {
        if (IsIconic(g->hwnd)) ShowWindow(g->hwnd, SW_RESTORE);
        else ShowWindow(g->hwnd, SW_SHOW);
        if (g->active != tab) {
            g->active = tab;
            TabCtrl_SetCurSel(g->tab, tab == listeditors::Tab::Aliases ? 0 : 1);
            applyTab();
        }
        SetForegroundWindow(g->hwnd);
        SetFocus(g->list);
        return;
    }
    if (!ensureWindow(owner, tab)) return;
    ShowWindow(g->hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(g->hwnd);
    SetFocus(g->list);
}

}  // namespace listeditorsui

namespace listeditors {
inline void open(HWND owner, Tab tab) { listeditorsui::open(owner, tab); }
}  // namespace listeditors
