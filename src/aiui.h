// AI Chat window and the API key prompt. The window owns a RichEdit transcript, loaded with
// msftedit.dll on first use and destroyed (with the library) on close, like Notes.
// AGPL-3.0, as Tinycast. Chat storage and Markdown spans live in aichat.h; providers in ai.h.
#pragma once
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <richedit.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <string>
#include <vector>
#include "ai.h"
#include "aichat.h"
#include "theme.h"
#include "ui.h"
#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "shell32")
#pragma comment(lib, "comctl32")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "shcore")

namespace aiui {

inline constexpr COLORREF kBg = theme::kBg, kText = theme::kText, kSub = theme::kSub,
                          kCodeBg = theme::kFieldBg;
inline constexpr const wchar_t* kChatClass = L"TinycastAIChat";
inline constexpr const wchar_t* kKeyClass = L"TinycastAIKey";
inline constexpr UINT kChatDeltaMsg = WM_APP + 1, kChatDoneMsg = WM_APP + 2;  // chat window only
inline constexpr UINT_PTR kRenderTimer = 1;
inline constexpr int kListId = 100, kNewId = 101, kDeleteId = 102, kTranscriptId = 103, kComposerId = 104,
                     kSendId = 105;

inline std::wstring g_chatsDir, g_keysPath;

inline void configure(const std::wstring& chatsDir, const std::wstring& keysPath) {
    g_chatsDir = chatsDir;
    g_keysPath = keysPath;
}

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

inline std::wstring toEditText(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) out += c == L'\n' ? L'\r' : c;
    return out;
}

inline std::wstring windowText(HWND h) {
    if (!h) return L"";
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return L"";
    std::wstring out((size_t)len + 1, L'\0');
    int got = GetWindowTextW(h, out.data(), len + 1);
    out.resize(got > 0 ? (size_t)got : 0);
    return out;
}

// ---- API key prompt ------------------------------------------------------

struct KeyPrompt {
    HWND hwnd = nullptr, edit = nullptr;
    HBRUSH brush = nullptr;
    HFONT font = nullptr;
    UINT dpi = 96;
    bool done = false, accepted = false;
};
inline KeyPrompt* g_keyPrompt = nullptr;
inline bool g_keyClassRegistered = false;

inline LRESULT CALLBACK keyEditProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN) {
        if (w == VK_RETURN) {
            SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), (LPARAM)h);
            return 0;
        }
        if (w == VK_ESCAPE) {
            SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), (LPARAM)h);
            return 0;
        }
    }
    if (m == WM_CHAR && (w == VK_RETURN || w == VK_ESCAPE)) return 0;
    return DefSubclassProc(h, m, w, l);
}

inline LRESULT CALLBACK keyWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    KeyPrompt* p = g_keyPrompt;
    switch (m) {
    case WM_COMMAND: {
        if (!p) return 0;
        int id = LOWORD(w);
        if (id == IDOK) {
            std::wstring key = ai::trim(windowText(p->edit));
            if (key.empty()) {
                MessageBoxW(h, L"Enter an API key.", L"Tinycast", MB_ICONINFORMATION);
                return 0;
            }
            if (!ai::saveApiKey(g_keysPath, key)) {
                MessageBoxW(h, L"Could not save the AI API key.", L"Tinycast", MB_ICONERROR);
                return 0;
            }
            p->accepted = true;
            DestroyWindow(h);
            return 0;
        }
        if (id == IDCANCEL) {
            DestroyWindow(h);
            return 0;
        }
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        if (p) p->done = true;
        return 0;
    default:
        break;
    }
    if (LRESULT out = 0; p && ui::handle(h, m, w, l, out, p->dpi)) return out;
    return DefWindowProcW(h, m, w, l);
}

inline std::wstring providerLabel(ai::Provider p) {
    return p == ai::Provider::Anthropic ? L"Anthropic" : L"OpenAI-compatible";
}

