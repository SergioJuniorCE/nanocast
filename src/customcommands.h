// User-defined commands: [Commands] in settings.ini and scripts under %APPDATA%\Tinycast\scripts.
// Pure parsing, quoting and placeholder logic (plus a small folder scan); running lives in main.cpp.
// AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <algorithm>
#include <climits>
#include <cwctype>
#include <string>
#include <vector>

namespace customcommands {

struct Entry {
    std::wstring name, line, id;  // line keeps a leading '!' marker; id is "command:<name>"
};

inline std::wstring trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

inline std::wstring idOf(const std::wstring& name) { return L"command:" + name; }

// NUL-separated (GetPrivateProfileSection) or newline text of "Name=command line" entries.
// Duplicate names are dropped, case-insensitively, keeping the first.
inline std::vector<Entry> parseSection(const std::wstring& section) {
    std::vector<Entry> entries;
    size_t start = 0;
    while (start <= section.size()) {
        size_t end = start;
        while (end < section.size() && section[end] != L'\0' && section[end] != L'\n') ++end;
        std::wstring line = trim(section.substr(start, end - start));
        start = end + 1;
        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring name = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (name.empty() || value.empty()) continue;
        bool duplicate = std::any_of(entries.begin(), entries.end(),
                                     [&](const Entry& e) { return _wcsicmp(e.name.c_str(), name.c_str()) == 0; });
        if (!duplicate) entries.push_back({name, value, idOf(name)});
    }
    return entries;
}

inline bool showsOutput(const std::wstring& line) {
    std::wstring text = trim(line);
    return !text.empty() && text[0] == L'!';
}

// Script output screen limits: keep the last 64 KB of stdout/stderr and wait at most 15 seconds.
constexpr size_t kOutputBytes = 64 * 1024;
constexpr size_t kOutputLines = 500;
constexpr DWORD kOutputTimeoutMs = 15000;

// Keeps the last maxBytes, dropping any partial UTF-8 sequence at the cut.
inline std::string tailBytes(const std::string& raw, size_t maxBytes) {
    if (raw.size() <= maxBytes) return raw;
    size_t start = raw.size() - maxBytes;
    while (start < raw.size() && ((unsigned char)raw[start] & 0xC0) == 0x80) ++start;
    return raw.substr(start);
}

inline std::wstring decodeOutput(const std::string& raw) {
    if (raw.empty() || raw.size() > (size_t)INT_MAX) return L"";
    const int len = (int)raw.size();
    std::wstring text;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(), len, nullptr, 0);
    if (n > 0) {
        text.resize((size_t)n);
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(), len, text.data(), n);
    } else {
        for (UINT cp : {CP_OEMCP, CP_ACP}) {
            n = MultiByteToWideChar(cp, 0, raw.data(), len, nullptr, 0);
            if (n <= 0) continue;
            text.resize((size_t)n);
            MultiByteToWideChar(cp, 0, raw.data(), len, text.data(), n);
            break;
        }
    }
    if (text.empty()) return L"";
    if (text[0] == 0xFEFF) text.erase(text.begin());
    std::wstring out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\0') continue;
        if (text[i] == L'\r') {
            if (i + 1 < text.size() && text[i + 1] == L'\n') ++i;
            out += L'\n';
        } else {
            out += text[i];
        }
    }
    return out;
}

// Last maxBytes decoded and split into lines; a final line break is not an extra blank line and at most
// maxLines newest lines are kept.
inline std::vector<std::wstring> prepareOutput(const std::string& raw, size_t maxBytes = kOutputBytes,
                                               size_t maxLines = kOutputLines) {
    std::wstring text = decodeOutput(tailBytes(raw, maxBytes));
    std::vector<std::wstring> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t nl = text.find(L'\n', start);
        if (nl == std::wstring::npos) nl = text.size();
        lines.push_back(text.substr(start, nl - start));
        if (nl == text.size()) break;
        start = nl + 1;
    }
    if (!lines.empty() && lines.back().empty()) lines.pop_back();
    if (lines.size() > maxLines) lines.erase(lines.begin(), lines.end() - (ptrdiff_t)maxLines);
    return lines;
}

struct OutputResult {
    bool started = false, timedOut = false;
    DWORD exitCode = 0;
    std::wstring error;
    std::vector<std::wstring> lines;
};

// Runs commandLine hidden with stdout and stderr captured through a pipe. Blocks until exit or timeout;
// callers run it on a worker thread. Output is kept bounded while reading, so a noisy script cannot grow memory.
inline OutputResult captureOutput(const std::wstring& commandLine, const std::wstring& workingDir,
                                  size_t maxBytes = kOutputBytes, DWORD timeoutMs = kOutputTimeoutMs) {
    OutputResult result;
    if (commandLine.empty()) {
        result.error = L"The command is empty.";
        return result;
    }
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) {
        result.error = L"Could not create a pipe for the script output.";
        return result;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{sizeof si};
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nul != INVALID_HANDLE_VALUE ? nul : nullptr;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    PROCESS_INFORMATION pi{};
    std::wstring command = commandLine;  // CreateProcessW may edit the buffer
    BOOL ok = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                             workingDir.empty() ? nullptr : workingDir.c_str(), &si, &pi);
    DWORD createError = ok ? 0 : GetLastError();
    CloseHandle(writePipe);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(readPipe);
        result.error = L"Could not run the command (error " + std::to_wstring(createError) + L").";
        return result;
    }
    result.started = true;
    CloseHandle(pi.hThread);
    std::string raw;
    raw.reserve((std::min)(maxBytes, (size_t)8192));
    auto drain = [&] {
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) break;
            char buf[4096];
            DWORD want = (std::min)(avail, (DWORD)sizeof buf), got = 0;
            if (!ReadFile(readPipe, buf, want, &got, nullptr) || got == 0) break;
            raw.append(buf, got);
            if (raw.size() > maxBytes) raw.erase(0, raw.size() - maxBytes);
        }
    };
    ULONGLONG deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        drain();
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) {
            drain();
            DWORD code = 0;
            if (GetExitCodeProcess(pi.hProcess, &code)) result.exitCode = code;
            break;
        }
        ULONGLONG nowMs = GetTickCount64();
        if (nowMs >= deadline) {
            result.timedOut = true;
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 1000);
            drain();
            break;
        }
        DWORD pause = (DWORD)(std::min)((ULONGLONG)20, deadline - nowMs);
        Sleep(pause ? pause : 1);
    }
    CloseHandle(readPipe);
    CloseHandle(pi.hProcess);
    result.lines = prepareOutput(raw, maxBytes, kOutputLines);
    return result;
}

