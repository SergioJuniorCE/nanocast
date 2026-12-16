// Secondary actions for the selected palette row (Ctrl+K), through the shell's own context menu.
// AGPL-3.0, as Tinycast. Shown in the actionmenu popover; state lives in main.cpp.
#pragma once
#include <windows.h>
#include <shellapi.h>
#include <shlguid.h>
#include <shobjidl.h>
#include <cwchar>
#include <string>
#include <vector>
#include "actionmenu.h"
#pragma comment(lib, "shell32")
#pragma comment(lib, "ole32")
#pragma comment(lib, "uuid")
#pragma comment(lib, "advapi32")

namespace actions {

enum class Kind { App, Answer, PlainAnswer, ClipboardCommand, Clip, Window, Emoji, File, Layout, Room, Calendar, Note, Dictionary, McpTool };
enum class Id {
    Open, RunAsAdmin, OpenFileLocation, CopyName, CopyAppId, Uninstall,
    CopyAnswer, CopyAnswerGrouped, Paste, Copy, DeleteEntry, TogglePin, CopyPath,
    CloseWindow, MinimizeWindow, DeleteLayout, EnterRoom, NextLayout, RememberArrangement, ChooseWindows,
    DeleteRoom, JoinMeeting, CopyMeetingLink, CopyContents, DeleteNote, CopyWord, CopyDefinition, CopyToolName,
};

struct Item {
    Id id;
    const wchar_t* label;  // '&' marks the keyboard accelerator
};

struct Target {
    Kind kind = Kind::App;
    int row = 0;  // selected row in the palette, passed back to the handlers
    bool pinned = false;  // Clip: whether the entry is pinned, so the menu offers Unpin instead of Pin
    const wchar_t* title = nullptr;  // the row's name, atop the menu
    const std::wstring* appName = nullptr;
    const std::wstring* appId = nullptr;
    const std::wstring* answerCopy = nullptr;
    const std::wstring* answerGrouped = nullptr;
    const std::wstring* filePath = nullptr;
    const std::wstring* calendarLink = nullptr;
    const std::wstring* noteText = nullptr;
    const std::wstring* word = nullptr;
    const std::wstring* definition = nullptr;
    const std::wstring* toolName = nullptr;
};

struct Handlers {
    void* ctx = nullptr;
    void (*run)(void* ctx, int row, bool copyOnly) = nullptr;  // Enter / Ctrl+Enter on the row
    void (*copyText)(void* ctx, const std::wstring& text) = nullptr;
    void (*deleteClip)(void* ctx, int row) = nullptr;
    void (*windowAction)(void* ctx, int row, Id id) = nullptr;
    void (*togglePin)(void* ctx, int row) = nullptr;
    void (*deleteLayout)(void* ctx, int row) = nullptr;
    void (*roomAction)(void* ctx, int row, Id id) = nullptr;
    void (*deleteNote)(void* ctx, int row) = nullptr;
    void (*dismiss)(void* ctx) = nullptr;
};

inline std::vector<Item> itemsFor(Kind kind, bool runAsAdministrator = false, bool openFileLocation = false,
                                  bool pinned = false, bool calendarHasLink = false) {
    std::vector<Item> out;
    switch (kind) {
    case Kind::App:
        out.push_back({Id::Open, L"&Open"});
        if (runAsAdministrator) out.push_back({Id::RunAsAdmin, L"&Run as administrator"});
        if (openFileLocation) out.push_back({Id::OpenFileLocation, L"Open &file location"});
        out.push_back({Id::CopyName, L"&Copy name"});
        out.push_back({Id::CopyAppId, L"Copy app &ID"});
        out.push_back({Id::Uninstall, L"&Uninstall"});
        break;
    case Kind::PlainAnswer:
    case Kind::Answer:
        out.push_back({Id::CopyAnswer, L"&Copy answer"});
        if (kind == Kind::Answer) out.push_back({Id::CopyAnswerGrouped, L"Copy &with grouping"});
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
    case Kind::Emoji:
        out.push_back({Id::Paste, L"&Paste"});
        out.push_back({Id::Copy, L"&Copy"});
        break;
    case Kind::Window:
        out.push_back({Id::CloseWindow, L"&Close window"});
        out.push_back({Id::MinimizeWindow, L"&Minimize"});
        break;
    case Kind::File:
        out.push_back({Id::Open, L"&Open"});
        out.push_back({Id::OpenFileLocation, L"Open &file location"});
        out.push_back({Id::CopyPath, L"Copy &path"});
        break;
    case Kind::Layout:
        out.push_back({Id::DeleteLayout, L"&Delete layout"});
        break;
    case Kind::Room:
        out.push_back({Id::EnterRoom, L"&Enter room"});
        out.push_back({Id::NextLayout, L"&Next layout"});
        out.push_back({Id::RememberArrangement, L"&Remember arrangement"});
        out.push_back({Id::ChooseWindows, L"Choose &windows"});
        out.push_back({Id::DeleteRoom, L"&Delete room"});
        break;
    case Kind::Calendar:
        if (calendarHasLink) {
            out.push_back({Id::JoinMeeting, L"&Join meeting"});
            out.push_back({Id::CopyMeetingLink, L"Copy &link"});
        }
        break;
    case Kind::Note:
        out.push_back({Id::Open, L"&Open"});
        out.push_back({Id::CopyContents, L"Copy &contents"});
        out.push_back({Id::DeleteNote, L"&Delete note"});
        break;
    case Kind::Dictionary:
        out.push_back({Id::CopyWord, L"Copy &word"});
        out.push_back({Id::CopyDefinition, L"Copy &definition"});
        break;
    case Kind::McpTool:
        out.push_back({Id::CopyToolName, L"Copy tool &name"});
        break;
    }
    return out;
}

inline wchar_t glyph(Id id) {
    switch (id) {
    case Id::Open:
    case Id::EnterRoom: return 0xE8A7;  // OpenInNewWindow
    case Id::RunAsAdmin: return 0xEA18;  // Shield
    case Id::OpenFileLocation: return 0xE838;  // FolderOpen
    case Id::Paste: return 0xE77F;
    case Id::TogglePin: return 0xE718;
    case Id::CloseWindow: return 0xE711;  // Cancel
    case Id::MinimizeWindow: return 0xE921;  // ChromeMinimize
    case Id::NextLayout: return 0xE8AB;  // Switch
    case Id::RememberArrangement: return 0xE74E;  // Save
    case Id::ChooseWindows: return 0xE762;  // MultiSelect
    case Id::JoinMeeting: return 0xE714;  // Video
    case Id::CopyMeetingLink: return 0xE71B;  // Link
    case Id::Uninstall:
    case Id::DeleteEntry:
    case Id::DeleteLayout:
    case Id::DeleteRoom:
    case Id::DeleteNote: return 0xE74D;  // Delete
    default: return 0xE8C8;  // Copy: every remaining action copies something
    }
}

// Run, copy, manage, then destructive last, as Raycast groups them.
inline int group(Id id) {
    switch (id) {
    case Id::Open:
    case Id::Paste:
    case Id::RunAsAdmin:
    case Id::OpenFileLocation:
    case Id::EnterRoom:
    case Id::JoinMeeting: return 0;
    case Id::TogglePin:
    case Id::MinimizeWindow:
    case Id::NextLayout:
    case Id::RememberArrangement:
    case Id::ChooseWindows: return 2;
    case Id::Uninstall:
    case Id::DeleteEntry:
    case Id::DeleteLayout:
    case Id::DeleteRoom:
    case Id::DeleteNote:
    case Id::CloseWindow: return 3;
    default: return 1;
    }
}

// Only what the palette's Enter and Ctrl+Enter run (handlers.run), so the keycaps never promise more.
inline const wchar_t* keys(Id id) {
    switch (id) {
    case Id::Open:
    case Id::Paste:
    case Id::JoinMeeting: return L"\uE751";  // Return key glyph
    case Id::Copy:
    case Id::CopyMeetingLink: return L"Ctrl \uE751";
    default: return nullptr;
    }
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

struct UninstallEntry {
    std::wstring displayName, installLocation, uninstallString;
};

inline std::wstring trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

inline std::wstring normalizeLocation(const std::wstring& s) {
    std::wstring out = trim(s);
    for (auto& c : out) {
        if (c == L'/') c = L'\\';
        else if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    while (!out.empty() && out.back() == L'\\') out.pop_back();
    return out;
}

// Display name match wins; else the longest InstallLocation containing the hint. Entries without an
// UninstallString are skipped (QuietUninstallString is never used).
inline int findUninstallEntry(const std::vector<UninstallEntry>& entries, const std::wstring& appName,
                              const std::wstring& locationHint = {}) {
    std::wstring name = trim(appName);
    if (!name.empty()) {
        for (size_t i = 0; i < entries.size(); ++i) {
            if (trim(entries[i].uninstallString).empty()) continue;
            if (_wcsicmp(trim(entries[i].displayName).c_str(), name.c_str()) == 0) return static_cast<int>(i);
        }
    }
    std::wstring hint = normalizeLocation(locationHint);
    if (!hint.empty()) {
        int best = -1;
        size_t bestLen = 0;
        for (size_t i = 0; i < entries.size(); ++i) {
            if (trim(entries[i].uninstallString).empty()) continue;
            std::wstring loc = normalizeLocation(entries[i].installLocation);
            if (loc.empty() || loc.size() < bestLen) continue;
            bool contains = hint == loc || (hint.size() > loc.size() && hint.compare(0, loc.size(), loc) == 0 &&
                                            hint[loc.size()] == L'\\');
            if (contains) {
                best = static_cast<int>(i);
                bestLen = loc.size();
            }
        }
        if (best >= 0) return best;
    }
    return -1;
}

// Packaged (UWP/MSIX) apps have an AppUserModelID of the form PackageFamilyName!AppId.
inline bool isPackagedAppId(const std::wstring& appId) {
    return appId.find(L'!') != std::wstring::npos;
}

inline std::wstring regValue(HKEY key, const wchar_t* name) {
    DWORD type = 0, size = 0;
    constexpr DWORD flags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ;
    if (RegGetValueW(key, nullptr, name, flags, &type, nullptr, &size) != ERROR_SUCCESS || size <= sizeof(wchar_t))
        return L"";
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(key, nullptr, name, flags, &type, value.data(), &size) != ERROR_SUCCESS) return L"";
    value.resize(wcsnlen(value.c_str(), value.size()));
    return value;
}

inline void collectUninstallEntries(HKEY root, const wchar_t* path, std::vector<UninstallEntry>& out) {
    HKEY key;
    if (RegOpenKeyExW(root, path, 0, KEY_READ, &key) != ERROR_SUCCESS) return;
    for (DWORD index = 0;; ++index) {
        wchar_t name[256];
        DWORD len = static_cast<DWORD>(ARRAYSIZE(name));
        LONG r = RegEnumKeyExW(key, index, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) continue;
        HKEY sub;
        if (RegOpenKeyExW(key, name, 0, KEY_READ, &sub) != ERROR_SUCCESS) continue;
        DWORD component = 0, size = sizeof component, type = 0;
        bool hidden = RegQueryValueExW(sub, L"SystemComponent", nullptr, &type,
                                       reinterpret_cast<LPBYTE>(&component), &size) == ERROR_SUCCESS &&
                      type == REG_DWORD && component == 1;
        if (!hidden) {
            UninstallEntry entry{regValue(sub, L"DisplayName"), regValue(sub, L"InstallLocation"),
                                 regValue(sub, L"UninstallString")};
            if (!entry.displayName.empty() || !entry.installLocation.empty()) out.push_back(std::move(entry));
        }
        RegCloseKey(sub);
    }
    RegCloseKey(key);
}

inline std::vector<UninstallEntry> uninstallEntries() {
    std::vector<UninstallEntry> entries;
    const wchar_t* uninstall = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    const wchar_t* wow = L"Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    collectUninstallEntries(HKEY_CURRENT_USER, uninstall, entries);
    collectUninstallEntries(HKEY_LOCAL_MACHINE, uninstall, entries);
    collectUninstallEntries(HKEY_CURRENT_USER, wow, entries);
    collectUninstallEntries(HKEY_LOCAL_MACHINE, wow, entries);
    return entries;
}

inline bool confirmUninstall(HWND owner, const std::wstring& name) {
    std::wstring text =
        L"Uninstall \"" + name + L"\"?\n\nThe app's own uninstaller will open and may ask for confirmation.";
    return MessageBoxW(owner, text.c_str(), L"Uninstall app", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES;
}

inline bool runUninstallString(const std::wstring& command) {
    std::wstring cmd = trim(command);
    if (cmd.empty()) return false;
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

inline void uninstallApp(HWND owner, const std::wstring& name, const std::wstring& appId) {
    if (!confirmUninstall(owner, name)) return;
    std::wstring command;
    if (!isPackagedAppId(appId)) {
        auto entries = uninstallEntries();
        int i = findUninstallEntry(entries, name, appId);
        if (i >= 0) command = entries[static_cast<size_t>(i)].uninstallString;
    }
    if (!runUninstallString(command))
        ShellExecuteW(owner, L"open", L"ms-settings:appsfeatures", nullptr, nullptr, SW_SHOWNORMAL);
}

// `at` is the menu's bottom-right corner, in screen pixels.
inline void show(HWND owner, POINT at, const Target& target, const Handlers& handlers) {
    ShellVerbs verbs;
    if (target.kind == Kind::App && target.appId) verbs = queryVerbs(*target.appId);
    auto items = itemsFor(target.kind, verbs.runAs, verbs.location, target.pinned, target.calendarLink != nullptr);
    if (items.empty()) return;

    std::vector<actionmenu::Entry> entries;
    for (const Item& item : items) entries.push_back({glyph(item.id), item.label, keys(item.id), group(item.id)});
    int chosen = actionmenu::show(owner, at, target.title, entries);
    if (chosen < 0) return;
    Id id = items[(size_t)chosen].id;

    switch (id) {
    case Id::Open:
    case Id::Paste: handlers.run(handlers.ctx, target.row, false); break;
    case Id::Copy: handlers.run(handlers.ctx, target.row, true); break;
    case Id::DeleteEntry: handlers.deleteClip(handlers.ctx, target.row); break;
    case Id::TogglePin:
        if (handlers.togglePin) handlers.togglePin(handlers.ctx, target.row);
        break;
    case Id::RunAsAdmin: invokeVerb(owner, *target.appId, "runas"); ShowWindow(owner, SW_HIDE); break;
    case Id::OpenFileLocation:
        if (target.kind == Kind::File && target.filePath) {
            std::wstring args = L"/select,\"" + *target.filePath + L"\"";
            ShellExecuteW(owner, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        } else {
            invokeVerb(owner, *target.appId, "openfilelocation");
        }
        ShowWindow(owner, SW_HIDE);
        break;
    case Id::CopyPath:
        if (target.filePath) handlers.copyText(handlers.ctx, *target.filePath);
        ShowWindow(owner, SW_HIDE);
        break;
    case Id::CopyName:
        if (target.appName) handlers.copyText(handlers.ctx, *target.appName);
        ShowWindow(owner, SW_HIDE);
        break;
    case Id::CopyAppId:
        if (target.appId) handlers.copyText(handlers.ctx, *target.appId);
        ShowWindow(owner, SW_HIDE);
        break;
    case Id::Uninstall:
        if (target.appName && target.appId) uninstallApp(owner, *target.appName, *target.appId);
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
        if (handlers.windowAction) handlers.windowAction(handlers.ctx, target.row, id);
        break;
    case Id::DeleteLayout:
        if (handlers.deleteLayout) handlers.deleteLayout(handlers.ctx, target.row);
        break;
    case Id::EnterRoom:
    case Id::NextLayout:
    case Id::RememberArrangement:
    case Id::ChooseWindows:
    case Id::DeleteRoom:
        if (handlers.roomAction) handlers.roomAction(handlers.ctx, target.row, id);
        break;
    case Id::JoinMeeting:
        handlers.run(handlers.ctx, target.row, false);
        break;
    case Id::CopyMeetingLink:
        handlers.run(handlers.ctx, target.row, true);
        break;
    case Id::CopyContents:
        if (target.noteText) handlers.copyText(handlers.ctx, *target.noteText);
        ShowWindow(owner, SW_HIDE);
        break;
    case Id::DeleteNote:
        if (handlers.deleteNote) handlers.deleteNote(handlers.ctx, target.row);
        break;
    case Id::CopyWord:
        if (target.word) handlers.copyText(handlers.ctx, *target.word);
        if (handlers.dismiss) handlers.dismiss(handlers.ctx);
        else ShowWindow(owner, SW_HIDE);
        break;
    case Id::CopyDefinition:
        if (target.definition) handlers.copyText(handlers.ctx, *target.definition);
        if (handlers.dismiss) handlers.dismiss(handlers.ctx);
        else ShowWindow(owner, SW_HIDE);
        break;
    case Id::CopyToolName:
        if (target.toolName) handlers.copyText(handlers.ctx, *target.toolName);
        if (handlers.dismiss) handlers.dismiss(handlers.ctx);
        else ShowWindow(owner, SW_HIDE);
        break;
    }
}

}  // namespace actions
