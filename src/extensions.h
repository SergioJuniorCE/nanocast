// Raycast extensions: manifest scanning, render-tree mapping, line-delimited JSON protocol and the
// helper-process pipe. AGPL-3.0, as Tinycast. The JavaScript runtime lives in tinycast-ext.exe.
#pragma once
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include "raycastimport.h"
#include "actionmenu.h"

namespace extensions {

// ---- tiny JSON helpers over raycastimport::Json ----

inline std::string jsonQuote(std::string_view text) {
    std::string out = "\"";
    for (unsigned char c : text) {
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
                sprintf_s(buf, "\\u%04x", (unsigned)c);
                out += buf;
            } else {
                out += (char)c;
            }
        }
    }
    out += '"';
    return out;
}

inline void appendJson(std::string& out, const raycastimport::Json& value) {
    using raycastimport::Json;
    switch (value.type) {
    case Json::Type::Null: out += "null"; break;
    case Json::Type::Bool: out += value.boolean ? "true" : "false"; break;
    case Json::Type::Number: out += value.number; break;
    case Json::Type::String: out += jsonQuote(value.string); break;
    case Json::Type::Array:
        out += '[';
        for (size_t i = 0; i < value.array.size(); ++i) {
            if (i) out += ',';
            appendJson(out, value.array[i]);
        }
        out += ']';
        break;
    case Json::Type::Object:
        out += '{';
        for (size_t i = 0; i < value.object.size(); ++i) {
            if (i) out += ',';
            out += jsonQuote(value.object[i].first);
            out += ':';
            appendJson(out, value.object[i].second);
        }
        out += '}';
        break;
    }
}

inline std::string jsonStringify(const raycastimport::Json& value) {
    std::string out;
    appendJson(out, value);
    return out;
}

inline std::string stringField(const raycastimport::Json& object, const char* key) {
    const auto* v = object.get(key);
    return v && v->type == raycastimport::Json::Type::String ? v->string : std::string();
}

inline bool boolField(const raycastimport::Json& object, const char* key, bool fallback) {
    const auto* v = object.get(key);
    return v && v->type == raycastimport::Json::Type::Bool ? v->boolean : fallback;
}

// ---- package.json manifest ----

struct Preference {
    std::string name;
    std::string type = "textfield";
    bool hasDefault = false;
    raycastimport::Json defaultValue;
};

struct Command {
    std::wstring name;  // palette label, from commands[].title
    std::wstring id;    // tinycast:ext/<extension>/<command>
    std::wstring extensionName, extensionTitle, commandName, mode;
    std::wstring description, subtitle, icon, extensionDir, entryFile;
    bool disabledByDefault = false;
    std::vector<std::wstring> keywords;
    std::vector<Preference> preferences;
};

struct Manifest {
    std::wstring name, title, dir;
    std::vector<Command> commands;
    std::vector<Preference> preferences;
};

inline std::vector<std::wstring> stringArrayField(const raycastimport::Json& object, const char* key) {
    std::vector<std::wstring> out;
    const auto* v = object.get(key);
    if (!v || v->type != raycastimport::Json::Type::Array) return out;
    for (const auto& entry : v->array)
        if (entry.type == raycastimport::Json::Type::String) out.push_back(raycastimport::toWide(entry.string));
    return out;
}

inline std::vector<Preference> parsePreferences(const raycastimport::Json& object) {
    std::vector<Preference> out;
    const auto* list = object.get("preferences");
    if (!list || list->type != raycastimport::Json::Type::Array) return out;
    for (const auto& entry : list->array) {
        if (entry.type != raycastimport::Json::Type::Object) continue;
        Preference p;
        p.name = stringField(entry, "name");
        if (p.name.empty()) continue;
        p.type = stringField(entry, "type");
        if (p.type.empty()) p.type = "textfield";
        if (const auto* def = entry.get("default")) {
            p.hasDefault = true;
            p.defaultValue = *def;
        }
        out.push_back(std::move(p));
    }
    return out;
}

inline std::optional<Manifest> parseManifest(const std::string& json, const std::wstring& dir) {
    raycastimport::Json root;
    if (!raycastimport::parseJson((const BYTE*)json.data(), json.size(), root) ||
        root.type != raycastimport::Json::Type::Object)
        return std::nullopt;
    std::string name = stringField(root, "name");
    if (name.empty()) return std::nullopt;
    const auto* commands = root.get("commands");
    if (!commands || commands->type != raycastimport::Json::Type::Array) return std::nullopt;
    Manifest m;
    m.name = raycastimport::toWide(name);
    m.title = raycastimport::toWide(stringField(root, "title"));
    if (m.title.empty()) m.title = m.name;
    m.dir = dir;
    m.preferences = parsePreferences(root);
    for (const auto& c : commands->array) {
        if (c.type != raycastimport::Json::Type::Object) continue;
        std::string commandName = stringField(c, "name"), title = stringField(c, "title");
        if (commandName.empty() || title.empty()) continue;
        Command cmd;
        cmd.extensionName = m.name;
        cmd.extensionTitle = m.title;
        cmd.commandName = raycastimport::toWide(commandName);
        cmd.name = raycastimport::toWide(title);
        cmd.mode = raycastimport::toWide(stringField(c, "mode"));
        if (cmd.mode.empty()) cmd.mode = L"view";
        cmd.description = raycastimport::toWide(stringField(c, "description"));
        cmd.subtitle = raycastimport::toWide(stringField(c, "subtitle"));
        cmd.icon = raycastimport::toWide(stringField(c, "icon"));
        cmd.extensionDir = dir;
        cmd.entryFile = dir + L"\\dist\\" + cmd.commandName + L".js";
        cmd.id = L"tinycast:ext/" + m.name + L"/" + cmd.commandName;
        cmd.disabledByDefault = boolField(c, "disabledByDefault", false);
        cmd.keywords = stringArrayField(c, "keywords");
        cmd.preferences = parsePreferences(c);
        m.commands.push_back(std::move(cmd));
    }
    if (m.commands.empty()) return std::nullopt;
    return m;
}

inline bool readTextFileUtf8(const std::wstring& path, std::string& out, size_t limit = 1u << 20) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || (uint64_t)size.QuadPart > limit) {
        CloseHandle(file);
        return false;
    }
    out.resize((size_t)size.QuadPart);
    DWORD read = 0;
    bool ok = out.empty() || (ReadFile(file, out.data(), (DWORD)out.size(), &read, nullptr) && read == out.size());
    CloseHandle(file);
    if (!ok) out.clear();
    return ok;
}

