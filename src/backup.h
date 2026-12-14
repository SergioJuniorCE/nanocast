// Backup and restore in upstream Tinycast's `.tinycast` format: a pbze (LZFSE-framed) Apple Archive
// holding manifest.json, JSON slices and plain Markdown/JSONL documents.
// Pure format logic plus small Win32 file helpers. AGPL-3.0, as Tinycast.
//
// The LZFSE/LZVN decoder below follows the bitstream format of Apple's reference lzfse:
// Copyright (c) 2015-2016, Apple Inc. All rights reserved.
// Redistribution and use in source and binary forms, with or without modification, are permitted
// provided that the following conditions are met: source redistributions retain this notice, binary
// redistributions reproduce it, and neither the copyright holder's name nor contributors' names are
// used to endorse derived products. THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND
// CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES ARE DISCLAIMED.
#pragma once
#include <windows.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <cwctype>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "clipboard.h"
#include "clipimage.h"
#include "customcommands.h"
#include "hotkey.h"
#include "quicklinks.h"
#include "ranking.h"
#include "snippets.h"
#include "userlists.h"

namespace backup {

constexpr int kFormat = 2;

// ---- UTF-8 and time helpers ----

inline std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), n, nullptr, nullptr);
    return out;
}

inline std::wstring wide(const std::string& text) {
    if (text.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), n);
    return out;
}

// Civil date from Unix seconds without the CRT's global time state.
inline void civilFromDays(long long z, int& y, unsigned& m, unsigned& d) {
    z += 719468;
    long long era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = (int)yoe + (int)(era * 400);
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp + (mp < 10 ? 3 : -9);
    y += m <= 2;
}

inline long long daysFromCivil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}

// Upstream's JSONEncoder uses ISO-8601 without fractional seconds.
inline std::string isoTime(double epoch) {
    long long secs = (long long)std::floor(epoch);
    long long days = secs >= 0 ? secs / 86400 : -((-secs + 86399) / 86400);
    long long rem = secs - days * 86400;
    int y = 0;
    unsigned m = 0, d = 0;
    civilFromDays(days, y, m, d);
    char buf[40];
    snprintf(buf, sizeof buf, "%04d-%02u-%02uT%02lld:%02lld:%02lldZ", y, m, d, rem / 3600,
             (rem / 60) % 60, rem % 60);
    return buf;
}

inline std::optional<double> parseIsoTime(const std::string& text) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (sscanf_s(text.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &s) != 6) return std::nullopt;
    if (y < 1 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 60)
        return std::nullopt;
    size_t at = 19;
    double frac = 0;
    if (at < text.size() && (text[at] == '.' || text[at] == ',')) {
        ++at;
        double scale = 0.1;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
            frac += (text[at] - '0') * scale;
            scale *= 0.1;
            ++at;
        }
    }
    double offset = 0;
    if (at < text.size()) {
        if (text[at] == 'Z' || text[at] == 'z') {
            ++at;
        } else if (text[at] == '+' || text[at] == '-') {
            int sign = text[at] == '-' ? -1 : 1;
            ++at;
            auto digit = [&](int& out) {
                if (at >= text.size() || text[at] < '0' || text[at] > '9') return false;
                out = out * 10 + (text[at++] - '0');
                return true;
            };
            int oh = 0, om = 0;
            if (!digit(oh) || !digit(oh)) return std::nullopt;
            if (at < text.size() && text[at] == ':') ++at;
            if (at < text.size()) {
                if (!digit(om) || !digit(om)) return std::nullopt;
            }
            offset = sign * (oh * 3600.0 + om * 60.0);
        }
    }
    double days = (double)daysFromCivil(y, (unsigned)mo, (unsigned)d);
    return days * 86400.0 + h * 3600.0 + mi * 60.0 + s + frac - offset;
}

// ---- Minimal JSON value, parser and Swift-like sorted-key writer ----
// Kept here so a backup never pulls in a JSON runtime.

struct Json {
    enum class Kind { Null, Bool, Number, String, Array, Object } kind = Kind::Null;
    bool boolean = false;
    long long integer = 0;
    double number = 0;
    bool isInteger = false;
    std::string string;
    std::vector<Json> array;
    std::map<std::string, Json> object;

    static Json null() { return Json{}; }
    static Json booleanValue(bool b) {
        Json j;
        j.kind = Kind::Bool;
        j.boolean = b;
        return j;
    }
    static Json intValue(long long n) {
        Json j;
        j.kind = Kind::Number;
        j.integer = n;
        j.number = (double)n;
        j.isInteger = true;
        return j;
    }
    static Json stringValue(std::string s) {
        Json j;
        j.kind = Kind::String;
        j.string = std::move(s);
        return j;
    }
    static Json arrayValue() {
        Json j;
        j.kind = Kind::Array;
        return j;
    }
    static Json objectValue() {
        Json j;
        j.kind = Kind::Object;
        return j;
    }
    const Json* get(const std::string& key) const {
        if (kind != Kind::Object) return nullptr;
        auto it = object.find(key);
        return it == object.end() ? nullptr : &it->second;
    }
    const std::string* str() const { return kind == Kind::String ? &string : nullptr; }
    bool b(bool fallback = false) const { return kind == Kind::Bool ? boolean : fallback; }
    long long i(long long fallback = 0) const {
        if (kind != Kind::Number) return fallback;
        return isInteger ? integer : (long long)number;
    }
};

