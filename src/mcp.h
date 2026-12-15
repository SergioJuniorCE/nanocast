// Model Context Protocol client, ported from Tinycast's Features/MCP.
// AGPL-3.0, as Tinycast. Pure JSON-RPC, config and SSE logic first; stdio and WinHTTP transports below.
#pragma once
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <climits>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "../res/version.h"
#pragma comment(lib, "winhttp")

namespace mcp {

constexpr const char* kProtocolVersion = "2025-06-18";
constexpr size_t kOutputLimit = 8u * 1024 * 1024;
constexpr size_t kMaxConfigBytes = 1u << 20;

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
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n);
    return out;
}

inline std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}

inline bool equalsIgnoreCase(const std::string& a, const std::string& b) {
    return a.size() == b.size() && _stricmp(a.c_str(), b.c_str()) == 0;
}

// ---- small JSON DOM ----

struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool boolean = false;
    std::string number, string;
    std::vector<Json> array;
    std::vector<std::pair<std::string, Json>> object;

    const Json* get(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        for (const auto& kv : object)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    const Json* get(const char* key) const {
        if (type != Type::Object) return nullptr;
        for (const auto& kv : object)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    bool getInt(long long& out) const {
        if (type != Type::Number) return false;
        long long value = 0;
        auto [ptr, ec] = std::from_chars(number.data(), number.data() + number.size(), value);
        if (ec != std::errc() || ptr != number.data() + number.size()) return false;
        out = value;
        return true;
    }
};

namespace detail {

inline bool hex4(const std::string& s, size_t& pos, uint32_t& out) {
    if (pos + 4 > s.size()) return false;
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        char c = s[pos++];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
              : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        v = (v << 4) | (uint32_t)d;
    }
    out = v;
    return true;
}

inline void appendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7f) {
        out += (char)cp;
    } else if (cp <= 0x7ff) {
        out += (char)(0xc0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3f));
    } else if (cp <= 0xffff) {
        out += (char)(0xe0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    } else {
        out += (char)(0xf0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3f));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    }
}

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : s(text) {}

    void ws() {
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r')) ++pos;
    }
    bool literal(const char* text, size_t n) {
        if (n > s.size() - pos || s.compare(pos, n, text, n) != 0) return false;
        pos += n;
        return true;
    }
    bool parseString(std::string& out) {
        if (pos >= s.size() || s[pos++] != '"') return false;
        out.clear();
        while (pos < s.size()) {
            unsigned char c = (unsigned char)s[pos++];
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c == '\\') {
                if (pos >= s.size()) return false;
                char e = s[pos++];
                switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!hex4(s, pos, cp)) return false;
                    if (cp >= 0xd800 && cp <= 0xdbff) {
                        if (pos + 2 > s.size() || s[pos] != '\\' || s[pos + 1] != 'u') return false;
                        pos += 2;
                        uint32_t low = 0;
                        if (!hex4(s, pos, low)) return false;
                        if (low < 0xdc00 || low > 0xdfff) return false;
                        cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                    } else if (cp >= 0xdc00 && cp <= 0xdfff) {
                        return false;
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return false;
                }
            } else if (c < 0x80) {
                out += (char)c;
            } else {
                int extra;
                uint32_t cp;
                if ((c & 0xe0) == 0xc0) { extra = 1; cp = c & 0x1f; }
                else if ((c & 0xf0) == 0xe0) { extra = 2; cp = c & 0x0f; }
                else if ((c & 0xf8) == 0xf0) { extra = 3; cp = c & 0x07; }
                else return false;
                if (pos + (size_t)extra > s.size()) return false;
                for (int i = 0; i < extra; ++i) {
                    unsigned char cont = (unsigned char)s[pos++];
                    if ((cont & 0xc0) != 0x80) return false;
                    cp = (cp << 6) | (cont & 0x3f);
                }
                if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) ||
                    cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
                    return false;
                appendUtf8(out, cp);
            }
        }
        return false;
    }
    bool number() {
        size_t start = pos;
        if (pos < s.size() && s[pos] == '-') ++pos;
        if (pos >= s.size()) return false;
        if (s[pos] == '0') {
            ++pos;
        } else if (s[pos] >= '1' && s[pos] <= '9') {
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        } else {
            return false;
        }
        if (pos < s.size() && s[pos] == '.') {
            ++pos;
            if (pos >= s.size() || s[pos] < '0' || s[pos] > '9') return false;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        }
        if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
            ++pos;
            if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
            if (pos >= s.size() || s[pos] < '0' || s[pos] > '9') return false;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        }
        return pos > start;
    }
    bool value(Json& out, int depth) {
        if (depth > 64) return false;
        ws();
        if (pos >= s.size()) return false;
        char c = s[pos];
        if (c == '{') {
            ++pos;
            out.type = Json::Type::Object;
            ws();
            if (pos < s.size() && s[pos] == '}') {
                ++pos;
                return true;
            }
            for (;;) {
                ws();
                std::string key;
                if (!parseString(key)) return false;
                ws();
                if (pos >= s.size() || s[pos++] != ':') return false;
                Json child;
                if (!value(child, depth + 1)) return false;
                bool replaced = false;
                for (auto& kv : out.object)
                    if (kv.first == key) {
                        kv.second = std::move(child);
                        replaced = true;
                        break;
                    }
                if (!replaced) out.object.push_back({std::move(key), std::move(child)});
                ws();
                if (pos >= s.size()) return false;
                if (s[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (s[pos] == '}') {
                    ++pos;
                    return true;
                }
                return false;
            }
        }
        if (c == '[') {
            ++pos;
            out.type = Json::Type::Array;
            ws();
            if (pos < s.size() && s[pos] == ']') {
                ++pos;
                return true;
            }
            for (;;) {
                Json child;
                if (!value(child, depth + 1)) return false;
                out.array.push_back(std::move(child));
                ws();
                if (pos >= s.size()) return false;
                if (s[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (s[pos] == ']') {
                    ++pos;
                    return true;
                }
                return false;
            }
        }
        if (c == '"') {
            out.type = Json::Type::String;
            return parseString(out.string);
        }
        if (c == 't') {
            out.type = Json::Type::Bool;
            out.boolean = true;
            return literal("true", 4);
        }
        if (c == 'f') {
            out.type = Json::Type::Bool;
            out.boolean = false;
            return literal("false", 5);
        }
        if (c == 'n') {
            out.type = Json::Type::Null;
            return literal("null", 4);
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            out.type = Json::Type::Number;
            size_t start = pos;
            if (!number()) return false;
            out.number = s.substr(start, pos - start);
            return true;
        }
        return false;
    }
    bool parse(Json& out) {
        ws();
        if (!value(out, 0)) return false;
        ws();
        return pos == s.size();
    }

private:
    const std::string& s;
    size_t pos = 0;
};

inline void escapeInto(std::string& out, const std::string& s) {
    static const char hex[] = "0123456789abcdef";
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
                out += "\\u00";
                out += hex[c >> 4];
                out += hex[c & 15];
            } else {
                out += (char)c;
            }
        }
    }
    out += '"';
}

}  // namespace detail