inline std::optional<Manifest> loadManifest(const std::wstring& extensionDir) {
    std::string text;
    if (!readTextFileUtf8(extensionDir + L"\\package.json", text)) return std::nullopt;
    return parseManifest(text, extensionDir);
}

// Builds the palette command list from %APPDATA%\Tinycast\extensions\<name> folders.
inline std::vector<Command> scanExtensions(const std::wstring& root) {
    std::vector<Command> out;
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW((root + L"\\*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return out;
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) continue;
        auto manifest = loadManifest(root + L"\\" + data.cFileName);
        if (!manifest) continue;
        for (auto& command : manifest->commands) out.push_back(std::move(command));
    } while (FindNextFileW(find, &data));
    FindClose(find);
    std::sort(out.begin(), out.end(), [](const Command& a, const Command& b) {
        int byName = _wcsicmp(a.name.c_str(), b.name.c_str());
        return byName != 0 ? byName < 0 : a.id < b.id;
    });
    return out;
}

inline std::wstring sanitizeName(const std::wstring& name) {
    std::wstring out;
    for (wchar_t c : name) {
        bool bad = c < 0x20 || c == L'\\' || c == L'/' || c == L':' || c == L'*' || c == L'?' || c == L'"' ||
                   c == L'<' || c == L'>' || c == L'|';
        out += bad ? L'_' : c;
    }
    if (out.empty() || out == L"." || out == L"..") out = L"extension";
    return out;
}

inline std::wstring supportDirFor(const std::wstring& dataDir, const std::wstring& extensionName) {
    if (dataDir.empty()) return L"";
    return dataDir + L"\\" + sanitizeName(extensionName);
}

inline std::wstring helperExePath() {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L"";
    std::wstring file(path, n);
    size_t slash = file.find_last_of(L"\\/");
    file.resize(slash == std::wstring::npos ? 0 : slash + 1);
    return file + L"tinycast-ext.exe";
}

// Picks the preference default for Windows: platform-keyed objects use windows, then macOS.
inline const raycastimport::Json* effectivePreferenceDefault(const Preference& p) {
    static const raycastimport::Json kFalse = [] {
        raycastimport::Json j;
        j.type = raycastimport::Json::Type::Bool;
        j.boolean = false;
        return j;
    }();
    static const raycastimport::Json kEmptyString = [] {
        raycastimport::Json j;
        j.type = raycastimport::Json::Type::String;
        return j;
    }();
    if (p.hasDefault) {
        const raycastimport::Json* value = &p.defaultValue;
        if (value->type == raycastimport::Json::Type::Object) {
            if (const auto* windows = value->get("windows")) return windows;
            if (const auto* macos = value->get("macOS")) return macos;
            return p.type == "checkbox" ? &kFalse : &kEmptyString;
        }
        return value;
    }
    return p.type == "checkbox" ? &kFalse : &kEmptyString;
}

// ---- @raycast/api render tree mapping ----

struct Action {
    std::wstring title;
    std::string handler;
    bool autoFocus = false;
};

struct TextRun {
    std::wstring text;
    bool bold = false;
    bool code = false;
    std::wstring url;
};

struct MarkdownLine {
    enum class Style { Paragraph, Heading1, Heading2, Heading3, Bullet, Code };
    Style style = Style::Paragraph;
    std::wstring text;
    std::vector<TextRun> runs;
};

struct MetadataItem {
    bool separator = false;
    std::wstring title, value, link;
};

struct RowItem {
    bool header = false;
    std::wstring title, subtitle, iconText, detail;  // detail is the joined accessory text
    std::wstring iconPath, linkUrl;
    std::vector<std::wstring> keywords;
    std::vector<Action> actions;
    std::vector<TextRun> runs;
    MarkdownLine::Style mdStyle = MarkdownLine::Style::Paragraph;
    int formField = -1;
};

struct FormOption {
    std::wstring title, value;
};

struct FormField {
    std::wstring id, type, title, placeholder, error;
    std::wstring value;  // text value, checkbox as "true"/"false", or dropdown value
    std::vector<FormOption> options;
    std::string handler;
};

enum class GridFit { Contain, Fill };
enum class GridInset { Zero, Small, Medium, Large };

struct RenderView {
    enum class Kind { List, Detail, Form, Grid };
    Kind kind = Kind::List;
    bool valid = false;
    bool searchable = false;  // List has onSearchTextChange, or filtering is false
    int columns = 5;          // Grid columns prop; Raycast's default is 5
    double aspectRatio = 1.0;  // Grid aspectRatio prop ("16/9"); default 1
    GridFit fit = GridFit::Contain;
    GridInset inset = GridInset::Zero;
    std::string searchHandler;
    std::vector<Action> listActions;
    std::vector<RowItem> rows;
    std::vector<MarkdownLine> markdown;
    std::vector<MetadataItem> metadata;
    std::vector<Action> detailActions;
    std::vector<FormField> fields;
    std::vector<Action> formActions;
    bool canGoBack = false;
};

inline std::wstring nodeText(const raycastimport::Json* value) {
    if (!value) return L"";
    switch (value->type) {
    case raycastimport::Json::Type::String: return raycastimport::toWide(value->string);
    case raycastimport::Json::Type::Number: return raycastimport::toWide(value->number);
    case raycastimport::Json::Type::Bool: return value->boolean ? L"true" : L"false";
    default: return L"";
    }
}

inline const raycastimport::Json* nodeProp(const raycastimport::Json& node, const char* key) {
    const auto* props = node.get("props");
    return props && props->type == raycastimport::Json::Type::Object ? props->get(key) : nullptr;
}

