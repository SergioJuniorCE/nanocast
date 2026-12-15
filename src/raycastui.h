// Raycast import UI and file plumbing: open dialog, passphrase prompt, backups, atomic writes, summary.
// AGPL-3.0, as Tinycast. All pure crypto/mapping/merging lives in raycastimport.h.
#pragma once
#include <windows.h>
#include <shellscalingapi.h>
#include <shobjidl.h>
#include <chrono>
#include <optional>
#include <string>
#include <vector>
#include "raycastimport.h"
#include "theme.h"
#include "ui.h"
#pragma comment(lib, "shcore")

namespace raycastui {

enum class TextEncoding { Utf8, Utf16Le, Ansi };

inline bool readTextFile(const std::wstring& path, std::wstring& text, bool& exists, TextEncoding& encoding) {
    text.clear();
    encoding = TextEncoding::Utf8;
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        exists = false;
        DWORD err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
    }
    exists = true;
    std::vector<BYTE> bytes;
    if (!clip::readFileBytes(path, 16u << 20, bytes)) return false;
    if (bytes.size() >= 2 && bytes[0] == 0xff && bytes[1] == 0xfe) {
        if ((bytes.size() - 2) % 2 != 0) return false;
        encoding = TextEncoding::Utf16Le;
        size_t chars = (bytes.size() - 2) / 2;
        text.resize(chars);
        if (chars) memcpy(text.data(), bytes.data() + 2, chars * sizeof(wchar_t));
        return true;
    }
    if (bytes.empty()) return true;
    size_t start = bytes.size() >= 3 && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf ? 3 : 0;
    if (start == bytes.size()) return true;
    const char* data = (const char*)bytes.data() + start;
    int length = (int)(bytes.size() - start);
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, length, nullptr, 0);
    UINT codePage = CP_UTF8, flags = MB_ERR_INVALID_CHARS;
    if (n <= 0) {
        encoding = TextEncoding::Ansi;
        codePage = CP_ACP;
        flags = 0;
        n = MultiByteToWideChar(codePage, flags, data, length, nullptr, 0);
    }
    if (n <= 0) return false;
    text.resize((size_t)n);
    MultiByteToWideChar(codePage, flags, data, length, text.data(), n);
    return true;
}

inline bool writeTextFile(const std::wstring& path, const std::wstring& text, TextEncoding encoding) {
    if (encoding == TextEncoding::Ansi) {
        if (text.empty()) return clip::writeBytesAtomic(path, "", 0);
        int length = (int)text.size();
        BOOL usedDefault = FALSE;
        int n = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, text.data(), length, nullptr, 0, nullptr,
                                    &usedDefault);
        if (n > 0 && !usedDefault) {
            std::string bytes((size_t)n, '\0');
            WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, text.data(), length, bytes.data(), n, nullptr, nullptr);
            return clip::writeBytesAtomic(path, bytes.data(), bytes.size());
        }
        encoding = TextEncoding::Utf16Le;  // promoted so newly imported non-ASCII text survives
    }
    if (encoding == TextEncoding::Utf16Le) {
        std::vector<BYTE> bytes;
        bytes.reserve(2 + text.size() * sizeof(wchar_t));
        bytes.push_back(0xff);
        bytes.push_back(0xfe);
        const BYTE* p = (const BYTE*)text.data();
        bytes.insert(bytes.end(), p, p + text.size() * sizeof(wchar_t));
        return clip::writeBytesAtomic(path, bytes.data(), bytes.size());
    }
    std::string utf8 = raycastimport::toUtf8(text);
    if (!text.empty() && utf8.empty()) return false;
    return clip::writeBytesAtomic(path, utf8.data(), utf8.size());
}

