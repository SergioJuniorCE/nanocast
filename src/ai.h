// AI provider layer: settings, DPAPI key storage, request bodies, SSE decoders and WinHTTP streaming.
// Port of Tinycast's Features/AI (AIRequestBody, AIStreamDecoder, HTTPAIProvider, AIProviderFailure).
// AGPL-3.0, as Tinycast. Pure logic is testable without network access; WinHTTP runs per stream.
#pragma once
#include <windows.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include "backup.h"
#pragma comment(lib, "winhttp")
#pragma comment(lib, "crypt32")

namespace ai {

constexpr const wchar_t* kUserAgent = L"Tinycast-Windows";
constexpr const wchar_t* kCancelled = L"Cancelled";
constexpr int kMaxOutputTokens = 32000;

// ---- UTF-8 ---------------------------------------------------------------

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
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
    return s.substr(a, b - a);
}

inline std::wstring lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

inline bool blank(const std::wstring& s) { return trim(s).empty(); }

// ---- Configuration and settings ------------------------------------------

enum class Provider { OpenAICompatible, Anthropic };

struct Config {
    bool enabled = false;
    Provider provider = Provider::OpenAICompatible;
    std::wstring model;
    std::wstring baseUrl;
    std::wstring apiKey;  // loaded from the DPAPI file, never from settings.ini
};

inline std::wstring defaultBaseUrl(Provider p) {
    return p == Provider::Anthropic ? L"https://api.anthropic.com" : L"https://api.openai.com/v1";
}

inline const wchar_t* providerId(Provider p) {
    return p == Provider::Anthropic ? L"anthropic" : L"openai-compatible";
}

inline Provider parseProvider(const std::wstring& value) {
    std::wstring v = lower(trim(value));
    return v == L"anthropic" || v == L"claude" ? Provider::Anthropic : Provider::OpenAICompatible;
}

inline bool parseBool(const std::wstring& value) {
    std::wstring v = lower(trim(value));
    return v == L"1" || v == L"on" || v == L"true" || v == L"yes";
}

// Reads the NUL-separated section GetPrivateProfileSectionW returns. Unknown keys and apiKey are ignored:
// keys never belong in settings.ini.
inline void parseSettings(const std::wstring& section, Config& config) {
    config.enabled = false;
    config.provider = Provider::OpenAICompatible;
    config.model.clear();
    config.baseUrl.clear();
    config.apiKey.clear();
    size_t i = 0;
    while (i < section.size()) {
        size_t end = section.find(L'\0', i);
        if (end == std::wstring::npos) end = section.size();
        std::wstring line = trim(section.substr(i, end - i));
        i = end + 1;
        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring key = lower(trim(line.substr(0, eq)));
        std::wstring value = trim(line.substr(eq + 1));
        if (key == L"enabled") config.enabled = parseBool(value);
        else if (key == L"provider") config.provider = parseProvider(value);
        else if (key == L"model") config.model = value;
        else if (key == L"baseurl" || key == L"base_url") config.baseUrl = value;
    }
    if (config.baseUrl.empty()) config.baseUrl = defaultBaseUrl(config.provider);
}

inline std::mutex& configMutex() {
    static std::mutex m;
    return m;
}

inline Config& configSlot() {
    static Config config;
    return config;
}

inline void configure(const Config& config) {
    std::lock_guard<std::mutex> lock(configMutex());
    configSlot() = config;
}

inline Config currentConfig() {
    std::lock_guard<std::mutex> lock(configMutex());
    return configSlot();
}

// ---- DPAPI key storage ---------------------------------------------------