inline void appendUtf8(std::string& out, unsigned cp) {
    if (cp <= 0x7F) {
        out += (char)cp;
    } else if (cp <= 0x7FF) {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    } else {
        out += (char)(0xF0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
}

struct JsonParser {
    const std::string& s;
    size_t at = 0;
    bool ok = true;

    void ws() {
        while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\r' || s[at] == '\n')) ++at;
    }
    bool consume(char c) {
        ws();
        if (at < s.size() && s[at] == c) {
            ++at;
            return true;
        }
        return false;
    }
    unsigned hex4() {
        if (at + 4 > s.size()) {
            ok = false;
            return 0;
        }
        unsigned v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s[at++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
            else {
                ok = false;
                return 0;
            }
        }
        return v;
    }
    bool parseString(std::string& out) {
        ws();
        if (at >= s.size() || s[at] != '"') return ok = false;
        ++at;
        out.clear();
        while (at < s.size()) {
            unsigned char c = (unsigned char)s[at++];
            if (c == '"') return true;
            if (c == '\\') {
                if (at >= s.size()) return ok = false;
                char e = s[at++];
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
                    unsigned cp = hex4();
                    if (!ok) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (at + 2 <= s.size() && s[at] == '\\' && s[at + 1] == 'u') {
                            at += 2;
                            unsigned lo = hex4();
                            if (!ok || lo < 0xDC00 || lo > 0xDFFF) return ok = false;
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else {
                            return ok = false;
                        }
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return ok = false;
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return ok = false;
                }
            } else if (c < 0x20) {
                return ok = false;
            } else {
                out += (char)c;
            }
        }
        return ok = false;
    }
    std::optional<Json> parseValue() {
        ws();
        if (at >= s.size()) {
            ok = false;
            return std::nullopt;
        }
        char c = s[at];
        if (c == '"') {
            std::string str;
            if (!parseString(str)) return std::nullopt;
            return Json::stringValue(std::move(str));
        }
        if (c == '{') {
            ++at;
            Json j = Json::objectValue();
            ws();
            if (consume('}')) return j;
            for (;;) {
                std::string key;
                if (!parseString(key)) {
                    ok = false;
                    return std::nullopt;
                }
                if (!consume(':')) {
                    ok = false;
                    return std::nullopt;
                }
                auto v = parseValue();
                if (!ok) return std::nullopt;
                j.object[std::move(key)] = std::move(*v);
                if (consume('}')) return j;
                if (!consume(',')) {
                    ok = false;
                    return std::nullopt;
                }
            }
        }
        if (c == '[') {
            ++at;
            Json j = Json::arrayValue();
            ws();
            if (consume(']')) return j;
            for (;;) {
                auto v = parseValue();
                if (!ok) return std::nullopt;
                j.array.push_back(std::move(*v));
                if (consume(']')) return j;
                if (!consume(',')) {
                    ok = false;
                    return std::nullopt;
                }
            }
        }
        if (s.compare(at, 4, "true") == 0) {
            at += 4;
            return Json::booleanValue(true);
        }
        if (s.compare(at, 5, "false") == 0) {
            at += 5;
            return Json::booleanValue(false);
        }
        if (s.compare(at, 4, "null") == 0) {
            at += 4;
            return Json::null();
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = at;
            if (s[at] == '-') ++at;
            bool integral = true;
            while (at < s.size() && s[at] >= '0' && s[at] <= '9') ++at;
            if (at < s.size() && s[at] == '.') {
                integral = false;
                ++at;
                while (at < s.size() && s[at] >= '0' && s[at] <= '9') ++at;
            }
            if (at < s.size() && (s[at] == 'e' || s[at] == 'E')) {
                integral = false;
                ++at;
                if (at < s.size() && (s[at] == '+' || s[at] == '-')) ++at;
                while (at < s.size() && s[at] >= '0' && s[at] <= '9') ++at;
            }
            if (at == start || (at == start + 1 && s[start] == '-')) {
                ok = false;
                return std::nullopt;
            }
            std::string num = s.substr(start, at - start);
            Json j;
            j.kind = Json::Kind::Number;
            j.number = strtod(num.c_str(), nullptr);
            if (integral) {
                j.isInteger = true;
                j.integer = _strtoi64(num.c_str(), nullptr, 10);
            }
            return j;
        }
        ok = false;
        return std::nullopt;
    }
};

inline std::optional<Json> parseJson(const std::string& text) {
    JsonParser p{text};
    auto v = p.parseValue();
    if (!p.ok) return std::nullopt;
    p.ws();
    if (p.at != text.size()) return std::nullopt;
    return v;
}

inline void dumpJsonString(std::string& out, const std::string& s) {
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

inline void dumpJson(std::string& out, const Json& j, bool pretty, int depth = 0);
inline void dumpIndent(std::string& out, int depth) {
    out.append((size_t)depth * 2, ' ');
}
inline void dumpJson(std::string& out, const Json& j, bool pretty, int depth) {
    switch (j.kind) {
    case Json::Kind::Null: out += "null"; break;
    case Json::Kind::Bool: out += j.boolean ? "true" : "false"; break;
    case Json::Kind::Number:
        if (j.isInteger) out += std::to_string(j.integer);
        else {
            char buf[64];
            snprintf(buf, sizeof buf, "%.17g", j.number);
            out += buf;
        }
        break;
    case Json::Kind::String: dumpJsonString(out, j.string); break;
    case Json::Kind::Array:
        if (j.array.empty()) {
            out += "[]";
            break;
        }
        out += '[';
        for (size_t i = 0; i < j.array.size(); ++i) {
            if (i) out += ',';
            if (pretty) out += '\n', dumpIndent(out, depth + 1);
            dumpJson(out, j.array[i], pretty, depth + 1);
        }
        if (pretty) out += '\n', dumpIndent(out, depth);
        out += ']';
        break;
    case Json::Kind::Object:
        if (j.object.empty()) {
            out += "{}";
            break;
        }
        out += '{';
        bool first = true;
        for (auto& [key, value] : j.object) {
            if (!first) out += ',';
            first = false;
            if (pretty) out += '\n', dumpIndent(out, depth + 1);
            dumpJsonString(out, key);
            out += pretty ? ": " : ":";
            dumpJson(out, value, pretty, depth + 1);
        }
        if (pretty) out += '\n', dumpIndent(out, depth);
        out += '}';
        break;
    }
}

inline std::string dumpJson(const Json& j, bool pretty) {
    std::string out;
    dumpJson(out, j, pretty);
    return out;
}

// ---- Apple Archive (AA01/YAA1) and pbze container ----

struct BundleFile {
    std::string data;
    int64_t mtime = 0;
};
using Bundle = std::map<std::string, BundleFile>;

inline void putLe(std::string& out, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) out += (char)((v >> (i * 8)) & 0xFF);
}
inline void putBe32(std::string& out, uint32_t v) {
    out += (char)(v >> 24);
    out += (char)(v >> 16);
    out += (char)(v >> 8);
    out += (char)v;
}
inline void putBe64(std::string& out, uint64_t v) {
    for (int i = 7; i >= 0; --i) out += (char)((v >> (i * 8)) & 0xFF);
}
inline uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
inline uint64_t le64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}
inline uint32_t be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
inline uint32_t be32(const std::string& s, size_t at) { return be32((const uint8_t*)s.data() + at); }
inline uint64_t readBe64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
    return v;
}