// Copies the file aside before a change; a missing file needs no backup.
inline bool backupFile(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
    }
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t stamp[32];
    swprintf_s(stamp, L"%04u%02u%02u-%02u%02u%02u", (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
               (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond);
    std::wstring base = path + L".bak-" + stamp;
    for (int attempt = 1; attempt < 1000; ++attempt) {
        std::wstring candidate = attempt == 1 ? base : base + L"-" + std::to_wstring(attempt);
        if (CopyFileW(path.c_str(), candidate.c_str(), TRUE)) return true;
        if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    }
    return false;
}

inline std::optional<std::wstring> pickFile(HWND owner) {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return std::nullopt;
    COMDLG_FILTERSPEC types[] = {{L"Raycast export", L"*.rayconfig"}, {L"All files", L"*.*"}};
    dialog->SetFileTypes(ARRAYSIZE(types), types);
    dialog->SetDefaultExtension(L"rayconfig");
    dialog->SetTitle(L"Import from Raycast");
    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options)))
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    std::optional<std::wstring> result;
    if (SUCCEEDED(dialog->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                result = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dialog->Release();
    return result;
}

struct PasswordState {
    std::wstring password;
    bool accepted = false;
    HWND edit = nullptr;
    HFONT font = nullptr;
    UINT dpi = 96;
};

inline LRESULT CALLBACK passwordProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* state = (PasswordState*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_CREATE: {
        auto* cs = (CREATESTRUCTW*)l;
        state = (PasswordState*)cs->lpCreateParams;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)state);
        auto S = [state](int v) { return MulDiv(v, (int)state->dpi, 96); };
        HWND label = CreateWindowExW(0, L"STATIC", L"&Passphrase for this Raycast export:", WS_CHILD | WS_VISIBLE,
                                     S(20), S(18), S(380), S(20), h, nullptr, cs->hInstance, nullptr);
        state->edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL,
                                      0, 0, 10, 10, h, (HMENU)(INT_PTR)100, cs->hInstance, nullptr);
        HWND cancel = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                      S(208), S(104), S(92), S(32), h, (HMENU)(INT_PTR)IDCANCEL, cs->hInstance, nullptr);
        HWND ok = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, S(308),
                                  S(104), S(92), S(32), h, (HMENU)(INT_PTR)IDOK, cs->hInstance, nullptr);
        state->font = theme::font(S(14));
        for (HWND child : {label, state->edit, ok, cancel}) SendMessageW(child, WM_SETFONT, (WPARAM)state->font, TRUE);
        ui::setTone(label, ui::kToneSub);
        ui::placeField(state->edit, RECT{S(20), S(46), S(400), S(78)}, S(10));
        SendMessageW(state->edit, EM_LIMITTEXT, 1024, 0);
        SetFocus(state->edit);
        return 0;
    }
    case WM_COMMAND:
        if (!state) break;
        if (LOWORD(w) == IDOK) {
            int len = GetWindowTextLengthW(state->edit);
            if (len < 0) len = 0;
            std::vector<wchar_t> buffer((size_t)len + 1, 0);
            GetWindowTextW(state->edit, buffer.data(), len + 1);
            state->password.assign(buffer.data(), (size_t)len);
            SecureZeroMemory(buffer.data(), buffer.size() * sizeof(wchar_t));
            state->accepted = true;
            DestroyWindow(h);
            return 0;
        }
        if (LOWORD(w) == IDCANCEL) {
            DestroyWindow(h);
            return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    }
    if (LRESULT out = 0; state && ui::handle(h, m, w, l, out, state->dpi)) return out;
    return DefWindowProcW(h, m, w, l);
}

