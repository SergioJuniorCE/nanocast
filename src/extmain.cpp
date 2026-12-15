// nanocast-ext.exe: the QuickJS extension host. One process per extension command, line-delimited
// JSON on stdin/stdout. AGPL-3.0, as Tinycast; QuickJS is MIT (third_party/quickjs).
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "../third_party/quickjs/quickjs.h"
#include "extensions.h"
#include "extensionsruntime.h"

#pragma comment(lib, "winhttp")
#pragma comment(lib, "bcrypt")

static HANDLE g_stdout = nullptr;
static std::wstring g_storagePath;
static std::wstring g_cachePath;
static std::wstring g_extensionDir;
static std::wstring g_supportDir;

static void writeAll(HANDLE handle, const char* data, size_t size) {
    size_t offset = 0;
    while (offset < size) {
        DWORD written = 0;
        if (!WriteFile(handle, data + offset, (DWORD)(size - offset), &written, nullptr) || !written) return;
        offset += written;
    }
}

static void emitLine(const std::string& line) {
    if (!g_stdout) return;
    writeAll(g_stdout, line.data(), line.size());
    writeAll(g_stdout, "\n", 1);
}

static void emitError(const std::string& message) {
    emitLine("{\"type\":\"error\",\"message\":" + extensions::jsonQuote(message) + "}");
}

static std::string jsString(JSContext* ctx, JSValueConst value) {
    size_t length = 0;
    const char* text = JS_ToCStringLen(ctx, &length, value);
    std::string out;
    if (text) {
        out.assign(text, length);
        JS_FreeCString(ctx, text);
    }
    return out;
}

static std::string exceptionText(JSContext* ctx) {
    JSValue exception = JS_GetException(ctx);
    std::string text = jsString(ctx, exception);
    JS_FreeValue(ctx, exception);
    return text.empty() ? std::string("JavaScript error") : text;
}

static void createDirectories(const std::wstring& path) {
    if (path.empty()) return;
    for (size_t i = 0; i < path.size(); ++i) {
        if (path[i] != L'\\' && path[i] != L'/') continue;
        if (i == 2 && path.size() > 2 && path[1] == L':') continue;
        std::wstring prefix = path.substr(0, i);
        if (!prefix.empty()) CreateDirectoryW(prefix.c_str(), nullptr);
    }
    CreateDirectoryW(path.c_str(), nullptr);
}

static std::string readStateFile(const std::wstring& path) {
    if (path.empty()) return {};
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > (8 << 20)) {
        CloseHandle(file);
        return {};
    }
    std::string text((size_t)size.QuadPart, '\0');
    DWORD read = 0;
    bool ok = text.empty() || (ReadFile(file, text.data(), (DWORD)text.size(), &read, nullptr) && read == text.size());
    CloseHandle(file);
    if (!ok) return {};
    return text;
}

static bool writeStateFile(const std::wstring& path, const std::string& text) {
    if (path.empty()) return false;
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) createDirectories(path.substr(0, slash));
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = text.empty() || (WriteFile(file, text.data(), (DWORD)text.size(), &written, nullptr) &&
                               written == text.size());
    CloseHandle(file);
    return ok;
}

static JSValue nativeEmit(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc > 0) emitLine(jsString(ctx, argv[0]));
    return JS_UNDEFINED;
}

static JSValue nativeLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    std::string level = argc > 0 ? jsString(ctx, argv[0]) : "log";
    std::string message = argc > 1 ? jsString(ctx, argv[1]) : "";
    emitLine("{\"type\":\"log\",\"level\":" + extensions::jsonQuote(level) + ",\"message\":" +
             extensions::jsonQuote(message) + "}");
    return JS_UNDEFINED;
}

static JSValue nativeStorageLoad(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    std::string text = readStateFile(g_storagePath);
    return JS_NewStringLen(ctx, text.data(), text.size());
}

static JSValue nativeStorageSave(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    bool ok = false;
    if (argc > 0) ok = writeStateFile(g_storagePath, jsString(ctx, argv[0]));
    return JS_NewBool(ctx, ok);
}

static JSValue nativeCacheLoad(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    std::string text = readStateFile(g_cachePath);
    return JS_NewStringLen(ctx, text.data(), text.size());
}

