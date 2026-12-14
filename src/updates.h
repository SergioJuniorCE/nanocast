// Update checking and installation from GitHub Releases, ported from Tinycast's Features/Updates.
// AGPL-3.0, as Tinycast. Pure logic first (semver, release JSON, checksum, schedule); Win32 below.
#pragma once
#include <array>
#include <climits>
#include <cwchar>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace updates {

constexpr const wchar_t* kApiUrl = L"https://api.github.com/repos/SergioJuniorCE/tinycast-win/releases/latest";
constexpr const wchar_t* kReleasePage = L"https://github.com/SergioJuniorCE/tinycast-win/releases";
constexpr const wchar_t* kUserAgent = L"Tinycast-Windows";
constexpr long long kCheckIntervalSeconds = 12LL * 60 * 60;
constexpr const wchar_t* kCheckFileName = L"update-check.txt";

// Port of upstream AppVersion: MAJOR.MINOR.PATCH, optionally -beta.N.
struct Version {
    int major = 0, minor = 0, patch = 0;
    int beta = -1;  // -1 for a stable release
};

inline bool isPrerelease(const Version& v) { return v.beta >= 0; }

inline bool operator==(const Version& a, const Version& b) {
    return a.major == b.major && a.minor == b.minor && a.patch == b.patch && a.beta == b.beta;
}

inline bool operator<(const Version& a, const Version& b) {
    if (a.major != b.major) return a.major < b.major;
    if (a.minor != b.minor) return a.minor < b.minor;
    if (a.patch != b.patch) return a.patch < b.patch;
    // A prerelease leads to its release, so it sorts below the stable triple.
    if (a.beta < 0 && b.beta < 0) return false;
    if (a.beta >= 0 && b.beta < 0) return true;
    if (a.beta < 0) return false;
    return a.beta < b.beta;
}

inline std::wstring versionString(const Version& v) {
    std::wstring s = std::to_wstring(v.major) + L"." + std::to_wstring(v.minor) + L"." + std::to_wstring(v.patch);
    if (v.beta >= 0) s += L"-beta." + std::to_wstring(v.beta);
    return s;
}

inline std::optional<int> parseNumber(std::wstring_view text) {
    if (text.empty()) return std::nullopt;
    int value = 0;
    for (wchar_t c : text) {
        if (c < L'0' || c > L'9') return std::nullopt;
        int digit = c - L'0';
        if (value > (INT_MAX - digit) / 10) return std::nullopt;
        value = value * 10 + digit;
    }
    return value;
}

inline std::vector<std::wstring_view> splitView(std::wstring_view s, wchar_t separator) {
    std::vector<std::wstring_view> out;
    size_t start = 0;
    for (;;) {
        size_t dot = s.find(separator, start);
        if (dot == std::wstring_view::npos) {
            out.push_back(s.substr(start));
            return out;
        }
        out.push_back(s.substr(start, dot - start));
        start = dot + 1;
    }
}

inline std::optional<Version> parseVersion(std::wstring_view text) {
    while (!text.empty() && iswspace(text.front())) text.remove_prefix(1);
    while (!text.empty() && iswspace(text.back())) text.remove_suffix(1);
    if (!text.empty() && text.front() == L'v') text.remove_prefix(1);

    size_t dash = text.find(L'-');
    std::wstring_view base = text.substr(0, dash);
    auto fields = splitView(base, L'.');
    if (fields.size() != 3) return std::nullopt;
    auto major = parseNumber(fields[0]);
    auto minor = parseNumber(fields[1]);
    auto patch = parseNumber(fields[2]);
    if (!major || !minor || !patch) return std::nullopt;

    Version v{*major, *minor, *patch, -1};
    if (dash != std::wstring_view::npos) {
        auto suffix = splitView(text.substr(dash + 1), L'.');
        if (suffix.size() != 2 || suffix[0] != L"beta") return std::nullopt;
        auto beta = parseNumber(suffix[1]);
        if (!beta) return std::nullopt;
        v.beta = *beta;
    }
    return v;
}

// [General] checkUpdates: opt-in, so only 1/on/true/yes turns automatic checks on.
inline bool settingEnabled(const std::wstring& value) {
    size_t a = 0, b = value.size();
    while (a < b && iswspace(value[a])) ++a;
    while (b > a && iswspace(value[b - 1])) --b;
    std::wstring v;
    for (size_t i = a; i < b; ++i) v += (wchar_t)towlower(value[i]);
    return v == L"1" || v == L"on" || v == L"true" || v == L"yes";
}

// Twice a day at most: 12 hours since the last successful check. A future stamp means the clock
// moved back, so check again rather than waiting out the skew.
inline bool checkDue(long long lastCheckedUnix, long long nowUnix) {
    if (lastCheckedUnix <= 0) return true;
    if (lastCheckedUnix > nowUnix) return true;
    return nowUnix - lastCheckedUnix >= kCheckIntervalSeconds;
}