inline bool safeArchivePath(const std::string& path, bool allowEmpty) {
    if (path.empty()) return allowEmpty;
    if (path[0] == '/' || path[0] == '\\') return false;
    if (path.find('\\') != std::string::npos || path.find('\0') != std::string::npos) return false;
    size_t start = 0;
    while (start <= path.size()) {
        size_t end = path.find('/', start);
        if (end == std::string::npos) end = path.size();
        std::string part = path.substr(start, end - start);
        if (part.empty() && end != path.size()) return false;
        if (part == ".." || part.find(':') != std::string::npos) return false;
        if (end == path.size()) break;
        start = end + 1;
    }
    return true;
}

// ---- LZFSE / LZVN decoder ----

namespace lzfse {

constexpr uint32_t kEndOfStream = 0x24787662, kUncompressed = 0x2d787662, kV1 = 0x31787662,
                   kV2 = 0x32787662, kLzvn = 0x6e787662;
constexpr int kLStates = 64, kMStates = 64, kDStates = 256, kLiteralStates = 1024;
constexpr int kLSymbols = 20, kMSymbols = 20, kDSymbols = 64, kLiteralSymbols = 256;

inline constexpr uint8_t kLExtra[20] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 3, 5, 8};
inline constexpr int32_t kLBase[20] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 20, 28, 60};
inline constexpr uint8_t kMExtra[20] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 5, 8, 11};
inline constexpr int32_t kMBase[20] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 24, 56, 312};
inline constexpr uint8_t kDExtra[64] = {0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4,
                                       5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7, 8, 8, 8, 8, 9, 9, 9, 9,
                                       10, 10, 10, 10, 11, 11, 11, 11, 12, 12, 12, 12, 13, 13, 13, 13,
                                       14, 14, 14, 14, 15, 15, 15, 15};
inline constexpr int32_t kDBase[64] = {
    0, 1, 2, 3, 4, 6, 8, 10, 12, 16, 20, 24, 28, 36, 44, 52, 60, 76, 92, 108, 124, 156, 188, 220, 252, 316, 380, 444,
    508, 636, 764, 892, 1020, 1276, 1532, 1788, 2044, 2556, 3068, 3580, 4092, 5116, 6140, 7164, 8188, 10236, 12284,
    14332, 16380, 20476, 24572, 28668, 32764, 40956, 49148, 57340, 65532, 81916, 98300, 114684, 131068, 163836,
    196604, 229372};

inline int bitWidth(uint32_t v) { return v ? std::bit_width(v) : 0; }

struct DecEntry {
    int8_t k = 0;
    uint8_t symbol = 0;
    int16_t delta = 0;
};
struct ValEntry {
    uint8_t totalBits = 0;
    uint8_t valueBits = 0;
    int16_t delta = 0;
    int32_t vbase = 0;
};

inline bool checkFreq(const uint16_t* freq, int n, int states) {
    int sum = 0;
    for (int i = 0; i < n; ++i) sum += freq[i];
    return sum == states;
}

inline bool initDecoder(int states, int nsymbols, const uint16_t* freq, DecEntry* t) {
    if (!checkFreq(freq, nsymbols, states)) return false;
    int nclz = 32 - bitWidth((uint32_t)states);
    int off = 0;
    for (int i = 0; i < nsymbols; ++i) {
        int f = freq[i];
        if (!f) continue;
        int k = (32 - bitWidth((uint32_t)f)) - nclz;
        int j0 = ((2 * states) >> k) - f;
        for (int j = 0; j < f; ++j) {
            if (off >= states) return false;
            DecEntry e;
            e.symbol = (uint8_t)i;
            if (j < j0) {
                e.k = (int8_t)k;
                e.delta = (int16_t)(((f + j) << k) - states);
            } else {
                e.k = (int8_t)(k - 1);
                e.delta = (int16_t)((j - j0) << (k - 1));
            }
            t[off++] = e;
        }
    }
    return off == states;
}

inline bool initValueDecoder(int states, int nsymbols, const uint16_t* freq, const uint8_t* vbits,
                             const int32_t* vbase, ValEntry* t) {
    if (!checkFreq(freq, nsymbols, states)) return false;
    int nclz = 32 - bitWidth((uint32_t)states);
    int off = 0;
    for (int i = 0; i < nsymbols; ++i) {
        int f = freq[i];
        if (!f) continue;
        int k = (32 - bitWidth((uint32_t)f)) - nclz;
        int j0 = ((2 * states) >> k) - f;
        for (int j = 0; j < f; ++j) {
            if (off >= states) return false;
            ValEntry e;
            e.valueBits = vbits[i];
            e.vbase = vbase[i];
            if (j < j0) {
                e.totalBits = (uint8_t)(k + e.valueBits);
                e.delta = (int16_t)(((f + j) << k) - states);
            } else {
                e.totalBits = (uint8_t)(k - 1 + e.valueBits);
                e.delta = (int16_t)((j - j0) << (k - 1));
            }
            t[off++] = e;
        }
    }
    return off == states;
}

