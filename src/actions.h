// Secondary actions for the selected palette row (Ctrl+K), through the shell's own context menu.
// AGPL-3.0, as Tinycast. No UI beyond a tracked popup menu; state lives in main.cpp.
#pragma once
#include <windows.h>
#include <shlguid.h>
#include <shobjidl.h>
#include <cwchar>
#include <string>
#include <vector>
#pragma comment(lib, "shell32")
#pragma comment(lib, "ole32")
#pragma comment(lib, "uuid")

namespace actions {

enum class Kind { App, Answer, ClipboardCommand, Clip, Window };
enum class Id {
    Open, RunAsAdmin, OpenFileLocation, CopyName, CopyAppId,
    CopyAnswer, CopyAnswerGrouped, Paste, Copy, DeleteEntry, TogglePin,
    CloseWindow, MinimizeWindow,
};

struct Item {
    Id id;
    const wchar_t* label;  // '&' marks the keyboard accelerator
};

struct Target {
    Kind kind = Kind::App;
    int row = 0;  // selected row in the palette, passed back to the handlers
    bool pinned = false;  // Clip: whether the entry is pinned, so the menu offers Unpin instead of Pin
    const std::wstring* appName = nullptr;
    const std::wstring* appId = nullptr;
    const std::wstring* answerCopy = nullptr;
    const std::wstring* answerGrouped = nullptr;
};

struct Handlers {
    void* ctx = nullptr;
    void (*run)(void* ctx, int row, bool copyOnly) = nullptr;  // Enter / Ctrl+Enter on the row
    void (*copyText)(void* ctx, const std::wstring& text) = nullptr;
    void (*deleteClip)(void* ctx, int row) = nullptr;
    void (*windowAction)(void* ctx, int row, Id id) = nullptr;
    void (*togglePin)(void* ctx, int row) = nullptr;
};

inline std::vector<Item> itemsFor(Kind kind, bool runAsAdministrator = false, bool openFileLocation = false,
                                  bool pinned = false) {
    std::vector<Item> out;
    switch (kind) {
    case Kind::App:
        out.push_back({Id::Open, L"&Open"});
        if (runAsAdministrator) out.push_back({Id::RunAsAdmin, L"&Run as administrator"});
        if (openFileLocation) out.push_back({Id::OpenFileLocation, L"Open &file location"});
        out.push_back({Id::CopyName, L"&Copy name"});
        out.push_back({Id::CopyAppId, L"Copy app &ID"});
        break;
    case Kind::Answer:
        out.push_back({Id::CopyAnswer, L"&Copy answer"});
        out.push_back({Id::CopyAnswerGrouped, L"Copy &with grouping"});
        break;
    case Kind::ClipboardCommand:
        out.push_back({Id::Open, L"&Open"});
        break;
    case Kind::Clip:
        out.push_back({Id::Paste, L"&Paste"});
        out.push_back({Id::Copy, L"&Copy"});
        out.push_back({Id::TogglePin, pinned ? L"&Unpin" : L"P&in"});
        out.push_back({Id::DeleteEntry, L"&Delete entry"});
        break;
    case Kind::Window:
        out.push_back({Id::CloseWindow, L"&Close window"});
        out.push_back({Id::MinimizeWindow, L"&Minimize"});
        break;
    }
    return out;
}

struct ShellVerbs {
    bool runAs = false, location = false;
};

inline bool findVerb(IContextMenu* menu, HMENU hmenu, const wchar_t* verb) {
    int count = GetMenuItemCount(hmenu);
    for (int i = 0; i < count; ++i) {
        MENUITEMINFOW info{sizeof info};
        info.fMask = MIIM_SUBMENU | MIIM_ID;
        if (!GetMenuItemInfoW(hmenu, i, TRUE, &info)) continue;
        if (info.hSubMenu) {
            if (findVerb(menu, info.hSubMenu, verb)) return true;
        } else if (info.wID) {
            wchar_t name[64];
            if (SUCCEEDED(menu->GetCommandString(info.wID, GCS_VERBW, nullptr,
                                                 reinterpret_cast<LPSTR>(name), ARRAYSIZE(name))) &&
                _wcsicmp(name, verb) == 0)
                return true;
        }
    }
    return false;
}

// Store apps usually expose neither verb, so only ask the shell what the item supports.
inline ShellVerbs queryVerbs(const std::wstring& appId) {
    ShellVerbs result;
    IShellItem* item = nullptr;
    IContextMenu* menu = nullptr;
    std::wstring path = L"shell:AppsFolder\\" + appId;
    if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) &&
        SUCCEEDED(item->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(&menu)))) {
        HMENU hmenu = CreatePopupMenu();
        if (hmenu && SUCCEEDED(menu->QueryContextMenu(hmenu, 0, 1, 0x6FFF, CMF_NORMAL))) {
            result.runAs = findVerb(menu, hmenu, L"runas");
            result.location = findVerb(menu, hmenu, L"openfilelocation");
        }
        if (hmenu) DestroyMenu(hmenu);
    }
    if (menu) menu->Release();
    if (item) item->Release();
    return result;
}