// Upstream ExtensionGridLayout.ratio: split on '/', drop non-numbers, accept one positive number or a
// positive numerator/denominator; anything else falls back to 1.
inline double parseAspectRatio(const std::string& text) {
    double parts[3]{};
    int count = 0;
    for (size_t start = 0; start <= text.size();) {
        size_t slash = text.find('/', start);
        size_t end = slash == std::string::npos ? text.size() : slash;
        if (end > start) {
            std::string token = text.substr(start, end - start);
            char* parsedEnd = nullptr;
            double value = std::strtod(token.c_str(), &parsedEnd);
            if (parsedEnd == token.c_str() + token.size()) {
                if (count < 3) parts[count] = value;
                ++count;
            }
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    if (count == 1) return std::isfinite(parts[0]) && parts[0] > 0 ? parts[0] : 1.0;
    if (count == 2 && std::isfinite(parts[0]) && std::isfinite(parts[1]) && parts[0] > 0 && parts[1] > 0) {
        double ratio = parts[0] / parts[1];
        return std::isfinite(ratio) && ratio > 0 ? ratio : 1.0;
    }
    return 1.0;
}

inline GridInset parseGridInset(const std::string& text) {
    if (text == "sm") return GridInset::Small;
    if (text == "md") return GridInset::Medium;
    if (text == "lg") return GridInset::Large;
    return GridInset::Zero;
}

inline std::string handlerId(const raycastimport::Json* value) {
    if (!value || value->type != raycastimport::Json::Type::Object) return {};
    const auto* fn = value->get("$fn");
    return fn && fn->type == raycastimport::Json::Type::String ? fn->string : std::string();
}

inline void collectActions(const raycastimport::Json& node, std::vector<Action>& out) {
    if (node.type == raycastimport::Json::Type::Array) {
        for (const auto& entry : node.array) collectActions(entry, out);
        return;
    }
    if (node.type != raycastimport::Json::Type::Object) return;
    const auto* type = node.get("type");
    if (!type || type->type != raycastimport::Json::Type::String) return;
    if (type->string == "Action") {
        Action action;
        action.title = nodeText(nodeProp(node, "title"));
        if (action.title.empty()) action.title = L"Action";
        action.handler = handlerId(nodeProp(node, "onAction"));
        const auto* focus = nodeProp(node, "autoFocus");
        action.autoFocus = focus && focus->type == raycastimport::Json::Type::Bool && focus->boolean;
        out.push_back(std::move(action));
        return;
    }
    if (type->string == "ActionPanel" || type->string == "ActionPanel.Section" ||
        type->string == "ActionPanel.Submenu" || type->string == "__slot") {
        if (const auto* children = node.get("children"); children && children->type == raycastimport::Json::Type::Array)
            for (const auto& child : children->array) collectActions(child, out);
        return;
    }
}

inline std::wstring accessoryText(const raycastimport::Json& accessories) {
    std::wstring out;
    if (accessories.type != raycastimport::Json::Type::Array) return out;
    for (const auto& entry : accessories.array) {
        std::wstring text;
        if (entry.type == raycastimport::Json::Type::String) {
            text = raycastimport::toWide(entry.string);
        } else if (entry.type == raycastimport::Json::Type::Object) {
            if (const auto* value = entry.get("text")) text = nodeText(value);
            if (text.empty()) if (const auto* value = entry.get("value")) text = nodeText(value);
            if (text.empty()) {
                if (const auto* tag = entry.get("tag")) {
                    if (tag->type == raycastimport::Json::Type::Object) text = nodeText(tag->get("value"));
                    else text = nodeText(tag);
                }
            }
        }
        if (text.empty()) continue;
        if (!out.empty()) out += L"  ";
        out += text;
    }
    return out;
}

inline bool hasImageExtension(std::wstring name) {
    for (auto& c : name) c = (wchar_t)towlower(c);
    for (const wchar_t* ext : {L".png", L".jpg", L".jpeg", L".bmp", L".gif", L".ico", L".webp"})
        if (name.size() >= wcslen(ext) && name.compare(name.size() - wcslen(ext), wcslen(ext), ext) == 0) return true;
    return false;
}

inline std::wstring resolveExtensionAsset(const std::wstring& extensionDir, const std::wstring& name) {
    if (extensionDir.empty() || name.empty()) return L"";
    for (const std::wstring& rel : {L"\\" + name, L"\\assets\\" + name}) {
        std::wstring candidate = extensionDir + rel;
        if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) return candidate;
    }
    return L"";
}

inline bool isRemoteOrDataUrl(const std::wstring& text) {
    if (text.starts_with(L"data:") || text.starts_with(L"//")) return true;
    size_t colon = text.find(L':');
    if (colon == std::wstring::npos || colon == 0) return false;
    for (size_t i = 0; i < colon; ++i) {
        wchar_t c = text[i];
        if (!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'+' ||
              c == L'-' || c == L'.'))
            return false;
    }
    return true;
}

inline void mapIcon(const raycastimport::Json* icon, const std::wstring& extensionDir, RowItem& item) {
    if (!icon) return;
    if (icon->type == raycastimport::Json::Type::String) {
        std::wstring text = raycastimport::toWide(icon->string);
        if (hasImageExtension(text)) {
            std::wstring path = resolveExtensionAsset(extensionDir, text);
            if (!path.empty()) {
                item.iconPath = path;
                return;
            }
        }
        // Remote SVG/data icons need a network image loader; never render the URL as a glyph.
        if (isRemoteOrDataUrl(text)) return;
        item.iconText = text;
        return;
    }
    if (icon->type == raycastimport::Json::Type::Object) {
        if (const auto* source = icon->get("source"); source && source->type == raycastimport::Json::Type::String) {
            std::wstring text = raycastimport::toWide(source->string);
            if (hasImageExtension(text)) {
                std::wstring path = resolveExtensionAsset(extensionDir, text);
                if (!path.empty()) {
                    item.iconPath = path;
                    return;
                }
            }
        }
    }
}

inline std::vector<TextRun> parseInlineMarkdown(const std::wstring& text) {
    std::vector<TextRun> runs;
    std::wstring plain;
    auto flush = [&] {
        if (plain.empty()) return;
        TextRun run;
        run.text = plain;
        runs.push_back(std::move(run));
        plain.clear();
    };
    for (size_t i = 0; i < text.size();) {
        if (text[i] == L'*' && i + 1 < text.size() && text[i + 1] == L'*') {
            size_t close = text.find(L"**", i + 2);
            if (close != std::wstring::npos) {
                flush();
                TextRun run;
                run.text = text.substr(i + 2, close - i - 2);
                run.bold = true;
                runs.push_back(std::move(run));
                i = close + 2;
                continue;
            }
        }
        if (text[i] == L'`') {
            size_t close = text.find(L'`', i + 1);
            if (close != std::wstring::npos) {
                flush();
                TextRun run;
                run.text = text.substr(i + 1, close - i - 1);
                run.code = true;
                runs.push_back(std::move(run));
                i = close + 1;
                continue;
            }
        }
        if (text[i] == L'[') {
            size_t close = text.find(L']', i + 1);
            if (close != std::wstring::npos && close + 1 < text.size() && text[close + 1] == L'(') {
                size_t end = text.find(L')', close + 2);
                if (end != std::wstring::npos) {
                    flush();
                    TextRun run;
                    run.text = text.substr(i + 1, close - i - 1);
                    run.url = text.substr(close + 2, end - close - 2);
                    runs.push_back(std::move(run));
                    i = end + 1;
                    continue;
                }
            }
        }
        plain += text[i++];
    }
    flush();
    if (runs.empty()) runs.push_back({L"", false, false, L""});
    return runs;
}

