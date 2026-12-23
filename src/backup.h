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
#include <functional>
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
#include "../res/version.h"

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

// SettingsBackup slices (settings, quicklinks, custom commands, window management) use a plain
// JSONEncoder/JSONDecoder upstream, so their Dates are seconds since 2001-01-01T00:00:00Z.
// Manifest, clipboard items and learning use BackupBundle's ISO-8601 coder instead.
constexpr double kAppleReferenceEpoch = 978307200.0;
inline double appleReferenceTime(double epoch) { return epoch - kAppleReferenceEpoch; }

// Upstream's BackupBundle JSONEncoder uses ISO-8601 without fractional seconds.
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
    static Json numberValue(double n) {
        Json j;
        j.kind = Kind::Number;
        j.number = n;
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
                if (key == "MTM") mtime = (int64_t)le64(data + p);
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
        error = "This file isn't a NanoCast backup, or it's damaged.";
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
        if (error.empty()) error = "This file isn't a NanoCast backup, or it's damaged.";
        return false;
    }
    return true;
}

// ---- Windows data model and upstream bundle mapping ----

struct NoteFile {
    std::wstring name;  // filename including .md
    std::string data;
    int64_t mtime = 0;
};

struct Model {
    std::wstring hotkey, clipboardHotkey;  // [General]
    bool clipboardHistory = true;
    std::vector<userlists::Alias> aliases;
    std::vector<std::wstring> favorites;
    std::vector<std::pair<std::wstring, std::wstring>> quicklinks;
    std::vector<customcommands::Entry> commands;
    std::vector<std::pair<std::wstring, std::wstring>> hotkeys;  // [Hotkeys] raw key=value lines
    std::vector<snippets::Snippet> snippets;
    ranking::Table ranking;
    clip::History clips;
    std::map<std::wstring, std::vector<BYTE>> images;  // image hash -> PNG bytes
    std::vector<NoteFile> notes;
};

struct Manifest {
    int format = 0;
    std::string appVersion;
    double createdAt = 0;
    std::map<std::string, long long> counts;
    bool has(const char* category) const { return counts.find(category) != counts.end(); }
    long long count(const char* category) const {
        auto it = counts.find(category);
        return it == counts.end() ? 0 : it->second;
    }
};

inline bool readManifest(const Bundle& bundle, Manifest& manifest, std::string& error) {
    manifest = Manifest{};
    auto it = bundle.find("manifest.json");
    if (it == bundle.end()) {
        error = "This file isn't a NanoCast backup, or it's damaged.";
        return false;
    }
    auto json = parseJson(it->second.data);
    if (!json || json->kind != Json::Kind::Object) {
        error = "This file isn't a NanoCast backup, or it's damaged.";
        return false;
    }
    const Json* fmt = json->get("format");
    if (!fmt || fmt->kind != Json::Kind::Number) {
        error = "This file isn't a NanoCast backup, or it's damaged.";
        return false;
    }
    manifest.format = (int)fmt->i();
    if (manifest.format != kFormat) {
        error = "This backup was made by a different version of NanoCast (format " +
                std::to_string(manifest.format) + ", expected " + std::to_string(kFormat) +
                "). Export again from the Mac that has your setup.";
        return false;
    }
    if (const Json* v = json->get("appVersion"); v && v->kind == Json::Kind::String) manifest.appVersion = v->string;
    if (const Json* d = json->get("createdAt"); d && d->kind == Json::Kind::String)
        manifest.createdAt = parseIsoTime(d->string).value_or(0);
    if (const Json* counts = json->get("counts"); counts && counts->kind == Json::Kind::Object)
        for (auto& [key, value] : counts->object)
            if (value.kind == Json::Kind::Number) manifest.counts[key] = value.i();
    return true;
}

inline std::optional<std::wstring> jsonWide(const Json* obj, const char* key) {
    if (!obj || obj->kind != Json::Kind::Object) return std::nullopt;
    const Json* v = obj->get(key);
    if (!v || v->kind != Json::Kind::String) return std::nullopt;
    return wide(v->string);
}

inline std::optional<bool> jsonBool(const Json* obj, const char* key) {
    if (!obj || obj->kind != Json::Kind::Object) return std::nullopt;
    const Json* v = obj->get(key);
    if (!v || v->kind != Json::Kind::Bool) return std::nullopt;
    return v->boolean;
}

inline std::string uuidFor(const char* prefix, const std::wstring& name) {
    std::string material = prefix + utf8(name);
    std::wstring hex = clip::hashBytes(material.data(), material.size());
    std::string h = utf8(hex);
    if (h.size() < 32) return "";
    std::string out = h.substr(0, 8) + "-" + h.substr(8, 4) + "-4" + h.substr(13, 3) + "-a" + h.substr(17, 3) +
                      "-" + h.substr(20, 12);
    return out;
}

// Carbon key codes used by upstream's on-disk HotKeyBinding: a small, fixed ANSI layout table.
struct CarbonKey {
    int carbon;
    UINT vk;
    const wchar_t* name;  // nullptr for a character key
};
inline const CarbonKey* carbonTable(size_t& count) {
    static const CarbonKey table[] = {
        {0x00, 'A', nullptr}, {0x01, 'S', nullptr}, {0x02, 'D', nullptr}, {0x03, 'F', nullptr},
        {0x04, 'H', nullptr}, {0x05, 'G', nullptr}, {0x06, 'Z', nullptr}, {0x07, 'X', nullptr},
        {0x08, 'C', nullptr}, {0x09, 'V', nullptr}, {0x0B, 'B', nullptr}, {0x0C, 'Q', nullptr},
        {0x0D, 'W', nullptr}, {0x0E, 'E', nullptr}, {0x0F, 'R', nullptr}, {0x10, 'Y', nullptr},
        {0x11, 'T', nullptr}, {0x12, '1', nullptr}, {0x13, '2', nullptr}, {0x14, '3', nullptr},
        {0x15, '4', nullptr}, {0x16, '6', nullptr}, {0x17, '5', nullptr}, {0x19, '9', nullptr},
        {0x1A, '7', nullptr}, {0x1C, '8', nullptr}, {0x1D, '0', nullptr}, {0x1F, 'O', nullptr},
        {0x20, 'U', nullptr}, {0x22, 'I', nullptr}, {0x23, 'P', nullptr}, {0x25, 'L', nullptr},
        {0x26, 'J', nullptr}, {0x28, 'K', nullptr}, {0x2D, 'N', nullptr}, {0x2E, 'M', nullptr},
        {0x24, VK_RETURN, L"Enter"}, {0x30, VK_TAB, L"Tab"}, {0x31, VK_SPACE, L"Space"},
        {0x33, VK_BACK, L"Backspace"}, {0x35, VK_ESCAPE, L"Esc"}, {0x72, VK_INSERT, L"Insert"},
        {0x73, VK_HOME, L"Home"}, {0x74, VK_PRIOR, L"PageUp"}, {0x75, VK_DELETE, L"Delete"},
        {0x77, VK_END, L"End"}, {0x79, VK_NEXT, L"PageDown"}, {0x7B, VK_LEFT, L"Left"},
        {0x7C, VK_RIGHT, L"Right"}, {0x7D, VK_DOWN, L"Down"}, {0x7E, VK_UP, L"Up"},
        {0x18, VK_OEM_PLUS, L"="}, {0x1B, VK_OEM_MINUS, L"-"}, {0x1E, VK_OEM_6, L"]"},
        {0x21, VK_OEM_4, L"["}, {0x27, VK_OEM_7, L"'"}, {0x29, VK_OEM_1, L";"},
        {0x2A, VK_OEM_5, L"\\"}, {0x2B, VK_OEM_COMMA, L","}, {0x2C, VK_OEM_2, L"/"},
        {0x2F, VK_OEM_PERIOD, L"."}, {0x32, VK_OEM_3, L"`"},
        {0x7A, VK_F1, L"F1"}, {0x78, VK_F2, L"F2"}, {0x63, VK_F3, L"F3"}, {0x76, VK_F4, L"F4"},
        {0x60, VK_F5, L"F5"}, {0x61, VK_F6, L"F6"}, {0x62, VK_F7, L"F7"}, {0x64, VK_F8, L"F8"},
        {0x65, VK_F9, L"F9"}, {0x6D, VK_F10, L"F10"}, {0x67, VK_F11, L"F11"}, {0x6F, VK_F12, L"F12"},
        {0x69, VK_F13, L"F13"}, {0x6B, VK_F14, L"F14"}, {0x71, VK_F15, L"F15"}, {0x6A, VK_F16, L"F16"},
        {0x40, VK_F17, L"F17"}, {0x4F, VK_F18, L"F18"}, {0x50, VK_F19, L"F19"}, {0x5A, VK_F20, L"F20"},
    };
    count = std::size(table);
    return table;
}

inline bool carbonFromWindowsKey(UINT vk, int& carbon) {
    size_t n = 0;
    const CarbonKey* table = carbonTable(n);
    for (size_t i = 0; i < n; ++i)
        if (table[i].vk == vk) {
            carbon = table[i].carbon;
            return true;
        }
    return false;
}

inline bool windowsKeyFromCarbon(int carbon, UINT& vk, std::wstring& keyText) {
    size_t n = 0;
    const CarbonKey* table = carbonTable(n);
    for (size_t i = 0; i < n; ++i)
        if (table[i].carbon == carbon) {
            vk = table[i].vk;
            keyText = table[i].name ? table[i].name : std::wstring(1, (wchar_t)table[i].vk);
            return true;
        }
    return false;
}

constexpr int kCarbonShift = 0x0200, kCarbonOption = 0x0800, kCarbonControl = 0x1000, kCarbonCommand = 0x0100;

inline bool bindingFromWindowsText(const std::wstring& text, int& carbonKey, int& carbonMods) {
    auto key = hotkey::parse(text);
    if (!key) return false;
    if (!carbonFromWindowsKey(key->vk, carbonKey)) return false;
    carbonMods = 0;
    if (key->mods & MOD_CONTROL) carbonMods |= kCarbonControl;
    if (key->mods & MOD_ALT) carbonMods |= kCarbonOption;
    if (key->mods & MOD_SHIFT) carbonMods |= kCarbonShift;
    if (key->mods & MOD_WIN) carbonMods |= kCarbonCommand;
    return true;
}

inline std::wstring windowsTextFromBinding(int carbonKey, int carbonMods) {
    if (carbonMods & ~(kCarbonShift | kCarbonOption | kCarbonControl | kCarbonCommand)) return L"";
    if (carbonMods & kCarbonCommand) {
        // Windows has no Command key; only accept upstream cmd shortcuts when there is no Ctrl/Alt
        // conflict. They still round-trip as Win+ key on Windows.
    }
    UINT vk = 0;
    std::wstring keyText;
    if (!windowsKeyFromCarbon(carbonKey, vk, keyText)) return L"";
    std::wstring out;
    auto add = [&](bool on, const wchar_t* name) {
        if (!on) return;
        if (!out.empty()) out += L'+';
        out += name;
    };
    add((carbonMods & kCarbonControl) != 0, L"Ctrl");
    add((carbonMods & kCarbonOption) != 0, L"Alt");
    add((carbonMods & kCarbonShift) != 0, L"Shift");
    add((carbonMods & kCarbonCommand) != 0, L"Win");
    if (!out.empty()) out += L'+';
    out += keyText;
    if (!hotkey::parse(out)) return L"";
    return out;
}

inline Json composerHotkeyJson(int carbonKey, int carbonMods) {
    Json inner = Json::objectValue();
    inner.object["carbonKeyCode"] = Json::intValue(carbonKey);
    inner.object["carbonModifiers"] = Json::intValue(carbonMods);
    Json one = Json::objectValue();
    one.object["_0"] = std::move(inner);
    Json combo = Json::objectValue();
    combo.object["combo"] = std::move(one);
    return combo;
}