inline void invokeVerb(HWND owner, const std::wstring& appId, const char* verb) {
    IShellItem* item = nullptr;
    IContextMenu* menu = nullptr;
    std::wstring path = L"shell:AppsFolder\\" + appId;
    if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) &&
        SUCCEEDED(item->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(&menu)))) {
        CMINVOKECOMMANDINFO info{};
        info.cbSize = sizeof info;
        info.hwnd = owner;
        info.lpVerb = verb;
        info.nShow = SW_SHOWNORMAL;
        menu->InvokeCommand(&info);
    }
    if (menu) menu->Release();
    if (item) item->Release();
}

inline void show(HWND owner, POINT at, const Target& target, const Handlers& handlers) {
    ShellVerbs verbs;
    if (target.kind == Kind::App && target.appId) verbs = queryVerbs(*target.appId);
    auto items = itemsFor(target.kind, verbs.runAs, verbs.location, target.pinned);
    if (items.empty()) return;

    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    for (size_t i = 0; i < items.size(); ++i)
        AppendMenuW(menu, MF_STRING, (UINT_PTR)(i + 1), items[i].label);
    int cmd = (int)TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, at.x, at.y, owner, nullptr);
    DestroyMenu(menu);
    if (cmd < 1 || cmd > (int)items.size()) return;

    switch (items[cmd - 1].id) {
    case Id::Open:
    case Id::Paste: handlers.run(handlers.ctx, target.row, false); break;
    case Id::Copy: handlers.run(handlers.ctx, target.row, true); break;
    case Id::DeleteEntry: handlers.deleteClip(handlers.ctx, target.row); break;
    case Id::TogglePin:
        if (handlers.togglePin) handlers.togglePin(handlers.ctx, target.row);
        break;
    case Id::RunAsAdmin: invokeVerb(owner, *target.appId, "runas"); ShowWindow(owner, SW_HIDE); break;
    case Id::OpenFileLocation: invokeVerb(owner, *target.appId, "openfilelocation"); ShowWindow(owner, SW_HIDE); break;
    case Id::CopyName:
        if (target.appName) handlers.copyText(handlers.ctx, *target.appName);
        ShowWindow(owner, SW_HIDE);
        break;
    case Id::CopyAppId:
        if (target.appId) handlers.copyText(handlers.ctx, *target.appId);
        ShowWindow(owner, SW_HIDE);
        break;
    case Id::CopyAnswer:
        if (target.answerCopy) handlers.copyText(handlers.ctx, *target.answerCopy);
        ShowWindow(owner, SW_HIDE);
        break;
    case Id::CopyAnswerGrouped:
        if (target.answerGrouped) handlers.copyText(handlers.ctx, *target.answerGrouped);
        ShowWindow(owner, SW_HIDE);
        break;
    case Id::CloseWindow:
    case Id::MinimizeWindow:
        if (handlers.windowAction) handlers.windowAction(handlers.ctx, target.row, items[cmd - 1].id);
        break;
    }
}

}  // namespace actions