inline std::vector<MarkdownLine> parseMarkdown(const std::wstring& markdown) {
    std::vector<MarkdownLine> lines;
    bool inCode = false;
    size_t start = 0;
    while (start <= markdown.size()) {
        size_t end = markdown.find(L'\n', start);
        std::wstring raw = end == std::wstring::npos ? markdown.substr(start) : markdown.substr(start, end - start);
        if (!raw.empty() && raw.back() == L'\r') raw.pop_back();
        start = end == std::wstring::npos ? markdown.size() + 1 : end + 1;
        std::wstring trimmed = raw;
        size_t first = trimmed.find_first_not_of(L" \t");
        trimmed = first == std::wstring::npos ? L"" : trimmed.substr(first);
        if (trimmed.starts_with(L"```")) {
            inCode = !inCode;
            continue;
        }
        if (inCode) {
            MarkdownLine line;
            line.style = MarkdownLine::Style::Code;
            line.text = raw;
            line.runs.push_back({raw, false, true, L""});
            lines.push_back(std::move(line));
            continue;
        }
        if (trimmed.empty()) continue;
        MarkdownLine line;
        size_t hashes = 0;
        while (hashes < trimmed.size() && trimmed[hashes] == L'#') ++hashes;
        if (hashes >= 1 && hashes <= 3 && hashes < trimmed.size() && trimmed[hashes] == L' ') {
            std::wstring body = trimmed.substr(hashes + 1);
            size_t bodyStart = body.find_first_not_of(L' ');
            line.style = hashes == 1 ? MarkdownLine::Style::Heading1
                                     : hashes == 2 ? MarkdownLine::Style::Heading2 : MarkdownLine::Style::Heading3;
            line.runs = parseInlineMarkdown(bodyStart == std::wstring::npos ? L"" : body.substr(bodyStart));
        } else if (trimmed.starts_with(L"- ") || trimmed.starts_with(L"* ")) {
            line.style = MarkdownLine::Style::Bullet;
            line.runs = parseInlineMarkdown(L"\u2022 " + trimmed.substr(2));
        } else {
            line.runs = parseInlineMarkdown(trimmed);
        }
        for (const auto& run : line.runs) line.text += run.text;
        lines.push_back(std::move(line));
    }
    return lines;
}

inline void mapListItem(const raycastimport::Json& node, const std::vector<Action>& listActions,
                        std::vector<RowItem>& out, const std::wstring& extensionDir = L"") {
    RowItem item;
    item.title = nodeText(nodeProp(node, "title"));
    item.subtitle = nodeText(nodeProp(node, "subtitle"));
    mapIcon(nodeProp(node, "icon"), extensionDir, item);
    if (const auto* accessories = nodeProp(node, "accessories")) item.detail = accessoryText(*accessories);
    if (const auto* keywords = nodeProp(node, "keywords"); keywords && keywords->type == raycastimport::Json::Type::Array)
        for (const auto& entry : keywords->array)
            if (entry.type == raycastimport::Json::Type::String) item.keywords.push_back(raycastimport::toWide(entry.string));
    if (const auto* actions = nodeProp(node, "actions")) collectActions(*actions, item.actions);
    if (item.actions.empty()) item.actions = listActions;
    out.push_back(std::move(item));
}

inline void mapGridItem(const raycastimport::Json& node, const std::vector<Action>& listActions,
                        std::vector<RowItem>& out, const std::wstring& extensionDir) {
    RowItem item;
    item.title = nodeText(nodeProp(node, "title"));
    item.subtitle = nodeText(nodeProp(node, "subtitle"));
    mapIcon(nodeProp(node, "content"), extensionDir, item);
    if (item.iconPath.empty() && item.iconText.empty()) mapIcon(nodeProp(node, "icon"), extensionDir, item);
    if (const auto* accessories = nodeProp(node, "accessories")) item.detail = accessoryText(*accessories);
    if (const auto* keywords = nodeProp(node, "keywords"); keywords && keywords->type == raycastimport::Json::Type::Array)
        for (const auto& entry : keywords->array)
            if (entry.type == raycastimport::Json::Type::String) item.keywords.push_back(raycastimport::toWide(entry.string));
    if (const auto* actions = nodeProp(node, "actions")) collectActions(*actions, item.actions);
    if (item.actions.empty()) item.actions = listActions;
    out.push_back(std::move(item));
}

inline void mapGridChild(const raycastimport::Json& node, const std::vector<Action>& listActions,
                         std::vector<RowItem>& out, const std::wstring& extensionDir) {
    if (node.type != raycastimport::Json::Type::Object) return;
    const auto* type = node.get("type");
    if (!type || type->type != raycastimport::Json::Type::String) return;
    if (type->string == "Grid.Section") {
        std::wstring title = nodeText(nodeProp(node, "title"));
        if (!title.empty()) {
            RowItem header;
            header.header = true;
            header.title = title;
            out.push_back(std::move(header));
        }
        if (const auto* children = node.get("children"); children && children->type == raycastimport::Json::Type::Array)
            for (const auto& child : children->array) mapGridChild(child, listActions, out, extensionDir);
        return;
    }
    if (type->string == "Grid.Item") {
        mapGridItem(node, listActions, out, extensionDir);
        return;
    }
    if (type->string == "__fragment") {
        if (const auto* children = node.get("children"); children && children->type == raycastimport::Json::Type::Array)
            for (const auto& child : children->array) mapGridChild(child, listActions, out, extensionDir);
    }
}

inline const raycastimport::Json* findEmptyView(const raycastimport::Json& node) {
    if (node.type != raycastimport::Json::Type::Object) return nullptr;
    const auto* type = node.get("type");
    if (type && type->type == raycastimport::Json::Type::String &&
        (type->string == "List.EmptyView" || type->string == "Grid.EmptyView"))
        return &node;
    if (const auto* children = node.get("children"); children && children->type == raycastimport::Json::Type::Array)
        for (const auto& child : children->array)
            if (const auto* found = findEmptyView(child)) return found;
    return nullptr;
}