inline bool parseJson(const std::string& text, Json& out) {
    out = Json{};
    detail::JsonParser p(text);
    return p.parse(out);
}

inline std::string serializeJson(const Json& v) {
    switch (v.type) {
    case Json::Type::Null: return "null";
    case Json::Type::Bool: return v.boolean ? "true" : "false";
    case Json::Type::Number: return v.number;
    case Json::Type::String: {
        std::string out;
        detail::escapeInto(out, v.string);
        return out;
    }
    case Json::Type::Array: {
        std::string out = "[";
        for (size_t i = 0; i < v.array.size(); ++i) {
            if (i) out += ',';
            out += serializeJson(v.array[i]);
        }
        out += ']';
        return out;
    }
    case Json::Type::Object: {
        std::string out = "{";
        for (size_t i = 0; i < v.object.size(); ++i) {
            if (i) out += ',';
            detail::escapeInto(out, v.object[i].first);
            out += ':';
            out += serializeJson(v.object[i].second);
        }
        out += '}';
        return out;
    }
    }
    return "null";
}

// ---- JSON-RPC 2.0 ----

struct Message {
    enum class Kind { Invalid, Response, Failure, Notification, Request } kind = Kind::Invalid;
    int id = 0;
    std::string idJson;  // raw JSON of the id, so a server request's id can be echoed verbatim
    std::string method;
    Json params;
    Json result;
    std::string error;
};

inline std::string requestJson(int id, const std::string& method, const std::string& paramsJson = "",
                               bool newlineTerminated = false) {
    std::string out = "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) + ",\"method\":";
    detail::escapeInto(out, method);
    if (!paramsJson.empty()) out += ",\"params\":" + paramsJson;
    out += '}';
    if (newlineTerminated) out += '\n';
    return out;
}

inline std::string notificationJson(const std::string& method, const std::string& paramsJson = "",
                                    bool newlineTerminated = false) {
    std::string out = "{\"jsonrpc\":\"2.0\",\"method\":";
    detail::escapeInto(out, method);
    if (!paramsJson.empty()) out += ",\"params\":" + paramsJson;
    out += '}';
    if (newlineTerminated) out += '\n';
    return out;
}

// NanoCast exposes no capabilities, so a server request is always declined the same way.
inline std::string declineJson(const std::string& idJson, bool newlineTerminated = false) {
    std::string out = "{\"jsonrpc\":\"2.0\",\"id\":" + (idJson.empty() ? std::string("null") : idJson) +
                      ",\"error\":{\"code\":-32601,\"message\":\"NanoCast exposes no MCP capabilities.\"}}";
    if (newlineTerminated) out += '\n';
    return out;
}

inline Message parseMessage(const std::string& text) {
    Message msg;
    Json root;
    if (!parseJson(text, root) || root.type != Json::Type::Object) return msg;
    const Json* id = root.get("id");
    const Json* method = root.get("method");
    if (method && method->type == Json::Type::String) {
        if (!id || id->type == Json::Type::Null) {
            msg.kind = Message::Kind::Notification;
            msg.method = method->string;
            if (const Json* params = root.get("params")) msg.params = *params;
            return msg;
        }
        msg.kind = Message::Kind::Request;
        msg.method = method->string;
        msg.idJson = serializeJson(*id);
        long long requestId = 0;
        if (id->getInt(requestId)) msg.id = (int)requestId;
        if (const Json* params = root.get("params")) msg.params = *params;
        return msg;
    }
    long long numericId = 0;
    if (!id || !id->getInt(numericId)) return msg;
    msg.id = (int)numericId;
    msg.idJson = serializeJson(*id);
    if (const Json* error = root.get("error")) {
        if (error->type != Json::Type::Object) return msg;
        msg.kind = Message::Kind::Failure;
        if (const Json* m = error->get("message"); m && m->type == Json::Type::String) msg.error = m->string;
        else msg.error = "The server failed.";
        return msg;
    }
    if (const Json* result = root.get("result")) {
        msg.kind = Message::Kind::Response;
        msg.result = *result;
        return msg;
    }
    return msg;
}

// Finds the response matching `id` among parsed messages, running notifications as they pass.
inline const Message* findResponse(const std::vector<Message>& messages, int id) {
    for (const auto& m : messages)
        if ((m.kind == Message::Kind::Response || m.kind == Message::Kind::Failure) && m.id == id) return &m;
    return nullptr;
}

// ---- SSE ----