// Only .combo bindings can be represented as Windows RegisterHotKey chords; other upstream bindings
// (double-tap, lone modifier, Globe) are reported and skipped.
inline bool bindingFromJson(const Json* binding, int& carbonKey, int& carbonMods) {
    if (!binding || binding->kind != Json::Kind::Object) return false;
    const Json* combo = binding->get("combo");
    if (!combo || combo->kind != Json::Kind::Object) return false;
    const Json* zero = combo->get("_0");
    if (!zero || zero->kind != Json::Kind::Object) return false;
    const Json* k = zero->get("carbonKeyCode");
    const Json* m = zero->get("carbonModifiers");
    if (!k || !m || k->kind != Json::Kind::Number || m->kind != Json::Kind::Number) return false;
    carbonKey = (int)k->i();
    carbonMods = (int)m->i();
    return true;
}

inline Json wideJson(const std::wstring& s) { return Json::stringValue(utf8(s)); }

// Upstream command ids for the commands Windows shares, and the reverse Windows targets.
inline std::optional<std::wstring> upstreamCommandForWindows(const std::wstring& id) {
    static const std::pair<const wchar_t*, const wchar_t*> map[] = {
        {L"nanocast:clipboard", L"command:clipboard-history"},
        {L"nanocast:snippets", L"command:search-snippets"},
        {L"nanocast:emoji", L"command:search-emoji"},
        {L"nanocast:files", L"command:search-files"},
        {L"nanocast:window", L"command:switch-windows"},
    };
    for (auto& [win, up] : map)
        if (id == win) return up;
    return std::nullopt;
}

inline std::optional<std::wstring> windowsTargetForUpstreamCommand(const std::wstring& id) {
    if (id.starts_with(L"nanocast:")) return id;
    static const std::pair<const wchar_t*, const wchar_t*> map[] = {
        {L"command:clipboard-history", L"nanocast:clipboard"},
        {L"command:search-snippets", L"nanocast:snippets"},
        {L"command:search-emoji", L"nanocast:emoji"},
        {L"command:search-files", L"nanocast:files"},
        {L"command:switch-windows", L"nanocast:window"},
    };
    for (auto& [up, win] : map)
        if (id == up) return win;
    return std::nullopt;
}

inline std::optional<std::wstring> upstreamSystemForWindows(const std::wstring& id) {
    static const std::pair<const wchar_t*, const wchar_t*> map[] = {
        {L"nanocast:lock-screen", L"lock-screen"},
        {L"nanocast:sleep", L"sleep"},
        {L"nanocast:shut-down", L"shut-down"},
        {L"nanocast:restart", L"restart"},
        {L"nanocast:sign-out", L"log-out"},
        {L"nanocast:empty-recycle-bin", L"empty-trash"},
        {L"nanocast:show-desktop", L"show-desktop"},
        {L"nanocast:toggle-mute", L"toggle-mute"},
        {L"nanocast:volume-up", L"volume-up"},
        {L"nanocast:volume-down", L"volume-down"},
        {L"nanocast:toggle-dark-mode", L"toggle-system-appearance"},
        {L"nanocast:turn-off-display", L"sleep-displays"},
    };
    for (auto& [win, up] : map)
        if (id == win) return up;
    return std::nullopt;
}

inline std::optional<std::wstring> windowsSystemForUpstream(const std::wstring& id) {
    static const std::pair<const wchar_t*, const wchar_t*> map[] = {
        {L"lock-screen", L"nanocast:lock-screen"},
        {L"sleep", L"nanocast:sleep"},
        {L"shut-down", L"nanocast:shut-down"},
        {L"restart", L"nanocast:restart"},
        {L"log-out", L"nanocast:sign-out"},
        {L"empty-trash", L"nanocast:empty-recycle-bin"},
        {L"show-desktop", L"nanocast:show-desktop"},
        {L"toggle-mute", L"nanocast:toggle-mute"},
        {L"volume-up", L"nanocast:volume-up"},
        {L"volume-down", L"nanocast:volume-down"},
        {L"toggle-system-appearance", L"nanocast:toggle-dark-mode"},
        {L"sleep-displays", L"nanocast:turn-off-display"},
    };
    for (auto& [up, win] : map)
        if (id == up) return win;
    return std::nullopt;
}

inline std::optional<std::wstring> upstreamWindowForWindows(const std::wstring& id) {
    static const wchar_t* ids[] = {L"left-half", L"right-half", L"top-half", L"bottom-half", L"top-left-quarter",
                                   L"top-right-quarter", L"bottom-left-quarter", L"bottom-right-quarter",
                                   L"first-third", L"center-third", L"last-third", L"maximize", L"almost-maximize",
                                   L"center", L"reasonable-size", L"next-display", L"previous-display", L"restore"};
    for (auto* up : ids) {
        std::wstring win = std::wstring(L"nanocast:window-") + up;
        if (id == win) return std::wstring(up);
    }
    return std::nullopt;
}

inline std::optional<std::wstring> windowsWindowForUpstream(const std::wstring& id) {
    static const wchar_t* ids[] = {L"left-half", L"right-half", L"top-half", L"bottom-half", L"top-left-quarter",
                                   L"top-right-quarter", L"bottom-left-quarter", L"bottom-right-quarter",
                                   L"first-third", L"center-third", L"last-third", L"maximize", L"almost-maximize",
                                   L"center", L"reasonable-size", L"next-display", L"previous-display", L"restore"};
    for (auto* win : ids)
        if (id == win) return std::wstring(L"nanocast:window-") + win;
    return std::nullopt;
}

// ---- Snippet Markdown files (upstream snippet serializer) ----

inline std::wstring defaultSnippetName(const std::string& filename) {
    std::string stem = filename;
    size_t slash = stem.find_last_of('/');
    if (slash != std::string::npos) stem = stem.substr(slash + 1);
    if (stem.size() >= 3 && _stricmp(stem.c_str() + stem.size() - 3, ".md") == 0) stem.resize(stem.size() - 3);
    for (auto& c : stem)
        if (c == '-') c = ' ';
    std::wstring out = wide(stem);
    bool start = true;
    for (auto& c : out) {
        if (c == L' ') start = true;
        else if (start && c >= L'a' && c <= L'z') {
            c = (wchar_t)(c - 32);
            start = false;
        } else {
            start = false;
        }
    }
    return out;
}

inline bool decodeSnippetScalar(const std::string& raw, std::string& out) {
    size_t a = 0, b = raw.size();
    while (a < b && (raw[a] == ' ' || raw[a] == '\t')) ++a;
    while (b > a && (raw[b - 1] == ' ' || raw[b - 1] == '\t')) --b;
    std::string value = raw.substr(a, b - a);
    if (value.empty() || value[0] != '"') return false;
    out.clear();
    size_t i = 1;
    while (i < value.size()) {
        char c = value[i++];
        if (c == '"') {
            for (size_t k = i; k < value.size(); ++k)
                if (value[k] != ' ' && value[k] != '\t') return false;
            return true;
        }
        if (c == '\\') {
            if (i >= value.size()) return false;
            char e = value[i++];
            if (e == '\\') out += '\\';
            else if (e == '"') out += '"';
            else if (e == 'n') out += '\n';
            else if (e == 'r') out += '\r';
            else if (e == 't') out += '\t';
            else return false;
        } else {
            if (c == '\n' || c == '\r' || c == '\t') return false;
            out += c;
        }
    }
    return false;
}

inline std::string encodeSnippetScalar(const std::wstring& text) {
    std::string s = utf8(text), out = "\"";
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    out += '"';
    return out;
}

struct ParsedSnippet {
    snippets::Snippet snippet;
    bool enabled = true, showsConfirmation = false, pinned = false;
    bool hasKeyword = false;
};

inline bool parseSnippetMarkdown(const std::string& content, const std::string& filename, ParsedSnippet& out) {
    out = ParsedSnippet{};
    struct Line {
        std::string text;
        size_t end = 0;  // index after terminator
    };
    std::vector<Line> lines;
    size_t start = 0, i = 0;
    while (i < content.size()) {
        char c = content[i];
        if (c != '\n' && c != '\r') {
            ++i;
            continue;
        }
        size_t end = i + 1;
        if (c == '\r' && end < content.size() && content[end] == '\n') ++end;
        lines.push_back({content.substr(start, i - start), end});
        start = end;
        i = end;
    }
    if (start < content.size() || lines.empty()) lines.push_back({content.substr(start), content.size()});
    if (lines.empty() || lines[0].text != "---") {
        out.snippet.name = defaultSnippetName(filename);
        out.snippet.text = wide(content);
        return true;
    }
    size_t closing = (size_t)-1;
    for (size_t k = 1; k < lines.size(); ++k)
        if (lines[k].text == "---") {
            closing = k;
            break;
        }
    if (closing == (size_t)-1) return false;
    std::optional<std::wstring> name, keyword;
    bool seen[5] = {};
    for (size_t k = 1; k < closing; ++k) {
        std::string t = lines[k].text;
        size_t a = t.find_first_not_of(" \t"), b = t.find_last_not_of(" \t");
        if (a == std::string::npos) continue;
        t = t.substr(a, b - a + 1);
        size_t colon = t.find(':');
        if (colon == std::string::npos) return false;
        std::string rawKey = t.substr(0, colon), rawValue = t.substr(colon + 1);
        size_t ka = rawKey.find_first_not_of(" \t"), kb = rawKey.find_last_not_of(" \t");
        if (ka == std::string::npos) return false;
        rawKey = rawKey.substr(ka, kb - ka + 1);
        std::string key;
        for (char c : rawKey) key += (char)tolower((unsigned char)c);
        int idx = -1;
        if (key == "name") idx = 0;
        else if (key == "keyword") idx = 1;
        else if (key == "enabled") idx = 2;
        else if (key == "show_confirmation") idx = 3;
        else if (key == "pinned") idx = 4;
        if (idx < 0 || seen[idx]) return false;
        seen[idx] = true;
        size_t va = rawValue.find_first_not_of(" \t"), vb = rawValue.find_last_not_of(" \t");
        std::string value = va == std::string::npos ? "" : rawValue.substr(va, vb - va + 1);
        if (idx == 0 || idx == 1) {
            std::string decoded;
            if (!decodeSnippetScalar(value, decoded)) return false;
            if (idx == 0) {
                std::wstring w = wide(decoded);
                std::wstring trimmed = snippets::trim(w);
                if (!trimmed.empty()) name = w;
            } else {
                keyword = wide(decoded);
                out.hasKeyword = true;
            }
        } else {
            if (value != "true" && value != "false") return false;
            bool flag = value == "true";
            if (idx == 2) out.enabled = flag;
            else if (idx == 3) out.showsConfirmation = flag;
            else out.pinned = flag;
        }
    }
    out.snippet.name = name ? *name : defaultSnippetName(filename);
    out.snippet.keyword = keyword ? *keyword : L"";
    out.snippet.text = wide(content.substr(lines[closing].end));
    return true;
}

inline std::string serializeSnippetMarkdown(const snippets::Snippet& snippet) {
    std::string out = "---\nname: " + encodeSnippetScalar(snippet.name) + "\n";
    if (!snippet.keyword.empty()) out += "keyword: " + encodeSnippetScalar(snippet.keyword) + "\n";
    out += "enabled: true\nshow_confirmation: false\n---\n";
    out += utf8(snippet.text);
    return out;
}

inline std::wstring snippetSlug(const std::wstring& name) {
    std::wstring slug;
    bool sep = false;
    for (wchar_t c : name) {
        wchar_t low = c;
        CharLowerBuffW(&low, 1);
        if (IsCharAlphaNumericW(low)) {
            if (sep && !slug.empty()) slug += L'-';
            sep = false;
            slug += low;
        } else {
            sep = true;
        }
    }
    if (slug.empty()) slug = L"snippet";
    return slug;
}