inline bool hasRealRows(const std::vector<RowItem>& rows) {
    for (const auto& row : rows)
        if (!row.header) return true;
    return false;
}

inline void mapEmptyView(const raycastimport::Json* emptyView, const std::vector<Action>& fallbackActions,
                         const std::wstring& extensionDir, std::vector<RowItem>& rows) {
    if (!emptyView || hasRealRows(rows)) return;
    RowItem item;
    item.title = nodeText(nodeProp(*emptyView, "title"));
    item.subtitle = nodeText(nodeProp(*emptyView, "description"));
    mapIcon(nodeProp(*emptyView, "icon"), extensionDir, item);
    if (const auto* actions = nodeProp(*emptyView, "actions")) collectActions(*actions, item.actions);
    if (item.actions.empty()) item.actions = fallbackActions;
    if (!item.title.empty() || !item.subtitle.empty()) rows.push_back(std::move(item));
}

inline void mapListChild(const raycastimport::Json& node, const std::vector<Action>& listActions,
                         std::vector<RowItem>& out, const std::wstring& extensionDir = L"") {
    if (node.type != raycastimport::Json::Type::Object) return;
    const auto* type = node.get("type");
    if (!type || type->type != raycastimport::Json::Type::String) return;
    if (type->string == "List.Section") {
        std::wstring title = nodeText(nodeProp(node, "title"));
        if (!title.empty()) {
            RowItem header;
            header.header = true;
            header.title = title;
            out.push_back(std::move(header));
        }
        if (const auto* children = node.get("children"); children && children->type == raycastimport::Json::Type::Array)
            for (const auto& child : children->array) mapListChild(child, listActions, out, extensionDir);
        return;
    }
    if (type->string == "List.Item") {
        mapListItem(node, listActions, out, extensionDir);
        return;
    }
    if (type->string == "__fragment") {
        if (const auto* children = node.get("children"); children && children->type == raycastimport::Json::Type::Array)
            for (const auto& child : children->array) mapListChild(child, listActions, out, extensionDir);
    }
}

inline void mapMetadataNode(const raycastimport::Json& node, std::vector<MetadataItem>& out) {
    using raycastimport::Json;
    if (node.type == Json::Type::Array) {
        for (const auto& entry : node.array) mapMetadataNode(entry, out);
        return;
    }
    if (node.type != Json::Type::Object) return;
    const auto* type = node.get("type");
    if (!type || type->type != Json::Type::String) return;
    if (type->string == "Detail.Metadata.Separator") {
        MetadataItem separator;
        separator.separator = true;
        out.push_back(separator);
        return;
    }
    if (type->string == "Detail.Metadata.Label" || type->string == "Detail.Metadata.Link") {
        MetadataItem item;
        item.title = nodeText(nodeProp(node, "title"));
        item.value = nodeText(nodeProp(node, "text"));
        if (item.value.empty()) item.value = nodeText(nodeProp(node, "value"));
        if (type->string == "Detail.Metadata.Link") item.link = nodeText(nodeProp(node, "target"));
        out.push_back(std::move(item));
        return;
    }
    if (type->string == "Detail.Metadata.TagList.Tag") {
        MetadataItem item;
        item.title = L"Tag";
        item.value = nodeText(nodeProp(node, "value"));
        if (item.value.empty()) item.value = nodeText(nodeProp(node, "text"));
        if (item.value.empty()) item.value = nodeText(nodeProp(node, "title"));
        out.push_back(std::move(item));
        return;
    }
    if (const auto* children = node.get("children"); children && children->type == Json::Type::Array)
        for (const auto& child : children->array) mapMetadataNode(child, out);
}

