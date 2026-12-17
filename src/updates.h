// Update checking and installation from GitHub Releases, ported from Tinycast's Features/Updates.
// AGPL-3.0, as Tinycast. Pure logic first (semver, release JSON, checksum, schedule); Win32 below.
#pragma once
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <objbase.h>
#include <shldisp.h>
#include <shlobj.h>
#include <array>
#include <climits>
#include <cwchar>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#pragma comment(lib, "winhttp")
#pragma comment(lib, "bcrypt")
#pragma comment(lib, "ole32")
#pragma comment(lib, "oleaut32")
#pragma comment(lib, "shell32")
#pragma comment(lib, "uuid")

namespace updates {

constexpr const wchar_t* kApiUrl = L"https://api.github.com/repos/SergioJuniorCE/nanocast/releases/latest";
constexpr const wchar_t* kReleasePage = L"https://github.com/SergioJuniorCE/nanocast/releases";
constexpr const wchar_t* kUserAgent = L"NanoCast-Windows";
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

inline const RawAsset* pickAsset(const std::vector<RawAsset>& assets, const std::wstring& tag, const wchar_t* extension) {
    const std::wstring preferred = L"nanocast-" + tag + L"-x64" + extension;
    for (const auto& a : assets)
        if (equalsIgnoreCase(a.name, preferred)) return &a;
    for (const auto& a : assets)
        if (endsWithIgnoreCase(a.name, extension)) return &a;
    return nullptr;
}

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

// Parses one release object from /releases/latest. Drafts, prereleases and releases without the
// requested asset (.zip for portable copies, .msi for MSI installs) are unusable (upstream
// ReleaseFeed.release, stable channel only).
inline std::optional<Release> parseReleaseJson(const std::wstring& json, bool preferMsi = false) {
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

    const detail::RawAsset* asset = detail::pickAsset(assets, release.tag, preferMsi ? L".msi" : L".zip");
    if (!asset || asset->url.empty()) return std::nullopt;
    release.assetName = asset->name;
    release.assetUrl = asset->url;
    release.assetSize = asset->size;
    for (const auto& a : assets)
        if (equalsIgnoreCase(a.name, asset->name + L".sha256")) {
            release.checksumUrl = a.url;
            break;
        }
    return release;
}

// True when exePath is under <localAppData>\Programs\NanoCast, where the per-user MSI installs.
inline bool isMsiInstall(const std::wstring& exePath, const std::wstring& localAppData) {
    if (exePath.empty() || localAppData.empty()) return false;
    auto normalize = [](std::wstring s) {
        for (wchar_t& c : s) {
            if (c == L'/') c = L'\\';
            c = (wchar_t)towlower(c);
        }
        return s;
    };
    std::wstring root = normalize(localAppData);
    while (!root.empty() && root.back() == L'\\') root.pop_back();
    root += L"\\programs\\nanocast\\";
    return normalize(exePath).starts_with(root);
}

constexpr const wchar_t* kUpdateReadyTitle = L"NanoCast update ready";
constexpr const wchar_t* kMsiFileName = L"download.msi";
constexpr const wchar_t* kPendingMsiFileName = L"pending-msi.txt";

// Balloon wording for hands-off updates staged by an automatic check.
inline std::wstring autoMsiBalloonText(const std::wstring& version) {
    return L"Version " + version + L" is ready and will install when NanoCast quits.";
}

inline std::wstring autoPortableBalloonText(const std::wstring& version) {
    return L"Version " + version +
           L" is installed. The new version starts the next time you open NanoCast, or restart now.";
}

// Marker for an MSI staged by an automatic update: install it only when the marker is newer than the
// running exe and the file is still there, so a finished or stale install never loops.
inline std::optional<Version> pendingMsiVersion(const std::wstring& markerText, const std::wstring& runningVersionText,
                                                bool msiExists) {
    if (!msiExists) return std::nullopt;
    auto marked = parseVersion(markerText);
    auto running = parseVersion(runningVersionText);
    if (!marked || !running || !(*running < *marked)) return std::nullopt;
    return *marked;
}

// True when the release needs no second download because a newer (or equal) version is already staged.
// A portable exe that was swapped once must not be swapped again from the same running process.
inline bool releaseAlreadyStaged(const std::wstring& stagedVersionText, bool msi, const Release& release) {
    if (stagedVersionText.empty()) return false;
    if (!msi) return true;
    auto staged = parseVersion(stagedVersionText);
    return staged && !(*staged < release.version);
}

inline std::wstring stagedMsiPath(const std::wstring& updateDir) {
    return updateDir.empty() ? L"" : updateDir + L"\\" + kMsiFileName;
}

inline std::wstring pendingMsiMarkerPath(const std::wstring& updateDir) {
    return updateDir.empty() ? L"" : updateDir + L"\\" + kPendingMsiFileName;
}

// Win32 side: WinHTTP, BCrypt SHA-256, Shell extraction and the exe swap. Runs on worker threads.

constexpr const wchar_t* kGitHubHeaders =
    L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";

inline std::wstring widen(const std::string& s) {
    if (s.empty() || s.size() > (size_t)INT_MAX) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n);
    return out;
}