// ---- Bundle composition ----

inline Json emptyObject() { return Json::objectValue(); }
inline Json emptyArray() { return Json::arrayValue(); }

inline Json settingsDataJson(const Model& model) {
    Json s = Json::objectValue();
    s.object["clipboardEnabled"] = Json::booleanValue(model.clipboardHistory);
    return s;
}

inline void putObjectField(Json& obj, const char* key, Json value) { obj.object[key] = std::move(value); }

struct ExportSummary {
    Manifest manifest;
    int missingImages = 0, missingTexts = 0;
    int skippedHotkeys = 0;
};

inline bool buildBundle(const Model& model, const std::string& appVersion, double now, Bundle& bundle,
                        ExportSummary& summary) {
    bundle.clear();
    summary = ExportSummary{};
    std::map<std::string, int> counts;

    // quicklinks + their hotkeys
    std::map<std::wstring, std::string> quicklinkIds;
    Json quicklinks = emptyArray();
    for (auto& [name, target] : model.quicklinks) {
        std::string id = uuidFor("quicklink:", name);
        quicklinkIds[name] = id;
        Json q = emptyObject();
        q.object["createdAt"] = Json::numberValue(appleReferenceTime(now));
        q.object["id"] = Json::stringValue(id);
        q.object["isEnabled"] = Json::booleanValue(true);
        q.object["link"] = wideJson(target);
        q.object["name"] = wideJson(name);
        q.object["showsInRootSearch"] = Json::booleanValue(true);
        quicklinks.array.push_back(std::move(q));
    }
    std::map<std::string, Json> quicklinkHotkeys, commandHotkeys;
    std::map<std::string, Json> commandHotkeyMap, appHotkeyMap, systemHotkeyMap, windowHotkeyMap;
    Json togglePalette;
    bool hasToggle = false, hasClipboardHotkey = false;
    std::map<std::wstring, std::string> commandIds;
    for (auto& c : model.commands) commandIds[c.name] = uuidFor("command:", c.name);

    auto addBinding = [&](const std::wstring& hotkeyText, const std::wstring& target, bool& ok) {
        int ck = 0, cm = 0;
        if (!bindingFromWindowsText(hotkeyText, ck, cm)) {
            ++summary.skippedHotkeys;
            ok = false;
            return false;
        }
        Json binding = composerHotkeyJson(ck, cm);
        if (target.starts_with(L"quicklink:")) {
            std::wstring name = target.substr(10);
            auto it = quicklinkIds.find(name);
            if (it == quicklinkIds.end()) {
                ++summary.skippedHotkeys;
                return false;
            }
            quicklinkHotkeys[it->second] = std::move(binding);
            ok = true;
            return true;
        }
        if (target.starts_with(L"command:")) {
            std::wstring name = target.substr(8);
            auto it = commandIds.find(name);
            if (it == commandIds.end()) {
                ++summary.skippedHotkeys;
                return false;
            }
            commandHotkeys[it->second] = std::move(binding);
            ok = true;
            return true;
        }
        if (target.starts_with(L"nanocast:")) {
            if (auto sys = upstreamSystemForWindows(target)) {
                systemHotkeyMap[utf8(*sys)] = std::move(binding);
            } else if (auto win = upstreamWindowForWindows(target)) {
                windowHotkeyMap[utf8(*win)] = std::move(binding);
            } else if (auto cmd = upstreamCommandForWindows(target)) {
                commandHotkeyMap[utf8(*cmd)] = std::move(binding);
            } else {
                commandHotkeyMap[utf8(target)] = std::move(binding);  // Windows-only command kept by id
            }
            ok = true;
            return true;
        }
        appHotkeyMap[utf8(target)] = std::move(binding);
        ok = true;
        return true;
    };

    if (!model.hotkey.empty()) {
        int ck = 0, cm = 0;
        if (bindingFromWindowsText(model.hotkey, ck, cm)) {
            togglePalette = composerHotkeyJson(ck, cm);
            hasToggle = true;
        } else {
            ++summary.skippedHotkeys;
        }
    }
    if (!model.clipboardHotkey.empty()) {
        int ck = 0, cm = 0;
        if (bindingFromWindowsText(model.clipboardHotkey, ck, cm)) {
            commandHotkeyMap["command:clipboard-history"] = composerHotkeyJson(ck, cm);
            hasClipboardHotkey = true;
        } else {
            ++summary.skippedHotkeys;
        }
    }
    for (auto& [keyText, target] : model.hotkeys) {
        bool ok = false;
        addBinding(keyText, target, ok);
    }
    (void)hasClipboardHotkey;

    // settings.json (configuration slice)
    {
        Json j = emptyObject();
        Json hotkeys = emptyObject();
        if (hasToggle) putObjectField(hotkeys, "togglePalette", togglePalette);
        if (!commandHotkeyMap.empty()) putObjectField(hotkeys, "commands", [&] {
            Json o = emptyObject();
            for (auto& [k, v] : commandHotkeyMap) o.object[k] = v;
            return o;
        }());
        if (!appHotkeyMap.empty()) putObjectField(hotkeys, "apps", [&] {
            Json o = emptyObject();
            for (auto& [k, v] : appHotkeyMap) o.object[k] = v;
            return o;
        }());
        if (!systemHotkeyMap.empty()) putObjectField(hotkeys, "systemActions", [&] {
            Json o = emptyObject();
            for (auto& [k, v] : systemHotkeyMap) o.object[k] = v;
            return o;
        }());
        if (!windowHotkeyMap.empty()) putObjectField(hotkeys, "windowCommands", [&] {
            Json o = emptyObject();
            for (auto& [k, v] : windowHotkeyMap) o.object[k] = v;
            return o;
        }());
        putObjectField(j, "favoriteApps", [&] {
            Json a = emptyArray();
            for (auto& fav : model.favorites) a.array.push_back(wideJson(fav));
            return a;
        }());
        putObjectField(j, "hiddenLauncherItems", emptyArray());
        putObjectField(j, "hiddenLauncherKinds", emptyArray());
        putObjectField(j, "hotkeys", std::move(hotkeys));
        Json aliases = emptyObject();
        for (auto& a : model.aliases) aliases.object.try_emplace(utf8(a.name), wideJson(a.target));
        putObjectField(j, "launcherAliases", std::move(aliases));
        putObjectField(j, "pinnedEmoji", emptyArray());
        putObjectField(j, "settings", settingsDataJson(model));
        bundle["settings.json"] = BundleFile{dumpJson(j, true) + "\n", 0};
        counts["configuration"] = 1;
    }

    // quicklinks.json
    {
        Json j = emptyObject();
        Json qh = emptyObject();
        Json qmap = emptyObject();
        for (auto& [k, v] : quicklinkHotkeys) qmap.object[k] = v;
        putObjectField(qh, "quicklinks", std::move(qmap));
        putObjectField(j, "hotkeys", std::move(qh));
        putObjectField(j, "quicklinks", quicklinks);
        bundle["quicklinks.json"] = BundleFile{dumpJson(j, true) + "\n", 0};
        counts["quicklinks"] = (int)model.quicklinks.size();
    }

    // custom-commands.json
    {
        Json j = emptyObject();
        Json commands = emptyArray();
        for (auto& c : model.commands) {
            Json o = emptyObject();
            Json args = emptyArray();
            putObjectField(o, "arguments", std::move(args));
            putObjectField(o, "command", wideJson(customcommands::commandText(c.line)));
            putObjectField(o, "id", Json::stringValue(commandIds[c.name]));
            putObjectField(o, "isEnabled", Json::booleanValue(true));
            putObjectField(o, "loadsShellEnvironment", Json::booleanValue(false));
            putObjectField(o, "name", wideJson(c.name));
            putObjectField(o, "requiresConfirmation", Json::booleanValue(false));
            putObjectField(o, "showsConfirmation", Json::booleanValue(false));
            putObjectField(o, "showsInRootSearch", Json::booleanValue(true));
            putObjectField(o, "showsOutput", Json::booleanValue(customcommands::showsOutput(c.line)));
            commands.array.push_back(std::move(o));
        }
        putObjectField(j, "customCommands", std::move(commands));
        Json ch = emptyObject();
        Json cmap = emptyObject();
        for (auto& [k, v] : commandHotkeys) cmap.object[k] = v;
        putObjectField(ch, "customCommands", std::move(cmap));
        putObjectField(j, "hotkeys", std::move(ch));
        bundle["custom-commands.json"] = BundleFile{dumpJson(j, true) + "\n", 0};
        counts["customCommands"] = (int)model.commands.size();
    }

    // window-management.json (Windows has no layouts, rooms or saved sizes)
    {
        Json j = emptyObject();
        putObjectField(j, "customWindowSizes", emptyArray());
        putObjectField(j, "hotkeys", emptyObject());
        putObjectField(j, "windowLayouts", emptyArray());
        putObjectField(j, "windowRooms", emptyArray());
        bundle["window-management.json"] = BundleFile{dumpJson(j, true) + "\n", 0};
        counts["windowManagement"] = 0;
    }

    // snippets/<slug>.md
    {
        std::set<std::string> used;
        int written = 0;
        for (auto& snippet : model.snippets) {
            std::string base = utf8(snippetSlug(snippet.name));
            std::string name = base + ".md";
            for (int suffix = 2; used.count(name); ++suffix) name = base + "-" + std::to_string(suffix) + ".md";
            used.insert(name);
            bundle["snippets/" + name] = BundleFile{serializeSnippetMarkdown(snippet), 0};
            ++written;
        }
        counts["snippets"] = written;
    }

    // notes/<name>.md
    {
        int written = 0;
        for (auto& note : model.notes) {
            std::string name = utf8(note.name);
            if (name.size() < 4 || name.find('/') != std::string::npos ||
                _stricmp(name.c_str() + name.size() - 3, ".md") != 0)
                continue;
            // Upstream's documents(in:extension:) compares pathExtension == "md" case-sensitively.
            name.replace(name.size() - 3, 3, ".md");
            if (!safeArchivePath(name, false)) continue;
            bundle["notes/" + name] = BundleFile{note.data, note.mtime};
            ++written;
        }
        counts["notes"] = written;
    }

    // clipboard/items.jsonl + clipboard/images/*.png
    {
        std::string lines;
        int written = 0;
        int missing = 0, missingText = 0;
        auto writeItem = [&](const Json& item) {
            lines += dumpJson(item, false);
            lines += '\n';
            ++written;
        };
        for (auto it = model.clips.entries.rbegin(); it != model.clips.entries.rend(); ++it) {
            const clip::Entry& e = *it;
            auto base = [&]() {
                Json o = emptyObject();
                o.object["createdAt"] = Json::stringValue(isoTime(e.copiedAt));
                if (e.isPinned()) o.object["pinnedAt"] = Json::stringValue(isoTime(e.pinnedAt));
                return o;
            };
            if (e.kind == clip::Kind::Text) {
                std::wstring text;
                if (!model.clips.loadText(e, text)) {
                    ++missingText;
                    continue;
                }
                Json o = base();
                o.object["kind"] = Json::stringValue("text");
                o.object["text"] = wideJson(text);
                writeItem(o);
            } else if (e.kind == clip::Kind::Files) {
                for (auto& path : e.paths) {
                    Json o = base();
                    o.object["kind"] = Json::stringValue("file");
                    o.object["text"] = wideJson(path);
                    writeItem(o);
                }
            } else if (e.kind == clip::Kind::Image) {
                auto img = model.images.find(e.hash);
                if (img == model.images.end() || img->second.empty()) {
                    ++missing;
                    continue;
                }
                std::string name = utf8(e.hash) + ".png";
                bundle["clipboard/images/" + name] = BundleFile{std::string(img->second.begin(), img->second.end()), 0};
                Json o = base();
                o.object["imageName"] = Json::stringValue(name);
                o.object["kind"] = Json::stringValue("image");
                writeItem(o);
            }
        }
        // Upstream always creates items.jsonl when the clipboard category is exported, even when empty.
        bundle["clipboard/items.jsonl"] = BundleFile{std::move(lines), 0};
        counts["clipboard"] = written;
        summary.missingImages = missing;
        summary.missingTexts = missingText;
    }

    // learning/{ranking,emoji,calculator}.json
    {
        Json rankingJson = emptyObject();
        for (auto& [key, visit] : model.ranking) {
            Json v = emptyObject();
            v.object["anchor"] = Json::stringValue(isoTime(visit.anchor));
            v.object["openedAt"] = Json::stringValue(isoTime(visit.openedAt));
            Json terms = emptyArray();
            for (auto& t : visit.terms) terms.array.push_back(wideJson(t));
            v.object["searchTerms"] = std::move(terms);
            rankingJson.object[utf8(key)] = std::move(v);
        }
        bundle["learning/ranking.json"] = BundleFile{dumpJson(rankingJson, true) + "\n", 0};
        bundle["learning/emoji.json"] = BundleFile{"[]\n", 0};
        bundle["learning/calculator.json"] = BundleFile{"[]\n", 0};
        counts["learning"] = (int)model.ranking.size();
    }

    Json manifest = emptyObject();
    manifest.object["appVersion"] = Json::stringValue(appVersion);
    Json c = emptyObject();
    for (auto& [k, v] : counts) c.object[k] = Json::intValue(v);
    manifest.object["counts"] = std::move(c);
    manifest.object["createdAt"] = Json::stringValue(isoTime(now));
    manifest.object["format"] = Json::intValue(kFormat);
    bundle["manifest.json"] = BundleFile{dumpJson(manifest, true) + "\n", 0};

    summary.manifest.format = kFormat;
    summary.manifest.appVersion = appVersion;
    summary.manifest.createdAt = now;
    for (auto& [k, v] : counts) summary.manifest.counts[k] = v;
    return true;
}