inline RenderView mapTree(const raycastimport::Json& tree, const std::wstring& extensionDir = L"") {
    RenderView view;
    const auto* children = tree.get("children");
    if (!children || children->type != raycastimport::Json::Type::Array) return view;
    const raycastimport::Json* active = nullptr;
    for (const auto& screen : children->array) {
        const auto* type = screen.get("type");
        if (!type || type->type != raycastimport::Json::Type::String || type->string != "__screen") continue;
        active = &screen;
        const auto* activeProp = screen.get("props") ? screen.get("props")->get("active") : nullptr;
        if (activeProp && activeProp->type == raycastimport::Json::Type::Bool && activeProp->boolean) break;
    }
    if (!active) return view;
    const auto* screenChildren = active->get("children");
    if (!screenChildren || screenChildren->type != raycastimport::Json::Type::Array) return view;
    const raycastimport::Json* root = nullptr;
    for (const auto& node : screenChildren->array) {
        const auto* type = node.get("type");
        if (type && type->type == raycastimport::Json::Type::String && type->string != "#text") {
            root = &node;
            break;
        }
    }
    if (!root) return view;
    const auto* rootType = root->get("type");
    if (!rootType || rootType->type != raycastimport::Json::Type::String) return view;
    view.valid = true;
    if (const auto* screenProps = active->get("props");
        screenProps && screenProps->type == raycastimport::Json::Type::Object) {
        const auto* canGoBack = screenProps->get("canGoBack");
        if (canGoBack && canGoBack->type == raycastimport::Json::Type::Bool && canGoBack->boolean)
            view.canGoBack = true;
    }
    const auto* props = root->get("props");
    const auto* rootProps = props && props->type == raycastimport::Json::Type::Object ? props : nullptr;
    if (rootType->string == "List") {
        if (rootProps) {
            const auto* filter = rootProps->get("filtering");
            if (filter && filter->type == raycastimport::Json::Type::Bool && !filter->boolean) view.searchable = true;
            const auto* search = rootProps->get("onSearchTextChange");
            view.searchHandler = handlerId(search);
            if (!view.searchHandler.empty() || (search && search->type == raycastimport::Json::Type::String))
                view.searchable = true;
            if (const auto* actions = rootProps->get("actions")) collectActions(*actions, view.listActions);
        }
        if (const auto* listChildren = root->get("children");
            listChildren && listChildren->type == raycastimport::Json::Type::Array)
            for (const auto& child : listChildren->array)
                mapListChild(child, view.listActions, view.rows, extensionDir);
        mapEmptyView(findEmptyView(*root), view.listActions, extensionDir, view.rows);
        return view;
    }
    if (rootType->string == "Grid") {
        view.kind = RenderView::Kind::Grid;
        if (rootProps) {
            if (const auto* columns = rootProps->get("columns");
                columns && columns->type == raycastimport::Json::Type::Number) {
                int value = std::atoi(columns->number.c_str());
                if (value > 0) view.columns = value;
            }
            view.aspectRatio = parseAspectRatio(stringField(*rootProps, "aspectRatio"));
            view.fit = stringField(*rootProps, "fit") == "fill" ? GridFit::Fill : GridFit::Contain;
            view.inset = parseGridInset(stringField(*rootProps, "inset"));
            const auto* filter = rootProps->get("filtering");
            if (filter && filter->type == raycastimport::Json::Type::Bool && !filter->boolean) view.searchable = true;
            const auto* search = rootProps->get("onSearchTextChange");
            view.searchHandler = handlerId(search);
            if (!view.searchHandler.empty() || (search && search->type == raycastimport::Json::Type::String))
                view.searchable = true;
            if (const auto* actions = rootProps->get("actions")) collectActions(*actions, view.listActions);
        }
        if (const auto* gridChildren = root->get("children");
            gridChildren && gridChildren->type == raycastimport::Json::Type::Array)
            for (const auto& child : gridChildren->array)
                mapGridChild(child, view.listActions, view.rows, extensionDir);
        mapEmptyView(findEmptyView(*root), view.listActions, extensionDir, view.rows);
        return view;
    }
    if (rootType->string == "Form") {
        view.kind = RenderView::Kind::Form;
        if (rootProps) {
            if (const auto* actions = rootProps->get("actions")) collectActions(*actions, view.formActions);
        }
        auto addField = [&](const raycastimport::Json& node, const std::wstring& kindName) {
            FormField field;
            field.type = kindName;
            field.id = nodeText(nodeProp(node, "id"));
            field.title = nodeText(nodeProp(node, "title"));
            if (field.title.empty()) field.title = nodeText(nodeProp(node, "label"));
            if (field.id.empty()) field.id = field.title;
            if (field.title.empty()) field.title = field.id;
            field.placeholder = nodeText(nodeProp(node, "placeholder"));
            field.error = nodeText(nodeProp(node, "error"));
            field.handler = handlerId(nodeProp(node, "onChange"));
            const auto* value = nodeProp(node, "value");
            const auto* defaultValue = nodeProp(node, "defaultValue");
            if (kindName == L"checkbox") {
                bool on = false;
                if (value && value->type == raycastimport::Json::Type::Bool) on = value->boolean;
                else if (value && value->type == raycastimport::Json::Type::String) on = raycastimport::toWide(value->string) == L"true";
                else if (defaultValue && defaultValue->type == raycastimport::Json::Type::Bool) on = defaultValue->boolean;
                field.value = on ? L"true" : L"false";
            } else {
                if (value) field.value = nodeText(value);
                else if (defaultValue) field.value = nodeText(defaultValue);
            }
            if (kindName == L"dropdown") {
                if (const auto* children = node.get("children");
                    children && children->type == raycastimport::Json::Type::Array) {
                    for (const auto& child : children->array) {
                        if (child.type != raycastimport::Json::Type::Object) continue;
                        const auto* childType = child.get("type");
                        if (!childType || childType->type != raycastimport::Json::Type::String ||
                            childType->string != "Form.Dropdown.Item")
                            continue;
                        FormOption option;
                        option.title = nodeText(nodeProp(child, "title"));
                        option.value = nodeText(nodeProp(child, "value"));
                        if (option.value.empty()) option.value = option.title;
                        if (option.title.empty()) option.title = option.value;
                        field.options.push_back(std::move(option));
                    }
                }
                if (field.value.empty() && !field.options.empty()) field.value = field.options[0].value;
            }
            view.fields.push_back(std::move(field));
        };
        auto walkForm = [&](auto&& self, const raycastimport::Json& node) -> void {
            if (node.type == raycastimport::Json::Type::Array) {
                for (const auto& entry : node.array) self(self, entry);
                return;
            }
            if (node.type != raycastimport::Json::Type::Object) return;
            const auto* type = node.get("type");
            if (!type || type->type != raycastimport::Json::Type::String) return;
            if (type->string == "Form.TextField") addField(node, L"textfield");
            else if (type->string == "Form.TextArea") addField(node, L"textarea");
            else if (type->string == "Form.Checkbox") addField(node, L"checkbox");
            else if (type->string == "Form.Dropdown") addField(node, L"dropdown");
            else if (type->string == "Form.Separator") return;
            if (const auto* children = node.get("children");
                children && children->type == raycastimport::Json::Type::Array) {
                const bool dropdown = type->string == "Form.Dropdown";
                if (!dropdown)
                    for (const auto& child : children->array) self(self, child);
            }
        };
        if (const auto* formChildren = root->get("children");
            formChildren && formChildren->type == raycastimport::Json::Type::Array)
            for (const auto& child : formChildren->array) walkForm(walkForm, child);
        for (size_t i = 0; i < view.fields.size(); ++i) {
            const FormField& field = view.fields[i];
            RowItem row;
            row.title = field.title;
            row.formField = (int)i;
            row.actions = view.formActions;
            if (field.type == L"checkbox") row.subtitle = field.value == L"true" ? L"[x]" : L"[ ]";
            else if (field.type == L"dropdown") {
                for (const auto& option : field.options)
                    if (option.value == field.value) {
                        row.subtitle = option.title;
                        break;
                    }
                if (row.subtitle.empty()) row.subtitle = field.value;
            } else row.subtitle = field.value;
            if (!field.error.empty()) row.detail = field.error;
            view.rows.push_back(std::move(row));
        }
        for (const auto& action : view.formActions) {
            RowItem row;
            row.title = action.title;
            row.detail = L"Action";
            row.actions.push_back(action);
            view.rows.push_back(std::move(row));
        }
        return view;
    }
    if (rootType->string == "Detail") {
        view.kind = RenderView::Kind::Detail;
        if (rootProps) {
            if (const auto* actions = rootProps->get("actions")) collectActions(*actions, view.detailActions);
            if (const auto* metadata = rootProps->get("metadata")) mapMetadataNode(*metadata, view.metadata);
            const auto* md = rootProps->get("markdown");
            if (md && md->type == raycastimport::Json::Type::String)
                view.markdown = parseMarkdown(raycastimport::toWide(md->string));
        }
        if (const auto* detailChildren = root->get("children");
            detailChildren && detailChildren->type == raycastimport::Json::Type::Array)
            for (const auto& child : detailChildren->array) collectActions(child, view.detailActions);
        if (!view.metadata.empty()) {
            bool any = false;
            for (const auto& entry : view.metadata) any = any || !entry.separator;
            if (any) {
                RowItem header;
                header.header = true;
                header.title = L"Details";
                view.rows.push_back(std::move(header));
            }
            for (const auto& entry : view.metadata) {
                if (entry.separator) continue;
                RowItem row;
                row.title = entry.title;
                row.subtitle = entry.value;
                row.linkUrl = entry.link;
                row.actions = view.detailActions;
                view.rows.push_back(std::move(row));
            }
        }
        for (const auto& line : view.markdown) {
            RowItem row;
            row.title = line.text;
            row.runs = line.runs;
            row.mdStyle = line.style;
            row.actions = view.detailActions;
            for (const auto& run : line.runs)
                if (!run.url.empty()) {
                    row.linkUrl = run.url;
                    break;
                }
            view.rows.push_back(std::move(row));
        }
        return view;
    }
    return view;
}