struct InStream {
    uint64_t accum = 0;
    int nbits = 0;
    bool ok = true;
};

inline uint64_t maskBits(int n) { return n >= 64 ? ~0ULL : ((1ULL << n) - 1); }

inline bool inInit(InStream& s, int n, const uint8_t*& buf, const uint8_t* start, const uint8_t* end) {
    if (n) {
        if (buf - start < 8) return false;
        buf -= 8;
        if (buf + 8 > end) return false;
        memcpy(&s.accum, buf, 8);
        s.nbits = n + 64;
    } else {
        if (buf - start < 7) return false;
        buf -= 7;
        if (buf + 7 > end) return false;
        memcpy(&s.accum, buf, 7);
        s.accum &= 0xffffffffffffffULL;
        s.nbits = 56;
    }
    if (s.nbits < 56 || s.nbits >= 64) return false;
    if ((s.accum >> s.nbits) != 0) return false;
    return true;
}

inline bool inFlush(InStream& s, const uint8_t*& buf, const uint8_t* start, const uint8_t* end) {
    int nbits = (63 - s.nbits) & -8;
    if (nbits <= 0) return s.ok;
    if (buf - start < (nbits >> 3)) return false;
    buf -= nbits >> 3;
    if (buf + 8 > end) return false;
    uint64_t incoming = 0;
    memcpy(&incoming, buf, 8);
    s.accum = (s.accum << nbits) | (incoming & maskBits(nbits));
    s.nbits += nbits;
    return true;
}

inline uint32_t inPull(InStream& s, int n) {
    if (n < 0 || n > s.nbits) {
        s.ok = false;
        return 0;
    }
    s.nbits -= n;
    uint64_t r = s.accum >> s.nbits;
    s.accum &= maskBits(s.nbits);
    return (uint32_t)r;
}

inline uint8_t fseDecode(uint16_t& state, const DecEntry* table, InStream& in) {
    const DecEntry& e = table[state];
    state = (uint16_t)((int)e.delta + (int)inPull(in, e.k));
    return e.symbol;
}

inline int32_t valueDecode(uint16_t& state, const ValEntry* table, InStream& in) {
    const ValEntry& e = table[state];
    uint32_t bits = inPull(in, e.totalBits);
    state = (uint16_t)(e.delta + (int)(bits >> e.valueBits));
    return (int32_t)(e.vbase + (int32_t)(bits & maskBits(e.valueBits)));
}

struct FreqHeader {
    uint32_t nRaw = 0, nLiterals = 0, nMatches = 0, nLitPayload = 0, nLmdPayload = 0;
    int litBits = 0, lmdBits = 0;
    uint16_t litState[4] = {}, lState = 0, mState = 0, dState = 0;
    uint16_t lFreq[kLSymbols] = {}, mFreq[kMSymbols] = {}, dFreq[kDSymbols] = {},
             literalFreq[kLiteralSymbols] = {};
};

inline int freqValue(uint32_t bits, int& nbits) {
    static const int8_t ntable[32] = {2, 3, 2, 5, 2, 3, 2, 8, 2, 3, 2, 5, 2, 3, 2, 14,
                                      2, 3, 2, 5, 2, 3, 2, 8, 2, 3, 2, 5, 2, 3, 2, 14};
    static const int8_t vtable[32] = {0, 2, 1, 4, 0, 3, 1, -1, 0, 2, 1, 5, 0, 3, 1, -1,
                                      0, 2, 1, 6, 0, 3, 1, -1, 0, 2, 1, 7, 0, 3, 1, -1};
    uint32_t b = bits & 31;
    int n = ntable[b];
    nbits = n;
    if (n == 8) return 8 + (int)((bits >> 4) & 0xf);
    if (n == 14) return 24 + (int)((bits >> 4) & 0x3ff);
    return vtable[b];
}

inline bool parseV2(const uint8_t* p, size_t avail, FreqHeader& h, size_t& headerSize) {
    if (avail < 32) return false;
    uint64_t v0 = le64(p + 8), v1 = le64(p + 16), v2 = le64(p + 24);
    uint32_t hsize = (uint32_t)(v2 & 0xffffffffULL);
    if (hsize < 32 || hsize > avail) return false;
    headerSize = hsize;
    h.nRaw = le32(p + 4);
    h.nLiterals = (uint32_t)(v0 & 0xFFFFFULL);
    h.nLitPayload = (uint32_t)((v0 >> 20) & 0xFFFFFULL);
    h.nMatches = (uint32_t)((v0 >> 40) & 0xFFFFFULL);
    h.litBits = (int)((v0 >> 60) & 7) - 7;
    h.litState[0] = (uint16_t)(v1 & 0x3FF);
    h.litState[1] = (uint16_t)((v1 >> 10) & 0x3FF);
    h.litState[2] = (uint16_t)((v1 >> 20) & 0x3FF);
    h.litState[3] = (uint16_t)((v1 >> 30) & 0x3FF);
    h.nLmdPayload = (uint32_t)((v1 >> 40) & 0xFFFFFULL);
    h.lmdBits = (int)((v1 >> 60) & 7) - 7;
    h.lState = (uint16_t)((v2 >> 32) & 0x3FF);
    h.mState = (uint16_t)((v2 >> 42) & 0x3FF);
    h.dState = (uint16_t)((v2 >> 52) & 0x3FF);

    uint16_t* dst = h.lFreq;
    size_t total = kLSymbols + kMSymbols + kDSymbols + kLiteralSymbols;
    uint32_t accum = 0;
    int nbits = 0;
    size_t pos = 32;
    for (size_t i = 0; i < total; ++i) {
        while (pos < hsize && nbits + 8 <= 32) {
            accum |= (uint32_t)p[pos++] << nbits;
            nbits += 8;
        }
        int used = 0;
        int val = freqValue(accum, used);
        if (used > nbits || val < 0 || val > 65535) return false;
        if (i < kLSymbols) dst[i] = (uint16_t)val;
        else if (i < kLSymbols + kMSymbols) h.mFreq[i - kLSymbols] = (uint16_t)val;
        else if (i < kLSymbols + kMSymbols + kDSymbols) h.dFreq[i - kLSymbols - kMSymbols] = (uint16_t)val;
        else h.literalFreq[i - kLSymbols - kMSymbols - kDSymbols] = (uint16_t)val;
        accum >>= used;
        nbits -= used;
    }
    if (nbits >= 8 || pos != hsize) return false;
    return true;
}