static JSValue nativeCacheSave(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    bool ok = false;
    if (argc > 0) ok = writeStateFile(g_cachePath, jsString(ctx, argv[0]));
    return JS_NewBool(ctx, ok);
}

// CSPRNG for node:crypto/crypto.getRandomValues. Returns lowercase hex, or "" on failure.
static JSValue nativeRandomBytes(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    int32_t count = 0;
    if (argc < 1 || JS_ToInt32(ctx, &count, argv[0]) != 0 || count < 0 || count > 65536) return JS_NewString(ctx, "");
    std::string bytes((size_t)count, '\0');
    if (count > 0 && BCryptGenRandom(nullptr, (PUCHAR)bytes.data(), (ULONG)count, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        return JS_NewString(ctx, "");
    static const char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve((size_t)count * 2);
    for (unsigned char c : bytes) {
        out += hex[c >> 4];
        out += hex[c & 15];
    }
    return JS_NewStringLen(ctx, out.data(), out.size());
}

static bool normalizePath(const std::wstring& input, std::wstring& out) {
    if (input.empty()) return false;
    std::wstring mutableCopy = input;
    DWORD needed = GetFullPathNameW(mutableCopy.c_str(), 0, nullptr, nullptr);
    if (!needed) return false;
    out.resize(needed);
    DWORD written = GetFullPathNameW(mutableCopy.c_str(), needed, out.data(), nullptr);
    if (!written || written >= needed) return false;
    out.resize(written);
    return true;
}

static bool pathInside(const std::wstring& path, const std::wstring& root) {
    if (root.empty()) return false;
    std::wstring fullPath, fullRoot;
    if (!normalizePath(path, fullPath) || !normalizePath(root, fullRoot)) return false;
    if (fullPath.size() < fullRoot.size()) return false;
    if (_wcsnicmp(fullPath.c_str(), fullRoot.c_str(), fullRoot.size()) != 0) return false;
    return fullPath.size() == fullRoot.size() ||
           (fullPath.size() > fullRoot.size() && fullPath[fullRoot.size()] == L'\\');
}

static bool allowedFilePath(const std::wstring& path) {
    return pathInside(path, g_extensionDir) || pathInside(path, g_supportDir);
}

// Read-only access for extension assets and support files (readFileSync/existsSync).
static JSValue nativeReadFile(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_NULL;
    std::wstring path = raycastimport::toWide(jsString(ctx, argv[0]));
    if (!allowedFilePath(path)) return JS_NULL;
    std::string text;
    if (!extensions::readTextFileUtf8(path, text, 16u << 20)) return JS_NULL;
    return JS_NewStringLen(ctx, text.data(), text.size());
}

static JSValue nativeFileExists(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_NewBool(ctx, 0);
    std::wstring path = raycastimport::toWide(jsString(ctx, argv[0]));
    if (!allowedFilePath(path)) return JS_NewBool(ctx, 0);
    DWORD attrs = GetFileAttributesW(path.c_str());
    return JS_NewBool(ctx, attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY));
}

namespace {
struct HandleCloser {
    HINTERNET handle = nullptr;
    ~HandleCloser() {
        if (handle) WinHttpCloseHandle(handle);
    }
    HandleCloser() = default;
    HandleCloser(const HandleCloser&) = delete;
    HandleCloser& operator=(const HandleCloser&) = delete;
};
}  // namespace

static std::string errorJson(const std::string& message) {
    return "{\"ok\":false,\"error\":" + extensions::jsonQuote(message) + "}";
}

// Runs on a worker thread so the caller can enforce the timeout even on a slow or silent server.
static std::string performFetch(const std::string& method, const std::string& urlUtf8,
                                const std::string& headersJson, const std::string& body, bool hasBody,
                                int timeoutMs) {
    std::wstring url = raycastimport::toWide(urlUtf8);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (url.empty() || !WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc) ||
        (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) || !uc.lpszHostName ||
        uc.dwHostNameLength == 0)
        return errorJson("Invalid URL: " + urlUtf8);
    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring target(uc.lpszUrlPath ? uc.lpszUrlPath : L"/", uc.dwUrlPathLength);
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength) target.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    if (target.empty()) target = L"/";

    std::wstring headers;
    raycastimport::Json list;
    if (raycastimport::parseJson((const BYTE*)headersJson.data(), headersJson.size(), list) &&
        list.type == raycastimport::Json::Type::Array) {
        for (const auto& entry : list.array) {
            if (entry.type != raycastimport::Json::Type::Array || entry.array.size() != 2 ||
                entry.array[0].type != raycastimport::Json::Type::String ||
                entry.array[1].type != raycastimport::Json::Type::String)
                continue;
            std::wstring name = raycastimport::toWide(entry.array[0].string);
            std::wstring value = raycastimport::toWide(entry.array[1].string);
            for (auto& c : name)
                if (c == L'\r' || c == L'\n' || c == L':') c = L'_';
            for (auto& c : value)
                if (c == L'\r' || c == L'\n') c = L' ';
            if (name.empty()) continue;
            headers += name + L": " + value + L"\r\n";
        }
    }

    std::wstring wmethod = raycastimport::toWide(method.empty() ? "GET" : method);
    HandleCloser session, connect, request;
    session.handle = WinHttpOpen(L"NanoCast/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                 WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.handle)
        session.handle = WinHttpOpen(L"NanoCast/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.handle) return errorJson("Could not open WinHTTP.");
    WinHttpSetTimeouts(session.handle, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    connect.handle = WinHttpConnect(session.handle, host.c_str(), uc.nPort, 0);
    if (!connect.handle) return errorJson("Could not connect to " + raycastimport::toUtf8(host));
    DWORD flags = uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    request.handle = WinHttpOpenRequest(connect.handle, wmethod.c_str(), target.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!request.handle) return errorJson("Could not create the HTTP request.");
    const wchar_t* headerPtr = headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str();
    DWORD headerLen = headers.empty() ? 0 : (DWORD)headers.size();
    DWORD bodyLen = hasBody ? (DWORD)body.size() : 0;
    LPVOID bodyPtr = hasBody && bodyLen ? (LPVOID)body.data() : nullptr;
    if (!WinHttpSendRequest(request.handle, headerPtr, headerLen, bodyPtr, bodyLen, bodyLen, 0))
        return errorJson("Request failed (" + std::to_string(GetLastError()) + ")");
    if (!WinHttpReceiveResponse(request.handle, nullptr))
        return errorJson("No response (" + std::to_string(GetLastError()) + ")");

    DWORD status = 0, statusSize = sizeof status;
    WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    wchar_t statusText[256] = L"";
    DWORD statusTextSize = sizeof statusText;
    WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_TEXT, WINHTTP_HEADER_NAME_BY_INDEX, statusText,
                        &statusTextSize, WINHTTP_NO_HEADER_INDEX);
    std::string responseHeaders;
    DWORD rawSize = 0;
    WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER,
                        &rawSize, WINHTTP_NO_HEADER_INDEX);
    if (rawSize > 0) {
        std::wstring raw(rawSize / sizeof(wchar_t) + 1, L'\0');
        if (WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, raw.data(),
                                &rawSize, WINHTTP_NO_HEADER_INDEX)) {
            raw.resize(wcsnlen(raw.c_str(), raw.size()));
            responseHeaders = raycastimport::toUtf8(raw);
        }
    }
    std::string responseBody;
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.handle, &available))
            return errorJson("Could not read the response (" + std::to_string(GetLastError()) + ")");
        if (!available) break;
        char buffer[8192];
        DWORD want = available < sizeof buffer ? available : (DWORD)sizeof buffer;
        DWORD got = 0;
        if (!WinHttpReadData(request.handle, buffer, want, &got))
            return errorJson("Could not read the response (" + std::to_string(GetLastError()) + ")");
        if (!got) break;
        if (responseBody.size() + got > (16u << 20)) return errorJson("Response is too large.");
        responseBody.append(buffer, got);
    }

    // Response headers as [[name, value], ...] for the JS Headers class.
    std::string headerPairs = "[";
    bool firstHeader = true;
    size_t lineStart = 0;
    bool firstLine = true;
    while (lineStart < responseHeaders.size()) {
        size_t end = responseHeaders.find("\r\n", lineStart);
        if (end == std::string::npos) end = responseHeaders.size();
        std::string line = responseHeaders.substr(lineStart, end - lineStart);
        lineStart = end + 2;
        if (firstLine) {
            firstLine = false;
            continue;
        }
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string name = line.substr(0, colon), value = line.substr(colon + 1);
        while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.erase(0, 1);
        if (!firstHeader) headerPairs += ',';
        firstHeader = false;
        headerPairs += "[" + extensions::jsonQuote(name) + "," + extensions::jsonQuote(value) + "]";
    }
    headerPairs += "]";
    std::string result = "{\"ok\":true,\"status\":" + std::to_string(status) + ",\"statusText\":" +
                         extensions::jsonQuote(raycastimport::toUtf8(statusText)) + ",\"body\":" +
                         extensions::jsonQuote(responseBody) + ",\"headers\":" + headerPairs + "}";
    return result;
}