inline std::wstring lowerWide(std::wstring text) {
    for (auto& c : text) c = (wchar_t)towlower(c);
    return text;
}

// Edit controls return CRLF; Raycast strings use bare LF.
inline std::wstring normalizeNewlines(const std::wstring& text) {
    std::wstring out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != L'\r') {
            out += text[i];
            continue;
        }
        if (i + 1 < text.size() && text[i + 1] == L'\n') ++i;
        out += L'\n';
    }
    return out;
}

inline bool itemMatches(const RowItem& item, const std::wstring& queryLower) {
    if (queryLower.empty()) return true;
    std::wstring haystack = lowerWide(item.title + L" " + item.subtitle + L" " + item.detail);
    for (const auto& keyword : item.keywords) {
        haystack += L' ';
        haystack += lowerWide(keyword);
    }
    return haystack.find(queryLower) != std::wstring::npos;
}

// Palette-side filtering: keeps section headers only when one of their items matched.
inline std::vector<int> filteredRows(const RenderView& view, const std::wstring& query) {
    std::vector<int> out;
    if (view.searchable || view.kind == RenderView::Kind::Detail || view.kind == RenderView::Kind::Form) {
        for (int i = 0; i < (int)view.rows.size(); ++i) out.push_back(i);
        return out;
    }
    if (query.empty()) {
        for (int i = 0; i < (int)view.rows.size(); ++i) out.push_back(i);
        return out;
    }
    std::wstring lower = lowerWide(query);
    int pendingHeader = -1;
    for (int i = 0; i < (int)view.rows.size(); ++i) {
        const RowItem& item = view.rows[(size_t)i];
        if (item.header) {
            pendingHeader = i;
            continue;
        }
        if (!itemMatches(item, lower)) continue;
        if (pendingHeader >= 0) {
            out.push_back(pendingHeader);
            pendingHeader = -1;
        }
        out.push_back(i);
    }
    return out;
}

inline const Action* primaryAction(const std::vector<Action>& actions) {
    for (const auto& action : actions)
        if (action.autoFocus) return &action;
    return actions.empty() ? nullptr : &actions[0];
}

// ---- line-delimited JSON protocol ----

inline std::string requestSearch(const std::string& text) {
    return "{\"type\":\"search\",\"text\":" + jsonQuote(text) + "}";
}

inline std::string requestAction(const std::string& handler, const std::string& argsJson) {
    return "{\"type\":\"action\",\"handler\":" + jsonQuote(handler) + ",\"args\":" + argsJson + "}";
}

inline std::string requestAction(const std::string& handler) {
    return requestAction(handler, "[]");
}

inline std::string requestBack() { return "{\"type\":\"back\"}"; }

inline std::string requestStop() { return "{\"type\":\"stop\"}"; }

struct Event {
    enum class Type { Render, Toast, ClipboardCopy, ClipboardPaste, Open, Close, Error, Done, Log, Unknown };
    Type type = Type::Unknown;
    raycastimport::Json tree;
    std::wstring title, message, url, style, text;
};

inline bool parseEvent(const std::string& line, Event& out) {
    out = Event{};
    raycastimport::Json root;
    if (!raycastimport::parseJson((const BYTE*)line.data(), line.size(), root) ||
        root.type != raycastimport::Json::Type::Object)
        return false;
    std::string type = stringField(root, "type");
    if (type == "render") {
        out.type = Event::Type::Render;
        const auto* tree = root.get("tree");
        if (!tree || tree->type != raycastimport::Json::Type::Object) return false;
        out.tree = *tree;
    } else if (type == "toast") {
        out.type = Event::Type::Toast;
        out.style = raycastimport::toWide(stringField(root, "style"));
        out.title = raycastimport::toWide(stringField(root, "title"));
        out.message = raycastimport::toWide(stringField(root, "message"));
    } else if (type == "clipboard") {
        std::string action = stringField(root, "action");
        out.type = action == "paste" ? Event::Type::ClipboardPaste : Event::Type::ClipboardCopy;
        out.text = raycastimport::toWide(stringField(root, "text"));
    } else if (type == "open") {
        out.type = Event::Type::Open;
        out.url = raycastimport::toWide(stringField(root, "url"));
    } else if (type == "close") {
        out.type = Event::Type::Close;
    } else if (type == "error") {
        out.type = Event::Type::Error;
        out.message = raycastimport::toWide(stringField(root, "message"));
    } else if (type == "done") {
        out.type = Event::Type::Done;
    } else if (type == "log") {
        out.type = Event::Type::Log;
        out.message = raycastimport::toWide(stringField(root, "message"));
    }
    return true;
}

// ---- helper process pipe ----