// Mirrors upstream SSEParser: frames end at a blank line; data: lines join with '\n'; comments are skipped.
class SSEParser {
public:
    std::vector<std::string> feed(const std::string& data) {
        buffer_ += data;
        std::vector<std::string> out;
        for (;;) {
            size_t lf = buffer_.find("\n\n");
            size_t crlf = buffer_.find("\r\n\r\n");
            size_t at = std::string::npos, end = 0;
            if (lf != std::string::npos && (crlf == std::string::npos || lf < crlf)) {
                at = lf;
                end = lf + 2;
            } else if (crlf != std::string::npos) {
                at = crlf;
                end = crlf + 4;
            }
            if (at == std::string::npos) break;
            std::string frame = buffer_.substr(0, at);
            buffer_.erase(0, end);
            if (auto payload = parseFrame(frame)) out.push_back(std::move(*payload));
        }
        return out;
    }

    std::vector<std::string> finish() {
        std::vector<std::string> out;
        if (buffer_.empty()) return out;
        std::string frame = std::move(buffer_);
        buffer_.clear();
        if (auto payload = parseFrame(frame)) out.push_back(std::move(*payload));
        return out;
    }

private:
    static std::optional<std::string> parseFrame(const std::string& frame) {
        std::string text = frame;
        for (size_t i = 0; (i = text.find("\r\n", i)) != std::string::npos;) text.replace(i, 2, "\n");
        std::vector<std::string> dataLines;
        size_t start = 0;
        while (start <= text.size()) {
            size_t nl = text.find('\n', start);
            std::string line = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
            if (!line.empty() && line[0] != ':') {
                if (line == "data") {
                    dataLines.push_back("");
                } else if (line.rfind("data:", 0) == 0) {
                    std::string value = line.substr(5);
                    if (!value.empty() && value[0] == ' ') value.erase(0, 1);
                    dataLines.push_back(std::move(value));
                }
            }
            if (nl == std::string::npos) break;
            start = nl + 1;
        }
        if (dataLines.empty()) return std::nullopt;
        std::string joined;
        for (size_t i = 0; i < dataLines.size(); ++i) {
            if (i) joined += '\n';
            joined += dataLines[i];
        }
        return joined;
    }

    std::string buffer_;
};

inline bool isEventStream(const std::string& contentType) {
    std::string value = trim(contentType);
    for (auto& c : value) c = (char)tolower((unsigned char)c);
    return value.rfind("text/event-stream", 0) == 0;
}

// A JSON body is one message; an SSE body is every data frame it carried.
inline std::vector<Message> messagesFromHttp(const std::string& body, const std::string& contentType) {
    std::vector<Message> out;
    if (!isEventStream(contentType)) {
        out.push_back(parseMessage(body));
        return out;
    }
    SSEParser parser;
    for (auto& frame : parser.feed(body)) out.push_back(parseMessage(frame));
    for (auto& frame : parser.finish()) out.push_back(parseMessage(frame));
    return out;
}

// ---- tools ----

struct Tool {
    std::string name, description;
    std::string inputSchema = "{\"type\":\"object\"}";
};

inline std::vector<Tool> parseTools(const Json& result) {
    std::vector<Tool> out;
    const Json* tools = result.type == Json::Type::Object ? result.get("tools") : nullptr;
    if (!tools || tools->type != Json::Type::Array) return out;
    for (const auto& entry : tools->array) {
        if (entry.type != Json::Type::Object) continue;
        const Json* name = entry.get("name");
        if (!name || name->type != Json::Type::String || name->string.empty()) continue;
        Tool tool;
        tool.name = name->string;
        if (const Json* desc = entry.get("description"); desc && desc->type == Json::Type::String)
            tool.description = desc->string;
        if (const Json* schema = entry.get("inputSchema")) tool.inputSchema = serializeJson(*schema);
        out.push_back(std::move(tool));
    }
    return out;
}

struct ToolOutput {
    std::string content;
    bool isError = false;
};

inline ToolOutput flattenToolResult(const Json& result) {
    ToolOutput out;
    if (result.type != Json::Type::Object) {
        out.content = "The tool returned no content.";
        return out;
    }
    if (const Json* err = result.get("isError"); err && err->type == Json::Type::Bool) out.isError = err->boolean;
    const Json* content = result.get("content");
    std::vector<std::string> blocks;
    if (content && content->type == Json::Type::Array) {
        for (const auto& block : content->array) {
            if (block.type != Json::Type::Object) continue;
            const Json* type = block.get("type");
            if (!type || type->type != Json::Type::String) continue;
            if (type->string == "text") {
                if (const Json* text = block.get("text"); text && text->type == Json::Type::String)
                    blocks.push_back(text->string);
            } else if (type->string == "resource") {
                const Json* resource = block.get("resource");
                if (!resource || resource->type != Json::Type::Object) continue;
                if (const Json* text = resource->get("text"); text && text->type == Json::Type::String) {
                    blocks.push_back(text->string);
                } else if (const Json* uri = resource->get("uri"); uri && uri->type == Json::Type::String) {
                    blocks.push_back("[resource " + uri->string + "]");
                }
            } else if (type->string == "resource_link") {
                if (const Json* uri = block.get("uri"); uri && uri->type == Json::Type::String)
                    blocks.push_back("[resource " + uri->string + "]");
            } else if (type->string == "image" || type->string == "audio") {
                blocks.push_back("[" + type->string + " content omitted]");
            }
        }
    }
    if (!blocks.empty()) {
        for (size_t i = 0; i < blocks.size(); ++i) {
            if (i) out.content += '\n';
            out.content += blocks[i];
        }
        return out;
    }
    if (const Json* structured = result.get("structuredContent")) {
        out.content = serializeJson(*structured);
        return out;
    }
    out.content = "The tool returned no content.";
    return out;
}

// ---- configuration ----

enum class Transport { Stdio, Http };

struct Server {
    std::string name, slug;
    bool enabled = true;
    Transport transport = Transport::Stdio;
    // stdio
    std::string command;
    std::vector<std::string> args;
    std::vector<std::pair<std::string, std::string>> env;
    // http
    std::string url, headerName = "Authorization", headerValue;

    std::string summary() const {
        if (transport == Transport::Http) return url;
        std::string s = command;
        for (const auto& a : args) s += " " + a;
        return s;
    }
};