// The JS side wraps this in a Promise. Waiting here blocks the helper's JS loop but not the palette;
// on timeout the worker is detached and finishes on its own.
static JSValue nativeFetch(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    std::string method = argc > 0 ? jsString(ctx, argv[0]) : "GET";
    std::string url = argc > 1 ? jsString(ctx, argv[1]) : "";
    std::string headers = argc > 2 ? jsString(ctx, argv[2]) : "[]";
    std::string body = argc > 3 ? jsString(ctx, argv[3]) : "";
    bool hasBody = argc > 4 && JS_ToBool(ctx, argv[4]) != 0;
    int timeoutMs = 30000;
    if (argc > 5) {
        int32_t value = 0;
        if (JS_ToInt32(ctx, &value, argv[5]) == 0 && value > 0) timeoutMs = value;
    }
    auto result = std::make_shared<std::string>();
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!done) return JS_NewString(ctx, errorJson("Could not create a timeout event.").c_str());
    std::thread worker([result, done, method, url, headers, body, hasBody, timeoutMs] {
        *result = performFetch(method, url, headers, body, hasBody, timeoutMs);
        SetEvent(done);
    });
    DWORD waited = WaitForSingleObject(done, (DWORD)timeoutMs);
    std::string output;
    if (waited == WAIT_OBJECT_0) {
        worker.join();
        output = *result;
    } else {
        // shortcut: the worker keeps its socket until WinHTTP returns, close the handles to cancel
        // in-flight requests if slow servers become a real memory concern.
        worker.detach();
        output = errorJson("Request timed out");
    }
    CloseHandle(done);
    return JS_NewStringLen(ctx, output.data(), output.size());
}