inline bool httpFetch(const std::wstring& url, const wchar_t* headers, std::string* body,
                      const std::wstring& destPath, size_t maxBytes = 4u << 20) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    wchar_t host[256] = L"", path[2048] = L"", extra[1024] = L"";
    uc.lpszHostName = host;
    uc.dwHostNameLength = (DWORD)std::size(host);
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = (DWORD)std::size(path);
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = (DWORD)std::size(extra);
    if (url.size() >= 4096 || !WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return false;
    std::wstring target = path;
    target += extra;
    if (target.empty()) target = L"/";

    HINTERNET session = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        session = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET conn = nullptr, req = nullptr;
    bool ok = false;
    if (session) {
        WinHttpSetTimeouts(session, 10000, 10000, 20000, 20000);
        conn = WinHttpConnect(session, host, uc.nPort, 0);
    }
    if (conn) {
        DWORD flags = uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
        req = WinHttpOpenRequest(conn, L"GET", target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    }
    if (req) {
        DWORD headerLen = headers ? (DWORD)-1 : 0;
        ok = WinHttpSendRequest(req, headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headerLen,
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
             WinHttpReceiveResponse(req, nullptr);
    }
    if (ok) {
        DWORD status = 0, statusSize = sizeof status;
        ok = WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX) &&
             status == 200;
    }
    HANDLE file = INVALID_HANDLE_VALUE;
    if (ok && body) body->clear();
    if (ok && body && maxBytes == 0) ok = false;
    if (ok && !destPath.empty()) {
        file = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
        ok = file != INVALID_HANDLE_VALUE;
    }
    while (ok) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail)) {
            ok = false;
            break;
        }
        if (!avail) break;
        if (body) {
            if (avail > maxBytes - body->size()) {
                ok = false;
                break;
            }
            size_t old = body->size();
            body->resize(old + avail);
            DWORD got = 0;
            if (!WinHttpReadData(req, body->data() + old, avail, &got)) {
                ok = false;
                break;
            }
            body->resize(old + got);
            if (!got) break;
        } else {
            char buf[65536];
            DWORD want = avail < (DWORD)sizeof buf ? avail : (DWORD)sizeof buf;
            DWORD got = 0;
            if (!WinHttpReadData(req, buf, want, &got)) {
                ok = false;
                break;
            }
            if (!got) break;
            DWORD written = 0;
            if (!WriteFile(file, buf, got, &written, nullptr) || written != got) {
                ok = false;
                break;
            }
        }
    }
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (!ok && !destPath.empty()) DeleteFileW(destPath.c_str());
    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    if (session) WinHttpCloseHandle(session);
    return ok;
}