inline std::wstring commandText(const std::wstring& line) {
    std::wstring text = trim(line);
    if (!text.empty() && text[0] == L'!') text = trim(text.substr(1));
    return text;
}

inline bool hasPlaceholder(const std::wstring& line) { return line.find(L"{query}") != std::wstring::npos; }

// "type name, space, argument": splits `raw` at a case-insensitive prefix `trigger`; the rest is trimmed.
inline bool takeArgument(const std::wstring& raw, const std::wstring& trigger, std::wstring& head, std::wstring& arg) {
    if (trigger.empty() || raw.size() < trigger.size()) return false;
    if (CompareStringOrdinal(raw.c_str(), (int)trigger.size(), trigger.c_str(), (int)trigger.size(), TRUE) != CSTR_EQUAL)
        return false;
    if (raw.size() == trigger.size()) {
        head = raw;
        arg.clear();
        return true;
    }
    if (raw[trigger.size()] != L' ' && raw[trigger.size()] != L'\t') return false;
    head = raw.substr(0, trigger.size());
    arg = trim(raw.substr(trigger.size() + 1));
    return true;
}

// One argument quoted for CommandLineToArgvW / the C runtime parser: backslashes before a quote are
// doubled and the quote escaped, trailing backslashes are doubled before the closing quote.
inline std::wstring quoteArg(const std::wstring& arg) {
    std::wstring out = L"\"";
    for (size_t i = 0; i < arg.size();) {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            ++backslashes;
            ++i;
        }
        if (i == arg.size()) {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out += L'"';
        } else {
            out.append(backslashes, L'\\');
            out += arg[i];
        }
        ++i;
    }
    out += L'"';
    return out;
}

// Replaces every {query} with the quoted argument; an empty argument removes the placeholder.
inline std::wstring expand(const std::wstring& line, const std::wstring& argument) {
    constexpr size_t kPlaceholder = 7;  // L"{query}"
    std::wstring out = commandText(line);
    std::wstring replacement = argument.empty() ? L"" : quoteArg(argument);
    for (size_t at = out.find(L"{query}"); at != std::wstring::npos; at = out.find(L"{query}", at + replacement.size()))
        out.replace(at, kPlaceholder, replacement);
    return out;
}

inline std::wstring lowerExtension(const std::wstring& filename) {
    size_t dot = filename.rfind(L'.');
    if (dot == std::wstring::npos) return L"";
    std::wstring ext = filename.substr(dot);
    for (auto& c : ext) c = (wchar_t)towlower(c);
    return ext;
}

// The command line for a script file in the scripts folder, forwarding {query} as its argument.
inline std::wstring scriptLine(const std::wstring& path, const std::wstring& extension) {
    std::wstring ext = extension;
    for (auto& c : ext) c = (wchar_t)towlower(c);
    if (ext == L".ps1") return L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + path + L"\" {query}";
    if (ext == L".cmd" || ext == L".bat") return L"cmd.exe /d /c call \"" + path + L"\" {query}";
    if (ext == L".lnk") return L"cmd.exe /d /c start \"\" \"" + path + L"\" {query}";
    return L"\"" + path + L"\" {query}";  // .exe
}

// Non-recursive scan; each supported file becomes a command named after its file stem.
inline std::vector<Entry> scanFolder(const std::wstring& dir) {
    std::vector<Entry> entries;
    if (dir.empty()) return entries;
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return entries;
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring filename = data.cFileName;
        std::wstring ext = lowerExtension(filename);
        if (ext != L".cmd" && ext != L".bat" && ext != L".ps1" && ext != L".exe" && ext != L".lnk") continue;
        std::wstring stem = filename.substr(0, filename.size() - ext.size());
        if (stem.empty()) continue;
        std::wstring path = dir + L"\\" + filename;
        entries.push_back({stem, scriptLine(path, ext), idOf(stem)});
    } while (FindNextFileW(find, &data));
    FindClose(find);
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        int c = _wcsicmp(a.name.c_str(), b.name.c_str());
        return c ? c < 0 : a.name < b.name;
    });
    std::vector<Entry> unique;
    for (auto& e : entries)
        if (unique.empty() || _wcsicmp(unique.back().name.c_str(), e.name.c_str()) != 0) unique.push_back(std::move(e));
    return unique;
}

// Scripts join the [Commands] entries; an ini command with the same name wins.
inline void appendScripts(std::vector<Entry>& entries, const std::wstring& dir) {
    for (auto& script : scanFolder(dir)) {
        bool exists = std::any_of(entries.begin(), entries.end(),
                                  [&](const Entry& e) { return _wcsicmp(e.name.c_str(), script.name.c_str()) == 0; });
        if (!exists) entries.push_back(std::move(script));
    }
}

}  // namespace customcommands