inline std::string normalizeSlug(const std::string& name) {
    constexpr size_t kMaxLength = 24;
    std::string slug;
    bool pendingSeparator = false;
    for (unsigned char c : name) {
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            if (pendingSeparator && !slug.empty()) slug += '-';
            pendingSeparator = false;
            slug += (char)c;
        } else {
            pendingSeparator = true;
        }
        if (slug.size() > kMaxLength) slug.resize(kMaxLength);
        if (slug.size() >= kMaxLength) break;
    }
    return slug.empty() ? "server" : slug;
}

inline std::string makeSlug(const std::string& name, const std::set<std::string>& existing) {
    std::string base = normalizeSlug(name);
    if (!existing.contains(base)) return base;
    for (int suffix = 2; suffix <= 99; ++suffix) {
        std::string tail = "-" + std::to_string(suffix);
        std::string prefix = base;
        if (prefix.size() + tail.size() > 24) prefix.resize(24 - tail.size());
        std::string candidate = prefix + tail;
        if (!existing.contains(candidate)) return candidate;
    }
    return base;
}

inline bool settingEnabled(std::wstring_view value) {
    size_t a = 0, b = value.size();
    while (a < b && iswspace(value[a])) ++a;
    while (b > a && iswspace(value[b - 1])) --b;
    std::wstring v;
    for (size_t i = a; i < b; ++i) v += (wchar_t)towlower(value[i]);
    return v == L"1" || v == L"on" || v == L"true" || v == L"yes";
}

// settings.ini section as GetPrivateProfileSectionW returns it: NUL-separated "key=value" lines.
inline bool keyEnabledInSection(const std::wstring& section, const std::wstring& wanted) {
    size_t start = 0;
    while (start < section.size()) {
        size_t end = section.find(L'\0', start);
        if (end == std::wstring::npos) end = section.size();
        std::wstring line = section.substr(start, end - start);
        start = end + 1;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring key = line.substr(0, eq);
        size_t a = key.find_first_not_of(L" \t");
        size_t b = key.find_last_not_of(L" \t");
        if (a == std::wstring::npos) continue;
        if (_wcsicmp(key.substr(a, b - a + 1).c_str(), wanted.c_str()) == 0)
            return settingEnabled(std::wstring_view(line).substr(eq + 1));
    }
    return false;
}

inline bool enabledFromSection(const std::wstring& section) {
    return keyEnabledInSection(section, L"enabled");
}

// Per-server opt-in for offering a server's tools to AI chat: [MCP] tools.<slug>=1 (off by default).
inline std::wstring toolsSettingKey(const std::string& slug) {
    return L"tools." + toWide(slug);
}

inline bool serverToolsEnabled(const std::wstring& section, const std::string& slug) {
    return keyEnabledInSection(section, toolsSettingKey(slug));
}

namespace detail {

inline std::string fieldString(const Json& obj, const char* key, const char* fallback = nullptr) {
    if (const Json* v = obj.get(key); v && v->type == Json::Type::String) return v->string;
    if (fallback)
        if (const Json* v = obj.get(fallback); v && v->type == Json::Type::String) return v->string;
    return {};
}

inline bool fieldBool(const Json& obj, const char* key, bool fallback) {
    if (const Json* v = obj.get(key); v && v->type == Json::Type::Bool) return v->boolean;
    return fallback;
}

inline void readEnv(const Json& obj, Server& out) {
    if (const Json* env = obj.get("env"); env && env->type == Json::Type::Object) {
        for (const auto& kv : env->object)
            if (kv.second.type == Json::Type::String) out.env.push_back({kv.first, kv.second.string});
    }
}

inline void readArgs(const Json& obj, const char* key, const char* fallback, Server& out) {
    const Json* args = obj.get(key);
    if (!args && fallback) args = obj.get(fallback);
    if (args && args->type == Json::Type::Array)
        for (const auto& a : args->array)
            if (a.type == Json::Type::String) out.args.push_back(a.string);
}

inline bool parseStdioFields(const Json& obj, Server& out) {
    out.transport = Transport::Stdio;
    out.command = fieldString(obj, "command", "_0");
    readArgs(obj, "args", "_1", out);
    readArgs(obj, "arguments", nullptr, out);
    readEnv(obj, out);
    return !trim(out.command).empty();
}

inline bool parseHttpFields(const Json& obj, Server& out) {
    out.transport = Transport::Http;
    out.url = fieldString(obj, "url", "_0");
    if (out.url.empty()) return false;
    out.headerName = fieldString(obj, "headerName");
    if (out.headerName.empty()) out.headerName = "Authorization";
    out.headerValue = fieldString(obj, "headerValue");
    if (out.headerValue.empty()) {
        const Json* headers = obj.get("headers");
        if (headers && headers->type == Json::Type::Object && !headers->object.empty()) {
            const auto* chosen = &headers->object.front();
            if (const Json* auth = headers->get("Authorization")) {
                out.headerName = "Authorization";
                if (auth->type == Json::Type::String) out.headerValue = auth->string;
            } else if (chosen->second.type == Json::Type::String) {
                out.headerName = chosen->first;
                out.headerValue = chosen->second.string;
            }
        }
    }
    return true;
}

inline bool parseClaudeServer(const Json& obj, Server& out) {
    if (obj.type != Json::Type::Object) return false;
    bool hasCommand = false, hasUrl = false;
    if (const Json* c = obj.get("command"); c && c->type == Json::Type::String && !trim(c->string).empty())
        hasCommand = true;
    if (const Json* u = obj.get("url"); u && u->type == Json::Type::String && !trim(u->string).empty()) hasUrl = true;
    if (hasCommand) {
        if (!parseStdioFields(obj, out)) return false;
    } else if (hasUrl) {
        if (!parseHttpFields(obj, out)) return false;
    } else {
        return false;
    }
    out.enabled = fieldBool(obj, "enabled", true);
    if (fieldBool(obj, "disabled", false)) out.enabled = false;
    return true;
}

inline bool parseUpstreamServer(const Json& obj, Server& out) {
    if (obj.type != Json::Type::Object) return false;
    const Json* transport = obj.get("transport");
    if (!transport || transport->type != Json::Type::Object) return false;
    if (const Json* stdio = transport->get("stdio")) {
        if (stdio->type != Json::Type::Object || !parseStdioFields(*stdio, out)) return false;
    } else if (const Json* http = transport->get("http")) {
        if (http->type != Json::Type::Object || !parseHttpFields(*http, out)) return false;
    } else {
        return false;
    }
    out.enabled = fieldBool(obj, "isEnabled", fieldBool(obj, "enabled", true));
    if (fieldBool(obj, "disabled", false)) out.enabled = false;
    return true;
}

}  // namespace detail