inline bool parseV1(const uint8_t* p, size_t avail, FreqHeader& h, size_t& headerSize) {
    if (avail < 770) return false;
    headerSize = 770;
    h.nRaw = le32(p + 4);
    uint32_t payload = le32(p + 8);
    h.nLiterals = le32(p + 12);
    h.nMatches = le32(p + 16);
    h.nLitPayload = le32(p + 20);
    h.nLmdPayload = le32(p + 24);
    if (payload != h.nLitPayload + h.nLmdPayload) return false;
    h.litBits = (int32_t)le32(p + 28);
    for (int i = 0; i < 4; ++i) h.litState[i] = (uint16_t)(p[32 + i * 2] | (p[33 + i * 2] << 8));
    h.lmdBits = (int32_t)le32(p + 40);
    auto u16 = [&](size_t at) { return (uint16_t)(p[at] | (p[at + 1] << 8)); };
    h.lState = u16(44);
    h.mState = u16(46);
    h.dState = u16(48);
    for (int i = 0; i < kLSymbols; ++i) h.lFreq[i] = u16(50 + i * 2);
    for (int i = 0; i < kMSymbols; ++i) h.mFreq[i] = u16(90 + i * 2);
    for (int i = 0; i < kDSymbols; ++i) h.dFreq[i] = u16(130 + i * 2);
    for (int i = 0; i < kLiteralSymbols; ++i) h.literalFreq[i] = u16(258 + i * 2);
    return true;
}

inline bool validHeader(const FreqHeader& h) {
    if (h.nLiterals > 40000 || h.nMatches > 10000) return false;
    for (int i = 0; i < 4; ++i)
        if (h.litState[i] >= kLiteralStates) return false;
    if (h.lState >= kLStates || h.mState >= kMStates || h.dState >= kDStates) return false;
    return checkFreq(h.lFreq, kLSymbols, kLStates) && checkFreq(h.mFreq, kMSymbols, kMStates) &&
           checkFreq(h.dFreq, kDSymbols, kDStates) && checkFreq(h.literalFreq, kLiteralSymbols, kLiteralStates);
}

inline bool decodeCompressed(const uint8_t* blockStart, const uint8_t* blockEnd, size_t payloadOffset,
                             const FreqHeader& h, std::vector<uint8_t>& out, size_t limit) {
    if (!validHeader(h)) return false;
    if (payloadOffset + (size_t)h.nLitPayload + h.nLmdPayload > (size_t)(blockEnd - blockStart)) return false;
    const uint8_t* litStart = blockStart + payloadOffset;
    const uint8_t* litEnd = litStart + h.nLitPayload;
    const uint8_t* lmdStart = litEnd;
    const uint8_t* payloadEnd = lmdStart + h.nLmdPayload;

    std::vector<DecEntry> litTable(kLiteralStates);
    std::vector<ValEntry> lTable(kLStates), mTable(kMStates), dTable(kDStates);
    if (!initDecoder(kLiteralStates, kLiteralSymbols, h.literalFreq, litTable.data())) return false;
    if (!initValueDecoder(kLStates, kLSymbols, h.lFreq, kLExtra, kLBase, lTable.data())) return false;
    if (!initValueDecoder(kMStates, kMSymbols, h.mFreq, kMExtra, kMBase, mTable.data())) return false;
    if (!initValueDecoder(kDStates, kDSymbols, h.dFreq, kDExtra, kDBase, dTable.data())) return false;

    if (h.nLiterals % 4 != 0) return false;
    std::vector<uint8_t> literals(h.nLiterals);
    {
        InStream in;
        const uint8_t* buf = litEnd;
        // The reference reader's literal stream bounds are the start of the LZFSE stream.
        if (!inInit(in, h.litBits, buf, blockStart, payloadEnd)) return false;
        uint16_t s0 = h.litState[0], s1 = h.litState[1], s2 = h.litState[2], s3 = h.litState[3];
        for (uint32_t i = 0; i < h.nLiterals; i += 4) {
            if (!inFlush(in, buf, blockStart, payloadEnd)) return false;
            literals[i + 0] = fseDecode(s0, litTable.data(), in);
            literals[i + 1] = fseDecode(s1, litTable.data(), in);
            literals[i + 2] = fseDecode(s2, litTable.data(), in);
            literals[i + 3] = fseDecode(s3, litTable.data(), in);
            if (!in.ok) return false;
        }
    }

    InStream lmd;
    const uint8_t* lmdBuf = lmdStart + h.nLmdPayload;
    if (!inInit(lmd, h.lmdBits, lmdBuf, lmdStart, payloadEnd)) return false;
    uint16_t lState = h.lState, mState = h.mState, dState = h.dState;
    int32_t D = -1;
    size_t litPos = 0;
    for (uint32_t sym = 0; sym < h.nMatches; ++sym) {
        if (!inFlush(lmd, lmdBuf, lmdStart, payloadEnd)) return false;
        int32_t L = valueDecode(lState, lTable.data(), lmd);
        int32_t M = valueDecode(mState, mTable.data(), lmd);
        int32_t newD = valueDecode(dState, dTable.data(), lmd);
        if (!lmd.ok) return false;
        if (newD) D = newD;
        if (L < 0 || M < 0 || litPos + (size_t)L > h.nLiterals) return false;
        if (out.size() + (size_t)L + (size_t)M > limit) return false;
        out.insert(out.end(), literals.begin() + (ptrdiff_t)litPos, literals.begin() + (ptrdiff_t)(litPos + L));
        litPos += (size_t)L;
        if (D <= 0 || (size_t)D > out.size()) return false;
        for (int32_t i = 0; i < M; ++i) out.push_back(out[out.size() - (size_t)D]);
    }
    if (!lmd.ok) return false;
    return true;
}

