// AI chat history and Markdown styling spans. Pure logic plus UTF-8 file helpers.
// Port of Tinycast's Features/AI chat session/title rules and Markdown block kinds.
// AGPL-3.0, as Tinycast. One JSON file per conversation under %APPDATA%\NanoCast\chats.
#pragma once
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cwctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "backup.h"

namespace aichat {

struct ToolCall {
    std::wstring id, name, arguments;
};

struct Message {
    std::wstring role;   // "user", "assistant" or "tool"
    std::wstring text;
    std::wstring state;  // "complete", "streaming" or "failed"
    std::vector<ToolCall> toolCalls;  // assistant tool calls
    std::wstring toolCallId;          // tool result: id of the call it answers
    std::wstring toolName;            // tool result: display name
    bool toolError = false;
};

struct Conversation {
    std::wstring id, title;
    long long created = 0, updated = 0;
    std::vector<Message> messages;
};

inline std::string toUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

inline std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    UINT flags = MB_ERR_INVALID_CHARS;
    if (n <= 0) {
        flags = 0;
        n = MultiByteToWideChar(CP_UTF8, flags, s.data(), (int)s.size(), nullptr, 0);
    }
    if (n <= 0) return {};
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, flags, s.data(), (int)s.size(), out.data(), n);
    return out;
}

inline std::wstring trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

