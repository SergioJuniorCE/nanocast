// Slate agent tooling: a flat element list from paint rects, rect helpers and a small JSON tree writer.
// Header-only, allocation-light and independent of any app state.
// Slate header: extracted from NanoCast for Windows, licensed under the GNU AGPL-3.0 (see LICENSE).
#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace elements {

struct Element {
    std::wstring key;    // stable identifier, e.g. "save" or "tile.calculator"
    std::wstring role;   // widget kind: "button", "checkbox", "textfield", "tile", "label", ...
    std::wstring label;  // accessible name
    std::wstring text;   // visible text (may equal label); empty when none
    RECT rect{};         // bounds in the same coordinates the app paints with
    std::wstring state;  // space-separated flags, e.g. "enabled primary", "checked enabled", "selected"
};

inline int width(const RECT& r) { return r.right - r.left; }
inline int height(const RECT& r) { return r.bottom - r.top; }

inline bool contains(const RECT& r, POINT p) {
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}

inline bool overlaps(const RECT& a, const RECT& b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

// True when any edge of r falls outside bounds.
inline bool clipped(const RECT& r, const RECT& bounds) {
    return r.left < bounds.left || r.top < bounds.top || r.right > bounds.right || r.bottom > bounds.bottom;
}

namespace detail {

inline std::string utf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

inline void appendString(std::string& out, const std::wstring& s) {
    out += '"';
    for (unsigned char c : utf8(s)) {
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
                static const char hex[] = "0123456789abcdef";
                out += "\\u00";
                out += hex[(c >> 4) & 0xF];
                out += hex[c & 0xF];
            } else {
                out += (char)c;
            }
            break;
        }
    }
    out += '"';
}

}  // namespace detail

inline std::string toJson(const std::vector<Element>& items) {
    std::string out = "{\n  \"elements\": [";
    for (size_t i = 0; i < items.size(); ++i) {
        const Element& e = items[i];
        out += i ? ",\n    {" : "\n    {";
        out += "\"key\": ";
        detail::appendString(out, e.key);
        out += ", \"role\": ";
        detail::appendString(out, e.role);
        out += ", \"label\": ";
        detail::appendString(out, e.label);
        out += ", \"text\": ";
        detail::appendString(out, e.text);
        out += ", \"rect\": {\"x\": " + std::to_string(e.rect.left) + ", \"y\": " + std::to_string(e.rect.top) +
               ", \"w\": " + std::to_string(width(e.rect)) + ", \"h\": " + std::to_string(height(e.rect)) + "}";
        out += ", \"state\": ";
        detail::appendString(out, e.state);
        out += "}";
    }
    if (!items.empty()) out += "\n  ";
    out += "]\n}\n";
    return out;
}

inline bool writeJson(const wchar_t* path, const std::vector<Element>& items) {
    if (!path || !*path) return false;
    std::string json = toJson(items);
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(file, json.data(), (DWORD)json.size(), &written, nullptr);
    CloseHandle(file);
    return ok && written == (DWORD)json.size();
}

}  // namespace elements