inline std::optional<Digest> sha256File(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return std::nullopt;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    Digest digest{};
    DWORD got = 0;
    bool ok = SUCCEEDED(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) &&
              SUCCEEDED(BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, (PUCHAR)&got, sizeof got, &got, 0)) &&
              got == digest.size() && SUCCEEDED(BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0));
    BYTE buf[64 * 1024];
    while (ok) {
        DWORD read = 0;
        if (!ReadFile(file, buf, (DWORD)sizeof buf, &read, nullptr)) {
            ok = false;
            break;
        }
        if (!read) break;
        ok = SUCCEEDED(BCryptHashData(hash, buf, read, 0));
    }
    if (ok) ok = SUCCEEDED(BCryptFinishHash(hash, digest.data(), (ULONG)digest.size(), 0));
    CloseHandle(file);
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) return std::nullopt;
    return digest;
}

inline bool folderWritable(const std::wstring& dir) {
    if (dir.empty()) return false;
    wchar_t tmp[MAX_PATH];
    if (!GetTempFileNameW(dir.c_str(), L"tcu", 0, tmp)) return false;
    DeleteFileW(tmp);
    return true;
}

inline std::wstring folderOf(const std::wstring& path) {
    size_t sep = path.find_last_of(L"\\/");
    if (sep == std::wstring::npos) return L"";
    if (sep == 0) return path.substr(0, 1);
    if (sep == 2 && path.size() > 2 && path[1] == L':') return path.substr(0, 3);
    return path.substr(0, sep);
}

inline bool ensureDirectory(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) return (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0) {
        std::wstring parent = path.substr(0, slash);
        if (!parent.empty() && parent.back() != L':') ensureDirectory(parent);
    }
    return CreateDirectoryW(path.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

inline void removeTree(const std::wstring& dir) {
    if (dir.empty()) return;
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) continue;
            std::wstring path = dir + L"\\" + data.cFileName;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                removeTree(path);
            } else {
                SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(path.c_str());
            }
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    RemoveDirectoryW(dir.c_str());
}

inline long long readLastCheck(const std::wstring& path) {
    if (path.empty()) return 0;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return 0;
    char buf[64] = {};
    DWORD got = 0;
    bool ok = ReadFile(f, buf, (DWORD)sizeof buf - 1, &got, nullptr);
    CloseHandle(f);
    if (!ok) return 0;
    return parseUnixTime(widen(std::string(buf, got)));
}

inline bool writeLastCheck(const std::wstring& path, long long unixTime) {
    if (path.empty()) return false;
    std::string text = std::to_string(unixTime);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(f, text.data(), (DWORD)text.size(), &written, nullptr) && written == text.size();
    CloseHandle(f);
    return ok;
}

inline void removeOldExe(const std::wstring& exePath) {
    if (exePath.empty()) return;
    DeleteFileW((exePath + L".old").c_str());
    if (!folderOf(exePath).empty()) DeleteFileW((folderOf(exePath) + L"\\nanocast-ext.exe.old").c_str());
}

