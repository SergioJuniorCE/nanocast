// nanocast:// deeplinks: URL parsing with UTF-8 percent-decoding. Pure logic plus the registry command line.
// AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <cwctype>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace deeplink {

constexpr size_t kMaxLength = 32768;

struct Link {
    enum class Kind { Open, Command, App };
    Kind kind = Kind::Open;
    std::wstring target;  // command ID ("nanocast:clipboard") or app ID / name
    std::wstring query;   // for Kind::Open
};

inline int hexDigit(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}

inline void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// Percent-decodes to UTF-8 bytes, then validates and converts them to UTF-16. Invalid escapes and
// malformed UTF-8 fail the link rather than passing it through half-decoded.
inline std::optional<std::wstring> percentDecode(const std::wstring& in) {
    if (in.size() > kMaxLength) return std::nullopt;
    std::string bytes;
    bytes.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        wchar_t c = in[i];
        if (c == L'%') {
            if (i + 2 >= in.size()) return std::nullopt;
            int hi = hexDigit(in[i + 1]), lo = hexDigit(in[i + 2]);
            if (hi < 0 || lo < 0) return std::nullopt;
            unsigned int b = static_cast<unsigned int>(hi * 16 + lo);
            if (b == 0) return std::nullopt;  // never hand a NUL into a registry or edit buffer
            bytes.push_back(static_cast<char>(b));
            i += 2;
        } else if (c == L'\0') {
            return std::nullopt;
        } else if (c < 0x80) {
            bytes.push_back(static_cast<char>(c));
        } else {
            uint32_t cp = static_cast<uint32_t>(c);
            if (c >= 0xD800 && c <= 0xDBFF) {
                if (i + 1 >= in.size() || in[i + 1] < 0xDC00 || in[i + 1] > 0xDFFF) return std::nullopt;
                cp = 0x10000 + ((cp - 0xD800) << 10 | static_cast<uint32_t>(in[++i] - 0xDC00));
            } else if (c >= 0xDC00 && c <= 0xDFFF) {
                return std::nullopt;
            }
            appendUtf8(bytes, cp);
        }
        if (bytes.size() > kMaxLength) return std::nullopt;
    }
    if (bytes.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (n <= 0) return std::nullopt;
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), out.data(), n);
    return out;
}

inline bool startsWithScheme(const std::wstring& url) {
    static constexpr wchar_t scheme[] = L"nanocast://";
    constexpr size_t n = 11;
    if (url.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (towlower(url[i]) != scheme[i]) return false;
    return true;
}

// Forms: nanocast://commands/<command-id>, nanocast://open?query=<text>, nanocast://apps/<id or name>,
// and the bare nanocast:// which opens the launcher like upstream's empty link.
inline std::optional<Link> parse(const std::wstring& url) {
    if (url.size() > kMaxLength || !startsWithScheme(url)) return std::nullopt;
    std::wstring_view rest(url.data() + 11, url.size() - 11);
    if (auto hash = rest.find(L'#'); hash != std::wstring_view::npos) rest = rest.substr(0, hash);
    auto qpos = rest.find(L'?');
    std::wstring_view before = rest.substr(0, qpos);
    std::wstring_view queryString = qpos == std::wstring_view::npos ? std::wstring_view() : rest.substr(qpos + 1);
    auto slash = before.find(L'/');
    std::wstring_view hostRaw = before.substr(0, slash);
    std::wstring_view pathRaw = slash == std::wstring_view::npos ? std::wstring_view() : before.substr(slash + 1);

    auto hostOpt = percentDecode(std::wstring(hostRaw));
    auto pathOpt = percentDecode(std::wstring(pathRaw));
    if (!hostOpt || !pathOpt) return std::nullopt;
    std::wstring host = *hostOpt;
    for (auto& c : host) c = static_cast<wchar_t>(towlower(c));

    if ((host.empty() && pathOpt->empty()) || host == L"open") {
        if (!pathOpt->empty()) return std::nullopt;
        Link link{Link::Kind::Open, {}, {}};
        size_t start = 0;
        while (start <= queryString.size()) {
            size_t end = queryString.find(L'&', start);
            if (end == std::wstring_view::npos) end = queryString.size();
            std::wstring_view part = queryString.substr(start, end - start);
            if (!part.empty()) {
                auto eq = part.find(L'=');
                auto rawKey = eq == std::wstring_view::npos ? part : part.substr(0, eq);
                auto rawVal = eq == std::wstring_view::npos ? std::wstring_view() : part.substr(eq + 1);
                auto key = percentDecode(std::wstring(rawKey));
                auto val = percentDecode(std::wstring(rawVal));
                if (!key || !val) return std::nullopt;
                if (_wcsicmp(key->c_str(), L"query") == 0) link.query = std::move(*val);
            }
            if (end == queryString.size()) break;
            start = end + 1;
        }
        return link;
    }
    if (host == L"commands") {
        if (pathOpt->empty()) return std::nullopt;
        std::wstring target = *pathOpt;
        bool alreadyScoped = (target.size() >= 9 && _wcsnicmp(target.c_str(), L"nanocast:", 9) == 0) ||
                             (target.size() >= 7 && _wcsnicmp(target.c_str(), L"layout:", 7) == 0) ||
                             (target.size() >= 5 && _wcsnicmp(target.c_str(), L"room:", 5) == 0);
        if (!alreadyScoped) target = L"nanocast:" + target;
        return Link{Link::Kind::Command, std::move(target), {}};
    }
    if (host == L"apps") {
        if (pathOpt->empty()) return std::nullopt;
        return Link{Link::Kind::App, *pathOpt, {}};
    }
    return std::nullopt;
}

// HKCU\Software\Classes\nanocast\shell\open\command wants the exe quoted and "%1" separate.
inline std::wstring openCommand(const std::wstring& exe) {
    return L"\"" + exe + L"\" \"%1\"";
}

}  // namespace deeplink