static bool callNanoCast(JSContext* ctx, const char* method, int argc, JSValueConst* argv) {
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue api = JS_GetPropertyStr(ctx, global, "__nanocast");
    JSValue fn = JS_GetPropertyStr(ctx, api, method);
    JSValue result = JS_Call(ctx, fn, api, argc, argv);
    bool ok = !JS_IsException(result);
    if (!ok) emitError(exceptionText(ctx));
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, api);
    JS_FreeValue(ctx, global);
    return ok;
}

static double callNanoCastNumber(JSContext* ctx, const char* method, double fallback) {
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue api = JS_GetPropertyStr(ctx, global, "__nanocast");
    JSValue fn = JS_GetPropertyStr(ctx, api, method);
    JSValue result = JS_Call(ctx, fn, api, 0, nullptr);
    double out = fallback;
    if (JS_IsException(result)) emitError(exceptionText(ctx));
    else if (JS_ToFloat64(ctx, &out, result) != 0) out = fallback;
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, api);
    JS_FreeValue(ctx, global);
    return out;
}

static void pump(JSContext* ctx, JSRuntime* rt) {
    for (int round = 0; round < 100; ++round) {
        bool did = false;
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue api = JS_GetPropertyStr(ctx, global, "__nanocast");
        JSValue fn = JS_GetPropertyStr(ctx, api, "flushRender");
        JSValue result = JS_Call(ctx, fn, api, 0, nullptr);
        if (JS_IsException(result)) {
            emitError(exceptionText(ctx));
        } else {
            int32_t rendered = 0;
            if (JS_ToInt32(ctx, &rendered, result) == 0 && rendered) did = true;
        }
        JS_FreeValue(ctx, result);
        JS_FreeValue(ctx, fn);
        JS_FreeValue(ctx, api);
        JS_FreeValue(ctx, global);
        JSContext* jobContext = nullptr;
        int job = 0;
        while ((job = JS_ExecutePendingJob(rt, &jobContext)) > 0) did = true;
        if (job < 0) emitError(exceptionText(jobContext ? jobContext : ctx));
        if (!did) break;
    }
}