// File layout: "TCK1" then a CryptProtectData blob of count + length-prefixed UTF-8 name/key pairs.
inline bool storeKeys(const std::wstring& path, const std::map<std::wstring, std::wstring>& keys) {
    if (path.empty()) return false;
    std::string payload;
    auto put32 = [&](uint32_t v) {
        payload.push_back((char)(v & 0xFF));
        payload.push_back((char)((v >> 8) & 0xFF));
        payload.push_back((char)((v >> 16) & 0xFF));
        payload.push_back((char)((v >> 24) & 0xFF));
    };
    put32((uint32_t)keys.size());
    for (const auto& [name, key] : keys) {
        std::string n = toUtf8(name), k = toUtf8(key);
        if (n.size() > 0xFFFF || k.size() > 0xFFFF) return false;
        put32((uint32_t)n.size());
        payload += n;
        put32((uint32_t)k.size());
        payload += k;
    }
    DATA_BLOB in{(DWORD)payload.size(), (BYTE*)payload.data()};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"Tinycast AI keys", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return false;
    std::string file = "TCK1";
    file.append((const char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    std::wstring temp = path + L".tmp";
    HANDLE h = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(h, file.data(), (DWORD)file.size(), &wrote, nullptr) && wrote == file.size();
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

inline std::map<std::wstring, std::wstring> loadKeys(const std::wstring& path) {
    std::map<std::wstring, std::wstring> keys;
    if (path.empty()) return keys;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return keys;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 8 || size.QuadPart > (1 << 20)) {
        CloseHandle(h);
        return keys;
    }
    std::string file((size_t)size.QuadPart, '\0');
    DWORD got = 0;
    bool ok = ReadFile(h, file.data(), (DWORD)file.size(), &got, nullptr) && got == file.size();
    CloseHandle(h);
    if (!ok || file.compare(0, 4, "TCK1") != 0) return keys;
    DATA_BLOB in{(DWORD)(file.size() - 4), (BYTE*)file.data() + 4};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return keys;
    std::string payload((const char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    size_t at = 0;
    auto get32 = [&](uint32_t& v) {
        if (at + 4 > payload.size()) return false;
        v = (uint8_t)payload[at] | ((uint32_t)(uint8_t)payload[at + 1] << 8) |
            ((uint32_t)(uint8_t)payload[at + 2] << 16) | ((uint32_t)(uint8_t)payload[at + 3] << 24);
        at += 4;
        return true;
    };
    auto getString = [&](std::wstring& v) {
        uint32_t len = 0;
        if (!get32(len) || at + len > payload.size()) return false;
        v = toWide(payload.substr(at, len));
        at += len;
        return true;
    };
    uint32_t count = 0;
    if (!get32(count) || count > 256) return {};
    for (uint32_t k = 0; k < count; ++k) {
        std::wstring name, key;
        if (!getString(name) || !getString(key)) return {};
        keys[name] = key;
    }
    return keys;
}

inline std::wstring storedKey(const std::wstring& path, const std::wstring& name) {
    auto keys = loadKeys(path);
    auto it = keys.find(name);
    return it == keys.end() ? L"" : it->second;
}

inline bool setStoredKey(const std::wstring& path, const std::wstring& name, const std::wstring& key) {
    auto keys = loadKeys(path);
    if (key.empty()) keys.erase(name);
    else keys[name] = key;
    return storeKeys(path, keys);
}

// Updates the configured key for the current provider from the DPAPI file.
inline void loadStoredKey(const std::wstring& path) {
    Config c = currentConfig();
    c.apiKey = storedKey(path, providerId(c.provider));
    configure(c);
}

inline bool saveApiKey(const std::wstring& path, const std::wstring& key) {
    Config c = currentConfig();
    if (!setStoredKey(path, providerId(c.provider), trim(key))) return false;
    loadStoredKey(path);
    return true;
}

// ---- Request bodies ------------------------------------------------------

struct Tool {
    std::wstring name;
    std::wstring description;
    std::string parametersJson;  // JSON Schema object
};

struct ToolCall {
    std::wstring id;
    std::wstring name;
    std::string argumentsJson;
};

struct Message {
    std::wstring role;  // "user", "assistant", "system" or "tool"
    std::wstring text;
    std::vector<ToolCall> toolCalls;  // assistant tool calls
    std::wstring toolCallId;          // tool result: id of the call it answers
    bool toolError = false;           // tool result: MCP isError
};

struct Request {
    std::wstring system;
    std::vector<Message> messages;
    std::wstring model;  // empty uses the configured model
    std::vector<Tool> tools;
};

inline void appendJsonString(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out += (char)c;
            }
        }
    }
    out += '"';
}

inline std::string trimmedAscii(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}

// Embeds untrusted JSON (schemas, tool arguments) only after checking it is an object.
inline std::string jsonObjectOr(const std::string& raw, const char* fallback) {
    std::string trimmed = trimmedAscii(raw);
    if (trimmed.empty()) return fallback;
    auto parsed = backup::parseJson(trimmed);
    if (!parsed || parsed->kind != backup::Json::Kind::Object) return fallback;
    return trimmed;
}

inline void appendTools(std::string& out, Provider provider, const std::vector<Tool>& tools) {
    out += ",\"tools\":[";
    for (size_t i = 0; i < tools.size(); ++i) {
        if (i) out += ',';
        const Tool& tool = tools[i];
        if (provider == Provider::Anthropic) {
            out += "{\"name\":";
            appendJsonString(out, toUtf8(tool.name));
            if (!blank(tool.description)) {
                out += ",\"description\":";
                appendJsonString(out, toUtf8(tool.description));
            }
            out += ",\"input_schema\":";
            out += jsonObjectOr(tool.parametersJson, "{\"type\":\"object\"}");
            out += '}';
        } else {
            out += "{\"type\":\"function\",\"function\":{\"name\":";
            appendJsonString(out, toUtf8(tool.name));
            if (!blank(tool.description)) {
                out += ",\"description\":";
                appendJsonString(out, toUtf8(tool.description));
            }
            out += ",\"parameters\":";
            out += jsonObjectOr(tool.parametersJson, "{\"type\":\"object\"}");
            out += "}}";
        }
    }
    out += ']';
}

inline std::string requestBody(Provider provider, const Request& request) {
    std::string out;
    std::wstring model = trim(request.model);
    if (provider == Provider::Anthropic) {
        std::vector<std::wstring> systemParts;
        if (!blank(request.system)) systemParts.push_back(trim(request.system));
        for (const auto& m : request.messages)
            if (lower(m.role) == L"system" && !blank(m.text)) systemParts.push_back(trim(m.text));
        std::wstring system;
        for (size_t i = 0; i < systemParts.size(); ++i) {
            if (i) system += L"\n\n";
            system += systemParts[i];
        }
        out += "{\"model\":";
        appendJsonString(out, toUtf8(model));
        out += ",\"max_tokens\":";
        out += std::to_string(kMaxOutputTokens);
        out += ",\"stream\":true";
        if (!system.empty()) {
            out += ",\"system\":";
            appendJsonString(out, toUtf8(system));
        }
        if (!request.tools.empty()) appendTools(out, provider, request.tools);
        struct AnthropicMessage {
            std::wstring role;
            std::wstring text;
            bool blocks = false;
            bool toolResults = false;
            std::vector<std::string> parts;
        };
        std::vector<AnthropicMessage> messages;
        for (const auto& m : request.messages) {
            std::wstring role = lower(m.role);
            if (role == L"system") continue;
            if (role == L"tool") {
                if (messages.empty() || messages.back().role != L"user" || !messages.back().blocks ||
                    !messages.back().toolResults) {
                    AnthropicMessage group;
                    group.role = L"user";
                    group.blocks = true;
                    group.toolResults = true;
                    messages.push_back(std::move(group));
                }
                std::string block = "{\"type\":\"tool_result\",\"tool_use_id\":";
                appendJsonString(block, toUtf8(m.toolCallId));
                block += ",\"content\":";
                appendJsonString(block, toUtf8(m.text));
                if (m.toolError) block += ",\"is_error\":true";
                block += '}';
                messages.back().parts.push_back(std::move(block));
                continue;
            }
            if (role == L"assistant" && !m.toolCalls.empty()) {
                AnthropicMessage entry;
                entry.role = L"assistant";
                entry.blocks = true;
                if (!blank(m.text)) {
                    std::string part = "{\"type\":\"text\",\"text\":";
                    appendJsonString(part, toUtf8(m.text));
                    part += '}';
                    entry.parts.push_back(std::move(part));
                }
                for (const auto& call : m.toolCalls) {
                    std::string part = "{\"type\":\"tool_use\",\"id\":";
                    appendJsonString(part, toUtf8(call.id));
                    part += ",\"name\":";
                    appendJsonString(part, toUtf8(call.name));
                    part += ",\"input\":";
                    part += jsonObjectOr(call.argumentsJson, "{}");
                    part += '}';
                    entry.parts.push_back(std::move(part));
                }
                messages.push_back(std::move(entry));
                continue;
            }
            if (blank(m.text)) continue;
            if (role != L"assistant") role = L"user";
            AnthropicMessage entry;
            entry.role = role;
            entry.text = m.text;
            messages.push_back(std::move(entry));
        }
        out += ",\"messages\":[";
        for (size_t i = 0; i < messages.size(); ++i) {
            if (i) out += ',';
            out += "{\"role\":";
            appendJsonString(out, toUtf8(messages[i].role));
            out += ",\"content\":";
            if (messages[i].blocks) {
                out += '[';
                for (size_t k = 0; k < messages[i].parts.size(); ++k) {
                    if (k) out += ',';
                    out += messages[i].parts[k];
                }
                out += ']';
            } else {
                appendJsonString(out, toUtf8(messages[i].text));
            }
            out += '}';
        }
        out += "]}";
        return out;
    }
    out += "{\"model\":";
    appendJsonString(out, toUtf8(model));
    out += ",\"stream\":true";
    if (!request.tools.empty()) appendTools(out, provider, request.tools);
    out += ",\"messages\":[";
    bool first = true;
    auto next = [&]() {
        if (!first) out += ',';
        first = false;
    };
    if (!blank(request.system)) {
        next();
        out += "{\"role\":\"system\",\"content\":";
        appendJsonString(out, toUtf8(request.system));
        out += '}';
    }
    for (const auto& m : request.messages) {
        std::wstring role = lower(m.role);
        if (role == L"tool") {
            next();
            out += "{\"role\":\"tool\",\"tool_call_id\":";
            appendJsonString(out, toUtf8(m.toolCallId));
            out += ",\"content\":";
            appendJsonString(out, toUtf8(m.text));
            out += '}';
            continue;
        }
        if (role == L"assistant") {
            bool hasText = !blank(m.text), hasCalls = !m.toolCalls.empty();
            if (!hasText && !hasCalls) continue;
            next();
            out += "{\"role\":\"assistant\"";
            if (hasText) {
                out += ",\"content\":";
                appendJsonString(out, toUtf8(m.text));
            } else {
                out += ",\"content\":null";
            }
            if (hasCalls) {
                out += ",\"tool_calls\":[";
                for (size_t k = 0; k < m.toolCalls.size(); ++k) {
                    if (k) out += ',';
                    const auto& call = m.toolCalls[k];
                    out += "{\"id\":";
                    appendJsonString(out, toUtf8(call.id));
                    out += ",\"type\":\"function\",\"function\":{\"name\":";
                    appendJsonString(out, toUtf8(call.name));
                    out += ",\"arguments\":";
                    appendJsonString(out, call.argumentsJson);
                    out += "}}";
                }
                out += ']';
            }
            out += '}';
            continue;
        }
        if (role != L"system" && role != L"user") role = L"user";
        if (blank(m.text)) continue;
        next();
        out += "{\"role\":";
        appendJsonString(out, toUtf8(role));
        out += ",\"content\":";
        appendJsonString(out, toUtf8(m.text));
        out += '}';
    }
    out += "]}";
    return out;
}

// ---- Endpoint URLs -------------------------------------------------------

inline bool endsWith(const std::wstring& s, const wchar_t* suffix) {
    size_t n = wcslen(suffix);
    return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, suffix) == 0;
}

