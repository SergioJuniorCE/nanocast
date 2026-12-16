// Settings window logic: reads and edits settings.ini as text, preserving comments and unknown keys,
// and validates editable values. Pure logic plus small file helpers; the window lives in settingsui.h.
// AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <optional>
#include <string>
#include <vector>
#include "ai.h"
#include "backup.h"
#include "hotkey.h"

namespace settings {

struct Values {
    std::wstring hotkey, clipboardHotkey;  // [General]
    std::wstring uninstallKey = L"Delete";
    bool checkUpdates = false, confirmSystemCommands = true, snippetKeywords = false, clipboardHistory = true;
    bool extensionsEnabled = false;  // [Extensions]
    bool quickActionsEnabled = false;  // [QuickActions]
    bool cameraEnabled = false;        // [Camera]
    bool mcpEnabled = false;           // [MCP]
    bool dictationEnabled = false;     // [Dictation]
    std::wstring dictationLanguage;
    bool aiEnabled = false;  // [AI]
    ai::Provider aiProvider = ai::Provider::OpenAICompatible;
    std::wstring aiModel, aiBaseUrl;
    bool syncEnabled = false;  // [General]
    std::wstring syncFolder;
};

// First value for a key in a section, whether or not it is empty; nullopt when the key is absent.
inline std::optional<std::wstring> lookup(const std::wstring& text, const wchar_t* section, const wchar_t* key) {
    std::wstring current;
    bool in = false;
    for (auto& line : backup::splitIniLines(text)) {
        std::wstring name;
        if (backup::iniSectionHeader(line, name)) {
            in = _wcsicmp(name.c_str(), section) == 0;
            continue;
        }
        if (!in) continue;
        std::wstring k, v;
        if (backup::iniKeyValue(line, k, v) && _wcsicmp(k.c_str(), key) == 0) return v;
    }
    return std::nullopt;
}

inline bool truthy(const std::wstring& value) { return ai::parseBool(value); }

inline Values normalize(Values v) {
    v.hotkey = ai::trim(v.hotkey);
    v.clipboardHotkey = ai::trim(v.clipboardHotkey);
    v.uninstallKey = ai::trim(v.uninstallKey);
    v.dictationLanguage = ai::trim(v.dictationLanguage);
    v.aiModel = ai::trim(v.aiModel);
    v.aiBaseUrl = ai::trim(v.aiBaseUrl);
    v.syncFolder = ai::trim(v.syncFolder);
    return v;
}

inline Values load(const std::wstring& text) {
    Values v;
    auto raw = [&](const wchar_t* section, const wchar_t* key) { return lookup(text, section, key); };
    auto str = [&](const wchar_t* section, const wchar_t* key) {
        auto found = raw(section, key);
        return found ? ai::trim(*found) : std::wstring();
    };
    auto flag = [&](const wchar_t* section, const wchar_t* key) {
        auto found = raw(section, key);
        return found && truthy(*found);
    };
    v.hotkey = str(L"General", L"hotkey");
    v.clipboardHotkey = str(L"General", L"clipboardHotkey");
    if (auto found = raw(L"General", L"uninstallKey")) v.uninstallKey = ai::trim(*found);
    v.checkUpdates = flag(L"General", L"checkUpdates");
    if (auto found = raw(L"General", L"confirmSystemCommands")) {
        std::wstring s = ai::lower(ai::trim(*found));
        v.confirmSystemCommands = s.empty() || (s != L"0" && s != L"off" && s != L"false" && s != L"no");
    }
    v.snippetKeywords = flag(L"General", L"snippetKeywords");
    if (auto found = raw(L"General", L"clipboardHistory"))
        v.clipboardHistory = _wcsicmp(ai::trim(*found).c_str(), L"off") != 0;
    v.syncEnabled = flag(L"General", L"syncEnabled");
    v.syncFolder = str(L"General", L"syncFolder");
    v.extensionsEnabled = flag(L"Extensions", L"enabled");
    v.quickActionsEnabled = flag(L"QuickActions", L"enabled");
    v.cameraEnabled = flag(L"Camera", L"enabled");
    v.mcpEnabled = flag(L"MCP", L"enabled");
    v.dictationEnabled = flag(L"Dictation", L"enabled");
    v.dictationLanguage = str(L"Dictation", L"language");
    v.aiEnabled = flag(L"AI", L"enabled");
    if (auto found = raw(L"AI", L"provider")) v.aiProvider = ai::parseProvider(*found);
    v.aiModel = str(L"AI", L"model");
    v.aiBaseUrl = str(L"AI", L"baseUrl");
    if (v.aiBaseUrl.empty()) v.aiBaseUrl = str(L"AI", L"base_url");
    return v;
}

// Applies only fields that differ from `original` onto `existing`, keeping comments and unknown keys.
inline std::wstring apply(const std::wstring& existing, const Values& original, const Values& updated, bool& changed) {
    Values before = normalize(original), after = normalize(updated);
    std::vector<std::wstring> lines = backup::splitIniLines(existing);
    changed = false;
    auto setText = [&](const wchar_t* section, const wchar_t* key, const std::wstring& a, const std::wstring& b) {
        if (a == b) return;
        backup::iniSetSectionKey(lines, section, key, b);
        changed = true;
    };
    auto setFlag = [&](const wchar_t* section, const wchar_t* key, bool a, bool b) {
        if (a == b) return;
        backup::iniSetSectionKey(lines, section, key, b ? L"1" : L"0");
        changed = true;
    };
    setText(L"General", L"hotkey", before.hotkey, after.hotkey);
    setText(L"General", L"clipboardHotkey", before.clipboardHotkey, after.clipboardHotkey);
    setText(L"General", L"uninstallKey", before.uninstallKey, after.uninstallKey);
    setFlag(L"General", L"checkUpdates", before.checkUpdates, after.checkUpdates);
    setFlag(L"General", L"confirmSystemCommands", before.confirmSystemCommands, after.confirmSystemCommands);
    setFlag(L"General", L"snippetKeywords", before.snippetKeywords, after.snippetKeywords);
    if (before.clipboardHistory != after.clipboardHistory) {
        backup::iniSetSectionKey(lines, L"General", L"clipboardHistory", after.clipboardHistory ? L"on" : L"off");
        changed = true;
    }
    setFlag(L"General", L"syncEnabled", before.syncEnabled, after.syncEnabled);
    setText(L"General", L"syncFolder", before.syncFolder, after.syncFolder);
    setFlag(L"Extensions", L"enabled", before.extensionsEnabled, after.extensionsEnabled);
    setFlag(L"QuickActions", L"enabled", before.quickActionsEnabled, after.quickActionsEnabled);
    setFlag(L"Camera", L"enabled", before.cameraEnabled, after.cameraEnabled);
    setFlag(L"MCP", L"enabled", before.mcpEnabled, after.mcpEnabled);
    setFlag(L"Dictation", L"enabled", before.dictationEnabled, after.dictationEnabled);
    setText(L"Dictation", L"language", before.dictationLanguage, after.dictationLanguage);
    setFlag(L"AI", L"enabled", before.aiEnabled, after.aiEnabled);
    if (before.aiProvider != after.aiProvider) {
        backup::iniSetSectionKey(lines, L"AI", L"provider", ai::providerId(after.aiProvider));
        changed = true;
    }
    setText(L"AI", L"model", before.aiModel, after.aiModel);
    const wchar_t* baseKey = !lookup(existing, L"AI", L"baseUrl") && lookup(existing, L"AI", L"base_url")
                                 ? L"base_url"
                                 : L"baseUrl";
    setText(L"AI", baseKey, before.aiBaseUrl, after.aiBaseUrl);
    return changed ? backup::joinIniLines(lines) : existing;
}

struct Issues {
    std::wstring hotkey, clipboardHotkey, uninstallKey, aiBaseUrl;
    bool ok() const { return hotkey.empty() && clipboardHotkey.empty() && uninstallKey.empty() && aiBaseUrl.empty(); }
};

inline Issues validate(const Values& values) {
    Values v = normalize(values);
    Issues issues;
    auto launcher = v.hotkey.empty() ? std::optional<hotkey::Hotkey>() : hotkey::parse(v.hotkey);
    auto clipboard = v.clipboardHotkey.empty() ? std::optional<hotkey::Hotkey>() : hotkey::parse(v.clipboardHotkey);
    if (!v.hotkey.empty() && !launcher && !hotkey::winOnly(v.hotkey)) issues.hotkey = L"Not a hotkey NanoCast can read.";
    if (!v.clipboardHotkey.empty() && !clipboard) issues.clipboardHotkey = L"Not a hotkey NanoCast can read.";
    if (v.clipboardHistory && launcher && clipboard && launcher->mods == clipboard->mods && launcher->vk == clipboard->vk) {
        issues.hotkey = L"Already used by Clipboard History.";
        issues.clipboardHotkey = L"Already used by the launcher hotkey.";
    }
    if (!v.uninstallKey.empty() && !hotkey::parse(v.uninstallKey)) issues.uninstallKey = L"Not a key NanoCast can read.";
    if (!v.aiBaseUrl.empty()) {
        URL_COMPONENTS uc{};
        std::wstring host, target, error;
        if (!ai::crackEndpoint(v.aiBaseUrl, uc, host, target, error)) issues.aiBaseUrl = error;
    }
    return issues;
}

// Canonical text that hotkey::parse reads back; empty when the key can't be named.
inline std::wstring formatHotkey(UINT mods, UINT vk) {
    if (!vk) return L"";
    switch (vk) {
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_LWIN: case VK_RWIN: case VK_APPS:
        return L"";
    }
    std::wstring key;
    switch (vk) {
    case VK_SPACE: key = L"Space"; break;
    case VK_TAB: key = L"Tab"; break;
    case VK_RETURN: key = L"Enter"; break;
    case VK_ESCAPE: key = L"Esc"; break;
    case VK_BACK: key = L"Backspace"; break;
    case VK_INSERT: key = L"Insert"; break;
    case VK_DELETE: key = L"Delete"; break;
    case VK_HOME: key = L"Home"; break;
    case VK_END: key = L"End"; break;
    case VK_PRIOR: key = L"PageUp"; break;
    case VK_NEXT: key = L"PageDown"; break;
    case VK_UP: key = L"Up"; break;
    case VK_DOWN: key = L"Down"; break;
    case VK_LEFT: key = L"Left"; break;
    case VK_RIGHT: key = L"Right"; break;
    default:
        if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
            key = std::wstring(1, (wchar_t)vk);
        } else if (vk >= VK_F1 && vk <= VK_F24) {
            key = L"F" + std::to_wstring(vk - VK_F1 + 1);
        } else {
            UINT ch = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR);
            if (ch >= 0x20 && ch < 0x7F) key = std::wstring(1, (wchar_t)ch);
        }
        break;
    }
    if (key.empty()) return L"";
    std::wstring out;
    if (mods & MOD_CONTROL) out += L"Ctrl+";
    if (mods & MOD_ALT) out += L"Alt+";
    if (mods & MOD_SHIFT) out += L"Shift+";
    if (mods & MOD_WIN) out += L"Win+";
    out += key;
    return hotkey::parse(out) ? out : L"";
}

inline std::wstring readText(const std::wstring& path, bool& exists) {
    exists = GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    std::vector<BYTE> bytes;
    if (!backup::readFileAll(path, bytes, 16u << 20)) return L"";
    return backup::decodeText(bytes);
}

}  // namespace settings