inline std::vector<Server> parseConfig(const std::string& text) {
    std::vector<Server> servers;
    Json root;
    if (!parseJson(text, root)) return servers;
    std::set<std::string> slugs;
    auto add = [&](Server server, const std::string& explicitSlug) {
        server.name = trim(server.name);
        if (server.name.empty()) return;
        std::string wanted = explicitSlug.empty() ? server.name : explicitSlug;
        server.slug = makeSlug(wanted, slugs);
        slugs.insert(server.slug);
        servers.push_back(std::move(server));
    };
    if (root.type == Json::Type::Array) {
        for (const auto& item : root.array) {
            Server server;
            if (!detail::parseUpstreamServer(item, server)) continue;
            server.name = detail::fieldString(item, "name");
            if (server.name.empty()) server.name = detail::fieldString(item, "slug");
            std::string slug = detail::fieldString(item, "slug");
            add(std::move(server), slug);
        }
        return servers;
    }
    if (root.type != Json::Type::Object) return servers;
    const Json* map = root.get("mcpServers");
    if (!map || map->type != Json::Type::Object) return servers;
    for (const auto& [name, entry] : map->object) {
        Server server;
        if (!detail::parseClaudeServer(entry, server)) continue;
        server.name = name;
        add(std::move(server), name);
    }
    return servers;
}

inline bool readTextFile(const std::wstring& path, std::string& out, size_t maxBytes = kMaxConfigBytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart >= 0 && (unsigned long long)size.QuadPart <= maxBytes;
    if (ok) {
        out.resize((size_t)size.QuadPart);
        size_t got = 0;
        while (got < out.size()) {
            DWORD n = 0;
            if (!ReadFile(file, out.data() + got, (DWORD)std::min<size_t>(out.size() - got, 1u << 20), &n, nullptr) ||
                !n) {
                ok = false;
                break;
            }
            got += n;
        }
        if (ok) out.resize(got);
    }
    CloseHandle(file);
    if (!ok) out.clear();
    return ok;
}

inline std::vector<Server> loadConfigFile(const std::wstring& path) {
    std::string text;
    if (!readTextFile(path, text)) return {};
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF)
        text.erase(0, 3);
    return parseConfig(text);
}

// The only place NanoCast reads server definitions: the user's own %APPDATA%\NanoCast\mcp.json.
inline std::wstring configPath() {
    wchar_t appData[MAX_PATH] = L"";
    DWORD n = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return std::wstring(appData) + L"\\NanoCast\\mcp.json";
}

inline std::vector<Server> loadServers() {
    std::wstring path = configPath();
    return path.empty() ? std::vector<Server>{} : loadConfigFile(path);
}

// ---- Win32 transports ----

inline std::wstring quoteArg(const std::wstring& arg) {
    bool needsQuote = arg.empty();
    for (wchar_t c : arg)
        if (c == L' ' || c == L'\t' || c == L'"') needsQuote = true;
    if (!needsQuote) return arg;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out += L'"';
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            backslashes = 0;
            out += c;
        }
    }
    out.append(backslashes * 2, L'\\');
    out += L'"';
    return out;
}

inline std::wstring headerSafe(const std::string& text) {
    std::wstring out;
    for (wchar_t c : toWide(text))
        if (c != L'\r' && c != L'\n') out += c;
    return out;
}

namespace detail {

inline bool writeAll(HANDLE h, const std::string& data) {
    size_t written = 0;
    while (written < data.size()) {
        DWORD n = 0;
        if (!WriteFile(h, data.data() + written, (DWORD)std::min<size_t>(data.size() - written, 1u << 20), &n,
                       nullptr) ||
            !n)
            return false;
        written += n;
    }
    return true;
}

inline std::wstring environmentBlock(const std::vector<std::pair<std::string, std::string>>& extra) {
    if (extra.empty()) return {};
    std::vector<std::wstring> entries;
    if (LPWCH block = GetEnvironmentStringsW()) {
        for (LPWCH p = block; *p;) {
            std::wstring entry(p);
            p += entry.size() + 1;
            entries.push_back(std::move(entry));
        }
        FreeEnvironmentStringsW(block);
    }
    for (const auto& [key, value] : extra) {
        std::wstring prefix = toWide(key);
        bool replaced = false;
        for (auto& entry : entries) {
            size_t eq = entry.find(L'=');
            if (eq != std::wstring::npos && _wcsicmp(entry.substr(0, eq).c_str(), prefix.c_str()) == 0) {
                entry = prefix + L"=" + toWide(value);
                replaced = true;
                break;
            }
        }
        if (!replaced) entries.push_back(prefix + L"=" + toWide(value));
    }
    std::wstring out;
    for (const auto& entry : entries) {
        out += entry;
        out += L'\0';
    }
    out += L'\0';
    return out;
}

inline std::string pipeError(HANDLE process, const std::string& stderrText) {
    std::string detail = trim(stderrText);
    if (!detail.empty()) return detail;
    DWORD code = 0;
    if (process && WaitForSingleObject(process, 500) == WAIT_OBJECT_0) GetExitCodeProcess(process, &code);
    return "The server exited with status " + std::to_string(code) + ".";
}

}  // namespace detail