// Strips a trailing slash, then appends the provider's path unless it is already there, as upstream does.
inline std::wstring endpointUrl(Provider provider, const std::wstring& configuredBase) {
    std::wstring base = trim(configuredBase);
    if (base.empty()) base = defaultBaseUrl(provider);
    while (!base.empty() && base.back() == L'/') base.pop_back();
    if (provider == Provider::Anthropic) {
        if (endsWith(base, L"/messages")) return base;
        return base + L"/v1/messages";
    }
    if (endsWith(base, L"/chat/completions")) return base;
    return base + L"/chat/completions";
}

inline bool isLoopbackHost(const std::wstring& host) {
    return _wcsicmp(host.c_str(), L"localhost") == 0 || host == L"127.0.0.1" || host == L"::1";
}

// Validates the endpoint and fills the WinHTTP components. Remote plain HTTP is refused, as upstream does.
inline bool crackEndpoint(const std::wstring& url, URL_COMPONENTS& uc, std::wstring& host, std::wstring& target,
                          std::wstring& error) {
    wchar_t hostBuf[256] = L"", pathBuf[2048] = L"", extraBuf[1024] = L"";
    uc = {};
    uc.dwStructSize = sizeof uc;
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = (DWORD)std::size(hostBuf);
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = (DWORD)std::size(pathBuf);
    uc.lpszExtraInfo = extraBuf;
    uc.dwExtraInfoLength = (DWORD)std::size(extraBuf);
    if (url.empty() || url.size() >= 4096 || !WinHttpCrackUrl(url.c_str(), 0, 0, &uc) ||
        (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS)) {
        error = L"Enter a valid provider base URL.";
        return false;
    }
    host = hostBuf;
    target = pathBuf;
    target += extraBuf;
    if (target.empty()) target = L"/";
    if (uc.nScheme != INTERNET_SCHEME_HTTPS && !isLoopbackHost(host)) {
        error = L"Remote AI providers require an HTTPS base URL.";
        return false;
    }
    return true;
}

