// Aliases and Quicklinks list editor logic: section reading/rewriting and validation.
// Uses backup.h's comment-preserving INI helpers and atomic writer. AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <cwctype>
#include <string>
#include <utility>
#include <vector>
#include "backup.h"
#include "userlists.h"

namespace listeditors {

enum class Tab { Aliases, Quicklinks };

using Entry = std::pair<std::wstring, std::wstring>;  // name/alias, target

// Entries of one settings.ini section in file order; comments, blanks and malformed lines are skipped.
inline std::vector<Entry> readSection(const std::wstring& text, const wchar_t* section) {
    return backup::iniEntries(text, section);
}

// Rewrites only one section's key=value entries, keeping comments, other sections and their order.
inline std::wstring replaceSection(const std::wstring& text, const wchar_t* section, const std::vector<Entry>& entries) {
    std::vector<std::wstring> lines = backup::splitIniLines(text);
    backup::iniReplaceSection(lines, section, entries, false);
    return backup::joinIniLines(lines);
}

inline bool hasLineBreakOrNul(const std::wstring& s) {
    for (wchar_t c : s)
        if (c == L'\r' || c == L'\n' || c == L'\0') return true;
    return false;
}

// Empty on success; otherwise a message suitable for showing inline. excludeIndex is the row being edited.
inline std::wstring validateName(const std::wstring& rawName, const std::vector<Entry>& entries, int excludeIndex = -1) {
    if (hasLineBreakOrNul(rawName)) return L"Names cannot contain line breaks.";
    std::wstring name = userlists::trim(rawName);
    if (name.empty()) return L"Enter a name.";
    if (name.find(L'=') != std::wstring::npos) return L"Names cannot contain '='.";
    // parse() skips lines that start with a comment marker, so such a name would never load.
    if (name.front() == L';' || name.front() == L'#') return L"Names cannot start with ';' or '#'.";
    for (size_t i = 0; i < entries.size(); ++i)
        if ((int)i != excludeIndex && _wcsicmp(entries[i].first.c_str(), name.c_str()) == 0)
            return L"A name like this already exists.";
    return L"";
}

inline std::wstring validateTarget(const std::wstring& rawTarget, bool quicklink) {
    if (hasLineBreakOrNul(rawTarget)) return L"Targets cannot contain line breaks.";
    if (userlists::trim(rawTarget).empty())
        return quicklink ? L"Enter a URL or path." : L"Enter an app name, app ID, or command ID.";
    return L"";
}

inline std::wstring validateAliasTarget(const std::wstring& rawTarget) { return validateTarget(rawTarget, false); }

inline std::wstring validateQuicklinkTarget(const std::wstring& rawTarget) { return validateTarget(rawTarget, true); }

// Case-insensitive match against app names, app IDs and command IDs. '=' is fine in targets.
inline bool targetKnown(const std::wstring& rawTarget, const std::vector<std::wstring>& known) {
    std::wstring target = userlists::trim(rawTarget);
    if (target.empty()) return false;
    for (auto& k : known)
        if (_wcsicmp(k.c_str(), target.c_str()) == 0) return true;
    return false;
}

// A rough shape check for the quicklink target warning: URL scheme, host, Windows path, or a {token}.
inline bool looksLikeQuicklinkTarget(const std::wstring& rawTarget) {
    std::wstring t = userlists::trim(rawTarget);
    if (t.empty()) return false;
    size_t open = t.find(L'{');
    if (open != std::wstring::npos && t.find(L'}', open + 1) != std::wstring::npos) return true;
    if (t.size() >= 3 && iswalpha(t[0]) && t[1] == L':' && (t[2] == L'\\' || t[2] == L'/')) return true;
    if (t.rfind(L"\\\\", 0) == 0 || t.rfind(L"//", 0) == 0 || t[0] == L'/' || t[0] == L'\\') return true;
    if (t.find(L'\\') != std::wstring::npos) return true;
    if (t.rfind(L".\\", 0) == 0 || t.rfind(L"./", 0) == 0 || t.rfind(L"..\\", 0) == 0 ||
        t.rfind(L"../", 0) == 0)
        return true;
    size_t colon = t.find(L':');
    if (colon != std::wstring::npos && colon >= 2) {
        bool scheme = iswalpha(t[0]);
        for (size_t i = 1; scheme && i < colon; ++i) {
            wchar_t c = t[i];
            scheme = iswalpha(c) || iswdigit(c) || c == L'+' || c == L'-' || c == L'.';
        }
        std::wstring rest = t.substr(colon + 1);
        bool allDigits = !rest.empty();
        for (wchar_t c : rest)
            if (!iswdigit(c)) allDigits = false;
        if (scheme && !rest.empty() && !allDigits) return true;
    }
    std::wstring host = t.substr(0, t.find_first_of(L"/?#"));
    if (host.empty() || host.find_first_of(L" \t") != std::wstring::npos) return false;
    if (size_t port = host.rfind(L':'); port != std::wstring::npos) {
        bool digits = port + 1 < host.size();
        for (size_t i = port + 1; digits && i < host.size(); ++i)
            if (!iswdigit(host[i])) digits = false;
        if (!digits) return false;
        host.resize(port);
    }
    int dots = 0;
    size_t labelStart = 0;
    for (size_t i = 0; i <= host.size(); ++i) {
        if (i != host.size() && host[i] != L'.') continue;
        if (i == labelStart) return false;
        if (i < host.size()) ++dots;
        labelStart = i + 1;
    }
    if (dots < 1) return false;
    std::wstring tld = host.substr(host.rfind(L'.') + 1);
    if (tld.size() < 2 || !iswalpha(tld[0])) return false;
    for (wchar_t c : tld)
        if (!iswalpha(c)) return false;
    return true;
}

// Missing file reads as empty text, so a fresh settings.ini can be created on save.
inline bool readSettingsText(const std::wstring& path, std::wstring& text) {
    text.clear();
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
    }
    std::vector<BYTE> bytes;
    if (!backup::readFileAll(path, bytes, 8u << 20)) return false;
    text = backup::decodeText(bytes);
    return true;
}

// UTF-16LE with BOM, matching what backup restore writes and Win32 profile APIs read.
inline bool writeSettingsText(const std::wstring& path, const std::wstring& text) {
    return backup::writeFileTextAtomic(path, text, true);
}

inline bool saveSection(const std::wstring& path, const wchar_t* section, const std::vector<Entry>& entries) {
    std::wstring existing;
    if (!readSettingsText(path, existing)) return false;
    return writeSettingsText(path, replaceSection(existing, section, entries));
}

}  // namespace listeditors