enum LzvnOp {
    SmlD, MedD, LrgD, PreD, SmlM, LrgM, SmlL, LrgL, Nop, Eos, Undef
};

inline LzvnOp lzvnOp(uint8_t opc) {
    if (opc >= 0xA0 && opc <= 0xBF) return MedD;
    if (opc == 0xF0) return LrgM;
    if (opc >= 0xF1) return SmlM;
    if (opc == 0xE0) return LrgL;
    if (opc >= 0xE1 && opc <= 0xEF) return SmlL;
    if ((opc >= 0x70 && opc <= 0x7F) || (opc >= 0xD0 && opc <= 0xDF)) return Undef;
    int low = opc & 7;
    if (low <= 5) return SmlD;
    if (low == 7) return LrgD;
    if (opc == 0x06) return Eos;
    if (opc == 0x0E || opc == 0x16) return Nop;
    if (opc >= 0x40) return PreD;
    return Undef;
}

inline bool lzvnBlock(const uint8_t* src, size_t srcLen, size_t nRaw, std::vector<uint8_t>& out, size_t limit) {
    const size_t startSize = out.size();
    size_t sp = 0, produced = 0;
    size_t D = 0;
    bool eos = false;
    auto needOut = [&](size_t n) {
        return n <= nRaw - produced && startSize + produced + n <= limit;
    };
    while (!eos) {
        if (sp >= srcLen) return false;
        uint8_t opc = src[sp];
        LzvnOp op = lzvnOp(opc);
        size_t opcLen = 0, L = 0, M = 0;
        bool hasLiteral = false, hasMatch = false;
        switch (op) {
        case SmlD:
            opcLen = 2;
            L = (opc >> 6) & 3;
            M = ((opc >> 3) & 7) + 3;
            if (srcLen - sp <= opcLen + L) return false;
            D = (size_t)(opc & 7) << 8 | src[sp + 1];
            hasLiteral = hasMatch = true;
            break;
        case MedD: {
            opcLen = 3;
            L = (opc >> 3) & 3;
            if (srcLen - sp <= opcLen + L) return false;
            size_t o23 = (size_t)src[sp + 1] | ((size_t)src[sp + 2] << 8);
            M = (((size_t)opc & 7) << 2 | (o23 & 3)) + 3;
            D = (o23 >> 2) & 0x3FFF;
            hasLiteral = hasMatch = true;
            break;
        }
        case LrgD:
            opcLen = 3;
            L = (opc >> 6) & 3;
            M = ((opc >> 3) & 7) + 3;
            if (srcLen - sp <= opcLen + L) return false;
            D = (size_t)src[sp + 1] | ((size_t)src[sp + 2] << 8);
            hasLiteral = hasMatch = true;
            break;
        case PreD:
            opcLen = 1;
            L = (opc >> 6) & 3;
            M = ((opc >> 3) & 7) + 3;
            if (srcLen - sp <= opcLen + L) return false;
            hasLiteral = hasMatch = true;
            break;
        case SmlM:
            opcLen = 1;
            if (srcLen - sp <= opcLen) return false;
            M = opc & 0xF;
            hasMatch = true;
            break;
        case LrgM:
            opcLen = 2;
            if (srcLen - sp <= opcLen) return false;
            M = (size_t)src[sp + 1] + 16;
            hasMatch = true;
            break;
        case SmlL:
            opcLen = 1;
            L = opc & 0xF;
            if (srcLen - sp <= opcLen + L) return false;
            hasLiteral = true;
            break;
        case LrgL:
            opcLen = 2;
            if (srcLen - sp <= opcLen) return false;
            L = (size_t)src[sp + 1] + 16;
            if (srcLen - sp <= opcLen + L) return false;
            hasLiteral = true;
            break;
        case Nop:
            opcLen = 1;
            if (srcLen - sp <= 1) return false;
            sp += 1;
            continue;
        case Eos:
            opcLen = 8;
            if (srcLen - sp < 8) return false;
            sp += 8;
            eos = true;
            continue;
        case Undef:
            return false;
        }
        if (hasLiteral) {
            if (!needOut(L)) return false;
            if (srcLen - sp < opcLen + L) return false;
            out.insert(out.end(), src + sp + opcLen, src + sp + opcLen + L);
            produced += L;
        }
        sp += opcLen + (hasLiteral ? L : 0);
        if (hasMatch) {
            if (D == 0 || D > out.size()) return false;
            for (size_t i = 0; i < M; ++i) {
                if (!needOut(1)) return false;
                out.push_back(out[out.size() - D]);
                ++produced;
            }
        }
    }
    return produced == nRaw && sp == srcLen;
}