// ---- SSE parsing ---------------------------------------------------------

class SSEParser {
public:
    std::vector<std::string> feed(const char* data, size_t len) {
        if (len) buffer_.append(data, len);
        std::vector<std::string> payloads;
        for (;;) {
            std::string frame;
            if (!takeFrame(frame)) break;
            auto payload = Self::payload(frame);
            if (payload) payloads.push_back(std::move(*payload));
        }
        return payloads;
    }

    std::vector<std::string> feed(const std::string& bytes) { return feed(bytes.data(), bytes.size()); }

    std::vector<std::string> finish() {
        std::vector<std::string> payloads;
        if (!buffer_.empty()) {
            auto payload = Self::payload(buffer_);
            if (payload) payloads.push_back(std::move(*payload));
            buffer_.clear();
        }
        return payloads;
    }

    static std::optional<std::string> payload(std::string_view frame) {
        std::string text;
        text.reserve(frame.size());
        for (size_t i = 0; i < frame.size(); ++i) {
            if (frame[i] == '\r' && i + 1 < frame.size() && frame[i + 1] == '\n') {
                text += '\n';
                ++i;
            } else {
                text += frame[i];
            }
        }
        std::vector<std::string> dataLines;
        size_t start = 0;
        while (start <= text.size()) {
            size_t end = text.find('\n', start);
            std::string_view line = std::string_view(text).substr(start, end == std::string::npos ? end : end - start);
            if (!line.empty() && line[0] == ':') {
                // comment
            } else if (line == "data") {
                dataLines.emplace_back();
            } else if (line.substr(0, 5) == "data:") {
                line.remove_prefix(5);
                if (!line.empty() && line[0] == ' ') line.remove_prefix(1);
                dataLines.emplace_back(line);
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }
        if (dataLines.empty()) return std::nullopt;
        std::string joined;
        for (size_t i = 0; i < dataLines.size(); ++i) {
            if (i) joined += '\n';
            joined += dataLines[i];
        }
        return joined;
    }

private:
    using Self = SSEParser;

    bool takeFrame(std::string& frame) {
        size_t lf = buffer_.find("\n\n");
        size_t crlf = buffer_.find("\r\n\r\n");
        size_t pos = std::string::npos, skip = 0;
        if (lf != std::string::npos && (crlf == std::string::npos || lf < crlf)) {
            pos = lf;
            skip = 2;
        } else if (crlf != std::string::npos) {
            pos = crlf;
            skip = 4;
        }
        if (pos == std::string::npos) return false;
        frame = buffer_.substr(0, pos);
        buffer_.erase(0, pos + skip);
        return true;
    }

    std::string buffer_;
};

// ---- Streaming decoders --------------------------------------------------

inline const backup::Json* member(const backup::Json* object, const char* key) {
    return object && object->kind == backup::Json::Kind::Object ? object->get(key) : nullptr;
}

inline std::wstring findMessageIn(const backup::Json& json, int depth = 0) {
    if (depth >= 8) return L"";
    using Kind = backup::Json::Kind;
    if (json.kind == Kind::Array) {
        for (const auto& item : json.array) {
            auto found = findMessageIn(item, depth + 1);
            if (!found.empty()) return found;
        }
        return L"";
    }
    if (json.kind == Kind::String) {
        std::wstring text = trim(toWide(json.string));
        if (text.empty() || text[0] == L'<') return L"";
        return text;
    }
    if (json.kind != Kind::Object) return L"";
    for (const char* key : {"message", "detail", "msg", "error_message"}) {
        if (auto found = member(&json, key)) {
            auto text = findMessageIn(*found, depth + 1);
            if (!text.empty()) return text;
        }
    }
    if (auto error = member(&json, "error")) {
        if (error->kind == Kind::String) {
            auto text = findMessageIn(*error, depth + 1);
            if (!text.empty()) return text;
        } else if (error->kind == Kind::Object) {
            auto text = findMessageIn(*error, depth + 1);
            if (!text.empty()) return text;
        }
    }
    return L"";
}

inline std::wstring providerMessage(const std::string& body) {
    auto parsed = backup::parseJson(body);
    if (!parsed) return L"";
    return findMessageIn(*parsed);
}

inline std::wstring redact(std::wstring text, const std::wstring& secret) {
    if (secret.size() < 8) return text;
    size_t at = 0;
    while ((at = text.find(secret, at)) != std::wstring::npos) {
        text.replace(at, secret.size(), L"[redacted]");
        at += 10;
    }
    return text;
}

inline std::wstring keptMessage(std::wstring text, const std::wstring& secret) {
    text = redact(std::move(text), secret);
    return text.size() > 600 ? text.substr(0, 600) + L"..." : text;
}

inline std::wstring statusDescription(int status, const std::wstring& retryAfter, const std::string& body,
                                      const std::wstring& secret) {
    std::wstring line;
    switch (status) {
    case 401:
    case 403: line = L"API key rejected - check it in Settings."; break;
    case 429: {
        bool digits = !retryAfter.empty();
        for (wchar_t c : retryAfter) if (c < L'0' || c > L'9') digits = false;
        line = digits ? L"Rate limit reached - retry after " + retryAfter + L" seconds."
                      : L"Rate limit reached - try again later.";
        break;
    }
    default:
        if (status >= 500 && status <= 599)
            line = L"The provider is temporarily unavailable (HTTP " + std::to_wstring(status) + L").";
        else
            line = L"The provider rejected the model or request (HTTP " + std::to_wstring(status) + L").";
        break;
    }
    std::wstring said = keptMessage(providerMessage(body), secret);
    return said.empty() ? line : line + L"\n\n" + said;
}

class Decoder {
public:
    explicit Decoder(Provider provider, std::wstring secret = {})
        : provider_(provider), secret_(std::move(secret)) {}