class Host {
public:
    Host() = default;
    ~Host() { stop(); }
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    bool start(const std::wstring& helperExe, const std::wstring& extensionDir, const std::wstring& commandName,
               const std::wstring& supportDir, HWND notifyWnd, UINT notifyMsg) {
        stop();
        if (helperExe.empty() || extensionDir.empty() || commandName.empty()) return false;
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr, nul = nullptr;
        if (!CreatePipe(&inRead, &inWrite, &sa, 0)) return false;
        if (!CreatePipe(&outRead, &outWrite, &sa, 0)) {
            CloseHandle(inRead);
            CloseHandle(inWrite);
            return false;
        }
        SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
        nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        if (nul == INVALID_HANDLE_VALUE) {
            CloseHandle(inRead);
            CloseHandle(inWrite);
            CloseHandle(outRead);
            CloseHandle(outWrite);
            return false;
        }
        STARTUPINFOW si{sizeof si};
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdInput = inRead;
        si.hStdOutput = outWrite;
        si.hStdError = nul;
        PROCESS_INFORMATION pi{};
        std::wstring line = L"\"" + helperExe + L"\" \"" + extensionDir + L"\" \"" + commandName + L"\" \"" +
                            supportDir + L"\"";
        BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                                 &pi);
        CloseHandle(inRead);
        CloseHandle(outWrite);
        CloseHandle(nul);
        if (!ok) {
            CloseHandle(inWrite);
            CloseHandle(outRead);
            return false;
        }
        CloseHandle(pi.hThread);
        process_ = pi.hProcess;
        pid_ = pi.dwProcessId;
        inWrite_ = inWrite;
        outRead_ = outRead;
        notifyWnd_ = notifyWnd;
        notifyMsg_ = notifyMsg;
        reader_ = std::thread([this, read = outRead, wnd = notifyWnd, msg = notifyMsg] { readLoop(read, wnd, msg); });
        return true;
    }

    bool send(const std::string& line) {
        HANDLE in = inWrite_;
        if (!in || line.empty() || line.size() > (1u << 20)) return false;
        std::string data = line;
        data += '\n';
        size_t offset = 0;
        while (offset < data.size()) {
            DWORD written = 0;
            if (!WriteFile(in, data.data() + offset, (DWORD)(data.size() - offset), &written, nullptr) || !written)
                return false;
            offset += written;
        }
        return true;
    }

    void stop() {
        if (inWrite_) {
            send(requestStop());
            CloseHandle(inWrite_);
            inWrite_ = nullptr;
        }
        if (process_) {
            TerminateProcess(process_, 0);
            WaitForSingleObject(process_, 1000);
            CloseHandle(process_);
            process_ = nullptr;
            pid_ = 0;
        }
        if (reader_.joinable()) {
            CancelSynchronousIo(reader_.native_handle());
            reader_.join();
        }
        if (outRead_) {
            CloseHandle(outRead_);
            outRead_ = nullptr;
        }
    }

    bool running() const { return process_ != nullptr; }
    DWORD pid() const { return pid_; }

private:
    void readLoop(HANDLE read, HWND wnd, UINT msg) {
        std::string pending;
        char buffer[4096];
        for (;;) {
            DWORD n = 0;
            if (!ReadFile(read, buffer, sizeof buffer, &n, nullptr) || n == 0) break;
            pending.append(buffer, n);
            for (;;) {
                size_t newline = pending.find('\n');
                if (newline == std::string::npos) break;
                std::string line = pending.substr(0, newline);
                pending.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                auto* posted = new std::string(std::move(line));
                if (!wnd || !PostMessageW(wnd, msg, 0, (LPARAM)posted)) delete posted;
            }
        }
    }

    HANDLE process_ = nullptr, inWrite_ = nullptr, outRead_ = nullptr;
    DWORD pid_ = 0;
    HWND notifyWnd_ = nullptr;
    UINT notifyMsg_ = 0;
    std::thread reader_;
};

class Session {
public:
    Host host;
    bool started = false, loading = false, failed = false;
    std::wstring error;
    RenderView view;
    std::vector<int> display;
    std::wstring lastSearch;
    bool sentSearch = false;
    std::wstring extensionDir;

    void close() {
        host.stop();
        started = loading = failed = false;
        std::wstring().swap(error);
        view = RenderView{};
        std::vector<int>().swap(display);
        std::wstring().swap(lastSearch);
        sentSearch = false;
        std::wstring().swap(extensionDir);
    }

    bool start(const std::wstring& helperExe, const std::wstring& extensionDirArg, const std::wstring& commandName,
               const std::wstring& supportDir, HWND notifyWnd, UINT notifyMsg) {
        close();
        if (!host.start(helperExe, extensionDirArg, commandName, supportDir, notifyWnd, notifyMsg)) {
            failed = true;
            error = L"Could not start the extension host.";
            return false;
        }
        extensionDir = extensionDirArg;
        started = true;
        loading = true;
        return true;
    }

    void onRender(const raycastimport::Json& tree) {
        view = mapTree(tree, extensionDir);
        loading = false;
        failed = false;
        error.clear();
    }

    void onError(const std::wstring& message) {
        failed = true;
        loading = false;
        error = message.empty() ? L"The extension failed." : message;
    }

    std::wstring status() const {
        if (failed) return error;
        if (loading) return L"Loading...";
        return L"";
    }

    void update(const std::wstring& trimmed) {
        if (!started) return;
        if (view.kind == RenderView::Kind::Form || view.kind == RenderView::Kind::Detail) {
            display.clear();
            for (int i = 0; i < (int)view.rows.size(); ++i) display.push_back(i);
            return;
        }
        if (view.searchable) {
            if (!sentSearch || lastSearch != trimmed) {
                sentSearch = true;
                lastSearch = trimmed;
                host.send(requestSearch(raycastimport::toUtf8(trimmed)));
            }
        }
        display = filteredRows(view, trimmed);
    }
};

// Ctrl+K popup over a row's actions, drawn in the palette's style. Returns the chosen index or -1.
// `at` is the menu's bottom-right corner, in screen pixels; Enter on the row runs the primary action.
inline int showActionMenu(HWND owner, POINT at, const wchar_t* title, const std::vector<Action>& actions) {
    const Action* primary = primaryAction(actions);
    std::vector<actionmenu::Entry> entries;
    std::vector<int> index;
    for (size_t i = 0; i < actions.size(); ++i) {
        if (actions[i].title.empty()) continue;
        wchar_t glyph = actions[i].title.rfind(L"Copy", 0) == 0 ? 0xE8C8 : 0xE76C;  // Copy, else ChevronRight
        entries.push_back({glyph, actions[i].title.c_str(), &actions[i] == primary ? L"\uE751" : nullptr, 0});
        index.push_back((int)i);
    }
    int chosen = actionmenu::show(owner, at, title, entries);
    return chosen < 0 ? -1 : index[(size_t)chosen];
}

}  // namespace extensions