// ---- Parsing a backup bundle back into a patch ----

struct ClipImport {
    clip::Entry entry;
    std::vector<BYTE> png;
};

struct ModelPatch {
    std::optional<std::wstring> hotkey, clipboardHotkey;
    std::optional<bool> clipboardHistory;
    std::optional<std::vector<userlists::Alias>> aliases;
    std::optional<std::vector<std::wstring>> favorites;
    std::optional<std::vector<std::pair<std::wstring, std::wstring>>> quicklinks;
    std::optional<std::vector<customcommands::Entry>> commands;
    std::optional<std::vector<std::pair<std::wstring, std::wstring>>> hotkeyLines;
    std::vector<snippets::Snippet> snippets;
    std::vector<ClipImport> clips;
    std::vector<NoteFile> notes;
    std::optional<ranking::Table> ranking;
};

struct ImportSummary {
    int settingsFields = 0, hotkeys = 0, favorites = 0, aliases = 0, pinnedEmoji = 0, hiddenItems = 0;
    int quicklinks = 0, customCommands = 0;
    int clipboard = 0, snippets = 0, notes = 0, learning = 0;
    int ignoredSettings = 0, ignoredHotkeys = 0, ignoredCommands = 0, ignoredSnippets = 0, ignoredNotes = 0;
    int ignoredWindowItems = 0, ignoredLearning = 0, missingImages = 0, skippedClips = 0;
    int duplicateHotkeys = 0;
    std::vector<std::wstring> problems;
};

inline const BundleFile* bundleFile(const Bundle& bundle, const std::string& path) {
    auto it = bundle.find(path);
    return it == bundle.end() ? nullptr : &it->second;
}

inline bool safeFileName(const std::string& name) {
    return !name.empty() && name != "." && name != ".." && name.find('/') == std::string::npos &&
           name.find('\\') == std::string::npos && name.find(':') == std::string::npos &&
           name.find('\0') == std::string::npos;
}