    bool feed(const std::string& bytes, std::vector<std::wstring>& deltas, std::wstring& error) {
        return feed(bytes.data(), bytes.size(), deltas, error);
    }

    bool feed(const char* data, size_t len, std::vector<std::wstring>& deltas, std::wstring& error) {
        if (terminal_) return true;
        for (auto& payload : parser_.feed(data, len)) {
            if (!decode(payload, deltas, error)) return false;
            if (terminal_) break;
        }
        return true;
    }

    bool finish(std::vector<std::wstring>& deltas, std::wstring& error) {
        if (terminal_) return true;
        for (auto& payload : parser_.finish()) {
            if (!decode(payload, deltas, error)) return false;
            if (terminal_) break;
        }
        return true;
    }

    bool isTerminal() const { return terminal_; }

    // Tool calls assembled so far, ordered by the stream's tool/block index.
    std::vector<ToolCall> toolCalls() const {
        std::vector<ToolCall> out;
        out.reserve(toolCalls_.size());
        for (const auto& [index, call] : toolCalls_) out.push_back(call);
        return out;
    }

private:
    bool fail(std::wstring message, std::wstring& error) {
        terminal_ = true;
        error = std::move(message);
        return false;
    }

    bool decode(const std::string& payload, std::vector<std::wstring>& deltas, std::wstring& error) {
        if (provider_ == Provider::OpenAICompatible) return decodeOpenAI(payload, deltas, error);
        return decodeAnthropic(payload, deltas, error);
    }