// Prompts with a password-style edit and stores the key encrypted with DPAPI.
inline void promptApiKey() {
    if (g_keyPrompt) return;
    ai::Config cfg = ai::currentConfig();
    HINSTANCE inst = GetModuleHandleW(nullptr);
    KeyPrompt p;
    p.brush = CreateSolidBrush(kBg);
    if (!g_keyClassRegistered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = keyWndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = p.brush;
        wc.lpszClassName = kKeyClass;
        if (!RegisterClassW(&wc)) {
            DeleteObject(p.brush);
            return;
        }
        g_keyClassRegistered = true;
    }
    HWND owner = GetForegroundWindow();
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    UINT dpi = 96, dpiY = 96;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi, &dpiY))) dpi = 96;
    auto S = [dpi](int v) { return MulDiv(v, (int)dpi, 96); };
    p.dpi = dpi;
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(monitor, &mi);
    RECT size{0, 0, S(460), S(176)};
    AdjustWindowRectExForDpi(&size, WS_CAPTION | WS_SYSMENU, FALSE, 0, dpi);
    int width = size.right - size.left, height = size.bottom - size.top;
    g_keyPrompt = &p;
    p.hwnd = CreateWindowExW(0, kKeyClass, L"Set AI API Key", WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
                             mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2,
                             mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - height) / 2, width, height, owner,
                             nullptr, inst, nullptr);
    if (!p.hwnd) {
        g_keyPrompt = nullptr;
        if (g_keyClassRegistered) {
            UnregisterClassW(kKeyClass, inst);
            g_keyClassRegistered = false;
        }
        DeleteObject(p.brush);
        return;
    }
    HWND label = CreateWindowExW(0, L"STATIC",
                                 (L"API key for " + providerLabel(cfg.provider) +
                                  L". Stored encrypted with Windows DPAPI:")
                                     .c_str(),
                                 WS_CHILD | WS_VISIBLE, S(20), S(18), S(420), S(40), p.hwnd, (HMENU)100, inst, nullptr);
    p.edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, 0, 0,
                             10, 10, p.hwnd, (HMENU)101, inst, nullptr);  // not 1 or 2: the edit's EN_SETFOCUS would read as IDOK/IDCANCEL
    HWND cancel = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP, S(248), S(124), S(92),
                                  S(32), p.hwnd, (HMENU)IDCANCEL, inst, nullptr);
    HWND save = CreateWindowExW(0, L"BUTTON", L"Save", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, S(348),
                                S(124), S(92), S(32), p.hwnd, (HMENU)IDOK, inst, nullptr);
    p.font = theme::font(S(14));
    for (HWND child : {label, p.edit, save, cancel}) SendMessageW(child, WM_SETFONT, (WPARAM)p.font, FALSE);
    ui::setTone(label, ui::kToneSub);
    ui::placeField(p.edit, RECT{S(20), S(66), S(440), S(98)}, S(10));
    SetWindowSubclass(p.edit, keyEditProc, 0, 0);
    ui::frame(p.hwnd);
    ShowWindow(p.hwnd, SW_SHOW);
    SetForegroundWindow(p.hwnd);
    SetFocus(p.edit);
    MSG msg;
    while (!p.done && GetMessageW(&msg, nullptr, 0, 0)) {
        // Tab between the key and the buttons; Enter on a focused button presses it.
        if (IsWindow(p.hwnd) && (msg.hwnd == p.hwnd || IsChild(p.hwnd, msg.hwnd)) &&
            (ui::enterPressesFocusedButton(&msg) || IsDialogMessageW(p.hwnd, &msg)))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    g_keyPrompt = nullptr;
    if (p.font) DeleteObject(p.font);
    if (g_keyClassRegistered) {
        UnregisterClassW(kKeyClass, inst);
        g_keyClassRegistered = false;
    }
    if (p.brush) DeleteObject(p.brush);
}

// ---- Chat window ---------------------------------------------------------

struct Turn {
    int labelStart = 0, labelEnd = 0, textStart = 0, textEnd = 0;
    bool assistant = false;
    std::wstring normalized;
};

struct ChatDeltaMsg {
    uint64_t generation = 0;
    std::wstring text;
};

struct ChatDoneMsg {
    uint64_t generation = 0;
    std::wstring error;
};