// One server connection: handshake on connect, then tools/list and tools/call on demand.
// Blocking; call from a worker thread or the thread that owns it. Destructor disconnects.
class Client {
public:
    Client() = default;
    explicit Client(Server server) : server_(std::move(server)) {}
    ~Client() { disconnect(); }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    const Server& server() const { return server_; }
    bool connected() const { return connected_; }

    bool connect(std::wstring& error) {
        error.clear();
        if (connected_) return true;
        nextId_ = 1;
        sessionId_.clear();
        if (server_.transport == Transport::Http) {
            std::string url = trim(server_.url);
            if (url.size() >= 4096 || !(url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0)) {
                error = L"The server address is not valid.";
                return false;
            }
            connected_ = true;
        } else {
            if (!startStdio(error)) return false;
            connected_ = true;
        }
        const std::string handshake = std::string("{\"protocolVersion\":\"") + kProtocolVersion +
            "\",\"capabilities\":{},\"clientInfo\":{\"name\":\"nanocast\",\"version\":\"" NANOCAST_VERSION_STR "\"}}";
        Json result;
        if (!request("initialize", handshake, result, error)) {
            disconnect();
            return false;
        }
        if (!notify("notifications/initialized")) {
            error = L"The server could not be reached.";
            disconnect();
            return false;
        }
        return true;
    }

    std::vector<Tool> listTools(std::wstring& error) {
        error.clear();
        Json result;
        if (!request("tools/list", "", result, error)) return {};
        return parseTools(result);
    }

    bool callTool(const std::string& name, const std::string& argsJson, ToolOutput& out, std::wstring& error) {
        error.clear();
        std::string args = "{}";
        Json parsed;
        if (!argsJson.empty() && parseJson(argsJson, parsed) && parsed.type == Json::Type::Object)
            args = serializeJson(parsed);
        std::string params = "{\"name\":";
        detail::escapeInto(params, name);
        params += ",\"arguments\":" + args + "}";
        Json result;
        if (!request("tools/call", params, result, error)) return false;
        out = flattenToolResult(result);
        return true;
    }

    void disconnect();

private:
    bool request(const std::string& method, const std::string& paramsJson, Json& result, std::wstring& error) {
        error.clear();
        if (!connected_) {
            error = L"The server is not running.";
            return false;
        }
        std::string body = requestJson(nextId_++, method, paramsJson);
        if (server_.transport == Transport::Http) return requestHttp(body, method == "tools/call" ? 60 : 15, result, error);
        return requestStdio(body, method == "tools/call" ? 60 : 15, result, error);
    }

    bool notify(const std::string& method) {
        if (!connected_) return false;
        std::string body = notificationJson(method);
        if (server_.transport == Transport::Http) {
            std::string ignoredBody, ignoredType;
            DWORD status = 0;
            std::wstring ignoredError;
            httpPost(body, 15, ignoredBody, ignoredType, status, ignoredError);
            return status >= 200 && status < 300;
        }
        return detail::writeAll(stdin_, body + "\n");
    }

    bool startStdio(std::wstring& error);
    bool requestStdio(const std::string& body, int timeoutSeconds, Json& result, std::wstring& error);
    bool requestHttp(const std::string& body, int timeoutSeconds, Json& result, std::wstring& error);
    bool httpPost(const std::string& body, int timeoutSeconds, std::string& responseBody, std::string& contentType,
                  DWORD& status, std::wstring& error);
    std::wstring exitedMessage();

    Server server_;
    bool connected_ = false;
    int nextId_ = 1;
    std::string sessionId_;
    // stdio state
    HANDLE process_ = nullptr;
    HANDLE job_ = nullptr;
    HANDLE stdin_ = INVALID_HANDLE_VALUE;
    HANDLE stdout_ = INVALID_HANDLE_VALUE;
    HANDLE stderr_ = INVALID_HANDLE_VALUE;
    std::string outBuf_, errBuf_;
};

inline bool Client::startStdio(std::wstring& error) {
    error.clear();
    std::wstring commandLine = quoteArg(toWide(server_.command));
    for (const auto& arg : server_.args) commandLine += L" " + quoteArg(toWide(arg));
    std::vector<wchar_t> cmd(commandLine.begin(), commandLine.end());
    cmd.push_back(L'\0');

    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE inRead = nullptr, outWrite = nullptr, errWrite = nullptr;
    if (!CreatePipe(&inRead, &stdin_, &sa, 0)) {
        error = L"Could not start the MCP server.";
        return false;
    }
    if (!CreatePipe(&stdout_, &outWrite, &sa, 0) || !CreatePipe(&stderr_, &errWrite, &sa, 0)) {
        error = L"Could not start the MCP server.";
        disconnect();
        if (inRead) CloseHandle(inRead);
        if (outWrite) CloseHandle(outWrite);
        if (errWrite) CloseHandle(errWrite);
        return false;
    }
    job_ = CreateJobObjectW(nullptr, nullptr);
    if (job_) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &info, sizeof info);
    }

    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<BYTE> attrBuf(attrSize);
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    HANDLE inherit[3] = {inRead, outWrite, errWrite};
    bool attrOk = InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) &&
                  UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, nullptr,
                                            nullptr);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = attrOk ? (DWORD)sizeof si : (DWORD)sizeof(STARTUPINFOW);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = inRead;
    si.StartupInfo.hStdOutput = outWrite;
    si.StartupInfo.hStdError = errWrite;
    if (attrOk) si.lpAttributeList = attrs;
    PROCESS_INFORMATION pi{};
    std::wstring envBlock = detail::environmentBlock(server_.env);
    wchar_t profile[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
    DWORD flags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | (attrOk ? EXTENDED_STARTUPINFO_PRESENT : 0);
    bool ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, flags, envBlock.empty() ? nullptr : envBlock.data(),
                             *profile ? profile : nullptr, &si.StartupInfo, &pi);
    DWORD launchError = GetLastError();
    if (attrOk) DeleteProcThreadAttributeList(attrs);
    CloseHandle(inRead);
    CloseHandle(outWrite);
    CloseHandle(errWrite);
    if (!ok) {
        error = L"Could not start \"" + toWide(server_.command) + L"\"";
        if (launchError) error += L" (error " + std::to_wstring(launchError) + L")";
        error += L".";
        disconnect();
        return false;
    }
    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    if (job_) {
        if (!AssignProcessToJobObject(job_, process_)) {
            CloseHandle(job_);
            job_ = nullptr;
        }
    }
    outBuf_.clear();
    errBuf_.clear();
    return true;
}