    bool decodeOpenAI(const std::string& payload, std::vector<std::wstring>& deltas, std::wstring& error) {
        if (payload == "[DONE]") {
            terminal_ = true;
            return true;
        }
        auto parsed = backup::parseJson(payload);
        if (!parsed || parsed->kind != backup::Json::Kind::Object)
            return fail(L"The provider returned malformed streaming data.", error);
        const backup::Json* errorNode = parsed->get("error");
        if (errorNode && errorNode->kind != backup::Json::Kind::Null) {
            std::wstring said = keptMessage(findMessageIn(*errorNode), secret_);
            if (said.empty()) said = keptMessage(providerMessage(payload), secret_);
            if (said.empty()) said = L"The provider stopped the response with an error.";
            return fail(said, error);
        }
        const backup::Json* choices = parsed->get("choices");
        if (choices && choices->kind == backup::Json::Kind::Array && !choices->array.empty()) {
            const backup::Json* delta = choices->array[0].get("delta");
            if (delta) {
                const backup::Json* content = delta->get("content");
                if (content && content->kind == backup::Json::Kind::String && !content->string.empty())
                    deltas.push_back(toWide(content->string));
                const backup::Json* calls = delta->get("tool_calls");
                if (calls && calls->kind == backup::Json::Kind::Array) {
                    for (const auto& entry : calls->array) {
                        if (entry.kind != backup::Json::Kind::Object) continue;
                        const backup::Json* indexNode = entry.get("index");
                        int index = indexNode && indexNode->kind == backup::Json::Kind::Number
                                        ? (int)indexNode->i()
                                        : (int)toolCalls_.size();
                        ToolCall& call = toolCalls_[index];
                        if (const auto* id = entry.get("id"); id && id->str() && !id->string.empty())
                            call.id = toWide(id->string);
                        const backup::Json* fn = entry.get("function");
                        if (fn && fn->kind == backup::Json::Kind::Object) {
                            const auto* name = fn->get("name");
                            if (name && name->str()) call.name += toWide(*name->str());
                            const auto* args = fn->get("arguments");
                            if (args && args->str()) call.argumentsJson += *args->str();
                        }
                    }
                }
            }
        }
        return true;
    }