inline long long parseUnixTime(std::wstring_view text) {
    while (!text.empty() && iswspace(text.front())) text.remove_prefix(1);
    while (!text.empty() && iswspace(text.back())) text.remove_suffix(1);
    if (text.empty()) return 0;
    long long value = 0;
    for (wchar_t c : text) {
        if (c < L'0' || c > L'9') return 0;
        int digit = c - L'0';
        if (value > (LLONG_MAX - digit) / 10) return 0;
        value = value * 10 + digit;
    }
    return value;
}

using Digest = std::array<unsigned char, 32>;

inline int hexDigit(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}

// First line of a sha256sum-style file: 64 hex digits, then whitespace or the end.
inline std::optional<Digest> parseChecksum(const std::wstring& text) {
    size_t i = 0;
    while (i < text.size() && iswspace(text[i])) ++i;
    Digest digest{};
    for (int k = 0; k < 64; ++k) {
        if (i >= text.size()) return std::nullopt;
        int d = hexDigit(text[i++]);
        if (d < 0) return std::nullopt;
        if (k % 2 == 0) digest[k / 2] = (unsigned char)(d << 4);
        else digest[k / 2] |= (unsigned char)d;
    }
    if (i < text.size() && !iswspace(text[i])) return std::nullopt;
    return digest;
}

struct Release {
    Version version;
    std::wstring versionText;
    std::wstring tag;
    std::wstring htmlUrl;
    std::wstring assetName;
    std::wstring assetUrl;
    std::wstring checksumUrl;  // empty when the release has no .sha256 asset
    long long assetSize = 0;
};

inline std::wstring releasePage(const Release& release) {
    return release.htmlUrl.empty() ? std::wstring(kReleasePage) : release.htmlUrl;
}

inline bool isNewer(const Release& release, const Version& running) { return running < release.version; }

inline bool equalsIgnoreCase(const std::wstring& a, const std::wstring& b) {
    return a.size() == b.size() && _wcsicmp(a.c_str(), b.c_str()) == 0;
}

inline bool endsWithIgnoreCase(const std::wstring& s, const std::wstring& suffix) {
    return s.size() >= suffix.size() && _wcsicmp(s.c_str() + s.size() - suffix.size(), suffix.c_str()) == 0;
}

namespace detail {

// Tiny JSON reader for GitHub's release endpoint: enough to pull the fields we use and skip the rest.
class Json {
public:
    explicit Json(std::wstring_view text) : s(text) {}

    void skipWs() {
        while (i < s.size() && (s[i] == L' ' || s[i] == L'\t' || s[i] == L'\r' || s[i] == L'\n')) ++i;
    }

    bool take(wchar_t c) {
        skipWs();
        if (i < s.size() && s[i] == c) {
            ++i;
            return true;
        }
        return false;
    }

    bool parseString(std::wstring& out) {
        skipWs();
        if (i >= s.size() || s[i] != L'"') return false;
        ++i;
        out.clear();
        while (i < s.size()) {
            wchar_t c = s[i++];
            if (c == L'"') return true;
            if (c == L'\\') {
                if (i >= s.size()) return false;
                wchar_t e = s[i++];
                switch (e) {
                case L'"': out += L'"'; break;
                case L'\\': out += L'\\'; break;
                case L'/': out += L'/'; break;
                case L'b': out += L'\b'; break;
                case L'f': out += L'\f'; break;
                case L'n': out += L'\n'; break;
                case L'r': out += L'\r'; break;
                case L't': out += L'\t'; break;
                case L'u': {
                    if (i + 4 > s.size()) return false;
                    unsigned value = 0;
                    for (int k = 0; k < 4; ++k) {
                        int d = hexDigit(s[i++]);
                        if (d < 0) return false;
                        value = (value << 4) | (unsigned)d;
                    }
                    out += (wchar_t)value;
                    break;
                }
                default: return false;
                }
            } else if (c < 0x20) {
                return false;
            } else {
                out += c;
            }
        }
        return false;
    }

    bool parseBool(bool& out) {
        skipWs();
        if (s.substr(i, 4) == L"true") {
            i += 4;
            out = true;
            return true;
        }
        if (s.substr(i, 5) == L"false") {
            i += 5;
            out = false;
            return true;
        }
        return false;
    }

    bool parseInteger(long long& out) {
        skipWs();
        bool negative = false;
        if (i < s.size() && s[i] == L'-') {
            negative = true;
            ++i;
        }
        if (i >= s.size() || s[i] < L'0' || s[i] > L'9') return false;
        long long value = 0;
        while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') {
            int d = s[i++] - L'0';
            if (value > (LLONG_MAX - d) / 10) return false;
            value = value * 10 + d;
        }
        out = negative ? -value : value;
        return true;
    }