inline bool safeWindowsFileName(const std::wstring& name) {
    if (name.empty() || name == L"." || name == L".." || name.size() > 200) return false;
    if (name.back() == L' ' || name.back() == L'.') return false;
    for (wchar_t c : name)
        if (c < 32 || c == L'<' || c == L'>' || c == L':' || c == L'"' || c == L'/' || c == L'\\' || c == L'|' ||
            c == L'?' || c == L'*')
            return false;
    std::wstring stem = name.substr(0, name.find(L'.'));
    for (auto& c : stem) c = (wchar_t)towupper(c);
    static const wchar_t* reserved[] = {L"CON", L"PRN", L"AUX", L"NUL", L"COM1", L"COM2", L"COM3", L"COM4",
                                        L"COM5", L"COM6", L"COM7", L"COM8", L"COM9", L"LPT1", L"LPT2",
                                        L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9"};
    for (auto* r : reserved)
        if (stem == r) return false;
    return true;
}

// mode: 0 configuration slice (no item-keyed maps), 1 quicklinks, 2 custom commands, 3 window management.
inline void parseHotkeyMaps(const Json* hotkeys, int mode, std::optional<std::wstring>& winToggle,
                            std::optional<std::wstring>& winClipboard,
                            std::vector<std::pair<std::wstring, std::wstring>>& extraLines,
                            std::map<std::string, std::string>& quicklinkHotkeyKeys,
                            std::map<std::string, std::string>& commandHotkeyKeys, ImportSummary& summary) {
    if (!hotkeys || hotkeys->kind != Json::Kind::Object) return;
    auto& obj = hotkeys->object;
    auto decode = [&](const Json* binding, std::wstring& text) {
        int ck = 0, cm = 0;
        if (!bindingFromJson(binding, ck, cm)) {
            ++summary.ignoredHotkeys;
            return false;
        }
        text = windowsTextFromBinding(ck, cm);
        if (text.empty()) {
            ++summary.ignoredHotkeys;
            return false;
        }
        return true;
    };
    auto parseMap = [&](const char* key, const std::function<void(const std::string&, const Json*)>& fn) {
        auto it = obj.find(key);
        if (it == obj.end() || it->second.kind != Json::Kind::Object) return;
        for (auto& [id, binding] : it->second.object) fn(id, &binding);
    };
    if (mode == 0) {
        if (auto it = obj.find("togglePalette"); it != obj.end()) {
            std::wstring text;
            if (decode(&it->second, text)) {
                if (winToggle) ++summary.duplicateHotkeys;
                else winToggle = text;
            }
        }
        parseMap("commands", [&](const std::string& id, const Json* binding) {
            std::wstring w = wide(id);
            std::wstring text;
            if (w == L"command:clipboard-history") {
                if (!decode(binding, text)) return;
                if (winClipboard) ++summary.duplicateHotkeys;
                else winClipboard = text;
                return;
            }
            auto target = windowsTargetForUpstreamCommand(w);
            if (!target) {
                ++summary.ignoredHotkeys;
                return;
            }
            if (decode(binding, text)) extraLines.push_back({text, *target});
        });
        parseMap("apps", [&](const std::string& id, const Json* binding) {
            std::wstring text;
            if (decode(binding, text)) extraLines.push_back({text, wide(id)});
        });
        parseMap("systemActions", [&](const std::string& id, const Json* binding) {
            auto target = windowsSystemForUpstream(wide(id));
            if (!target) {
                ++summary.ignoredHotkeys;
                return;
            }
            std::wstring text;
            if (decode(binding, text)) extraLines.push_back({text, *target});
        });
        parseMap("windowCommands", [&](const std::string& id, const Json* binding) {
            auto target = windowsWindowForUpstream(wide(id));
            if (!target) {
                ++summary.ignoredHotkeys;
                return;
            }
            std::wstring text;
            if (decode(binding, text)) extraLines.push_back({text, *target});
        });
        parseMap("panes", [&](const std::string&, const Json*) { ++summary.ignoredHotkeys; });
    } else if (mode == 1) {
        parseMap("quicklinks", [&](const std::string& id, const Json* binding) {
            std::wstring text;
            if (decode(binding, text)) quicklinkHotkeyKeys[id] = utf8(text);
        });
    } else if (mode == 2) {
        parseMap("customCommands", [&](const std::string& id, const Json* binding) {
            std::wstring text;
            if (decode(binding, text)) commandHotkeyKeys[id] = utf8(text);
        });
    } else {
        parseMap("windowLayouts", [&](const std::string&, const Json*) { ++summary.ignoredHotkeys; });
        parseMap("windowRooms", [&](const std::string&, const Json*) { ++summary.ignoredHotkeys; });
        parseMap("customWindowSizes", [&](const std::string&, const Json*) { ++summary.ignoredHotkeys; });
    }
}

inline bool hasNewline(const std::wstring& s) { return s.find_first_of(L"\r\n") != std::wstring::npos; }

inline void parseConfiguration(const Bundle& bundle, ModelPatch& patch, ImportSummary& summary) {
    const BundleFile* file = bundleFile(bundle, "settings.json");
    if (!file) return;
    auto json = parseJson(file->data);
    if (!json || json->kind != Json::Kind::Object) return;
    if (const Json* settings = json->get("settings"); settings && settings->kind == Json::Kind::Object) {
        for (auto& [key, value] : settings->object) {
            if (key == "clipboardEnabled" && value.kind == Json::Kind::Bool) {
                patch.clipboardHistory = value.boolean;
            } else if (value.kind != Json::Kind::Null) {
                ++summary.ignoredSettings;
            }
        }
    }
    if (const Json* favorites = json->get("favoriteApps"); favorites && favorites->kind == Json::Kind::Array) {
        std::vector<std::wstring> list;
        for (auto& item : favorites->array) {
            if (item.kind != Json::Kind::String) continue;
            std::wstring value = wide(item.string);
            if (value.empty() || hasNewline(value)) {
                ++summary.ignoredSettings;
                continue;
            }
            list.push_back(std::move(value));
        }
        patch.favorites = std::move(list);
    }
    if (const Json* aliases = json->get("launcherAliases"); aliases && aliases->kind == Json::Kind::Object) {
        std::vector<userlists::Alias> list;
        for (auto& [name, target] : aliases->object) {
            if (target.kind != Json::Kind::String) continue;
            std::wstring n = wide(name), t = wide(target.string);
            if (n.empty() || t.empty() || hasNewline(n) || hasNewline(t) || n.find(L'=') != std::wstring::npos) {
                ++summary.ignoredSettings;
                continue;
            }
            list.push_back({std::move(n), std::move(t)});
        }
        patch.aliases = std::move(list);
    }
    if (const Json* hidden = json->get("hiddenLauncherItems"); hidden && hidden->kind == Json::Kind::Array)
        if (!hidden->array.empty()) summary.ignoredSettings += (int)hidden->array.size();
    if (const Json* hidden = json->get("hiddenLauncherKinds"); hidden && hidden->kind == Json::Kind::Array)
        if (!hidden->array.empty()) summary.ignoredSettings += (int)hidden->array.size();
    if (const Json* pinned = json->get("pinnedEmoji"); pinned && pinned->kind == Json::Kind::Array)
        if (!pinned->array.empty()) summary.ignoredSettings += (int)pinned->array.size();
    std::optional<std::wstring> toggle, clipboard;
    std::vector<std::pair<std::wstring, std::wstring>> lines;
    std::map<std::string, std::string> qk, ck;
    parseHotkeyMaps(json->get("hotkeys"), 0, toggle, clipboard, lines, qk, ck, summary);
    if (toggle) patch.hotkey = *toggle;
    if (clipboard) patch.clipboardHotkey = *clipboard;
    if (!lines.empty()) patch.hotkeyLines = std::move(lines);
}

inline void parseQuicklinks(const Bundle& bundle, ModelPatch& patch, ImportSummary& summary) {
    const BundleFile* file = bundleFile(bundle, "quicklinks.json");
    if (!file) return;
    auto json = parseJson(file->data);
    if (!json || json->kind != Json::Kind::Object) return;
    std::map<std::string, std::wstring> idToName;
    if (const Json* list = json->get("quicklinks"); list && list->kind == Json::Kind::Array) {
        std::vector<std::pair<std::wstring, std::wstring>> links;
        for (auto& item : list->array) {
            if (item.kind != Json::Kind::Object) continue;
            auto name = jsonWide(&item, "name");
            auto link = jsonWide(&item, "link");
            if (!name || !link || name->empty() || link->empty()) continue;
            if (hasNewline(*name) || hasNewline(*link) || name->find(L'=') != std::wstring::npos) {
                ++summary.ignoredSettings;
                continue;
            }
            std::string id;
            if (auto idStr = jsonWide(&item, "id"); idStr && !idStr->empty()) id = utf8(*idStr);
            else id = uuidFor("quicklink:", *name);
            idToName[id] = *name;
            bool enabled = jsonBool(&item, "isEnabled").value_or(true);
            if (!enabled) ++summary.ignoredSettings;
            links.push_back({*name, *link});
        }
        patch.quicklinks = std::move(links);
    }
    if (const Json* hotkeys = json->get("hotkeys")) {
        std::optional<std::wstring> dummyToggle, dummyClip;
        std::vector<std::pair<std::wstring, std::wstring>> lines;
        std::map<std::string, std::string> qk, ck;
        parseHotkeyMaps(hotkeys, 1, dummyToggle, dummyClip, lines, qk, ck, summary);
        for (auto& [id, textUtf8] : qk) {
            auto it = idToName.find(id);
            if (it == idToName.end()) {
                ++summary.ignoredHotkeys;
                continue;
            }
            if (hasNewline(it->second) || it->second.find(L'=') != std::wstring::npos) {
                ++summary.ignoredSettings;
                continue;
            }
            lines.push_back({wide(textUtf8), L"quicklink:" + it->second});
        }
        if (!lines.empty()) {
            if (patch.hotkeyLines) patch.hotkeyLines->insert(patch.hotkeyLines->end(), lines.begin(), lines.end());
            else patch.hotkeyLines = std::move(lines);
        }
    }
}

inline void parseCustomCommands(const Bundle& bundle, ModelPatch& patch, ImportSummary& summary) {
    const BundleFile* file = bundleFile(bundle, "custom-commands.json");
    if (!file) return;
    auto json = parseJson(file->data);
    if (!json || json->kind != Json::Kind::Object) return;
    std::map<std::string, std::wstring> idToName;
    if (const Json* list = json->get("customCommands"); list && list->kind == Json::Kind::Array) {
        std::vector<customcommands::Entry> entries;
        for (auto& item : list->array) {
            if (item.kind != Json::Kind::Object) continue;
            auto name = jsonWide(&item, "name");
            auto command = jsonWide(&item, "command");
            if (!name || !command) continue;
            std::wstring n = customcommands::trim(*name), cmd = customcommands::trim(*command);
            if (n.empty() || cmd.empty()) continue;
            if (hasNewline(n) || hasNewline(cmd) || n.find(L'=') != std::wstring::npos) {
                ++summary.ignoredCommands;
                continue;
            }
            bool duplicate = false;
            for (auto& e : entries)
                if (_wcsicmp(e.name.c_str(), n.c_str()) == 0) duplicate = true;
            if (duplicate) continue;
            auto id = jsonWide(&item, "id");
            std::string idStr = id && !id->empty() ? utf8(*id) : uuidFor("command:", n);
            idToName[idStr] = n;
            bool showsOutput = jsonBool(&item, "showsOutput").value_or(false);
            std::wstring line = showsOutput ? L"!" + cmd : cmd;
            if (const Json* args = item.get("arguments"); args && args->kind == Json::Kind::Array && !args->array.empty())
                ++summary.ignoredCommands;
            if (jsonBool(&item, "requiresConfirmation").value_or(false) ||
                jsonBool(&item, "showsConfirmation").value_or(false) ||
                jsonBool(&item, "loadsShellEnvironment").value_or(false))
                ++summary.ignoredCommands;
            if (const Json* wd = item.get("workingDirectory"); wd && wd->kind == Json::Kind::String) ++summary.ignoredCommands;
            entries.push_back({n, line, customcommands::idOf(n)});
        }
        patch.commands = std::move(entries);
    }
    if (const Json* hotkeys = json->get("hotkeys")) {
        std::optional<std::wstring> dummyToggle, dummyClip;
        std::vector<std::pair<std::wstring, std::wstring>> lines;
        std::map<std::string, std::string> qk, ck;
        parseHotkeyMaps(hotkeys, 2, dummyToggle, dummyClip, lines, qk, ck, summary);
        for (auto& [id, textUtf8] : ck) {
            auto it = idToName.find(id);
            if (it == idToName.end()) {
                ++summary.ignoredHotkeys;
                continue;
            }
            lines.push_back({wide(textUtf8), L"command:" + it->second});
        }
        if (!lines.empty()) {
            if (patch.hotkeyLines) patch.hotkeyLines->insert(patch.hotkeyLines->end(), lines.begin(), lines.end());
            else patch.hotkeyLines = std::move(lines);
        }
    }
}

inline void parseWindowManagement(const Bundle& bundle, ModelPatch&, ImportSummary& summary) {
    const BundleFile* file = bundleFile(bundle, "window-management.json");
    if (!file) return;
    auto json = parseJson(file->data);
    if (!json || json->kind != Json::Kind::Object) return;
    for (auto* key : {"windowLayouts", "windowRooms", "customWindowSizes"}) {
        if (const Json* list = json->get(key); list && list->kind == Json::Kind::Array)
            summary.ignoredWindowItems += (int)list->array.size();
    }
    if (const Json* hotkeys = json->get("hotkeys")) {
        std::optional<std::wstring> a, b;
        std::vector<std::pair<std::wstring, std::wstring>> lines;
        std::map<std::string, std::string> qk, ck;
        parseHotkeyMaps(hotkeys, 3, a, b, lines, qk, ck, summary);
    }
}

inline void parseClipboard(const Bundle& bundle, ModelPatch& patch, ImportSummary& summary) {
    const BundleFile* file = bundleFile(bundle, "clipboard/items.jsonl");
    if (!file) return;
    size_t at = 0;
    while (at < file->data.size()) {
        size_t end = file->data.find('\n', at);
        if (end == std::string::npos) end = file->data.size();
        std::string line = file->data.substr(at, end - at);
        at = end + 1;
        if (line.empty()) continue;
        auto json = parseJson(line);
        if (!json || json->kind != Json::Kind::Object) {
            ++summary.skippedClips;
            continue;
        }
        auto kind = jsonWide(&*json, "kind");
        if (!kind) {
            ++summary.skippedClips;
            continue;
        }
        auto created = jsonWide(&*json, "createdAt");
        double copiedAt = created ? parseIsoTime(utf8(*created)).value_or(0) : 0;
        double pinnedAt = 0;
        if (auto pinned = jsonWide(&*json, "pinnedAt")) pinnedAt = parseIsoTime(utf8(*pinned)).value_or(0);
        ClipImport imp;
        bool ok = false;
        if (*kind == L"text") {
            if (auto text = jsonWide(&*json, "text"); text && !text->empty()) {
                imp.entry.kind = clip::Kind::Text;
                imp.entry.text = *text;
                imp.entry.copiedAt = copiedAt;
                imp.entry.pinnedAt = pinnedAt;
                ok = true;
            }
        } else if (*kind == L"image") {
            auto imageName = jsonWide(&*json, "imageName");
            if (!imageName) continue;
            std::string name = utf8(*imageName);
            if (!safeFileName(name)) continue;
            const BundleFile* img = bundleFile(bundle, "clipboard/images/" + name);
            if (!img) {
                ++summary.missingImages;
                continue;
            }
            if (img->data.empty() || img->data.size() > clip::kMaxImageBytes) continue;
            int w = 0, h = 0;
            if (!clipimage::pngSize((const BYTE*)img->data.data(), img->data.size(), w, h)) continue;
            std::wstring hash = clip::hashBytes(img->data.data(), img->data.size());
            if (hash.empty()) continue;
            imp.entry.kind = clip::Kind::Image;
            imp.entry.hash = hash;
            imp.entry.width = w;
            imp.entry.height = h;
            imp.entry.bytes = (UINT32)img->data.size();
            imp.entry.copiedAt = copiedAt;
            imp.entry.pinnedAt = pinnedAt;
            imp.png.assign(img->data.begin(), img->data.end());
            ok = true;
        } else if (*kind == L"file") {
            if (auto text = jsonWide(&*json, "text"); text && !text->empty()) {
                imp.entry.kind = clip::Kind::Files;
                imp.entry.paths.push_back(*text);
                imp.entry.copiedAt = copiedAt;
                imp.entry.pinnedAt = pinnedAt;
                ok = true;
            }
        }
        if (!ok) {
            ++summary.skippedClips;
            continue;
        }
        patch.clips.push_back(std::move(imp));
    }
}

inline void parseSnippets(const Bundle& bundle, ModelPatch& patch, ImportSummary& summary) {
    for (auto& [path, file] : bundle) {
        if (!path.starts_with("snippets/")) continue;
        std::string name = path.substr(9);
        if (name.find('/') != std::string::npos || !safeFileName(name) || name.size() < 3 ||
            _stricmp(name.c_str() + name.size() - 3, ".md") != 0)
            continue;
        ParsedSnippet parsed;
        if (!parseSnippetMarkdown(file.data, name, parsed)) {
            ++summary.ignoredSnippets;
            continue;
        }
        if (!parsed.enabled || parsed.showsConfirmation || parsed.pinned) ++summary.ignoredSnippets;
        if (hasNewline(parsed.snippet.name) || parsed.snippet.name.find_first_of(L"[]") != std::wstring::npos ||
            hasNewline(parsed.snippet.keyword)) {
            ++summary.ignoredSnippets;
            continue;
        }
        patch.snippets.push_back(std::move(parsed.snippet));
    }
}

inline void parseNotes(const Bundle& bundle, ModelPatch& patch, ImportSummary& summary) {
    for (auto& [path, file] : bundle) {
        if (!path.starts_with("notes/")) continue;
        std::string name = path.substr(6);
        if (name.find('/') != std::string::npos || !safeFileName(name) || name.size() < 3 ||
            _stricmp(name.c_str() + name.size() - 3, ".md") != 0)
            continue;
        NoteFile note{wide(name), file.data, file.mtime};
        if (!safeWindowsFileName(note.name)) {
            ++summary.ignoredNotes;
            continue;
        }
        patch.notes.push_back(std::move(note));
    }
}

inline void parseLearning(const Bundle& bundle, ModelPatch& patch, ImportSummary& summary) {
    if (const BundleFile* file = bundleFile(bundle, "learning/ranking.json")) {
        auto json = parseJson(file->data);
        if (json && json->kind == Json::Kind::Object) {
            ranking::Table table;
            for (auto& [key, value] : json->object) {
                if (value.kind != Json::Kind::Object) continue;
                auto anchor = jsonWide(&value, "anchor");
                auto opened = jsonWide(&value, "openedAt");
                if (!anchor || !opened) continue;
                auto a = parseIsoTime(utf8(*anchor));
                auto o = parseIsoTime(utf8(*opened));
                if (!a || !o) continue;
                ranking::Visit v;
                v.anchor = *a;
                v.openedAt = *o;
                if (const Json* terms = value.get("searchTerms"); terms && terms->kind == Json::Kind::Array)
                    for (auto& term : terms->array)
                        if (term.kind == Json::Kind::String) v.terms.push_back(wide(term.string));
                table[wide(key)] = std::move(v);
            }
            patch.ranking = std::move(table);
        }
    }
    for (auto* part : {"learning/emoji.json", "learning/calculator.json"}) {
        if (const BundleFile* file = bundleFile(bundle, part)) {
            auto json = parseJson(file->data);
            if (json && json->kind == Json::Kind::Array)
                summary.ignoredLearning += (int)json->array.size();
        }
    }
}

inline bool parseBundle(const Bundle& bundle, ModelPatch& patch, ImportSummary& summary, std::string& error) {
    Manifest manifest;
    if (!readManifest(bundle, manifest, error)) return false;
    patch = ModelPatch{};
    summary = ImportSummary{};
    if (manifest.has("configuration")) parseConfiguration(bundle, patch, summary);
    if (manifest.has("quicklinks")) parseQuicklinks(bundle, patch, summary);
    if (manifest.has("customCommands")) parseCustomCommands(bundle, patch, summary);
    if (manifest.has("windowManagement")) parseWindowManagement(bundle, patch, summary);
    if (manifest.has("clipboard")) parseClipboard(bundle, patch, summary);
    if (manifest.has("snippets")) parseSnippets(bundle, patch, summary);
    if (manifest.has("notes")) parseNotes(bundle, patch, summary);
    if (manifest.has("learning")) parseLearning(bundle, patch, summary);
    return true;
}

// ---- Applying a patch to a model (merge semantics matching upstream) ----

inline bool clipDuplicate(const clip::History& history, const clip::Entry& incoming) {
    if (incoming.kind == clip::Kind::Text) return history.findText(incoming.text) >= 0;
    for (auto& e : history.entries) {
        if (e.kind != incoming.kind) continue;
        if (incoming.kind == clip::Kind::Image && e.hash == incoming.hash) return true;
        if (incoming.kind == clip::Kind::Files && clip::samePaths(e.paths, incoming.paths)) return true;
    }
    return false;
}

inline std::wstring uniqueNoteName(const Model& model, const std::wstring& wanted) {
    auto exists = [&](const std::wstring& n) {
        for (auto& note : model.notes)
            if (_wcsicmp(note.name.c_str(), n.c_str()) == 0) return true;
        return false;
    };
    if (!exists(wanted)) return wanted;
    std::wstring stem = wanted.substr(0, wanted.size() - 3), ext = wanted.substr(wanted.size() - 3);
    for (int n = 2;; ++n) {
        std::wstring candidate = stem + L" " + std::to_wstring(n) + ext;
        if (safeWindowsFileName(candidate) && !exists(candidate)) return candidate;
    }
}

inline void applyPatch(Model& model, const ModelPatch& patch, ImportSummary& summary, double now) {
    if (patch.clipboardHistory) {
        model.clipboardHistory = *patch.clipboardHistory;
        ++summary.settingsFields;
    }
    if (patch.hotkey) {
        model.hotkey = *patch.hotkey;
        ++summary.hotkeys;
    }
    if (patch.clipboardHotkey) {
        model.clipboardHotkey = *patch.clipboardHotkey;
        ++summary.hotkeys;
    }
    if (patch.aliases) {
        model.aliases = *patch.aliases;
        summary.aliases = (int)patch.aliases->size();
    }
    if (patch.favorites) {
        model.favorites = *patch.favorites;
        summary.favorites = (int)patch.favorites->size();
    }
    if (patch.quicklinks) {
        model.quicklinks.clear();
        for (auto& [name, link] : *patch.quicklinks) model.quicklinks.push_back({name, link});
        summary.quicklinks = (int)model.quicklinks.size();
    }
    if (patch.commands) {
        model.commands = *patch.commands;
        summary.customCommands = (int)model.commands.size();
    }
    if (patch.hotkeyLines) {
        for (auto& [key, target] : *patch.hotkeyLines) {
            // A binding for the same target replaces the old one; others are kept.
            std::erase_if(model.hotkeys, [&](auto& existing) {
                return _wcsicmp(existing.second.c_str(), target.c_str()) == 0;
            });
            model.hotkeys.push_back({key, target});
            ++summary.hotkeys;
        }
    }
    // Snippets merge: deduped on name and body.
    for (auto& snippet : patch.snippets) {
        bool exists = false;
        for (auto& existing : model.snippets)
            if (existing.name == snippet.name && existing.text == snippet.text) {
                exists = true;
                break;
            }
        if (exists) continue;
        model.snippets.push_back(snippet);
        ++summary.snippets;
    }
    // Clipboard history merges, deduped on text, paths or image hash; imported rows sit at the front.
    for (auto it = patch.clips.begin(); it != patch.clips.end(); ++it) {
        const ClipImport& incoming = *it;
        if (incoming.entry.kind == clip::Kind::Image) {
            if (!incoming.png.empty()) model.images[incoming.entry.hash] = incoming.png;
            if (incoming.entry.hash.empty()) {
                ++summary.skippedClips;
                continue;
            }
        }
        if (clipDuplicate(model.clips, incoming.entry)) continue;
        model.clips.entries.insert(model.clips.entries.begin(), incoming.entry);
        ++summary.clipboard;
    }
    if (!patch.clips.empty()) model.clips.trim();
    // Notes merge as new files; a taken title gets a numeric suffix.
    for (auto& note : patch.notes) {
        if (!safeWindowsFileName(note.name)) {
            ++summary.ignoredNotes;
            continue;
        }
        NoteFile added = note;
        added.name = uniqueNoteName(model, added.name);
        model.notes.push_back(std::move(added));
        ++summary.notes;
    }
    if (patch.ranking) {
        model.ranking = *patch.ranking;
        summary.learning = (int)patch.ranking->size();
    }
    (void)now;
}

// ---- Settings INI text editing (preserves comments and unrelated keys) ----

inline std::vector<std::wstring> splitIniLines(const std::wstring& text) {
    std::vector<std::wstring> lines;
    size_t start = 0, i = 0;
    while (i < text.size()) {
        if (text[i] == L'\r' || text[i] == L'\n') {
            lines.push_back(text.substr(start, i - start));
            if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') ++i;
            ++i;
            start = i;
        } else {
            ++i;
        }
    }
    if (start < text.size()) lines.push_back(text.substr(start));
    return lines;
}

inline std::wstring joinIniLines(const std::vector<std::wstring>& lines) {
    std::wstring out;
    for (auto& line : lines) {
        out += line;
        out += L"\r\n";
    }
    return out;
}

inline bool iniCommentOrBlank(const std::wstring& line) {
    std::wstring t = userlists::trim(line);
    return t.empty() || t[0] == L';' || t[0] == L'#';
}

inline bool iniKeyValue(const std::wstring& line, std::wstring& key, std::wstring& value) {
    if (iniCommentOrBlank(line)) return false;
    size_t eq = line.find(L'=');
    if (eq == std::wstring::npos) return false;
    key = userlists::trim(line.substr(0, eq));
    value = userlists::trim(line.substr(eq + 1));
    return !key.empty();
}

inline bool iniSectionHeader(const std::wstring& line, std::wstring& name) {
    std::wstring t = userlists::trim(line);
    if (t.size() >= 2 && t.front() == L'[' && t.back() == L']') {
        name = userlists::trim(t.substr(1, t.size() - 2));
        return true;
    }
    return false;
}

inline std::vector<std::pair<std::wstring, std::wstring>> iniEntries(const std::wstring& text, const wchar_t* section) {
    std::vector<std::pair<std::wstring, std::wstring>> entries;
    std::wstring current;
    bool in = false;
    for (auto& line : splitIniLines(text)) {
        std::wstring name;
        if (iniSectionHeader(line, name)) {
            in = _wcsicmp(name.c_str(), section) == 0;
            continue;
        }
        if (!in) continue;
        std::wstring key, value;
        if (iniKeyValue(line, key, value) && !value.empty()) entries.push_back({key, value});
    }
    return entries;
}

inline std::wstring iniEntriesText(const std::vector<std::pair<std::wstring, std::wstring>>& entries) {
    std::wstring out;
    for (auto& [key, value] : entries) {
        out += key;
        out += L'=';
        out += value;
        out += L'\n';
    }
    return out;
}

inline std::wstring iniValue(const std::wstring& text, const wchar_t* section, const wchar_t* key) {
    for (auto& [k, v] : iniEntries(text, section))
        if (_wcsicmp(k.c_str(), key) == 0) return v;
    return L"";
}

inline void iniSetSectionKey(std::vector<std::wstring>& lines, const wchar_t* sectionName, const wchar_t* key,
                             const std::wstring& value) {
    size_t header = (size_t)-1, end = lines.size();
    std::wstring section;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (iniSectionHeader(lines[i], section)) {
            if (header != (size_t)-1) {
                end = i;
                break;
            }
            if (_wcsicmp(section.c_str(), sectionName) == 0) header = i;
        }
    }
    if (header == (size_t)-1) {
        if (!lines.empty() && !userlists::trim(lines.back()).empty()) lines.push_back(L"");
        lines.push_back(std::wstring(L"[") + sectionName + L"]");
        lines.push_back(std::wstring(key) + L"=" + value);
        return;
    }
    for (size_t i = header + 1; i < end; ++i) {
        std::wstring k, v;
        if (iniKeyValue(lines[i], k, v) && _wcsicmp(k.c_str(), key) == 0) {
            lines[i] = std::wstring(key) + L"=" + value;
            return;
        }
    }
    lines.insert(lines.begin() + (ptrdiff_t)end, std::wstring(key) + L"=" + value);
}