    bool decodeAnthropic(const std::string& payload, std::vector<std::wstring>& deltas, std::wstring& error) {
        auto parsed = backup::parseJson(payload);
        if (!parsed || parsed->kind != backup::Json::Kind::Object)
            return fail(L"The provider returned malformed streaming data.", error);
        const backup::Json* typeNode = parsed->get("type");
        std::string type = typeNode && typeNode->str() ? *typeNode->str() : "";
        if (type == "message_stop") {
            terminal_ = true;
            return true;
        }
        if (type == "error") {
            const backup::Json* err = parsed->get("error");
            std::wstring said = err ? keptMessage(findMessageIn(*err), secret_) : L"";
            if (said.empty() && err) {
                const backup::Json* et = err->get("type");
                std::string etv = et && et->str() ? *et->str() : "";
                if (etv == "authentication_error") said = L"API key rejected - check it in Settings.";
                else if (etv == "rate_limit_error") said = L"Rate limit reached - try again later.";
            }
            if (said.empty()) said = L"The provider stopped the response with an error.";
            return fail(said, error);
        }
        if (type == "content_block_start") {
            const backup::Json* block = parsed->get("content_block");
            const backup::Json* typeNode2 = block ? block->get("type") : nullptr;
            if (block && typeNode2 && typeNode2->str() && *typeNode2->str() == "tool_use") {
                const backup::Json* indexNode = parsed->get("index");
                int index = indexNode && indexNode->kind == backup::Json::Kind::Number
                                ? (int)indexNode->i()
                                : (int)toolCalls_.size();
                ToolCall& call = toolCalls_[index];
                if (const auto* id = block->get("id"); id && id->str()) call.id = toWide(*id->str());
                if (const auto* name = block->get("name"); name && name->str()) call.name = toWide(*name->str());
                if (const auto* input = block->get("input");
                    input && input->kind == backup::Json::Kind::Object && !input->object.empty())
                    call.argumentsJson = backup::dumpJson(*input, false);
            }
        }
        if (type == "content_block_delta") {
            const backup::Json* delta = parsed->get("delta");
            if (delta) {
                const backup::Json* dt = delta->get("type");
                if (dt && dt->str() && *dt->str() == "input_json_delta") {
                    const backup::Json* partial = delta->get("partial_json");
                    if (partial && partial->str() && !partial->string.empty()) {
                        const backup::Json* indexNode = parsed->get("index");
                        int index = indexNode && indexNode->kind == backup::Json::Kind::Number
                                        ? (int)indexNode->i()
                                        : 0;
                        toolCalls_[index].argumentsJson += *partial->str();
                    }
                    return true;
                }
                const backup::Json* text = delta->get("text");
                if (dt && dt->str() && *dt->str() == "text_delta" && text && text->str() && !text->string.empty())
                    deltas.push_back(toWide(text->string));
            }
        }
        return true;
    }