inline std::wstring Client::exitedMessage() {
    if (stdout_ != INVALID_HANDLE_VALUE) {
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(stdout_, nullptr, 0, nullptr, &avail, nullptr)) break;
            if (!avail) break;
            char buf[4096];
            DWORD got = 0;
            if (!ReadFile(stdout_, buf, (DWORD)std::min<DWORD>(avail, sizeof buf), &got, nullptr) || !got) break;
            outBuf_.append(buf, got);
            if (outBuf_.size() > kOutputLimit) break;
        }
    }
    if (stderr_ != INVALID_HANDLE_VALUE) {
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(stderr_, nullptr, 0, nullptr, &avail, nullptr) || !avail) break;
            char buf[4096];
            DWORD got = 0;
            if (!ReadFile(stderr_, buf, (DWORD)std::min<DWORD>(avail, sizeof buf), &got, nullptr) || !got) break;
            errBuf_.append(buf, got);
            if (errBuf_.size() > 8192) errBuf_.erase(0, errBuf_.size() - 8192);
        }
    }
    return toWide(detail::pipeError(process_, errBuf_));
}

inline bool Client::requestStdio(const std::string& body, int timeoutSeconds, Json& result, std::wstring& error) {
    if (stdin_ == INVALID_HANDLE_VALUE) {
        error = L"The server is not running.";
        return false;
    }
    if (!detail::writeAll(stdin_, body + "\n")) {
        error = exitedMessage();
        return false;
    }
    const int wantId = nextId_ - 1;
    const ULONGLONG deadline = GetTickCount64() + (ULONGLONG)timeoutSeconds * 1000;
    for (;;) {
        bool closed = false;
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(stdout_, nullptr, 0, nullptr, &avail, nullptr)) {
                closed = true;
                break;
            }
            if (!avail) break;
            char buf[65536];
            DWORD got = 0;
            if (!ReadFile(stdout_, buf, (DWORD)std::min<DWORD>(avail, sizeof buf), &got, nullptr) || !got) {
                closed = true;
                break;
            }
            outBuf_.append(buf, got);
            if (outBuf_.size() > kOutputLimit) {
                error = L"The server sent an unterminated oversized response and was disconnected.";
                return false;
            }
        }
        while (true) {
            size_t nl = outBuf_.find('\n');
            if (nl == std::string::npos) break;
            std::string line = outBuf_.substr(0, nl);
            outBuf_.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            Message msg = parseMessage(line);
            if (msg.kind == Message::Kind::Request) {
                detail::writeAll(stdin_, declineJson(msg.idJson, true));  // NanoCast exposes no capabilities
            } else if ((msg.kind == Message::Kind::Response || msg.kind == Message::Kind::Failure) && msg.id == wantId) {
                if (msg.kind == Message::Kind::Failure) {
                    error = toWide(msg.error);
                    return false;
                }
                result = std::move(msg.result);
                return true;
            }
        }
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(stderr_, nullptr, 0, nullptr, &avail, nullptr) || !avail) break;
            char buf[4096];
            DWORD got = 0;
            if (!ReadFile(stderr_, buf, (DWORD)std::min<DWORD>(avail, sizeof buf), &got, nullptr) || !got) break;
            errBuf_.append(buf, got);
            if (errBuf_.size() > 8192) errBuf_.erase(0, errBuf_.size() - 8192);
        }
        if (closed) {
            error = exitedMessage();
            return false;
        }
        if (GetTickCount64() >= deadline) {
            error = L"The server did not respond in time.";
            return false;
        }
        Sleep(5);
    }
}