static std::string preferenceOverrideJson(const extensions::Preference& preference, const raycastimport::Json& value) {
    using raycastimport::Json;
    const Json* chosen = &value;
    if (value.type == Json::Type::Object) {
        if (const auto* windows = value.get("windows")) chosen = windows;
        else if (const auto* macos = value.get("macOS")) chosen = macos;
    }
    if (preference.type == "checkbox") {
        bool on = false;
        if (chosen->type == Json::Type::Bool) on = chosen->boolean;
        else if (chosen->type == Json::Type::Number) on = chosen->number != "0" && !chosen->number.empty();
        else if (chosen->type == Json::Type::String) {
            std::string lower = chosen->string;
            for (auto& c : lower) c = (char)tolower((unsigned char)c);
            on = lower == "1" || lower == "true" || lower == "on" || lower == "yes";
        }
        return on ? "true" : "false";
    }
    std::string text;
    switch (chosen->type) {
    case Json::Type::String: text = chosen->string; break;
    case Json::Type::Number: text = chosen->number; break;
    case Json::Type::Bool: text = chosen->boolean ? "true" : "false"; break;
    default: break;
    }
    return extensions::jsonQuote(text);
}

static std::string preferredJson(const std::vector<extensions::Preference>& extensionPrefs,
                                 const std::vector<extensions::Preference>& commandPrefs,
                                 const std::wstring& supportDir) {
    struct Entry {
        const extensions::Preference* preference;
        std::string json;
    };
    std::vector<Entry> values;
    auto set = [&](const extensions::Preference& preference) {
        std::string json = extensions::jsonStringify(*extensions::effectivePreferenceDefault(preference));
        for (auto& entry : values) {
            if (entry.preference->name == preference.name) {
                entry.preference = &preference;
                entry.json = json;
                return;
            }
        }
        values.push_back({&preference, json});
    };
    for (const auto& preference : extensionPrefs) set(preference);
    for (const auto& preference : commandPrefs) set(preference);

    std::string stored;
    raycastimport::Json overrides;
    if (!supportDir.empty() && extensions::readTextFileUtf8(supportDir + L"\\preferences.json", stored) &&
        raycastimport::parseJson((const BYTE*)stored.data(), stored.size(), overrides) &&
        overrides.type == raycastimport::Json::Type::Object) {
        for (auto& entry : values) {
            if (const auto* value = overrides.get(entry.preference->name.c_str()))
                entry.json = preferenceOverrideJson(*entry.preference, *value);
        }
    }

    std::string out = "{";
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) out += ',';
        out += extensions::jsonQuote(values[i].preference->name);
        out += ':';
        out += values[i].json;
    }
    out += '}';
    return out;
}