    bool skipValue(int depth = 0) {
        if (depth > 64) return false;
        skipWs();
        if (i >= s.size()) return false;
        wchar_t c = s[i];
        if (c == L'"') {
            std::wstring ignored;
            return parseString(ignored);
        }
        if (c == L'{' || c == L'[') {
            wchar_t close = c == L'{' ? L'}' : L']';
            ++i;
            skipWs();
            if (i < s.size() && s[i] == close) {
                ++i;
                return true;
            }
            for (;;) {
                if (c == L'{') {
                    std::wstring key;
                    if (!parseString(key) || !take(L':')) return false;
                }
                if (!skipValue(depth + 1)) return false;
                skipWs();
                if (i < s.size() && s[i] == L',') {
                    ++i;
                    continue;
                }
                if (i < s.size() && s[i] == close) {
                    ++i;
                    return true;
                }
                return false;
            }
        }
        if (c == L't') {
            if (s.substr(i, 4) != L"true") return false;
            i += 4;
            return true;
        }
        if (c == L'f') {
            if (s.substr(i, 5) != L"false") return false;
            i += 5;
            return true;
        }
        if (c == L'n') {
            if (s.substr(i, 4) != L"null") return false;
            i += 4;
            return true;
        }
        if (c == L'-' || (c >= L'0' && c <= L'9')) {
            if (i < s.size() && s[i] == L'-') ++i;
            if (i >= s.size() || s[i] < L'0' || s[i] > L'9') return false;
            while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') ++i;
            if (i < s.size() && s[i] == L'.') {
                ++i;
                if (i >= s.size() || s[i] < L'0' || s[i] > L'9') return false;
                while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') ++i;
            }
            if (i < s.size() && (s[i] == L'e' || s[i] == L'E')) {
                ++i;
                if (i < s.size() && (s[i] == L'+' || s[i] == L'-')) ++i;
                if (i >= s.size() || s[i] < L'0' || s[i] > L'9') return false;
                while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') ++i;
            }
            return true;
        }
        return false;
    }

private:
    std::wstring_view s;
    size_t i = 0;
};

struct RawAsset {
    std::wstring name, url;
    long long size = 0;
};

inline bool parseAssets(Json& p, std::vector<RawAsset>& out) {
    if (!p.take(L'[')) return false;
    if (p.take(L']')) return true;
    for (;;) {
        if (!p.take(L'{')) return false;
        RawAsset asset;
        if (!p.take(L'}')) {
            for (;;) {
                std::wstring key;
                if (!p.parseString(key) || !p.take(L':')) return false;
                if (key == L"name") {
                    if (!p.parseString(asset.name)) return false;
                } else if (key == L"browser_download_url") {
                    if (!p.parseString(asset.url)) return false;
                } else if (key == L"size") {
                    if (!p.parseInteger(asset.size)) return false;
                } else if (!p.skipValue()) {
                    return false;
                }
                if (p.take(L',')) continue;
                if (p.take(L'}')) break;
                return false;
            }
        }
        out.push_back(std::move(asset));
        if (p.take(L',')) continue;
        if (p.take(L']')) return true;
        return false;
    }
}

}  // namespace detail

// Parses one release object from /releases/latest. Drafts, prereleases and releases without a zip
// are unusable (upstream ReleaseFeed.release, stable channel only).
inline std::optional<Release> parseReleaseJson(const std::wstring& json) {
    detail::Json p(json);
    Release release;
    bool draft = false, prerelease = false;
    std::vector<detail::RawAsset> assets;
    if (!p.take(L'{')) return std::nullopt;
    if (!p.take(L'}')) {
        for (;;) {
            std::wstring key;
            if (!p.parseString(key) || !p.take(L':')) return std::nullopt;
            if (key == L"tag_name") {
                if (!p.parseString(release.tag)) return std::nullopt;
            } else if (key == L"html_url") {
                if (!p.parseString(release.htmlUrl)) return std::nullopt;
            } else if (key == L"draft") {
                if (!p.parseBool(draft)) return std::nullopt;
            } else if (key == L"prerelease") {
                if (!p.parseBool(prerelease)) return std::nullopt;
            } else if (key == L"assets") {
                if (!detail::parseAssets(p, assets)) return std::nullopt;
            } else if (!p.skipValue()) {
                return std::nullopt;
            }
            if (p.take(L',')) continue;
            if (p.take(L'}')) break;
            return std::nullopt;
        }
    }

    auto version = parseVersion(release.tag);
    if (!version || draft || prerelease || isPrerelease(*version)) return std::nullopt;
    release.version = *version;
    release.versionText = versionString(*version);

    const std::wstring preferred = L"tinycast-" + release.tag + L"-x64.zip";
    const detail::RawAsset* zip = nullptr;
    for (const auto& a : assets)
        if (equalsIgnoreCase(a.name, preferred)) {
            zip = &a;
            break;
        }
    if (!zip)
        for (const auto& a : assets)
            if (endsWithIgnoreCase(a.name, L".zip")) {
                zip = &a;
                break;
            }
    if (!zip || zip->url.empty()) return std::nullopt;
    release.assetName = zip->name;
    release.assetUrl = zip->url;
    release.assetSize = zip->size;
    for (const auto& a : assets)
        if (equalsIgnoreCase(a.name, zip->name + L".sha256")) {
            release.checksumUrl = a.url;
            break;
        }
    return release;
}

}  // namespace updates