    Provider provider_;
    std::wstring secret_;
    SSEParser parser_;
    bool terminal_ = false;
    std::map<int, ToolCall> toolCalls_;
};

// ---- Streaming over WinHTTP ----------------------------------------------

struct Stream {
    std::atomic_bool cancelled{false};
    std::mutex mutex;
    std::vector<ToolCall> toolCalls;
};

using StreamHandle = std::shared_ptr<Stream>;
using DeltaFn = std::function<void(const std::wstring&)>;
using DoneFn = std::function<void(const std::wstring&)>;  // error; empty means success

inline void cancel(const StreamHandle& stream) {
    if (stream) stream->cancelled.store(true);
}

inline std::vector<ToolCall> collectedToolCalls(const StreamHandle& stream) {
    if (!stream) return {};
    std::lock_guard<std::mutex> lock(stream->mutex);
    return stream->toolCalls;
}

// Starts the request on a detached worker thread. Callbacks run on that worker thread; onDone is called
// exactly once, with kCancelled if cancel was called before completion.
inline StreamHandle stream(const Request& request, DeltaFn onDelta, DoneFn onDone) {
    auto handle = std::make_shared<Stream>();
    Config cfg = currentConfig();
    Request req = request;
    if (trim(req.model).empty()) req.model = cfg.model;
    std::thread([handle, cfg, req = std::move(req), onDelta = std::move(onDelta), onDone = std::move(onDone)]() mutable {
        auto done = [&](std::wstring error) {
            if (handle->cancelled.load()) error = kCancelled;
            if (onDone) onDone(error);
        };
        if (!cfg.enabled) {
            done(L"AI is turned off. Set enabled=1 under [AI] in settings.ini.");
            return;
        }
        if (trim(req.model).empty()) {
            done(L"No AI model is set. Add model= under [AI] in settings.ini.");
            return;
        }
        std::wstring url = endpointUrl(cfg.provider, cfg.baseUrl);
        URL_COMPONENTS uc{};
        std::wstring host, target, error;
        if (!crackEndpoint(url, uc, host, target, error)) {
            done(error);
            return;
        }
        std::string body = requestBody(cfg.provider, req);
        if (body.size() > (8u << 20)) {
            done(L"The AI request is too large.");
            return;
        }
        std::wstring headers = L"Content-Type: application/json\r\nAccept: text/event-stream\r\n";
        if (cfg.provider == Provider::Anthropic) {
            if (!cfg.apiKey.empty()) headers += L"x-api-key: " + cfg.apiKey + L"\r\n";
            headers += L"anthropic-version: 2023-06-01\r\n";
        } else if (!cfg.apiKey.empty()) {
            headers += L"Authorization: Bearer " + cfg.apiKey + L"\r\n";
        }
        HINTERNET session = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                        WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session)
            session = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
        HINTERNET connect = nullptr, handleReq = nullptr;
        if (session) {
            WinHttpSetTimeouts(session, 10000, 10000, 20000, 60000);
            connect = WinHttpConnect(session, host.c_str(), uc.nPort, 0);
        }
        if (connect) {
            DWORD flags = uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
            handleReq = WinHttpOpenRequest(connect, L"POST", target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        }
        bool ok = false;
        if (handleReq) {
            ok = WinHttpSendRequest(handleReq, headers.c_str(), (DWORD)headers.size(), body.data(), (DWORD)body.size(),
                                    (DWORD)body.size(), 0) &&
                 WinHttpReceiveResponse(handleReq, nullptr);
        }
        if (!ok) {
            if (handleReq) WinHttpCloseHandle(handleReq);
            if (connect) WinHttpCloseHandle(connect);
            if (session) WinHttpCloseHandle(session);
            done(L"The provider could not be reached.");
            return;
        }
        DWORD status = 0, statusSize = sizeof status;
        WinHttpQueryHeaders(handleReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
        if (status != 200) {
            std::string errBody;
            while (errBody.size() < 8000 && !handle->cancelled.load()) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(handleReq, &avail) || !avail) break;
                char buf[2048];
                DWORD want = (std::min)(avail, (DWORD)sizeof buf);
                want = (std::min)(want, (DWORD)(8000 - errBody.size()));
                DWORD got = 0;
                if (!WinHttpReadData(handleReq, buf, want, &got) || !got) break;
                errBody.append(buf, got);
            }
            wchar_t retry[64] = L"";
            DWORD retrySize = (DWORD)std::size(retry) * sizeof(wchar_t);
            if (!WinHttpQueryHeaders(handleReq, WINHTTP_QUERY_CUSTOM, L"Retry-After", retry, &retrySize,
                                     WINHTTP_NO_HEADER_INDEX))
                retry[0] = L'\0';
            WinHttpCloseHandle(handleReq);
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            done(statusDescription((int)status, retry, errBody, cfg.apiKey));
            return;
        }
        Decoder decoder(cfg.provider, cfg.apiKey);
        bool failed = false;
        std::wstring errorText;
        std::vector<std::wstring> deltas;
        // shortcut: cancel is noticed on the next chunk or the 60 s receive timeout; use WinHTTP async I/O if
        // stopping a stalled stream needs to be immediate.
        while (!handle->cancelled.load() && !decoder.isTerminal()) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(handleReq, &avail)) {
                failed = true;
                errorText = L"The network connection was lost.";
                break;
            }
            if (!avail) break;
            char buf[8192];
            DWORD want = (std::min)(avail, (DWORD)sizeof buf), got = 0;
            if (!WinHttpReadData(handleReq, buf, want, &got)) {
                failed = true;
                errorText = L"The network connection was lost.";
                break;
            }
            if (!got) break;
            std::wstring decodeError;
            if (!decoder.feed(buf, got, deltas, decodeError)) {
                failed = true;
                errorText = decodeError.empty() ? L"The provider returned malformed streaming data." : decodeError;
                break;
            }
            for (auto& delta : deltas)
                if (!handle->cancelled.load() && onDelta) onDelta(delta);
            deltas.clear();
            if (failed || decoder.isTerminal()) break;
        }
        if (!failed && !handle->cancelled.load() && !decoder.isTerminal()) {
            std::wstring decodeError;
            if (!decoder.finish(deltas, decodeError)) {
                failed = true;
                errorText = decodeError;
            } else {
                for (auto& delta : deltas)
                    if (!handle->cancelled.load() && onDelta) onDelta(delta);
                if (!decoder.isTerminal()) {
                    failed = true;
                    errorText = L"The connection closed before the response completed.";
                }
            }
        }
        if (!failed && !handle->cancelled.load()) {
            auto calls = decoder.toolCalls();
            std::lock_guard<std::mutex> lock(handle->mutex);
            handle->toolCalls = std::move(calls);
        }
        WinHttpCloseHandle(handleReq);
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        done(failed ? errorText : L"");
    }).detach();
    return handle;
}

}  // namespace ai