// Decodes one complete LZFSE stream (the payload of a pbze chunk).
inline bool decompress(const uint8_t* data, size_t size, std::vector<uint8_t>& out, size_t expected) {
    size_t pos = 0;
    out.clear();
    if (expected) out.reserve(expected);
    while (pos < size) {
        if (size - pos < 4) return false;
        uint32_t magic = le32(data + pos);
        if (magic == kEndOfStream) {
            pos += 4;
            return expected == 0 || out.size() == expected;
        }
        if (magic == kUncompressed) {
            if (size - pos < 8) return false;
            uint32_t nraw = le32(data + pos + 4);
            pos += 8;
            if (size - pos < nraw) return false;
            if (out.size() + nraw > expected && expected) return false;
            out.insert(out.end(), data + pos, data + pos + nraw);
            pos += nraw;
            continue;
        }
        if (magic == kLzvn) {
            if (size - pos < 12) return false;
            uint32_t nraw = le32(data + pos + 4);
            uint32_t payload = le32(data + pos + 8);
            pos += 12;
            if (size - pos < payload) return false;
            if (expected && out.size() + nraw > expected) return false;
            if (!lzvnBlock(data + pos, payload, nraw, out, expected ? expected : SIZE_MAX)) return false;
            pos += payload;
            continue;
        }
        if (magic == kV1 || magic == kV2) {
            FreqHeader h;
            size_t hsize = 0;
            const uint8_t* p = data + pos;
            size_t avail = size - pos;
            if (magic == kV2) {
                if (!parseV2(p, avail, h, hsize)) return false;
            } else {
                if (!parseV1(p, avail, h, hsize)) return false;
            }
            if (hsize + (size_t)h.nLitPayload + h.nLmdPayload > avail) return false;
            if (expected && out.size() + h.nRaw > expected) return false;
            size_t before = out.size();
            if (!decodeCompressed(p, data + size, hsize, h, out, expected ? expected : SIZE_MAX)) return false;
            if (out.size() - before != h.nRaw) return false;
            pos += hsize + h.nLitPayload + h.nLmdPayload;
            continue;
        }
        return false;
    }
    return false;  // a complete LZFSE stream ends with bvx$
}

}  // namespace lzfse

inline bool encodeArchive(const Bundle& bundle, std::string& out) {
    struct Item {
        char type;
        std::string path;
        const std::string* data = nullptr;
        int64_t mtime = 0;
    };
    std::set<std::string> dirs;
    dirs.insert("");
    for (auto& [path, file] : bundle) {
        size_t slash = path.rfind('/');
        while (slash != std::string::npos) {
            dirs.insert(path.substr(0, slash));
            if (slash == 0) break;
            slash = path.rfind('/', slash - 1);
        }
    }
    std::vector<Item> items;
    for (auto& d : dirs)
        if (!safeArchivePath(d, true)) return false;
    items.push_back({'D', "", nullptr, 0});
    for (auto& d : dirs)
        if (!d.empty()) items.push_back({'D', d, nullptr, 0});
    for (auto& [path, file] : bundle) {
        if (!safeArchivePath(path, false)) return false;
        items.push_back({'F', path, &file.data, file.mtime});
    }

    out.clear();
    const char magic[4] = {'A', 'A', '0', '1'};
    for (auto& item : items) {
        std::string header;
        header.append(magic, 4);
        putLe(header, 0, 2);  // header size patched below
        auto field = [&](const char* key) { header.append(key, 3); };
        field("TYP");
        header += '1';
        header += item.type;
        field("PAT");
        header += 'P';
        putLe(header, item.path.size(), 2);
        header += item.path;
        if (item.type == 'F' && item.data) {
            field("DAT");
            size_t n = item.data->size();
            if (n <= 0xFFFF) {
                header += 'A';
                putLe(header, n, 2);
            } else if (n <= 0xFFFFFFFFULL) {
                header += 'B';
                putLe(header, n, 4);
            } else {
                header += 'C';
                putLe(header, n, 8);
            }
        }
        field("MOD");
        header += '2';
        putLe(header, item.type == 'D' ? 0755 : 0644, 2);
        field("MTM");
        header += 'T';
        putLe(header, (uint64_t)(item.mtime >= 0 ? item.mtime : 0), 8);
        putLe(header, 0, 4);
        if (header.size() > 0xFFFF) return false;
        uint16_t hsize = (uint16_t)header.size();
        header[4] = (char)(hsize & 0xFF);
        header[5] = (char)(hsize >> 8);
        out += header;
        if (item.type == 'F' && item.data) out += *item.data;
    }
    return true;
}

enum class ArchiveResult { Ok, NotArchive, Damaged, Symlink };