struct ChatState {
    HWND hwnd = nullptr, list = nullptr, transcript = nullptr, composer = nullptr;
    HWND newBtn = nullptr, deleteBtn = nullptr, sendBtn = nullptr;
    HMODULE richLib = nullptr;
    HBRUSH bgBrush = nullptr, fieldBrush = nullptr;
    HFONT font = nullptr;
    UINT dpi = 96;
    std::vector<aichat::Conversation> chats;
    aichat::Conversation current;
    int active = -1;
    ai::StreamHandle stream;
    uint64_t generation = 0;
    bool loading = false, renderDirty = false;
};

inline ChatState* g = nullptr;
inline bool g_chatClassRegistered = false;

inline int S(int v) { return MulDiv(v, (int)(g ? g->dpi : 96), 96); }

struct Style {
    bool bold = false, italic = false, mono = false, codeBlock = false, marker = false;
    int heading = 0, list = 0;
};

inline void applyCharFormat(int start, int end, const Style& s) {
    if (!g || !g->transcript || end <= start) return;
    CHARRANGE cr{(LONG)start, (LONG)end};
    SendMessageW(g->transcript, EM_EXSETSEL, 0, (LPARAM)&cr);
    CHARFORMAT2W cf{};
    cf.cbSize = sizeof cf;
    cf.dwMask = CFM_FACE | CFM_SIZE | CFM_BOLD | CFM_ITALIC | CFM_COLOR | CFM_BACKCOLOR;
    cf.dwEffects = ((s.bold || s.heading > 0) ? CFE_BOLD : 0) | (s.italic ? CFE_ITALIC : 0);
    int dip = s.heading == 1 ? 22 : s.heading == 2 ? 19 : s.heading == 3 ? 17 : ((s.mono || s.codeBlock) ? 14 : 15);
    cf.yHeight = (LONG)dip * 15;
    cf.crTextColor = s.marker ? kBg : kText;
    cf.crBackColor = (s.marker || s.heading > 0) ? kBg : ((s.mono || s.codeBlock) ? kCodeBg : kBg);
    wcscpy_s(cf.szFaceName, LF_FACESIZE, (s.mono || s.codeBlock) ? L"Consolas" : theme::uiFace());
    SendMessageW(g->transcript, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}

inline void applyListIndent(int start, int end, int level) {
    if (!g || !g->transcript) return;
    CHARRANGE cr{(LONG)start, (LONG)(start + 1)};
    if (cr.cpMax > end) cr.cpMax = (LONG)end;
    SendMessageW(g->transcript, EM_EXSETSEL, 0, (LPARAM)&cr);
    PARAFORMAT2 pf{};
    pf.cbSize = sizeof pf;
    pf.dwMask = PFM_STARTINDENT | PFM_OFFSET;
    pf.dxStartIndent = (LONG)level * 18 * 15;
    pf.dxOffset = 0;
    SendMessageW(g->transcript, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
}

inline void renderTranscript() {
    if (!g || !g->transcript) return;
    std::wstring source;
    std::vector<Turn> turns;
    for (size_t i = 0; i < g->current.messages.size(); ++i) {
        const auto& m = g->current.messages[i];
        if (!source.empty()) source += L"\n\n";
        Turn turn;
        turn.labelStart = (int)source.size();
        source += m.role == L"user" ? L"You" : L"AI";
        turn.labelEnd = (int)source.size();
        source += L'\n';
        turn.textStart = (int)source.size();
        turn.normalized = normalizeNewlines(m.text);
        source += turn.normalized;
        turn.textEnd = (int)source.size();
        turn.assistant = m.role == L"assistant";
        turns.push_back(std::move(turn));
    }
    if (source.empty()) source = L"Start a conversation. Type a message below and press Enter.";
    std::wstring editText = toEditText(source);
    SendMessageW(g->transcript, EM_SETREADONLY, FALSE, 0);
    SETTEXTEX st{};
    st.flags = ST_DEFAULT;
    st.codepage = 1200;
    SendMessageW(g->transcript, EM_SETTEXTEX, (WPARAM)&st, (LPARAM)editText.c_str());
    int len = (int)editText.size();
    Style base;
    applyCharFormat(0, len, base);
    if (turns.empty()) {
        Style hint;
        hint.italic = true;
        applyCharFormat(0, len, hint);
    }
    for (const auto& turn : turns) {
        Style labelStyle;
        labelStyle.bold = true;
        applyCharFormat(turn.labelStart, turn.labelEnd, labelStyle);
        if (!turn.assistant || turn.textEnd <= turn.textStart) continue;
        auto spans = aichat::markdownSpans(turn.normalized);
        std::vector<Style> styles((size_t)(turn.textEnd - turn.textStart));
        struct ListLine {
            int start, end, level;
        };
        std::vector<ListLine> lists;
        for (const auto& span : spans) {
            int a = (std::max)(0, span.start), b = (std::min)((int)styles.size(), span.end);
            for (int k = a; k < b; ++k) {
                Style& s = styles[(size_t)k];
                s.bold = s.bold || span.bold;
                s.italic = s.italic || span.italic;
                s.mono = s.mono || span.mono;
                s.codeBlock = s.codeBlock || span.codeBlock;
                s.marker = s.marker || span.marker;
                s.heading = (std::max)(s.heading, span.heading);
                s.list = (std::max)(s.list, span.list);
            }
            if (span.list > 0 && !span.marker) lists.push_back({span.start, span.end, span.list});
        }
        int i = 0;
        int n = (int)styles.size();
        while (i < n) {
            int j = i + 1;
            while (j < n) {
                const Style& a = styles[(size_t)i];
                const Style& b = styles[(size_t)j];
                if (a.bold != b.bold || a.italic != b.italic || a.mono != b.mono || a.codeBlock != b.codeBlock ||
                    a.marker != b.marker || a.heading != b.heading || a.list != b.list)
                    break;
                ++j;
            }
            applyCharFormat(turn.textStart + i, turn.textStart + j, styles[(size_t)i]);
            i = j;
        }
        for (const auto& item : lists)
            applyListIndent(turn.textStart + item.start, turn.textStart + item.end, item.level);
    }
    SendMessageW(g->transcript, EM_SETREADONLY, TRUE, 0);
    CHARRANGE end{(LONG)len, (LONG)len};
    SendMessageW(g->transcript, EM_EXSETSEL, 0, (LPARAM)&end);
    SendMessageW(g->transcript, EM_HIDESELECTION, TRUE, TRUE);
    SendMessageW(g->transcript, EM_SCROLLCARET, 0, 0);
}

inline void layoutChat() {
    if (!g || !g->hwnd) return;
    RECT rc{};
    GetClientRect(g->hwnd, &rc);
    int w = (int)(rc.right - rc.left), h = (int)(rc.bottom - rc.top);
    int pad = S(14), side = S(224), btnH = S(32), compH = S(40), gap = S(8);
    SendMessageW(g->list, LB_SETITEMHEIGHT, 0, S(34));
    int half = (side - pad - gap) / 2;
    MoveWindow(g->newBtn, pad, pad, half, btnH, TRUE);
    MoveWindow(g->deleteBtn, pad + half + gap, pad, half, btnH, TRUE);
    int listTop = pad + btnH + S(12);
    MoveWindow(g->list, pad - S(6), listTop, side - pad + S(6), (std::max)(S(40), h - listTop - pad), TRUE);
    int mainX = side + S(24);
    int mainW = (std::max)(S(100), w - mainX - S(24));
    int transcriptH = (std::max)(S(100), h - pad * 2 - S(16) - compH);
    MoveWindow(g->transcript, mainX, pad, mainW, transcriptH, TRUE);
    int sendW = S(80);
    int compY = h - pad - compH;
    ui::placeField(g->composer, RECT{mainX, compY, mainX + (std::max)(S(60), mainW - sendW - gap), compY + compH},
                   S(12));
    MoveWindow(g->sendBtn, mainX + mainW - sendW, compY, sendW, compH, TRUE);
    InvalidateRect(g->hwnd, nullptr, FALSE);
}

inline void rebuildList() {
    if (!g || !g->list) return;
    g->loading = true;
    SendMessageW(g->list, LB_RESETCONTENT, 0, 0);
    for (const auto& c : g->chats) {
        std::wstring title = aichat::displayTitle(c);
        SendMessageW(g->list, LB_ADDSTRING, 0, (LPARAM)title.c_str());
    }
    SendMessageW(g->list, LB_SETCURSEL, g->active >= 0 ? (WPARAM)g->active : (WPARAM)-1, 0);
    g->loading = false;
}

inline void cancelStream() {
    if (!g) return;
    if (g->stream) ai::cancel(g->stream);
    g->stream.reset();
    ++g->generation;
    if (g->renderDirty && g->hwnd) {
        KillTimer(g->hwnd, kRenderTimer);
        g->renderDirty = false;
    }
}

inline void interruptCurrent() {
    cancelStream();
    if (g && !g->current.messages.empty() && g->current.messages.back().state == L"streaming") {
        auto& m = g->current.messages.back();
        m.state = L"failed";
        if (m.text.empty()) m.text = L"Response interrupted.";
    }
}

inline void syncCurrentIntoChats() {
    if (!g || g->current.id.empty()) return;
    bool found = false;
    for (auto& c : g->chats) {
        if (c.id == g->current.id) {
            c = g->current;
            found = true;
            break;
        }
    }
    if (!found) g->chats.push_back(g->current);
    std::sort(g->chats.begin(), g->chats.end(), [](const aichat::Conversation& a, const aichat::Conversation& b) {
        if (a.updated != b.updated) return a.updated > b.updated;
        return a.id > b.id;
    });
    for (int i = 0; i < (int)g->chats.size(); ++i)
        if (g->chats[(size_t)i].id == g->current.id) {
            g->active = i;
            break;
        }
}

inline void saveCurrent() {
    if (!g || g->current.id.empty()) return;
    g->current.updated = aichat::nowSeconds();
    aichat::saveConversation(g_chatsDir, g->current);
    syncCurrentIntoChats();
}

inline void leaveCurrent() {
    if (!g) return;
    interruptCurrent();
    if (!g->current.id.empty()) saveCurrent();
}

inline void startStream(const ai::Request& request) {
    if (!g) return;
    cancelStream();
    uint64_t gen = g->generation;
    HWND hwnd = g->hwnd;
    g->stream = ai::stream(
        request,
        [hwnd, gen](const std::wstring& delta) {
            auto* msg = new ChatDeltaMsg{gen, delta};
            if (!hwnd || !PostMessageW(hwnd, kChatDeltaMsg, 0, (LPARAM)msg)) delete msg;
        },
        [hwnd, gen](const std::wstring& error) {
            auto* msg = new ChatDoneMsg{gen, error};
            if (!hwnd || !PostMessageW(hwnd, kChatDoneMsg, 0, (LPARAM)msg)) delete msg;
        });
}

inline void sendMessage() {
    if (!g || g->stream) return;
    std::wstring text = ai::trim(windowText(g->composer));
    if (text.empty()) return;
    if (g->current.id.empty()) {
        g->current = aichat::Conversation{};
        g->current.id = aichat::newId();
        g->current.created = g->current.updated = aichat::nowSeconds();
    }
    if (g->current.title.empty()) g->current.title = aichat::titleFrom(text);
    g->current.messages.push_back({L"user", text, L"complete"});
    g->current.messages.push_back({L"assistant", L"", L"streaming"});
    saveCurrent();
    SetWindowTextW(g->composer, L"");
    rebuildList();
    renderTranscript();
    ai::Request request;
    for (size_t i = 0; i + 1 < g->current.messages.size(); ++i) {
        const auto& m = g->current.messages[i];
        if (m.text.empty()) continue;
        if (m.role == L"user" || m.state == L"complete")
            request.messages.push_back({m.role, m.text});
    }
    startStream(request);
    SetFocus(g->composer);
}

inline void newChat() {
    if (!g) return;
    leaveCurrent();
    g->current = aichat::Conversation{};
    g->active = -1;
    rebuildList();
    renderTranscript();
    SetWindowTextW(g->composer, L"");
    SetFocus(g->composer);
}

inline void selectChat(int index) {
    if (!g || index < 0 || index >= (int)g->chats.size()) return;
    if (index == g->active && g->chats[(size_t)index].id == g->current.id) return;
    std::wstring targetId = g->chats[(size_t)index].id;
    leaveCurrent();
    int found = -1;
    for (int i = 0; i < (int)g->chats.size(); ++i)
        if (g->chats[(size_t)i].id == targetId) {
            found = i;
            break;
        }
    if (found < 0) return;
    g->current = g->chats[(size_t)found];
    g->active = found;
    rebuildList();
    renderTranscript();
    SetWindowTextW(g->composer, L"");
    SetFocus(g->composer);
}

inline void deleteChat() {
    if (!g || g->active < 0 || g->active >= (int)g->chats.size()) return;
    std::wstring targetId = g->chats[(size_t)g->active].id;
    std::wstring title = aichat::displayTitle(g->chats[(size_t)g->active]);
    std::wstring question = L"Delete \"" + title + L"\"?";
    if (MessageBoxW(g->hwnd, question.c_str(), L"Tinycast AI Chat", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) !=
        IDYES)
        return;
    bool wasCurrent = g->current.id == targetId;
    if (wasCurrent) {
        interruptCurrent();
    }
    aichat::deleteConversation(g_chatsDir, targetId);
    g->chats.erase(g->chats.begin() + g->active);
    if (wasCurrent) {
        g->current = aichat::Conversation{};
        g->active = -1;
        if (!g->chats.empty()) {
            g->current = g->chats[0];
            g->active = 0;
        }
    } else {
        g->active = -1;
        for (int i = 0; i < (int)g->chats.size(); ++i)
            if (g->chats[(size_t)i].id == g->current.id) {
                g->active = i;
                break;
            }
    }
    rebuildList();
    renderTranscript();
    SetWindowTextW(g->composer, L"");
    SetFocus(g->composer);
}

inline LRESULT CALLBACK composerProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN) {
        if (w == VK_RETURN) {
            sendMessage();
            return 0;
        }
        if (w == VK_ESCAPE) {
            PostMessageW(GetParent(h), WM_CLOSE, 0, 0);
            return 0;
        }
    }
    if (m == WM_CHAR && (w == VK_RETURN || w == VK_ESCAPE)) return 0;
    return DefSubclassProc(h, m, w, l);
}

