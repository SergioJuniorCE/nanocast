// tinycast-ext.exe: the QuickJS extension host. One process per extension command, line-delimited
// JSON on stdin/stdout. AGPL-3.0, as Tinycast; QuickJS is MIT (third_party/quickjs).
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "../third_party/quickjs/quickjs.h"
#include "extensions.h"
#include "extensionsruntime.h"

static HANDLE g_stdout = nullptr;
static std::wstring g_storagePath;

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

static std::string readStorage() {
    if (g_storagePath.empty()) return {};
    HANDLE file = CreateFileW(g_storagePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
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

static bool writeStorage(const std::string& text) {
    if (g_storagePath.empty()) return false;
    size_t slash = g_storagePath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) createDirectories(g_storagePath.substr(0, slash));
    HANDLE file = CreateFileW(g_storagePath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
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
    std::string text = readStorage();
    return JS_NewStringLen(ctx, text.data(), text.size());
}

static JSValue nativeStorageSave(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    bool ok = false;
    if (argc > 0) ok = writeStorage(jsString(ctx, argv[0]));
    return JS_NewBool(ctx, ok);
}

static bool callTinycast(JSContext* ctx, const char* method, int argc, JSValueConst* argv) {
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue api = JS_GetPropertyStr(ctx, global, "__tinycast");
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

static void pump(JSContext* ctx, JSRuntime* rt) {
    for (int round = 0; round < 100; ++round) {
        bool did = false;
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue api = JS_GetPropertyStr(ctx, global, "__tinycast");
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

static std::string preferredJson(const std::vector<extensions::Preference>& extensionPrefs,
                                 const std::vector<extensions::Preference>& commandPrefs) {
    std::vector<std::pair<std::string, std::string>> values;
    auto set = [&](const extensions::Preference& preference) {
        std::string json = extensions::jsonStringify(*extensions::effectivePreferenceDefault(preference));
        for (auto& entry : values) {
            if (entry.first == preference.name) {
                entry.second = json;
                return;
            }
        }
        values.push_back({preference.name, json});
    };
    for (const auto& preference : extensionPrefs) set(preference);
    for (const auto& preference : commandPrefs) set(preference);
    std::string out = "{";
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) out += ',';
        out += extensions::jsonQuote(values[i].first);
        out += ':';
        out += values[i].second;
    }
    out += '}';
    return out;
}

int wmain(int argc, wchar_t** argv) {
    g_stdout = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    if (argc < 4) {
        emitError("Usage: tinycast-ext.exe <extensionDir> <commandName> <supportDir>");
        return 2;
    }
    std::wstring extensionDir = argv[1];
    std::wstring commandName = argv[2];
    std::wstring supportDir = argv[3];
    g_storagePath = supportDir + L"\\storage.json";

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
                         ",\"preferences\":" + preferredJson(manifest->preferences, command->preferences) +
                         ",\"launchProps\":{\"launchType\":\"userInitiated\",\"arguments\":{}},\"mode\":" +
                         extensions::jsonQuote(raycastimport::toUtf8(command->mode)) + "}";

    JSRuntime* rt = JS_NewRuntime();
    if (!rt) {
        emitError("Could not create the JavaScript runtime.");
        return 1;
    }
    JS_SetMemoryLimit(rt, 64u << 20);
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
    JS_SetPropertyStr(ctx, global, "__native", native);
    JS_FreeValue(ctx, global);

    const char* runtime = extensionRuntimeJs();
    JSValue evaluated = JS_Eval(ctx, runtime, strlen(runtime), "<tinycast-runtime>", JS_EVAL_TYPE_GLOBAL);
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
    callTinycast(ctx, "start", 4, startArgs);
    for (auto& arg : startArgs) JS_FreeValue(ctx, arg);
    pump(ctx, rt);

    std::string pending;
    char buffer[4096];
    for (;;) {
        DWORD count = 0;
        if (!ReadFile(input, buffer, sizeof buffer, &count, nullptr) || count == 0) break;
        pending.append(buffer, count);
        for (;;) {
            size_t newline = pending.find('\n');
            if (newline == std::string::npos) break;
            std::string line = pending.substr(0, newline);
            pending.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            raycastimport::Json message;
            if (!raycastimport::parseJson((const BYTE*)line.data(), line.size(), message) ||
                message.type != raycastimport::Json::Type::Object)
                continue;
            std::string type = extensions::stringField(message, "type");
            if (type == "stop") {
                JS_FreeContext(ctx);
                JS_FreeRuntime(rt);
                return 0;
            }
            if (type == "search") {
                std::string text = extensions::stringField(message, "text");
                JSValue arg = JS_NewStringLen(ctx, text.data(), text.size());
                callTinycast(ctx, "search", 1, &arg);
                JS_FreeValue(ctx, arg);
                pump(ctx, rt);
            } else if (type == "action") {
                std::string handler = extensions::stringField(message, "handler");
                const auto* args = message.get("args");
                std::string argsJson = args ? extensions::jsonStringify(*args) : "[]";
                JSValue actionArgs[2] = {
                    JS_NewStringLen(ctx, handler.data(), handler.size()),
                    JS_NewStringLen(ctx, argsJson.data(), argsJson.size()),
                };
                callTinycast(ctx, "action", 2, actionArgs);
                JS_FreeValue(ctx, actionArgs[0]);
                JS_FreeValue(ctx, actionArgs[1]);
                pump(ctx, rt);
            }
        }
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return 0;
}