inline void iniReplaceSection(std::vector<std::wstring>& lines, const wchar_t* section,
                              const std::vector<std::pair<std::wstring, std::wstring>>& entries, bool mergeTargets) {
    size_t header = (size_t)-1, end = lines.size();
    std::wstring name;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (iniSectionHeader(lines[i], name)) {
            if (header != (size_t)-1) {
                end = i;
                break;
            }
            if (_wcsicmp(name.c_str(), section) == 0) header = i;
        }
    }
    std::vector<std::wstring> kept;
    size_t insertAt = 0;
    if (header == (size_t)-1) {
        if (!lines.empty() && !userlists::trim(lines.back()).empty()) lines.push_back(L"");
        lines.push_back(std::wstring(L"[") + section + L"]");
        header = lines.size() - 1;
        end = lines.size();
        insertAt = lines.size();
    } else {
        insertAt = end;
        bool sawKey = false;
        for (size_t i = header + 1; i < end; ++i) {
            std::wstring k, v;
            if (!iniCommentOrBlank(lines[i]) && iniKeyValue(lines[i], k, v)) {
                bool drop = !mergeTargets;
                if (mergeTargets) {
                    drop = false;
                    for (auto& [nk, nv] : entries)
                        if (_wcsicmp(v.c_str(), nv.c_str()) == 0) {
                            drop = true;
                            break;
                        }
                }
                if (drop) {
                    if (!sawKey) insertAt = i;
                    sawKey = true;
                    continue;
                }
            }
            kept.push_back(lines[i]);
        }
        // Preserve trailing comments outside the key block; new entries go where old keys were.
        if (!sawKey) {
            while (!kept.empty() && userlists::trim(kept.back()).empty()) kept.pop_back();
            insertAt = header + 1 + kept.size();
        }
        lines.erase(lines.begin() + (ptrdiff_t)(header + 1), lines.begin() + (ptrdiff_t)end);
        lines.insert(lines.begin() + (ptrdiff_t)(header + 1), kept.begin(), kept.end());
        end = header + 1 + kept.size();
        insertAt = (std::min)(insertAt, end);
    }
    std::vector<std::wstring> add;
    for (auto& [k, v] : entries) add.push_back(k + L"=" + v);
    lines.insert(lines.begin() + (ptrdiff_t)insertAt, add.begin(), add.end());
}