inline bool Client::httpPost(const std::string& body, int timeoutSeconds, std::string& responseBody,
                             std::string& contentType, DWORD& status, std::wstring& error) {
    error.clear();
    responseBody.clear();
    contentType.clear();
    status = 0;
    std::string url = trim(server_.url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    wchar_t host[256] = L"", path[2048] = L"", extra[1024] = L"";
    uc.lpszHostName = host;
    uc.dwHostNameLength = (DWORD)std::size(host);
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = (DWORD)std::size(path);
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = (DWORD)std::size(extra);
    if (url.size() >= 4096 || !WinHttpCrackUrl(toWide(url).c_str(), 0, 0, &uc)) {
        error = L"The server address is not valid.";
        return false;
    }
    std::wstring target = path;
    target += extra;
    if (target.empty()) target = L"/";

    HINTERNET session = WinHttpOpen(L"NanoCast-Windows", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        session = WinHttpOpen(L"NanoCast-Windows", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET conn = nullptr, req = nullptr;
    bool ok = false;
    if (session) {
        WinHttpSetTimeouts(session, 10000, 10000, timeoutSeconds * 1000, timeoutSeconds * 1000);
        conn = WinHttpConnect(session, host, uc.nPort, 0);
    }
    if (conn) {
        DWORD flags = uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
        req = WinHttpOpenRequest(conn, L"POST", target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    }
    std::wstring headers = L"Content-Type: application/json\r\n"
                           L"Accept: application/json, text/event-stream\r\n"
                           L"MCP-Protocol-Version: ";
    headers += toWide(kProtocolVersion);
    headers += L"\r\n";
    if (!sessionId_.empty()) {
        headers += L"Mcp-Session-Id: ";
        headers += headerSafe(sessionId_);
        headers += L"\r\n";
    }
    const std::wstring headerName = headerSafe(server_.headerName);
    const std::wstring headerValue = headerSafe(server_.headerValue);
    if (!headerName.empty() && !headerValue.empty()) {
        headers += headerName;
        headers += L": ";
        headers += headerValue;
        headers += L"\r\n";
    }
    if (req) {
        ok = WinHttpSendRequest(req, headers.c_str(), (DWORD)-1, (LPVOID)body.data(), (DWORD)body.size(),
                                (DWORD)body.size(), 0) &&
             WinHttpReceiveResponse(req, nullptr);
    }
    DWORD winError = ok ? 0 : GetLastError();
    if (ok) {
        DWORD size = sizeof status;
        ok = WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) != 0;
    }
    if (ok) {
        wchar_t typeBuf[256] = L"";
        DWORD len = sizeof typeBuf;
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX, typeBuf, &len,
                                WINHTTP_NO_HEADER_INDEX))
            contentType = toUtf8(typeBuf);
    }
    if (ok) {
        wchar_t sessionBuf[512] = L"";
        DWORD len = sizeof sessionBuf;
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CUSTOM, L"Mcp-Session-Id", sessionBuf, &len,
                                WINHTTP_NO_HEADER_INDEX)) {
            std::string sid = trim(toUtf8(sessionBuf));
            if (!sid.empty()) sessionId_ = sid;
        }
    }
    while (ok) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail)) {
            ok = false;
            winError = GetLastError();
            break;
        }
        if (!avail) break;
        if (avail > kOutputLimit - responseBody.size()) {
            error = L"The server sent an oversized response.";
            ok = false;
            break;
        }
        size_t old = responseBody.size();
        responseBody.resize(old + avail);
        DWORD got = 0;
        if (!WinHttpReadData(req, responseBody.data() + old, avail, &got)) {
            ok = false;
            winError = GetLastError();
            break;
        }
        responseBody.resize(old + got);
        if (!got) break;
    }
    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    if (session) WinHttpCloseHandle(session);
    if (!ok) {
        if (error.empty()) {
            if (winError == ERROR_WINHTTP_TIMEOUT) error = L"The server took too long to respond.";
            else if (winError == ERROR_WINHTTP_CANNOT_CONNECT || winError == ERROR_WINHTTP_NAME_NOT_RESOLVED ||
                     winError == ERROR_WINHTTP_CONNECTION_ERROR)
                error = L"The server could not be reached.";
            else error = L"The request to the server failed.";
        }
        return false;
    }
    if (status == 401 || status == 403) {
        error = L"The server rejected NanoCast's credentials.";
        return false;
    }
    if (status == 404 && !sessionId_.empty()) {
        sessionId_.clear();
        error = L"The server ended the session.";
        return false;
    }
    if (status < 200 || status >= 300) {
        error = L"The server answered HTTP " + std::to_wstring(status) + L".";
        return false;
    }
    return true;
}

inline bool Client::requestHttp(const std::string& body, int timeoutSeconds, Json& result, std::wstring& error) {
    std::string responseBody, contentType;
    DWORD status = 0;
    if (!httpPost(body, timeoutSeconds, responseBody, contentType, status, error)) return false;
    const int wantId = nextId_ - 1;
    auto messages = messagesFromHttp(responseBody, contentType);
    const Message* match = findResponse(messages, wantId);
    if (!match) {
        error = L"The server sent a response NanoCast could not read.";
        return false;
    }
    if (match->kind == Message::Kind::Failure) {
        error = toWide(match->error);
        return false;
    }
    result = match->result;
    return true;
}

inline void Client::disconnect() {
    if (stdin_ != INVALID_HANDLE_VALUE) {
        CloseHandle(stdin_);
        stdin_ = INVALID_HANDLE_VALUE;
    }
    if (process_) {
        WaitForSingleObject(process_, 300);
        TerminateProcess(process_, 1);
        CloseHandle(process_);
        process_ = nullptr;
    }
    if (job_) {
        CloseHandle(job_);  // KILL_ON_JOB_CLOSE takes the server's children with it
        job_ = nullptr;
    }
    if (stdout_ != INVALID_HANDLE_VALUE) {
        CloseHandle(stdout_);
        stdout_ = INVALID_HANDLE_VALUE;
    }
    if (stderr_ != INVALID_HANDLE_VALUE) {
        CloseHandle(stderr_);
        stderr_ = INVALID_HANDLE_VALUE;
    }
    std::string().swap(outBuf_);
    std::string().swap(errBuf_);
    sessionId_.clear();
    connected_ = false;
    nextId_ = 1;
}

// Holds one connection per server, started only when asked. Blocking; not thread-safe.
class Manager {
public:
    explicit Manager(std::vector<Server> servers = {}) : servers_(std::move(servers)) {}

    const std::vector<Server>& servers() const { return servers_; }

    bool connect(size_t index, std::wstring& error) {
        error.clear();
        if (index >= servers_.size()) {
            error = L"The server is not configured.";
            return false;
        }
        if (index >= clients_.size()) clients_.resize(servers_.size());
        if (clients_[index] && clients_[index]->connected()) return true;
        auto client = std::make_unique<Client>(servers_[index]);
        if (!client->connect(error)) return false;
        clients_[index] = std::move(client);
        return true;
    }

    bool connected(size_t index) const {
        return index < clients_.size() && clients_[index] && clients_[index]->connected();
    }

    std::vector<Tool> listTools(size_t index, std::wstring& error) {
        error.clear();
        if (!connected(index)) {
            error = L"The server is not running.";
            return {};
        }
        return clients_[index]->listTools(error);
    }

    bool callTool(size_t index, const std::string& name, const std::string& argsJson, ToolOutput& out,
                  std::wstring& error) {
        error.clear();
        if (!connected(index)) {
            error = L"The server is not running.";
            return false;
        }
        return clients_[index]->callTool(name, argsJson, out, error);
    }

    void disconnectAll() {
        clients_.clear();
    }

private:
    std::vector<Server> servers_;
    std::vector<std::unique_ptr<Client>> clients_;
};

}  // namespace mcp