inline bool ensureDirectory(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) return (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0) {
        std::wstring parent = path.substr(0, slash);
        if (!parent.empty() && parent.back() != L':') ensureDirectory(parent);
    }
    return CreateDirectoryW(path.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

inline long long nowSeconds() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER t;
    t.LowPart = ft.dwLowDateTime;
    t.HighPart = ft.dwHighDateTime;
    return (long long)((t.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

inline bool validId(const std::wstring& id) {
    if (id.empty() || id.size() > 64) return false;
    for (wchar_t c : id) {
        bool ok = (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'-' || c == L'_';
        if (!ok) return false;
    }
    return true;
}

inline std::wstring newId() {
    static std::atomic<uint32_t> counter{0};
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER t;
    t.LowPart = ft.dwLowDateTime;
    t.HighPart = ft.dwHighDateTime;
    uint64_t value = t.QuadPart ^ ((uint64_t)GetCurrentProcessId() << 32) ^
                     ((uint64_t)counter.fetch_add(1) * 0x9E3779B97F4A7C15ULL);
    wchar_t buf[40];
    swprintf_s(buf, L"%016llx%08x", (unsigned long long)value, (unsigned)GetCurrentThreadId());
    std::wstring id(buf);
    for (auto& c : id) c = (c >= L'A' && c <= L'F') ? (wchar_t)(c + 32) : c;
    return id;
}

// First line folded to one line, at most 60 characters, as upstream names a new conversation.
inline std::wstring titleFrom(const std::wstring& text) {
    std::wstring folded;
    bool space = false;
    for (wchar_t c : trim(text)) {
        if (iswspace(c)) {
            space = !folded.empty();
            continue;
        }
        if (space) folded += L' ';
        space = false;
        folded += c;
    }
    if (folded.empty()) return L"New Chat";
    if (folded.size() > 60) return folded.substr(0, 59) + L"\u2026";
    return folded;
}

inline const wchar_t* displayTitle(const Conversation& c) {
    return c.title.empty() ? L"New Chat" : c.title.c_str();
}

inline std::string conversationJson(const Conversation& c) {
    backup::Json root = backup::Json::objectValue();
    root.object["id"] = backup::Json::stringValue(toUtf8(c.id));
    root.object["title"] = backup::Json::stringValue(toUtf8(c.title));
    root.object["created"] = backup::Json::intValue(c.created);
    root.object["updated"] = backup::Json::intValue(c.updated);
    backup::Json messages = backup::Json::arrayValue();
    for (const auto& m : c.messages) {
        backup::Json item = backup::Json::objectValue();
        item.object["role"] = backup::Json::stringValue(toUtf8(m.role));
        item.object["text"] = backup::Json::stringValue(toUtf8(m.text));
        item.object["state"] = backup::Json::stringValue(toUtf8(m.state));
        if (!m.toolCalls.empty()) {
            backup::Json calls = backup::Json::arrayValue();
            for (const auto& call : m.toolCalls) {
                backup::Json entry = backup::Json::objectValue();
                entry.object["id"] = backup::Json::stringValue(toUtf8(call.id));
                entry.object["name"] = backup::Json::stringValue(toUtf8(call.name));
                entry.object["arguments"] = backup::Json::stringValue(toUtf8(call.arguments));
                calls.array.push_back(std::move(entry));
            }
            item.object["toolCalls"] = std::move(calls);
        }
        if (!m.toolCallId.empty()) item.object["toolCallId"] = backup::Json::stringValue(toUtf8(m.toolCallId));
        if (!m.toolName.empty()) item.object["toolName"] = backup::Json::stringValue(toUtf8(m.toolName));
        if (m.toolError) item.object["toolError"] = backup::Json::booleanValue(true);
        messages.array.push_back(std::move(item));
    }
    root.object["messages"] = std::move(messages);
    return backup::dumpJson(root, true) + "\n";
}

inline std::optional<Conversation> parseConversation(const std::string& text) {
    auto root = backup::parseJson(text);
    if (!root || root->kind != backup::Json::Kind::Object) return std::nullopt;
    Conversation c;
    const auto* id = root->get("id");
    const auto* title = root->get("title");
    const auto* created = root->get("created");
    const auto* updated = root->get("updated");
    const auto* messages = root->get("messages");
    if (!id || !id->str() || !title || !title->str() || !created || !updated || !messages ||
        messages->kind != backup::Json::Kind::Array)
        return std::nullopt;
    c.id = toWide(*id->str());
    if (!validId(c.id)) return std::nullopt;
    c.title = toWide(*title->str());
    c.created = created->i();
    c.updated = updated->i();
    for (const auto& item : messages->array) {
        if (item.kind != backup::Json::Kind::Object) return std::nullopt;
        const auto* role = item.get("role");
        const auto* msgText = item.get("text");
        const auto* state = item.get("state");
        if (!role || !role->str() || !msgText || !msgText->str()) return std::nullopt;
        Message m;
        m.role = toWide(*role->str());
        if (m.role != L"user" && m.role != L"assistant" && m.role != L"tool") return std::nullopt;
        m.text = toWide(*msgText->str());
        m.state = state && state->str() ? toWide(*state->str()) : L"complete";
        if (const auto* calls = item.get("toolCalls")) {
            if (calls->kind != backup::Json::Kind::Array) return std::nullopt;
            for (const auto& entry : calls->array) {
                if (entry.kind != backup::Json::Kind::Object) return std::nullopt;
                const auto* callId = entry.get("id");
                const auto* name = entry.get("name");
                const auto* args = entry.get("arguments");
                if (!callId || !callId->str() || !name || !name->str() || !args || !args->str())
                    return std::nullopt;
                m.toolCalls.push_back({toWide(*callId->str()), toWide(*name->str()), toWide(*args->str())});
            }
        }
        if (const auto* callId = item.get("toolCallId"); callId && callId->str()) m.toolCallId = toWide(*callId->str());
        if (const auto* name = item.get("toolName"); name && name->str()) m.toolName = toWide(*name->str());
        if (const auto* err = item.get("toolError"); err && err->kind == backup::Json::Kind::Bool)
            m.toolError = err->boolean;
        c.messages.push_back(std::move(m));
    }
    return c;
}

inline bool readFileBytes(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 || size.QuadPart > (32 << 20)) {
        CloseHandle(h);
        return false;
    }
    out.assign((size_t)size.QuadPart, '\0');
    DWORD got = 0;
    bool ok = out.empty() || (ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size());
    CloseHandle(h);
    return ok;
}

inline bool writeFileAtomic(const std::wstring& path, const std::string& bytes) {
    std::wstring temp = path + L".tmp";
    HANDLE h = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(h, bytes.data(), (DWORD)bytes.size(), &wrote, nullptr) && wrote == bytes.size();
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(temp.c_str());
        return false;
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp.c_str());
        return false;
    }
    return true;
}

inline std::wstring chatPath(const std::wstring& dir, const std::wstring& id) {
    return dir + L"\\" + id + L".json";
}

inline bool saveConversation(const std::wstring& dir, const Conversation& c) {
    if (!validId(c.id) || !ensureDirectory(dir)) return false;
    return writeFileAtomic(chatPath(dir, c.id), conversationJson(c));
}

inline std::optional<Conversation> loadConversation(const std::wstring& dir, const std::wstring& id) {
    if (!validId(id)) return std::nullopt;
    std::string bytes;
    if (!readFileBytes(chatPath(dir, id), bytes)) return std::nullopt;
    auto c = parseConversation(bytes);
    if (!c || c->id != id) return std::nullopt;
    return c;
}

inline std::vector<Conversation> listConversations(const std::wstring& dir) {
    std::vector<Conversation> out;
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW((dir + L"\\*.json").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return out;
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = data.cFileName;
        if (name.size() <= 5 || name.substr(name.size() - 5) != L".json") continue;
        std::wstring id = name.substr(0, name.size() - 5);
        if (auto c = loadConversation(dir, id)) out.push_back(std::move(*c));
    } while (FindNextFileW(find, &data));
    FindClose(find);
    std::sort(out.begin(), out.end(), [](const Conversation& a, const Conversation& b) {
        if (a.updated != b.updated) return a.updated > b.updated;
        return a.id > b.id;
    });
    return out;
}

inline bool deleteConversation(const std::wstring& dir, const std::wstring& id) {
    if (!validId(id)) return false;
    return DeleteFileW(chatPath(dir, id).c_str()) != 0 || GetLastError() == ERROR_FILE_NOT_FOUND;
}

// One-line transcript preview: whitespace folded, long text cut with an ellipsis.
inline std::wstring compactPreview(const std::wstring& text, size_t maxChars) {
    std::wstring folded;
    bool space = false;
    for (wchar_t c : trim(text)) {
        if (iswspace(c)) {
            space = !folded.empty();
            continue;
        }
        if (space) folded += L' ';
        space = false;
        folded += c;
    }
    if (folded.size() > maxChars) return folded.substr(0, maxChars > 0 ? maxChars - 1 : 0) + L"\u2026";
    return folded;
}

// ---- Markdown styling spans ----------------------------------------------
// Ranges index the normalized LF text. Renderers merge overlapping spans into per-character styles.

struct Span {
    int start = 0, end = 0;
    bool bold = false, italic = false, mono = false;
    bool codeBlock = false;
    bool marker = false;  // markdown syntax to hide (or dim) in the rendered transcript
    int heading = 0;      // 1..6
    int list = 0;         // 1-based list nesting level
};

inline bool isSpaceW(wchar_t c) { return iswspace(c) || c == L'\t'; }

inline void addSpan(std::vector<Span>& spans, int start, int end, bool bold, bool italic, bool mono, bool codeBlock,
                    bool marker, int heading, int list) {
    if (end <= start) return;
    Span s;
    s.start = start;
    s.end = end;
    s.bold = bold;
    s.italic = italic;
    s.mono = mono;
    s.codeBlock = codeBlock;
    s.marker = marker;
    s.heading = heading;
    s.list = list;
    spans.push_back(s);
}

inline void scanInline(const std::wstring& text, int start, int end, std::vector<Span>& spans, int depth) {
    if (depth > 4) return;
    int i = start;
    while (i < end) {
        wchar_t c = text[i];
        if (c == L'`') {
            int run = 1;
            while (i + run < end && text[i + run] == L'`') ++run;
            int close = i + run;
            while (close + run <= end) {
                if (text[close] == L'`') {
                    int closeRun = 1;
                    while (close + closeRun < end && text[close + closeRun] == L'`') ++closeRun;
                    if (closeRun == run) {
                        addSpan(spans, i, i + run, false, false, true, false, true, 0, 0);
                        addSpan(spans, i + run, close, false, false, true, false, false, 0, 0);
                        addSpan(spans, close, close + run, false, false, true, false, true, 0, 0);
                        i = close + run;
                        goto next;
                    }
                    close += closeRun;
                } else {
                    ++close;
                }
            }
            ++i;
            continue;
        }
        if ((c == L'*' || c == L'_') && i + 1 < end) {
            bool doubleMarker = text[i + 1] == c;
            int len = doubleMarker ? 2 : 1;
            int contentStart = i + len;
            if (contentStart < end && !isSpaceW(text[contentStart])) {
                int close = contentStart;
                int found = -1;
                while (close < end) {
                    if (text[close] == c) {
                        if (doubleMarker) {
                            if (close + 1 < end && text[close + 1] == c) {
                                found = close;
                                break;
                            }
                        } else if (close == contentStart || text[close - 1] != c) {
                            if (close + 1 >= end || text[close + 1] != c) {
                                found = close;
                                break;
                            }
                        }
                    }
                    ++close;
                }
                if (found > contentStart) {
                    for (int k = 0; k < len; ++k) {
                        addSpan(spans, i + k, i + k + 1, false, false, false, false, true, 0, 0);
                        addSpan(spans, found + k, found + k + 1, false, false, false, false, true, 0, 0);
                    }
                    if (doubleMarker) {
                        addSpan(spans, contentStart, found, true, false, false, false, false, 0, 0);
                    } else {
                        addSpan(spans, contentStart, found, false, true, false, false, false, 0, 0);
                    }
                    scanInline(text, contentStart, found, spans, depth + 1);
                    i = found + len;
                    continue;
                }
            }
        }
        ++i;
    next:;
    }
}

inline std::vector<Span> markdownSpans(const std::wstring& text) {
    std::vector<Span> spans;
    int n = (int)text.size();
    bool inCode = false;
    int lineStart = 0;
    while (lineStart <= n) {
        size_t found = text.find(L'\n', (size_t)lineStart);
        bool hasNewline = found != std::wstring::npos;
        int lineEnd = hasNewline ? (int)found : n;
        int lineAfter = hasNewline ? lineEnd + 1 : n;
        int first = lineStart;
        while (first < lineEnd && (text[first] == L' ' || text[first] == L'\t')) ++first;
        int last = lineEnd;
        while (last > first && (text[last - 1] == L' ' || text[last - 1] == L'\t')) --last;
        bool fenced = false;
        if (last - first >= 3 && (text[first] == L'`' || text[first] == L'~')) {
            wchar_t ch = text[first];
            int run = 0;
            while (first + run < last && text[first + run] == ch) ++run;
            if (run >= 3) fenced = true;  // opening lines may carry a language after the fence
        }
        if (inCode) {
            if (fenced) {
                addSpan(spans, lineStart, hasNewline ? lineAfter : lineEnd, false, false, true, true, true, 0, 0);
                inCode = false;
            } else {
                addSpan(spans, lineStart, hasNewline ? lineAfter : lineEnd, false, false, true, true, false, 0, 0);
            }
            lineStart = lineAfter;
            if (lineStart >= n && !hasNewline) break;
            continue;
        }
        if (fenced) {
            addSpan(spans, lineStart, hasNewline ? lineAfter : lineEnd, false, false, true, true, true, 0, 0);
            inCode = true;
            lineStart = lineAfter;
            if (lineStart >= n && !hasNewline) break;
            continue;
        }
        if (first < last) {
            // Heading: up to three leading spaces, 1-6 hashes, then space or end of line.
            int h = first;
            while (h < last && h - first < 3 && text[h] == L'#') ++h;
            int hashes = h - first;
            if (hashes >= 1 && hashes <= 6 && (h == last || text[h] == L' ' || text[h] == L'\t')) {
                int contentStart = h;
                while (contentStart < last && (text[contentStart] == L' ' || text[contentStart] == L'\t'))
                    ++contentStart;
                addSpan(spans, lineStart, lineEnd, true, false, false, false, false, hashes, 0);
                addSpan(spans, lineStart, contentStart, true, false, false, false, true, hashes, 0);
                scanInline(text, contentStart, lineEnd, spans, 0);
                lineStart = lineAfter;
                if (lineStart >= n && !hasNewline) break;
                continue;
            }
            // Horizontal rule.
            bool rule = true;
            int count = 0;
            wchar_t ruleChar = 0;
            for (int k = first; k < last; ++k) {
                if (text[k] == L' ') continue;
                if (text[k] != L'-' && text[k] != L'*' && text[k] != L'_') {
                    rule = false;
                    break;
                }
                if (!ruleChar) ruleChar = text[k];
                if (text[k] != ruleChar) {
                    rule = false;
                    break;
                }
                ++count;
            }
            if (rule && count >= 3) {
                addSpan(spans, lineStart, lineEnd, false, false, false, false, true, 0, 0);
                lineStart = lineAfter;
                if (lineStart >= n && !hasNewline) break;
                continue;
            }
            // Block quote.
            if (text[first] == L'>') {
                int contentStart = first + 1;
                if (contentStart < last && text[contentStart] == L' ') ++contentStart;
                addSpan(spans, lineStart, lineEnd, false, true, false, false, false, 0, 0);
                addSpan(spans, lineStart, contentStart, false, true, false, false, true, 0, 0);
                scanInline(text, contentStart, lineEnd, spans, 0);
                lineStart = lineAfter;
                if (lineStart >= n && !hasNewline) break;
                continue;
            }
            // List item: -, *, + or N. / N) followed by a space.
            int markerEnd = -1;
            if (first + 1 < last && (text[first] == L'-' || text[first] == L'*' || text[first] == L'+') &&
                (text[first + 1] == L' ' || text[first + 1] == L'\t')) {
                markerEnd = first + 1;
            } else if (first < last && text[first] >= L'0' && text[first] <= L'9') {
                int k = first;
                while (k < last && text[k] >= L'0' && text[k] <= L'9') ++k;
                if (k + 1 < last && (text[k] == L'.' || text[k] == L')') &&
                    (text[k + 1] == L' ' || text[k + 1] == L'\t'))
                    markerEnd = k + 1;
            }
            if (markerEnd >= 0) {
                int indent = (first - lineStart) / 2 + 1;
                addSpan(spans, lineStart, lineEnd, false, false, false, false, false, 0, indent);
                int contentStart = markerEnd;
                while (contentStart < last && (text[contentStart] == L' ' || text[contentStart] == L'\t'))
                    ++contentStart;
                scanInline(text, contentStart, lineEnd, spans, 0);
                lineStart = lineAfter;
                if (lineStart >= n && !hasNewline) break;
                continue;
            }
            scanInline(text, first, last, spans, 0);
        }
        lineStart = lineAfter;
        if (lineStart >= n && !hasNewline) break;
    }
    return spans;
}

}  // namespace aichat