inline void iniSetGeneralKey(std::vector<std::wstring>& lines, const wchar_t* key, const std::wstring& value) {
    iniSetSectionKey(lines, L"General", key, value);
}

inline std::wstring applySettingsIniText(const std::wstring& existing, const ModelPatch& patch) {
    std::vector<std::wstring> lines = splitIniLines(existing);
    if (patch.clipboardHistory)
        iniSetGeneralKey(lines, L"clipboardHistory", *patch.clipboardHistory ? L"on" : L"off");
    if (patch.hotkey) iniSetGeneralKey(lines, L"hotkey", *patch.hotkey);
    if (patch.clipboardHotkey) iniSetGeneralKey(lines, L"clipboardHotkey", *patch.clipboardHotkey);

    if (patch.aliases) {
        std::vector<std::pair<std::wstring, std::wstring>> e;
        for (auto& a : *patch.aliases) e.push_back({a.name, a.target});
        iniReplaceSection(lines, L"Aliases", e, false);
    }
    if (patch.favorites) {
        std::vector<std::pair<std::wstring, std::wstring>> e;
        for (size_t i = 0; i < patch.favorites->size(); ++i)
            e.push_back({std::to_wstring(i + 1), (*patch.favorites)[i]});
        iniReplaceSection(lines, L"Favorites", e, false);
    }
    if (patch.quicklinks) {
        std::vector<std::pair<std::wstring, std::wstring>> e;
        for (auto& [name, target] : *patch.quicklinks) e.push_back({name, target});
        iniReplaceSection(lines, L"Quicklinks", e, false);
    }
    if (patch.commands) {
        std::vector<std::pair<std::wstring, std::wstring>> e;
        for (auto& c : *patch.commands) e.push_back({c.name, c.line});
        iniReplaceSection(lines, L"Commands", e, false);
    }
    if (patch.hotkeyLines) {
        std::vector<std::pair<std::wstring, std::wstring>> e;
        for (auto& [key, target] : *patch.hotkeyLines) e.push_back({key, target});
        iniReplaceSection(lines, L"Hotkeys", e, true);
    }
    return joinIniLines(lines);
}

// ---- Win32 file helpers for the app's data folder ----

inline bool readFileAll(const std::wstring& path, std::vector<BYTE>& out, size_t maxSize = 2ull << 30) {
    out.clear();
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart >= 0 && (uint64_t)size.QuadPart <= maxSize &&
              (uint64_t)size.QuadPart <= MAXDWORD;
    DWORD read = 0;
    if (ok) {
        out.resize((size_t)size.QuadPart);
        ok = out.empty() || (ReadFile(f, out.data(), (DWORD)out.size(), &read, nullptr) && read == out.size());
    }
    CloseHandle(f);
    if (!ok) out.clear();
    return ok;
}

inline std::wstring decodeText(const std::vector<BYTE>& bytes) {
    if (bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE) {
        size_t n = (bytes.size() - 2) / 2;
        std::wstring out(n, L'\0');
        if (n) memcpy(out.data(), bytes.data() + 2, n * 2);
        return out;
    }
    const BYTE* data = bytes.data();
    size_t size = bytes.size();
    if (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        data += 3;
        size -= 3;
    }
    if (!size) return L"";
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char*)data, (int)size, nullptr, 0);
    UINT cp = CP_UTF8;
    if (n <= 0) {
        cp = CP_ACP;
        n = MultiByteToWideChar(cp, 0, (const char*)data, (int)size, nullptr, 0);
    }
    if (n <= 0) return L"";
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(cp, 0, (const char*)data, (int)size, out.data(), n);
    return out;
}

inline bool writeFileTextAtomic(const std::wstring& path, const std::wstring& text, bool utf16) {
    if (utf16) {
        std::vector<BYTE> bytes;
        bytes.reserve(2 + text.size() * 2);
        bytes.push_back(0xFF);
        bytes.push_back(0xFE);
        for (wchar_t c : text) {
            bytes.push_back((BYTE)(c & 0xFF));
            bytes.push_back((BYTE)((c >> 8) & 0xFF));
        }
        return clip::writeBytesAtomic(path, bytes.data(), bytes.size());
    }
    std::string s = utf8(text);
    return clip::writeBytesAtomic(path, s.data(), s.size());
}

inline bool writeFileBytesAtomic(const std::wstring& path, const void* data, size_t size) {
    return clip::writeBytesAtomic(path, data, size);
}

inline bool copyFileIfExists(const std::wstring& source, const std::wstring& dest) {
    if (GetFileAttributesW(source.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
    if (CopyFileW(source.c_str(), dest.c_str(), FALSE)) return true;
    return false;
}

// `ok` is false when the folder could not be listed to the end; a missing folder is an empty one.
inline std::vector<std::wstring> listDirectoryFiles(const std::wstring& dir, const wchar_t* pattern,
                                                    bool* ok = nullptr) {
    std::vector<std::wstring> names;
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW((dir + L"\\" + pattern).c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (ok) *ok = err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
        return names;
    }
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) names.push_back(data.cFileName);
    } while (FindNextFileW(find, &data));
    if (ok) *ok = GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(find);
    std::sort(names.begin(), names.end(), [](auto& a, auto& b) {
        int c = _wcsicmp(a.c_str(), b.c_str());
        return c ? c < 0 : a < b;
    });
    return names;
}