inline ArchiveResult decodeArchive(const uint8_t* data, size_t size, Bundle& out, std::string& error) {
    size_t pos = 0;
    while (pos < size) {
        if (size - pos < 6) {
            error = "truncated archive header";
            return ArchiveResult::Damaged;
        }
        if (memcmp(data + pos, "AA01", 4) != 0 && memcmp(data + pos, "YAA1", 4) != 0) {
            error = "not an Apple Archive";
            return ArchiveResult::NotArchive;
        }
        uint16_t hsize = (uint16_t)(data[pos + 4] | (data[pos + 5] << 8));
        if (hsize < 6 || pos + hsize > size) {
            error = "bad archive header size";
            return ArchiveResult::Damaged;
        }
        size_t p = pos + 6, hend = pos + hsize;
        uint8_t typ = 0;
        bool hasTyp = false;
        int64_t mtime = 0;
        std::string path;
        std::vector<std::pair<std::string, uint64_t>> blobs;
        auto need = [&](size_t n) { return p + n <= hend; };
        while (p < hend) {
            if (hend - p < 4) {
                error = "truncated archive field";
                return ArchiveResult::Damaged;
            }
            std::string key((const char*)data + p, 3);
            uint8_t subtype = data[p + 3];
            p += 4;
            auto readUint = [&](int bytes, uint64_t& v) {
                if (!need((size_t)bytes)) return false;
                v = 0;
                for (int i = 0; i < bytes; ++i) v |= (uint64_t)data[p + i] << (i * 8);
                p += bytes;
                return true;
            };
            uint64_t u = 0;
            switch (subtype) {
            case '*': break;
            case '1':
                if (!readUint(1, u)) return error = "truncated field", ArchiveResult::Damaged;
                if (key == "TYP") typ = (uint8_t)u, hasTyp = true;
                break;
            case '2':
                if (!readUint(2, u)) return error = "truncated field", ArchiveResult::Damaged;
                break;
            case '4':
                if (!readUint(4, u)) return error = "truncated field", ArchiveResult::Damaged;
                break;
            case '8':
                if (!readUint(8, u)) return error = "truncated field", ArchiveResult::Damaged;
                break;
            case 'A':
                if (!readUint(2, u)) return error = "truncated field", ArchiveResult::Damaged;
                blobs.push_back({key, u});
                break;
            case 'B':
                if (!readUint(4, u)) return error = "truncated field", ArchiveResult::Damaged;
                blobs.push_back({key, u});
                break;
            case 'C':
                if (!readUint(8, u)) return error = "truncated field", ArchiveResult::Damaged;
                blobs.push_back({key, u});
                break;
            case 'F':
                if (!need(4)) return error = "truncated field", ArchiveResult::Damaged;
                p += 4;
                break;
            case 'G':
                if (!need(20)) return error = "truncated field", ArchiveResult::Damaged;
                p += 20;
                break;
            case 'H':
                if (!need(32)) return error = "truncated field", ArchiveResult::Damaged;
                p += 32;
                break;
            case 'I':
                if (!need(48)) return error = "truncated field", ArchiveResult::Damaged;
                p += 48;
                break;
            case 'J':
                if (!need(64)) return error = "truncated field", ArchiveResult::Damaged;
                p += 64;
                break;
            case 'S':
                if (!need(8)) return error = "truncated field", ArchiveResult::Damaged;
                p += 8;
                break;
            case 'T':
                if (!need(12)) return error = "truncated field", ArchiveResult::Damaged;
                if (key == "MTM") mtime = (int64_t)le64(data + p);
                p += 12;
                break;
            case 'P': {
                if (!need(2)) return error = "truncated field", ArchiveResult::Damaged;
                uint16_t n = (uint16_t)(data[p] | (data[p + 1] << 8));
                p += 2;
                if (!need(n)) return error = "truncated field", ArchiveResult::Damaged;
                std::string val((const char*)data + p, n);
                p += n;
                if (key == "PAT") path = val;
                break;
            }
            default:
                error = "unknown archive field type";
                return ArchiveResult::Damaged;
            }
        }
        p = hend;
        uint64_t totalBlob = 0;
        for (auto& b : blobs) totalBlob += b.second;
        if (totalBlob > size - p) {
            error = "truncated archive data";
            return ArchiveResult::Damaged;
        }
        std::string dat;
        uint64_t off = 0;
        for (auto& b : blobs) {
            if (b.first == "DAT") dat.assign((const char*)data + p + off, (size_t)b.second);
            off += b.second;
        }
        p += (size_t)totalBlob;
        pos = p;
        if (!hasTyp) continue;
        if (!safeArchivePath(path, true)) continue;  // hostile paths are skipped, as upstream's filter does
        if (typ == 'L') {
            error = "backup contains a symbolic link";
            return ArchiveResult::Symlink;
        }
        if (typ == 'F' && !path.empty()) {
            out[path] = BundleFile{std::move(dat), mtime};
        }
    }
    return ArchiveResult::Ok;
}

// Wrap a plain archive in the pbze (LZFSE) container. Stored chunks have deflated == inflated, which
// Apple's decompressor accepts, so writing needs no compressor.
inline bool packArchive(const Bundle& bundle, std::vector<uint8_t>& out, std::string& error) {
    std::string plain;
    if (!encodeArchive(bundle, plain)) {
        error = "couldn't encode archive";
        return false;
    }
    constexpr size_t kChunk = 1u << 20;
    std::string file;
    file.append("pbze", 4);
    putBe64(file, kChunk);
    for (size_t at = 0; at < plain.size(); at += kChunk) {
        size_t n = (std::min)(kChunk, plain.size() - at);
        putBe64(file, n);
        putBe64(file, n);
        file.append(plain, at, n);
    }
    out.assign(file.begin(), file.end());
    return true;
}

inline bool unpackArchive(const std::vector<uint8_t>& in, Bundle& out, std::string& error) {
    if (in.size() < 12 || memcmp(in.data(), "pbze", 4) != 0) {
        error = "This file isn't a Tinycast backup, or it's damaged.";
        return false;
    }
    std::string plain;
    size_t pos = 12;
    while (pos < in.size()) {
        if (in.size() - pos < 16) {
            error = "This backup is truncated.";
            return false;
        }
        uint64_t inflated = readBe64(in.data() + pos);
        uint64_t deflated = readBe64(in.data() + pos + 8);
        pos += 16;
        if (deflated > in.size() - pos || inflated > 256u << 20) {
            error = "This backup is damaged.";
            return false;
        }
        if (deflated == inflated) {
            plain.append((const char*)in.data() + pos, (size_t)deflated);
        } else {
            std::vector<uint8_t> chunk;
            if (inflated > SIZE_MAX || !lzfse::decompress(in.data() + pos, (size_t)deflated, chunk, (size_t)inflated) ||
                chunk.size() != inflated) {
                error = "This backup uses a corrupt LZFSE stream.";
                return false;
            }
            plain.append((const char*)chunk.data(), chunk.size());
        }
        pos += (size_t)deflated;
    }
    out.clear();
    ArchiveResult r = decodeArchive((const uint8_t*)plain.data(), plain.size(), out, error);
    if (r != ArchiveResult::Ok) {
        if (error.empty()) error = "This file isn't a Tinycast backup, or it's damaged.";
        return false;
    }
    return true;
}

}  // namespace backup