inline bool fileExists(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

inline std::wstring readMarker(const std::wstring& path) {
    if (path.empty()) return L"";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return L"";
    char buf[64] = {};
    DWORD got = 0;
    bool ok = ReadFile(f, buf, (DWORD)sizeof buf - 1, &got, nullptr);
    CloseHandle(f);
    return ok ? widen(std::string(buf, got)) : L"";
}

inline bool writeMarker(const std::wstring& path, const std::wstring& text) {
    if (path.empty()) return false;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    std::string bytes;
    for (wchar_t c : text) bytes += c < 0x80 ? (char)c : '?';
    DWORD written = 0;
    bool ok = WriteFile(f, bytes.data(), (DWORD)bytes.size(), &written, nullptr) && written == bytes.size();
    CloseHandle(f);
    return ok;
}

// Copies the zip's contents with the Shell's own zip folder. CopyHere can return before the files land,
// so wait for both executables to reach their archived sizes.
inline bool extractZip(const std::wstring& zipPath, const std::wstring& destDir) {
    if (!ensureDirectory(destDir)) return false;
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(co)) return false;
    IShellDispatch* shell = nullptr;
    Folder* source = nullptr, *dest = nullptr;
    FolderItems* items = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(__uuidof(Shell), nullptr, CLSCTX_INPROC_SERVER, IID_IShellDispatch,
                                   reinterpret_cast<void**>(&shell))) &&
        shell) {
        auto nameSpace = [&](const std::wstring& path) -> Folder* {
            VARIANT v;
            VariantInit(&v);
            v.vt = VT_BSTR;
            v.bstrVal = SysAllocString(path.c_str());
            Folder* folder = nullptr;
            if (v.bstrVal) shell->NameSpace(v, &folder);
            VariantClear(&v);
            return folder;
        };
        source = nameSpace(zipPath);
        dest = nameSpace(destDir);
        if (source && dest && SUCCEEDED(source->Items(&items)) && items) {
            VARIANT vItems, options;
            VariantInit(&vItems);
            VariantInit(&options);
            vItems.vt = VT_DISPATCH;
            vItems.pdispVal = items;
            items->AddRef();
            options.vt = VT_I4;
            options.lVal = 4 | 16 | 0x200 | 0x400;  // silent, no confirmation/mkdir/error UI
            // CopyHere is asynchronous. Require both complete files with no active writer.
            auto sizeInZip = [&](const wchar_t* name) {
                FolderItem* item = nullptr;
                BSTR entry = SysAllocString(name);
                LONG size = 0;
                if (entry && SUCCEEDED(source->ParseName(entry, &item)) && item) {
                    if (FAILED(item->get_Size(&size))) size = 0;
                    item->Release();
                }
                SysFreeString(entry);
                return size;
            };
            LONG launcherSize = sizeInZip(L"nanocast.exe"), helperSize = sizeInZip(L"nanocast-ext.exe");
            auto ready = [&](const wchar_t* name, LONG expected) {
                HANDLE file = CreateFileW((destDir + name).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file == INVALID_HANDLE_VALUE) return false;
                LARGE_INTEGER size{};
                bool complete = GetFileSizeEx(file, &size) && size.QuadPart == expected;
                CloseHandle(file);
                return complete;
            };
            HRESULT hr = launcherSize > 0 && helperSize > 0 ? dest->CopyHere(vItems, options) : E_FAIL;
            VariantClear(&vItems);
            if (SUCCEEDED(hr)) {
                for (int i = 0; i < 400; ++i) {
                    if (ready(L"\\nanocast.exe", launcherSize) && ready(L"\\nanocast-ext.exe", helperSize)) {
                        ok = true;
                        break;
                    }
                    Sleep(50);
                }
            }
        }
    }
    if (items) items->Release();
    if (dest) dest->Release();
    if (source) source->Release();
    if (shell) shell->Release();
    CoUninitialize();
    return ok;
}

// Downloads the release asset to destPath and checks it against the release's SHA-256 file.
inline bool downloadVerified(const Release& release, const std::wstring& destPath, std::wstring& error) {
    if (release.checksumUrl.empty()) {
        error = L"This release has no SHA-256 checksum file, so NanoCast will not install it.";
        return false;
    }
    DeleteFileW(destPath.c_str());
    std::string checksumBody;
    if (!httpFetch(release.checksumUrl, nullptr, &checksumBody, L"")) {
        error = L"Could not download the update checksum.";
        return false;
    }
    auto expected = parseChecksum(widen(checksumBody));
    if (!expected) {
        error = L"The update checksum file could not be read.";
        return false;
    }
    if (!httpFetch(release.assetUrl, nullptr, nullptr, destPath)) {
        error = L"Could not download the update.";
        return false;
    }
    auto actual = sha256File(destPath);
    if (!actual || *actual != *expected) {
        DeleteFileW(destPath.c_str());
        error = L"The downloaded update did not match its SHA-256 checksum, so it was discarded.";
        return false;
    }
    return true;
}