inline int64_t fileTimeToUnix(const FILETIME& ft) {
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    if (u.QuadPart < 116444736000000000ULL) return 0;
    return (int64_t)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

inline bool ensureDirectory(const std::wstring& dir) {
    if (dir.empty()) return false;
    if (CreateDirectoryW(dir.c_str(), nullptr)) return true;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}

// Reads the Windows data folder into the export model. Notes and snippets are optional.
// False only when the file is certainly not there; one that cannot be looked at now counts as present.
inline bool mayExist(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    DWORD err = GetLastError();
    return err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND;
}

// With `strict`, anything that is there but cannot be read is an error. Sync needs that: it takes a missing item for
// one the user deleted, and deletes it on every other PC.
inline bool gatherFromDisk(const std::wstring& dataDir, double now, bool includeImages, Model& model,
                           std::wstring& error, bool strict = false) {
    model = Model{};
    std::wstring settingsPath = dataDir + L"\\settings.ini";
    std::wstring snippetsPath = dataDir + L"\\snippets.ini";
    std::wstring rankingPath = dataDir + L"\\launcher-ranking.tsv";
    std::wstring clipsPath = dataDir + L"\\clipboard.bin";
    std::wstring clipsDir = dataDir + L"\\clips";
    std::wstring notesDir = dataDir + L"\\notes";
    std::vector<BYTE> bytes;
    std::wstring settingsText;
    if (mayExist(settingsPath)) {
        if (!readFileAll(settingsPath, bytes, 16u << 20)) {
            error = L"Couldn't read settings.ini.";
            return false;
        }
        settingsText = decodeText(bytes);
    }
    model.hotkey = iniValue(settingsText, L"General", L"hotkey");
    model.clipboardHotkey = iniValue(settingsText, L"General", L"clipboardHotkey");
    std::wstring history = iniValue(settingsText, L"General", L"clipboardHistory");
    model.clipboardHistory = _wcsicmp(history.c_str(), L"off") != 0;
    auto hotkeys = iniEntries(settingsText, L"Hotkeys");
    for (auto& [key, target] : hotkeys) model.hotkeys.push_back({key, target});
    auto aliasEntries = iniEntries(settingsText, L"Aliases");
    model.aliases = userlists::parseAliases(iniEntriesText(aliasEntries));
    model.favorites = userlists::parseFavorites(iniEntriesText(iniEntries(settingsText, L"Favorites")));
    model.quicklinks = quicklinks::parse(iniEntriesText(iniEntries(settingsText, L"Quicklinks")));
    model.commands = customcommands::parseSection(iniEntriesText(iniEntries(settingsText, L"Commands")));
    bool ok = true;
    model.snippets = snippets::load(snippetsPath, &ok);
    if (strict && !ok) {
        error = L"Couldn't read snippets.ini.";
        return false;
    }
    if (GetFileAttributesW(rankingPath.c_str()) != INVALID_FILE_ATTRIBUTES)
        model.ranking = ranking::load(rankingPath, now);
    if (mayExist(clipsPath)) {
        clip::Loaded loaded;
        model.clips = clip::load(clipsPath, clipsDir, &loaded);
        if (strict && (loaded == clip::Loaded::Busy || loaded == clip::Loaded::Damaged)) {
            error = L"Couldn't read clipboard.bin.";
            return false;
        }
        model.clips.dir = clipsDir;
        if (includeImages) {
            for (auto& entry : model.clips.entries) {
                if (entry.kind != clip::Kind::Image) continue;
                std::vector<BYTE> png;
                if (clip::readImage(clipsDir, entry.hash, png)) model.images[entry.hash] = std::move(png);
            }
        }
    }
    if (mayExist(notesDir)) {
        auto noteNames = listDirectoryFiles(notesDir, L"*.md", &ok);
        if (strict && !ok) {
            error = L"Couldn't read the notes folder.";
            return false;
        }
        for (auto& rawName : noteNames) {
            if (rawName.size() < 3 || _wcsicmp(rawName.c_str() + rawName.size() - 3, L".md") != 0) continue;
            if (!safeWindowsFileName(rawName)) continue;
            std::wstring full = notesDir + L"\\" + rawName;
            if (!readFileAll(full, bytes, 32u << 20)) {
                if (!strict) continue;
                error = L"Couldn't read the note " + rawName + L".";
                return false;
            }
            int64_t mtime = 0;
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (GetFileAttributesExW(full.c_str(), GetFileExInfoStandard, &fad)) mtime = fileTimeToUnix(fad.ftLastWriteTime);
            NoteFile note{rawName, std::string((const char*)bytes.data(), bytes.size()), mtime};
            model.notes.push_back(std::move(note));
        }
    }
    return true;
}

inline std::wstring wideError(const std::string& text) { return wide(text); }

inline bool exportToFile(const std::wstring& dataDir, const std::wstring& outPath, double now,
                         ExportSummary& summary, std::wstring& error) {
    Model model;
    if (!gatherFromDisk(dataDir, now, true, model, error)) return false;
    Bundle bundle;
    if (!buildBundle(model, NANOCAST_VERSION_STR, now, bundle, summary)) {
        error = L"Couldn't build the backup.";
        return false;
    }
    std::vector<uint8_t> bytes;
    std::string packError;
    if (!packArchive(bundle, bytes, packError)) {
        error = L"Couldn't write the backup file.";
        return false;
    }
    if (!writeFileBytesAtomic(outPath, bytes.data(), bytes.size())) {
        error = L"Couldn't write the backup file.";
        return false;
    }
    return true;
}

struct PreparedRestore {
    Bundle bundle;
    ModelPatch patch;
    ImportSummary summary;
    Manifest manifest;
};

inline bool prepareRestoreFile(const std::wstring& path, PreparedRestore& out, std::wstring& error) {
    out = PreparedRestore{};
    std::vector<BYTE> bytes;
    if (!readFileAll(path, bytes)) {
        error = L"Couldn't read the backup file.";
        return false;
    }
    std::string err;
    if (!unpackArchive(bytes, out.bundle, err)) {
        error = wideError(err);
        return false;
    }
    if (!readManifest(out.bundle, out.manifest, err)) {
        error = wideError(err);
        return false;
    }
    if (!parseBundle(out.bundle, out.patch, out.summary, err)) {
        error = wideError(err);
        return false;
    }
    return true;
}

inline bool patchHasSettings(const ModelPatch& patch) {
    return patch.hotkey || patch.clipboardHotkey || patch.clipboardHistory || patch.aliases || patch.favorites ||
           patch.quicklinks || patch.commands || patch.hotkeyLines;
}

inline bool copyCurrentFiles(const std::wstring& dataDir, double now, std::wstring& backupDir, std::wstring& error) {
    (void)now;
    std::wstring root = dataDir + L"\\backups";
    if (!ensureDirectory(root)) {
        error = L"Couldn't create the backups folder.";
        return false;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t ts[32];
    swprintf_s(ts, L"%04u%02u%02u-%02u%02u%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::wstring dir = root + L"\\" + ts;
    for (int n = 2; GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES; ++n)
        dir = root + L"\\" + ts + L"-" + std::to_wstring(n);
    if (!CreateDirectoryW(dir.c_str(), nullptr)) {
        error = L"Couldn't create the backup folder.";
        return false;
    }
    backupDir = dir;
    for (auto* name : {L"settings.ini", L"snippets.ini", L"launcher-ranking.tsv", L"clipboard.bin"}) {
        if (!copyFileIfExists(dataDir + L"\\" + name, dir + L"\\" + name)) {
            error = L"Couldn't copy current files into the backup folder.";
            return false;
        }
    }
    for (auto& [sub, pattern] : {std::pair<const wchar_t*, const wchar_t*>{L"clips", L"*"},
                                 std::pair<const wchar_t*, const wchar_t*>{L"notes", L"*.md"}}) {
        std::wstring srcDir = dataDir + L"\\" + sub;
        if (GetFileAttributesW(srcDir.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        std::vector<std::wstring> names = listDirectoryFiles(srcDir, pattern);
        if (names.empty()) continue;
        std::wstring dstDir = dir + L"\\" + sub;
        if (!CreateDirectoryW(dstDir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
            error = L"Couldn't copy current files into the backup folder.";
            return false;
        }
        for (auto& name : names)
            if (!copyFileIfExists(srcDir + L"\\" + name, dstDir + L"\\" + name)) {
                error = L"Couldn't copy current files into the backup folder.";
                return false;
            }
    }
    return true;
}

inline bool applyRestoreDisk(const std::wstring& dataDir, const PreparedRestore& prepared, ImportSummary& summary,
                             double now, std::wstring& backupDir, std::wstring& error) {
    if (!copyCurrentFiles(dataDir, now, backupDir, error)) return false;
    Model current;
    if (!gatherFromDisk(dataDir, now, false, current, error)) return false;
    std::wstring settingsPath = dataDir + L"\\settings.ini";
    std::wstring snippetsPath = dataDir + L"\\snippets.ini";
    std::wstring rankingPath = dataDir + L"\\launcher-ranking.tsv";
    std::wstring clipsPath = dataDir + L"\\clipboard.bin";
    std::wstring clipsDir = dataDir + L"\\clips";
    std::wstring notesDir = dataDir + L"\\notes";
    std::vector<BYTE> bytes;
    std::wstring originalSettings;
    if (readFileAll(settingsPath, bytes, 16u << 20)) {
        originalSettings = decodeText(bytes);
    } else if (mayExist(settingsPath)) {  // writing now would leave only the restored part
        error = L"Couldn't read settings.ini.";
        return false;
    }
    std::wstring originalSnippets;
    if (readFileAll(snippetsPath, bytes, 4u << 20)) {
        originalSnippets = decodeText(bytes);
    } else if (mayExist(snippetsPath)) {
        error = L"Couldn't read snippets.ini.";
        return false;
    }
    size_t originalSnippetsCount = current.snippets.size();
    size_t originalNotesCount = current.notes.size();

    summary = prepared.summary;
    applyPatch(current, prepared.patch, summary, now);

    // Images and long text are new blobs; write them first so a failure leaves the old history intact.
    if (!prepared.patch.clips.empty()) {
        ensureDirectory(clipsDir);
        current.clips.dir = clipsDir;
        for (auto& imp : prepared.patch.clips) {
            if (imp.entry.kind == clip::Kind::Image && !imp.png.empty())
                if (!clip::writeImage(clipsDir, imp.entry.hash, imp.png)) {
                    error = L"Couldn't write the restored clipboard images.";
                    return false;
                }
        }
        for (auto& entry : current.clips.entries)
            if (entry.kind == clip::Kind::Text && !current.clips.externalizeText(entry)) {
                error = L"Couldn't write the restored clipboard history.";
                return false;
            }
        if (!clip::save(current.clips, clipsPath)) {
            error = L"Couldn't save the restored clipboard history.";
            return false;
        }
    }
    if (prepared.patch.ranking) {
        if (!ranking::save(current.ranking, rankingPath)) {
            error = L"Couldn't save the restored launcher ranking.";
            return false;
        }
    }
    if (patchHasSettings(prepared.patch)) {
        std::wstring updated = applySettingsIniText(originalSettings, prepared.patch);
        if (!writeFileTextAtomic(settingsPath, updated, true)) {
            error = L"Couldn't write settings.ini.";
            return false;
        }
    }
    if (summary.snippets > 0) {
        std::wstring append;
        for (size_t i = originalSnippetsCount; i < current.snippets.size(); ++i) {
            auto& s = current.snippets[i];
            if (!s.name.empty() && s.name.find(L'\n') == std::wstring::npos && s.name.find(L'\r') == std::wstring::npos &&
                s.name.find(L'[') == std::wstring::npos && s.name.find(L']') == std::wstring::npos) {
                append += L"[";
                append += s.name;
                append += L"]\r\n";
                if (!s.keyword.empty()) {
                    append += L"keyword=";
                    append += s.keyword;
                    append += L"\r\n";
                }
                append += L"---\r\n";
                append += s.text;
                append += L"\r\n===\r\n";
            }
        }
        if (!originalSnippets.empty() && originalSnippets.back() != L'\n' && originalSnippets.back() != L'\r')
            originalSnippets += L"\r\n";
        if (!writeFileTextAtomic(snippetsPath, originalSnippets + append, false)) {
            error = L"Couldn't write snippets.ini.";
            return false;
        }
    }
    if (summary.notes > 0) {
        ensureDirectory(notesDir);
        for (size_t i = originalNotesCount; i < current.notes.size(); ++i) {
            auto& note = current.notes[i];
            if (!safeWindowsFileName(note.name)) continue;
            std::wstring path = notesDir + L"\\" + note.name;
            if (!writeFileBytesAtomic(path, note.data.data(), note.data.size())) {
                error = L"Couldn't write notes.";
                return false;
            }
            if (note.mtime > 0) {
                HANDLE f = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE |
                                                                          FILE_SHARE_DELETE,
                                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (f != INVALID_HANDLE_VALUE) {
                    ULARGE_INTEGER u{};
                    u.QuadPart = (uint64_t)note.mtime * 10000000ULL + 116444736000000000ULL;
                    FILETIME ft{u.LowPart, u.HighPart};
                    SetFileTime(f, nullptr, nullptr, &ft);
                    CloseHandle(f);
                }
            }
        }
    }
    return true;
}

// ---- Human-readable summaries ----

inline std::wstring exportSummaryText(const ExportSummary& s) {
    std::wstring out = L"Saved a NanoCast backup (format 2).\n\n";
    out += L"Settings & Shortcuts\n";
    out += L"Clipboard History: " + std::to_wstring(s.manifest.count("clipboard")) + L" clips\n";
    out += L"Snippets: " + std::to_wstring(s.manifest.count("snippets")) + L"\n";
    out += L"Notes: " + std::to_wstring(s.manifest.count("notes")) + L"\n";
    out += L"Quicklinks: " + std::to_wstring(s.manifest.count("quicklinks")) + L"\n";
    out += L"Custom Commands: " + std::to_wstring(s.manifest.count("customCommands")) + L"\n";
    out += L"Window Management: empty (Windows has no layouts or rooms)\n";
    out += L"Launcher Learning: " + std::to_wstring(s.manifest.count("learning")) + L" records\n";
    if (s.missingImages > 0)
        out += L"\n" + std::to_wstring(s.missingImages) + L" clipboard images were unavailable and skipped.";
    if (s.missingTexts > 0)
        out += L"\n" + std::to_wstring(s.missingTexts) + L" clipboard text clips were unavailable and skipped.";
    if (s.skippedHotkeys > 0)
        out += L"\n" + std::to_wstring(s.skippedHotkeys) + L" shortcuts couldn't be converted and were skipped.";
    return out;
}

inline std::wstring restoreSummaryText(const ImportSummary& s) {
    std::wstring out;
    auto addLine = [&](const std::wstring& line) {
        if (!out.empty()) out += L"\n";
        out += line;
    };
    if (s.settingsFields > 0) addLine(L"Applied " + std::to_wstring(s.settingsFields) + L" settings.");
    if (s.hotkeys > 0) addLine(L"Applied " + std::to_wstring(s.hotkeys) + L" shortcuts.");
    if (s.favorites > 0) addLine(L"Applied " + std::to_wstring(s.favorites) + L" favorites.");
    if (s.aliases > 0) addLine(L"Applied " + std::to_wstring(s.aliases) + L" aliases.");
    if (s.quicklinks > 0) addLine(L"Applied " + std::to_wstring(s.quicklinks) + L" quicklinks.");
    if (s.customCommands > 0) addLine(L"Applied " + std::to_wstring(s.customCommands) + L" custom commands.");
    if (s.clipboard > 0) addLine(L"Imported " + std::to_wstring(s.clipboard) + L" clipboard clips.");
    if (s.snippets > 0) addLine(L"Imported " + std::to_wstring(s.snippets) + L" snippets.");
    if (s.notes > 0) addLine(L"Imported " + std::to_wstring(s.notes) + L" notes.");
    if (s.learning > 0) addLine(L"Replaced launcher learning with " + std::to_wstring(s.learning) + L" records.");

    int ignoredTotal = s.ignoredSettings + s.ignoredHotkeys + s.ignoredCommands + s.ignoredSnippets +
                       s.ignoredNotes + s.ignoredWindowItems + s.ignoredLearning;
    if (ignoredTotal > 0) {
        std::wstring line = L"Skipped items Windows doesn't support:";
        if (s.ignoredSettings) line += L" " + std::to_wstring(s.ignoredSettings) + L" settings/items,";
        if (s.ignoredHotkeys) line += L" " + std::to_wstring(s.ignoredHotkeys) + L" shortcuts,";
        if (s.ignoredCommands) line += L" " + std::to_wstring(s.ignoredCommands) + L" custom-command options,";
        if (s.ignoredSnippets) line += L" " + std::to_wstring(s.ignoredSnippets) + L" snippet options,";
        if (s.ignoredNotes) line += L" " + std::to_wstring(s.ignoredNotes) + L" notes,";
        if (s.ignoredWindowItems) line += L" " + std::to_wstring(s.ignoredWindowItems) + L" window layouts/rooms/sizes,";
        if (s.ignoredLearning) line += L" " + std::to_wstring(s.ignoredLearning) + L" emoji/calculator learning records,";
        if (!line.empty() && line.back() == L',') line.pop_back();
        line += L".";
        addLine(line);
    }
    if (s.duplicateHotkeys > 0) addLine(L"Skipped " + std::to_wstring(s.duplicateHotkeys) + L" duplicate shortcuts.");
    if (s.missingImages > 0)
        addLine(std::to_wstring(s.missingImages) + L" clipboard images were missing from the backup.");
    if (s.skippedClips > 0) addLine(L"Skipped " + std::to_wstring(s.skippedClips) + L" unreadable or missing clips.");
    if (out.empty()) out = L"Nothing to import from this file.";
    return out;
}

}  // namespace backup