inline void unregisterIfClosed();

inline void closeRequested() {
    if (!g || !g->hwnd) return;
    HWND h = g->hwnd;
    DestroyWindow(h);
    unregisterIfClosed();
}

inline void unregisterIfClosed() {
    if (!g && g_chatClassRegistered) {
        UnregisterClassW(kChatClass, GetModuleHandleW(nullptr));
        g_chatClassRegistered = false;
    }
}

inline void applyFont() {
    if (!g) return;
    if (g->font) DeleteObject(g->font);
    g->font = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                          theme::uiFace());
    for (HWND control : {g->list, g->composer, g->newBtn, g->deleteBtn, g->sendBtn})
        if (control) SendMessageW(control, WM_SETFONT, (WPARAM)g->font, FALSE);
}

inline LRESULT CALLBACK chatWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE:
        layoutChat();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = (MINMAXINFO*)l;
        info->ptMinTrackSize.x = S(560);
        info->ptMinTrackSize.y = S(360);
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
        layoutChat();
        return 0;
    }
    case WM_TIMER:
        if (w == kRenderTimer && g) {
            KillTimer(h, kRenderTimer);
            g->renderDirty = false;
            renderTranscript();
        }
        return 0;
    case WM_COMMAND: {
        if (!g) return 0;
        int id = LOWORD(w), code = HIWORD(w);
        if (id == kListId && code == LBN_SELCHANGE && !g->loading) {
            int sel = (int)SendMessageW(g->list, LB_GETCURSEL, 0, 0);
            if (sel >= 0) selectChat(sel);
        } else if (id == kNewId && code == BN_CLICKED) {
            newChat();
        } else if (id == kDeleteId && code == BN_CLICKED) {
            deleteChat();
        } else if (id == kSendId && code == BN_CLICKED) {
            sendMessage();
        }
        return 0;
    }
    case kChatDeltaMsg: {
        auto* msg = (ChatDeltaMsg*)l;
        if (g && msg && msg->generation == g->generation && g->stream && !g->current.messages.empty() &&
            g->current.messages.back().state == L"streaming") {
            g->current.messages.back().text += msg->text;
            if (!g->renderDirty) {
                g->renderDirty = true;
                SetTimer(h, kRenderTimer, 60, nullptr);
            }
        }
        delete msg;
        return 0;
    }
    case kChatDoneMsg: {
        auto* msg = (ChatDoneMsg*)l;
        if (g && msg && msg->generation == g->generation && g->stream) {
            g->stream.reset();
            if (!g->current.messages.empty() && g->current.messages.back().state == L"streaming") {
                auto& reply = g->current.messages.back();
                if (msg->error.empty()) {
                    reply.state = L"complete";
                } else if (msg->error == ai::kCancelled) {
                    reply.state = L"failed";
                    if (reply.text.empty()) reply.text = L"Response interrupted.";
                } else {
                    reply.state = L"failed";
                    reply.text += (reply.text.empty() ? L"" : L"\n\n") + msg->error;
                }
            }
            if (g->renderDirty) {
                KillTimer(h, kRenderTimer);
                g->renderDirty = false;
            }
            saveCurrent();
            rebuildList();
            renderTranscript();
        }
        delete msg;
        return 0;
    }
    case WM_CTLCOLORLISTBOX:
        if (g && (HWND)l == g->list) {  // the chat list is a sidebar, not a field
            SetDCBrushColor((HDC)w, kBg);
            return (LRESULT)GetStockObject(DC_BRUSH);
        }
        break;
    case WM_SETFOCUS:
        if (g && g->composer) SetFocus(g->composer);
        return 0;
    case WM_CLOSE:
        closeRequested();
        return 0;
    case WM_ENDSESSION:
        if (w && g) {
            interruptCurrent();
            saveCurrent();
        }
        return 0;
    case WM_DESTROY: {
        if (!g) return 0;
        interruptCurrent();
        if (!g->current.id.empty()) saveCurrent();
        ChatState* state = g;
        g = nullptr;
        for (HWND child : {state->transcript, state->list, state->composer, state->newBtn, state->deleteBtn,
                           state->sendBtn})
            if (child && IsWindow(child)) DestroyWindow(child);
        if (state->richLib) FreeLibrary(state->richLib);
        if (state->font) DeleteObject(state->font);
        if (state->bgBrush) DeleteObject(state->bgBrush);
        if (state->fieldBrush) DeleteObject(state->fieldBrush);
        delete state;
        return 0;
    }
    default:
        break;
    }
    if (LRESULT out = 0; g && ui::handle(h, m, w, l, out, g->dpi)) return out;
    return DefWindowProcW(h, m, w, l);
}