int wmain(int argc, wchar_t** argv) {
    g_stdout = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    if (argc < 4) {
        emitError("Usage: nanocast-ext.exe <extensionDir> <commandName> <supportDir>");
        return 2;
    }
    std::wstring extensionDir = argv[1];
    std::wstring commandName = argv[2];
    std::wstring supportDir = argv[3];
    g_extensionDir = extensionDir;
    g_supportDir = supportDir;
    g_storagePath = supportDir + L"\\storage.json";
    g_cachePath = supportDir + L"\\cache.json";

    auto manifest = extensions::loadManifest(extensionDir);
    if (!manifest) {
        emitError("Couldn't read the extension's package.json.");
        return 1;
    }
    const extensions::Command* command = nullptr;
    for (const auto& candidate : manifest->commands)
        if (candidate.commandName == commandName) {
            command = &candidate;
            break;
        }
    if (!command) {
        emitError("Unknown command: " + raycastimport::toUtf8(commandName));
        return 1;
    }
    std::string code;
    if (!extensions::readTextFileUtf8(command->entryFile, code, 16u << 20)) {
        emitError("Couldn't read " + raycastimport::toUtf8(command->entryFile));
        return 1;
    }

    std::string environment = "{";
    auto envField = [&](const char* key, const std::string& value, bool raw = false) {
        if (environment.size() > 1) environment += ',';
        environment += extensions::jsonQuote(key);
        environment += ':';
        environment += raw ? value : extensions::jsonQuote(value);
    };
    envField("extensionName", raycastimport::toUtf8(manifest->name));
    envField("extensionTitle", raycastimport::toUtf8(manifest->title));
    envField("ownerOrAuthorName", raycastimport::toUtf8(manifest->title));
    envField("commandName", raycastimport::toUtf8(command->commandName));
    envField("commandMode", raycastimport::toUtf8(command->mode));
    envField("assetsPath", raycastimport::toUtf8(extensionDir + L"\\assets"));
    envField("supportPath", raycastimport::toUtf8(supportDir));
    envField("isDevelopment", "false", true);
    envField("raycastVersion", "2.0.3");
    envField("textSize", "medium");
    envField("appearance", "dark");
    envField("launchType", "userInitiated");
    envField("canAccess", "false", true);
    environment += '}';

    std::string config = "{\"environment\":" + environment +
                         ",\"preferences\":" + preferredJson(manifest->preferences, command->preferences, supportDir) +
                         ",\"launchProps\":{\"launchType\":\"userInitiated\",\"arguments\":{}},\"mode\":" +
                         extensions::jsonQuote(raycastimport::toUtf8(command->mode)) + "}";

    JSRuntime* rt = JS_NewRuntime();
    if (!rt) {
        emitError("Could not create the JavaScript runtime.");
        return 1;
    }
    // Some store bundles embed large tables (Password Generator's word list is ~6 MB of JS), so
    // give the per-command helper headroom while keeping its hard cap bounded.
    JS_SetMemoryLimit(rt, 128u << 20);
    JS_SetMaxStackSize(rt, 1u << 20);
    JSContext* ctx = JS_NewContext(rt);
    if (!ctx) {
        JS_FreeRuntime(rt);
        emitError("Could not create the JavaScript context.");
        return 1;
    }
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue native = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, native, "emit", JS_NewCFunction(ctx, nativeEmit, "emit", 1));
    JS_SetPropertyStr(ctx, native, "log", JS_NewCFunction(ctx, nativeLog, "log", 2));
    JS_SetPropertyStr(ctx, native, "storageLoad", JS_NewCFunction(ctx, nativeStorageLoad, "storageLoad", 0));
    JS_SetPropertyStr(ctx, native, "storageSave", JS_NewCFunction(ctx, nativeStorageSave, "storageSave", 1));
    JS_SetPropertyStr(ctx, native, "cacheLoad", JS_NewCFunction(ctx, nativeCacheLoad, "cacheLoad", 0));
    JS_SetPropertyStr(ctx, native, "cacheSave", JS_NewCFunction(ctx, nativeCacheSave, "cacheSave", 1));
    JS_SetPropertyStr(ctx, native, "randomBytes", JS_NewCFunction(ctx, nativeRandomBytes, "randomBytes", 1));
    JS_SetPropertyStr(ctx, native, "readFile", JS_NewCFunction(ctx, nativeReadFile, "readFile", 1));
    JS_SetPropertyStr(ctx, native, "fileExists", JS_NewCFunction(ctx, nativeFileExists, "fileExists", 1));
    JS_SetPropertyStr(ctx, native, "fetch", JS_NewCFunction(ctx, nativeFetch, "fetch", 6));
    JS_SetPropertyStr(ctx, global, "__native", native);
    JS_FreeValue(ctx, global);

    const char* runtime = extensionRuntimeJs();
    JSValue evaluated = JS_Eval(ctx, runtime, strlen(runtime), "<nanocast-runtime>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(evaluated)) {
        emitError("Extension runtime failed: " + exceptionText(ctx));
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        return 1;
    }
    JS_FreeValue(ctx, evaluated);

    std::string filename = raycastimport::toUtf8(command->entryFile);
    std::string dirname = raycastimport::toUtf8(extensionDir);
    JSValue startArgs[4] = {
        JS_NewStringLen(ctx, config.data(), config.size()),
        JS_NewStringLen(ctx, code.data(), code.size()),
        JS_NewStringLen(ctx, filename.data(), filename.size()),
        JS_NewStringLen(ctx, dirname.data(), dirname.size()),
    };
    callNanoCast(ctx, "start", 4, startArgs);
    for (auto& arg : startArgs) JS_FreeValue(ctx, arg);
    pump(ctx, rt);

    struct Incoming {
        std::mutex mutex;
        std::deque<std::string> lines;
        bool eof = false;
        HANDLE event = nullptr;
    };
    auto incoming = std::make_shared<Incoming>();
    incoming->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!incoming->event) {
        emitError("Could not create the input event.");
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        return 1;
    }
    std::thread reader([input, incoming] {
        std::string pending;
        char buffer[4096];
        for (;;) {
            DWORD count = 0;
            if (!ReadFile(input, buffer, sizeof buffer, &count, nullptr) || count == 0) break;
            pending.append(buffer, count);
            std::vector<std::string> lines;
            for (;;) {
                size_t newline = pending.find('\n');
                if (newline == std::string::npos) break;
                std::string line = pending.substr(0, newline);
                pending.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty()) lines.push_back(std::move(line));
            }
            if (!lines.empty()) {
                std::lock_guard<std::mutex> lock(incoming->mutex);
                for (auto& line : lines) incoming->lines.push_back(std::move(line));
                SetEvent(incoming->event);
            }
        }
        std::lock_guard<std::mutex> lock(incoming->mutex);
        incoming->eof = true;
        SetEvent(incoming->event);
    });

    DWORD timeout = 0;
    for (;;) {
        WaitForSingleObject(incoming->event, timeout);
        ResetEvent(incoming->event);
        std::deque<std::string> batch;
        bool eof = false;
        {
            std::lock_guard<std::mutex> lock(incoming->mutex);
            batch.swap(incoming->lines);
            eof = incoming->eof;
        }
        for (const auto& line : batch) {
            raycastimport::Json message;
            if (!raycastimport::parseJson((const BYTE*)line.data(), line.size(), message) ||
                message.type != raycastimport::Json::Type::Object)
                continue;
            std::string type = extensions::stringField(message, "type");
            if (type == "stop") {
                reader.detach();
                JS_FreeContext(ctx);
                JS_FreeRuntime(rt);
                return 0;
            }
            if (type == "search") {
                std::string text = extensions::stringField(message, "text");
                JSValue arg = JS_NewStringLen(ctx, text.data(), text.size());
                callNanoCast(ctx, "search", 1, &arg);
                JS_FreeValue(ctx, arg);
                pump(ctx, rt);
            } else if (type == "back") {
                callNanoCast(ctx, "back", 0, nullptr);
                pump(ctx, rt);
            } else if (type == "action") {
                std::string handler = extensions::stringField(message, "handler");
                const auto* args = message.get("args");
                std::string argsJson = args ? extensions::jsonStringify(*args) : "[]";
                JSValue actionArgs[2] = {
                    JS_NewStringLen(ctx, handler.data(), handler.size()),
                    JS_NewStringLen(ctx, argsJson.data(), argsJson.size()),
                };
                callNanoCast(ctx, "action", 2, actionArgs);
                JS_FreeValue(ctx, actionArgs[0]);
                JS_FreeValue(ctx, actionArgs[1]);
                pump(ctx, rt);
            }
        }
        if (eof && batch.empty()) break;
        callNanoCast(ctx, "runTimers", 0, nullptr);
        pump(ctx, rt);
        double delay = callNanoCastNumber(ctx, "nextTimerDelay", -1);
        timeout = delay < 0 ? INFINITE : (DWORD)delay;
    }
    if (reader.joinable()) reader.join();
    CloseHandle(incoming->event);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return 0;
}