// Keep both backups until restart because either executable may still be running.
inline bool installStagedPortable(const std::wstring& exePath, const wchar_t* newExe, const wchar_t* newHelper,
                                  std::wstring& error) {
    const auto folder = folderOf(exePath);
    const auto helper = folder + L"\\nanocast-ext.exe";
    const auto oldExe = exePath + L".old", oldHelper = helper + L".old";
    const bool hadHelper = fileExists(helper);
    bool savedExe = MoveFileExW(exePath.c_str(), oldExe.c_str(), MOVEFILE_REPLACE_EXISTING);
    bool savedHelper = savedExe && hadHelper && MoveFileExW(helper.c_str(), oldHelper.c_str(), MOVEFILE_REPLACE_EXISTING);
    bool installedHelper = savedExe && (!hadHelper || savedHelper) && MoveFileW(newHelper, helper.c_str());
    if (installedHelper && MoveFileW(newExe, exePath.c_str())) return true;

    bool restored = true;
    if (installedHelper && !DeleteFileW(helper.c_str())) restored = false;
    if (savedHelper && !MoveFileW(oldHelper.c_str(), helper.c_str())) restored = false;
    if (savedExe && !MoveFileW(oldExe.c_str(), exePath.c_str())) restored = false;
    error = restored ? L"Could not replace NanoCast and its extension helper. Check folder permissions and try again."
                     : L"Rollback failed. Restore the .old files in the NanoCast folder or reinstall from the ZIP.";
    return false;
}

// Stage on the install volume so each rename works even for a portable drive.
inline bool swapPortable(const std::wstring& extractDir, const std::wstring& exePath, std::wstring& error, bool& needsPage) {
    const auto folder = folderOf(exePath);
    wchar_t newExe[MAX_PATH]{}, newHelper[MAX_PATH]{};
    auto stage = [&](const wchar_t* name, wchar_t* path) {
        return GetTempFileNameW(folder.c_str(), L"ncu", 0, path) &&
               CopyFileW((extractDir + name).c_str(), path, FALSE);
    };
    if (!stage(L"\\nanocast.exe", newExe) || !stage(L"\\nanocast-ext.exe", newHelper)) {
        error = L"Could not stage NanoCast and its extension helper. Check folder permissions and try again.";
    } else if (installStagedPortable(exePath, newExe, newHelper, error)) {
        return true;
    }
    if (*newExe) DeleteFileW(newExe);
    if (*newHelper) DeleteFileW(newHelper);
    needsPage = true;
    return false;
}

// Verify the archive before extracting and swapping the portable executables.
inline bool prepareAndSwap(const Release& release, const std::wstring& updateDir, const std::wstring& exePath,
                           std::wstring& error, bool& needsPage) {
    if (updateDir.empty() || exePath.empty()) {
        error = L"NanoCast could not find its install or update folder.";
        return false;
    }
    if (!folderWritable(folderOf(exePath))) {
        error = L"The folder NanoCast runs from is not writable.";
        needsPage = true;
        return false;
    }
    if (!ensureDirectory(updateDir)) {
        error = L"Could not create the update folder.";
        return false;
    }
    const std::wstring zipPath = updateDir + L"\\download.zip";
    const std::wstring extractDir = updateDir + L"\\extracted";
    removeTree(extractDir);
    if (!CreateDirectoryW(extractDir.c_str(), nullptr)) {
        error = L"Could not create a clean extraction folder.";
        return false;
    }

    if (!downloadVerified(release, zipPath, error)) {
        RemoveDirectoryW(extractDir.c_str());
        return false;
    }
    bool extracted = extractZip(zipPath, extractDir);
    DeleteFileW(zipPath.c_str());
    if (!extracted) {
        removeTree(extractDir);
        error = L"The update archive could not be extracted.";
        return false;
    }
    bool swapped = swapPortable(extractDir, exePath, error, needsPage);
    removeTree(extractDir);
    RemoveDirectoryW(updateDir.c_str());
    return swapped;
}

// MSI installs run the installer instead of swapping files; the caller launches msiexec after quitting.
inline bool prepareMsiUpdate(const Release& release, const std::wstring& updateDir, std::wstring& msiPath,
                             std::wstring& error) {
    if (updateDir.empty()) {
        error = L"NanoCast could not find its update folder.";
        return false;
    }
    if (!ensureDirectory(updateDir)) {
        error = L"Could not create the update folder.";
        return false;
    }
    msiPath = stagedMsiPath(updateDir);
    return downloadVerified(release, msiPath, error);
}

}  // namespace updates