inline std::optional<std::wstring> promptPassword(HWND owner) {
    static bool registered = false;
    const wchar_t* cls = L"TinycastRaycastPassword";
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = passwordProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return std::nullopt;
        registered = true;
    }
    PasswordState state;
    POINT cursor{};
    GetCursorPos(&cursor);
    UINT dpiY = 96;
    if (FAILED(GetDpiForMonitor(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &state.dpi,
                                &dpiY)))
        state.dpi = 96;
    RECT size{0, 0, MulDiv(420, (int)state.dpi, 96), MulDiv(156, (int)state.dpi, 96)};
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
                exStyle = WS_EX_DLGMODALFRAME | WS_EX_TOPMOST | WS_EX_CONTROLPARENT;
    AdjustWindowRectExForDpi(&size, style, FALSE, exStyle, state.dpi);
    HWND h = CreateWindowExW(exStyle, cls, L"Import from Raycast", style, 0, 0, size.right - size.left,
                             size.bottom - size.top, owner, nullptr, inst, &state);
    if (!h) return std::nullopt;
    ui::frame(h);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    RECT rc{};
    GetWindowRect(h, &rc);
    int width = rc.right - rc.left, height = rc.bottom - rc.top;
    int x = work.left + ((work.right - work.left) - width) / 2;
    int y = work.top + ((work.bottom - work.top) - height) / 2;
    SetWindowPos(h, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(h);
    SetFocus(state.edit);
    MSG msg;
    while (IsWindow(h) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (ui::enterPressesFocusedButton(&msg)) continue;
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(h, WM_COMMAND, IDOK, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(h, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(h, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (state.font) DeleteObject(state.font);
    std::optional<std::wstring> result;
    if (state.accepted) {
        result = state.password;
        SecureZeroMemory(state.password.data(), state.password.size() * sizeof(wchar_t));
        state.password.clear();
    }
    return result;
}

struct Outcome {
    bool cancelled = false;
    std::wstring error;  // already translated into a user-facing message
    raycastimport::Summary summary;
};

inline Outcome run(const std::wstring& settingsPath, const std::wstring& snippetsPath,
                   const std::wstring& clipsPath, clip::History& history, HWND owner) {
    Outcome out;
    auto file = pickFile(owner);
    if (!file) {
        out.cancelled = true;
        return out;
    }
    std::vector<BYTE> raw;
    if (!clip::readFileBytes(*file, 600u << 20, raw)) {
        out.error = L"The Raycast export could not be read.";
        return out;
    }
    if (!raycastimport::isExport(raw.data(), raw.size())) {
        out.error = raycastimport::errorText(raycastimport::Error::NotRaycastFile);
        return out;
    }
    auto passphrase = promptPassword(owner);
    if (!passphrase) {
        out.cancelled = true;
        return out;
    }
    std::string passUtf8 = raycastimport::toUtf8(*passphrase);
    SecureZeroMemory(passphrase->data(), passphrase->size() * sizeof(wchar_t));
    passphrase->clear();
    std::vector<BYTE> payload;
    raycastimport::Error error = raycastimport::decrypt(raw, passUtf8, payload);
    SecureZeroMemory(passUtf8.data(), passUtf8.size());
    if (error != raycastimport::Error::None) {
        out.error = raycastimport::errorText(error);
        return out;
    }
    raycastimport::Json root;
    bool parsedJson = raycastimport::parseJson(payload.data(), payload.size(), root);
    SecureZeroMemory(payload.data(), payload.size());
    if (!parsedJson || root.type != raycastimport::Json::Type::Object) {
        out.error = raycastimport::errorText(raycastimport::Error::Corrupt);
        return out;
    }
    double now = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
    raycastimport::Parsed parsed;
    raycastimport::mapPayload(root, now, parsed);

    std::wstring settingsText, snippetsText;
    bool settingsExists = false, snippetsExists = false;
    TextEncoding settingsEncoding = TextEncoding::Utf8, snippetsEncoding = TextEncoding::Utf8;
    if (!readTextFile(settingsPath, settingsText, settingsExists, settingsEncoding) ||
        !readTextFile(snippetsPath, snippetsText, snippetsExists, snippetsEncoding)) {
        out.error = L"Tinycast's settings or snippets file could not be read.";
        return out;
    }
    raycastimport::Summary& summary = out.summary;
    std::wstring mergedSettings = raycastimport::mergeSettings(settingsText, parsed, summary);
    std::wstring mergedSnippets = raycastimport::mergeSnippets(snippetsText, parsed, summary);

    bool clipWillChange = false;
    for (auto& c : parsed.clips) {
        if (c.text.empty() || c.text.size() > clip::kMaxChars ||
            c.text.find_first_not_of(L" \t\r\n") == std::wstring::npos)
            continue;
        bool duplicate = false;
        for (auto& e : history.entries)
            if (e.kind == clip::Kind::Text && e.text == c.text) {
                duplicate = true;
                break;
            }
        if (!duplicate) {
            clipWillChange = true;
            break;
        }
    }

    if (summary.settingsChanged && !backupFile(settingsPath)) {
        out.error = L"Could not back up settings.ini; nothing was changed.";
        return out;
    }
    if (summary.snippetsChanged && !backupFile(snippetsPath)) {
        out.error = L"Could not back up snippets.ini; nothing was changed.";
        return out;
    }
    if (clipWillChange && !backupFile(clipsPath)) {
        out.error = L"Could not back up clipboard history; nothing was changed.";
        return out;
    }
    if (summary.settingsChanged) {
        if (!writeTextFile(settingsPath, mergedSettings, settingsEncoding)) {
            summary.settingsChanged = false;
            out.error = L"Could not save settings.ini.";
            return out;
        }
    }
    if (summary.snippetsChanged) {
        if (!writeTextFile(snippetsPath, mergedSnippets, TextEncoding::Utf8)) {
            summary.snippetsChanged = false;
            out.error = L"Could not save snippets.ini.";
            return out;
        }
    }
    raycastimport::mergeClipboard(history, parsed, now, summary);
    return out;
}

inline std::wstring summaryText(const raycastimport::Summary& summary) {
    auto line = [](const wchar_t* label, const raycastimport::Counts& counts) {
        return std::wstring(label) + L": " + std::to_wstring(counts.imported) + L" imported, " +
               std::to_wstring(counts.skipped) + L" skipped\n";
    };
    std::wstring text = L"Raycast import finished.\n\n";
    text += line(L"Quicklinks", summary.quicklinks);
    text += line(L"Snippets", summary.snippets);
    text += line(L"Aliases", summary.aliases);
    text += line(L"Favorites", summary.favorites);
    text += line(L"Hotkeys", summary.hotkeys);
    text += line(L"Clipboard", summary.clipboard);
    if (summary.settingsChanged || summary.snippetsChanged || summary.clipboardChanged)
        text += L"\nBackups of changed files were saved beside them.";
    return text;
}

inline void showSummary(const raycastimport::Summary& summary) {
    MessageBoxW(nullptr, summaryText(summary).c_str(), L"Tinycast", MB_ICONINFORMATION | MB_OK);
}

}  // namespace raycastui