inline bool ensureWindow() {
    if (g) return true;
    auto* state = new ChatState();
    state->richLib = LoadLibraryW(L"msftedit.dll");
    state->bgBrush = CreateSolidBrush(kBg);
    state->fieldBrush = CreateSolidBrush(kBg);
    if (!state->richLib || !state->bgBrush || !state->fieldBrush) {
        if (state->richLib) FreeLibrary(state->richLib);
        if (state->bgBrush) DeleteObject(state->bgBrush);
        if (state->fieldBrush) DeleteObject(state->fieldBrush);
        delete state;
        return false;
    }
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!g_chatClassRegistered) {
        WNDCLASSEXW wc{sizeof wc};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = chatWndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = state->bgBrush;
        wc.lpszClassName = kChatClass;
        wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
        wc.hIconSm = wc.hIcon;
        if (!RegisterClassExW(&wc)) {
            FreeLibrary(state->richLib);
            DeleteObject(state->bgBrush);
            DeleteObject(state->fieldBrush);
            delete state;
            return false;
        }
        g_chatClassRegistered = true;
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    state->dpi = dpiX;
    g = state;
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(monitor, &mi);
    int width = S(860), height = S(600);
    int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2;
    int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - height) / 2;
    state->hwnd = CreateWindowExW(0, kChatClass, L"Tinycast AI Chat", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, width, height, nullptr,
                                  nullptr, inst, nullptr);
    if (!state->hwnd) {
        g = nullptr;
        if (g_chatClassRegistered) {
            UnregisterClassW(kChatClass, inst);
            g_chatClassRegistered = false;
        }
        FreeLibrary(state->richLib);
        DeleteObject(state->bgBrush);
        DeleteObject(state->fieldBrush);
        delete state;
        return false;
    }
    ui::frame(state->hwnd);
    state->list = CreateWindowExW(0, L"LISTBOX", L"Chats",
                                  WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT |
                                      LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
                                  0,
                                  0, 10, 10, state->hwnd, (HMENU)(INT_PTR)kListId, inst, nullptr);
    state->newBtn = CreateWindowExW(0, L"BUTTON", L"New Chat", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10,
                                    state->hwnd, (HMENU)(INT_PTR)kNewId, inst, nullptr);
    state->deleteBtn = CreateWindowExW(0, L"BUTTON", L"Delete", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10,
                                       state->hwnd, (HMENU)(INT_PTR)kDeleteId, inst, nullptr);
    state->transcript = CreateWindowExW(0, MSFTEDIT_CLASS, L"",
                                        WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_NOHIDESEL |
                                            ES_AUTOVSCROLL,
                                        0, 0, 10, 10, state->hwnd, (HMENU)(INT_PTR)kTranscriptId, inst, nullptr);
    state->composer = CreateWindowExW(0, L"EDIT", L"",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 10, 10, state->hwnd,
                                      (HMENU)(INT_PTR)kComposerId, inst, nullptr);
    state->sendBtn = CreateWindowExW(0, L"BUTTON", L"Send", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 0, 10, 10,
                                     state->hwnd, (HMENU)(INT_PTR)kSendId, inst, nullptr);
    if (!state->list || !state->transcript || !state->composer || !state->newBtn || !state->deleteBtn ||
        !state->sendBtn) {
        DestroyWindow(state->hwnd);
        if (g_chatClassRegistered) {
            UnregisterClassW(kChatClass, inst);
            g_chatClassRegistered = false;
        }
        return false;
    }
    applyFont();
    if (state->transcript) {
        SendMessageW(state->transcript, EM_SETBKGNDCOLOR, 0, (LPARAM)kBg);
        SendMessageW(state->transcript, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
        CHARFORMAT2W cf{};
        cf.cbSize = sizeof cf;
        cf.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_BACKCOLOR;
        cf.yHeight = 15 * 15;
        cf.crTextColor = kText;
        cf.crBackColor = kBg;
        wcscpy_s(cf.szFaceName, LF_FACESIZE, theme::uiFace());
        SendMessageW(state->transcript, EM_SETCHARFORMAT, SCF_DEFAULT, (LPARAM)&cf);
    }
    SetWindowSubclass(state->composer, composerProc, 1, 0);
    ui::field(state->composer);
    ui::darkScrollbars(state->transcript);
    ui::darkScrollbars(state->list);
    SendMessageW(state->composer, EM_SETCUEBANNER, TRUE, (LPARAM)L"Type a message, Enter to send...");
    layoutChat();
    return true;
}

inline void open() {
    if (g && g->hwnd) {
        ShowWindow(g->hwnd, SW_SHOWNORMAL);
        SetForegroundWindow(g->hwnd);
        SetFocus(g->composer);
        return;
    }
    if (!ensureWindow()) return;
    g->chats = aichat::listConversations(g_chatsDir);
    if (!g->chats.empty()) {
        g->current = g->chats[0];
        g->active = 0;
    } else {
        g->current = aichat::Conversation{};
        g->active = -1;
    }
    rebuildList();
    renderTranscript();
    ShowWindow(g->hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(g->hwnd);
    SetFocus(g->composer);
}

}  // namespace aiui
