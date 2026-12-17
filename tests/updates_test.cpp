#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include "../src/updates.h"

using namespace updates;

static Release mustParse(const std::wstring& json) {
    auto release = parseReleaseJson(json);
    assert(release.has_value());
    return *release;
}

static void testPortableSwap() {
    wchar_t temp[MAX_PATH], name[MAX_PATH];
    assert(GetTempPathW(MAX_PATH, temp));
    assert(GetTempFileNameW(temp, L"ncu", 0, name));
    assert(DeleteFileW(name) && CreateDirectoryW(name, nullptr));
    std::wstring root = name, dir = root + L"\\extracted", exe = root + L"\\launcher.exe";
    std::wstring helper = root + L"\\nanocast-ext.exe", error;
    bool page = false;
    assert(writeMarker(exe, L"old") && writeMarker(helper, L"old-helper"));
    assert(ensureDirectory(dir));
    assert(writeMarker(dir + L"\\nanocast.exe", L"new"));
    assert(writeMarker(dir + L"\\nanocast-ext.exe", L"new-helper"));
    HANDLE lock = CreateFileW(helper.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(lock != INVALID_HANDLE_VALUE);
    assert(!swapPortable(dir, exe, error, page));
    CloseHandle(lock);
    assert(readMarker(exe) == L"old" && readMarker(helper) == L"old-helper");
    assert(!fileExists(exe + L".old"));

    // Lock the staged launcher so the last rename fails after installing the new helper.
    const auto newExe = root + L"\\launcher.tmp", newHelper = root + L"\\helper.tmp";
    assert(writeMarker(newExe, L"new"));
    lock = CreateFileW(newExe.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(lock != INVALID_HANDLE_VALUE);
    for (bool hadHelper : {true, false}) {
        if (!hadHelper) assert(DeleteFileW(helper.c_str()));
        assert(writeMarker(newHelper, L"new-helper"));
        assert(!installStagedPortable(exe, newExe.c_str(), newHelper.c_str(), error));
        assert(!fileExists(newHelper));  // The helper rename succeeded before rollback.
        assert(readMarker(exe) == L"old");
        if (hadHelper)
            assert(readMarker(helper) == L"old-helper");
        else
            assert(!fileExists(helper));
        assert(!fileExists(exe + L".old") && !fileExists(helper + L".old"));
    }
    CloseHandle(lock);
    assert(writeMarker(helper, L"old-helper"));
    assert(swapPortable(dir, exe, error, page));
    assert(readMarker(exe) == L"new");
    assert(readMarker(helper) == L"new-helper");
    assert(readMarker(exe + L".old") == L"old" && readMarker(helper + L".old") == L"old-helper");
    removeOldExe(exe);
    assert(!fileExists(exe + L".old") && !fileExists(helper + L".old"));
    assert(DeleteFileW(helper.c_str()));
    assert(swapPortable(dir, exe, error, page));
    assert(readMarker(helper) == L"new-helper");
    assert(DeleteFileW((dir + L"\\nanocast-ext.exe").c_str()));
    assert(writeMarker(exe, L"unchanged"));
    assert(!swapPortable(dir, exe, error, page));
    assert(readMarker(exe) == L"unchanged" && readMarker(helper) == L"new-helper");
    removeTree(root);
}

int main() {
    testPortableSwap();
    // AppVersion port: optional leading v, three numeric fields, optional -beta.N only.
    auto v010 = parseVersion(L"v0.1.0");
    assert(v010 && v010->major == 0 && v010->minor == 1 && v010->patch == 0 && !isPrerelease(*v010));
    assert(versionString(*v010) == L"0.1.0");
    auto v120 = parseVersion(L"  1.2.3  ");
    assert(v120 && versionString(*v120) == L"1.2.3");
    auto beta = parseVersion(L"v1.2.3-beta.4");
    assert(beta && isPrerelease(*beta) && beta->beta == 4 && versionString(*beta) == L"1.2.3-beta.4");
    assert(parseVersion(L"1.2.3-beta.0")->beta == 0);

    // Reject malformed, signed, missing or unknown-suffix fields instead of guessing.
    assert(!parseVersion(L""));
    assert(!parseVersion(L"   "));
    assert(!parseVersion(L"v1.2"));
    assert(!parseVersion(L"v1.2.3.4"));
    assert(!parseVersion(L"v1..3"));
    assert(!parseVersion(L"v-1.2.3"));
    assert(!parseVersion(L"v+1.2.3"));
    assert(!parseVersion(L"v1.2.x"));
    assert(!parseVersion(L"v1.2.3-rc.1"));
    assert(!parseVersion(L"v1.2.3-beta"));
    assert(!parseVersion(L"v1.2.3-beta.x"));
    assert(!parseVersion(L"v1.2.3-beta.1.2"));
    assert(!parseVersion(L"v2147483648.0.0"));
    assert(parseVersion(L"2147483647.0.0"));

    // Semver precedence, with prereleases below their stable triple.
    assert(parseVersion(L"0.1.0") < parseVersion(L"0.2.0"));
    assert(parseVersion(L"0.2.0") < parseVersion(L"0.10.0"));
    assert(parseVersion(L"1.0.0") < parseVersion(L"1.0.1"));
    assert(parseVersion(L"1.0.0-beta.2") < parseVersion(L"1.0.0-beta.10"));
    assert(parseVersion(L"1.0.0-beta.10") < parseVersion(L"1.0.0"));
    assert(parseVersion(L"1.0.0") == parseVersion(L"v1.0.0"));
    assert(!(parseVersion(L"1.0.0") < parseVersion(L"1.0.0")));
    assert(!(parseVersion(L"0.2.0") < parseVersion(L"0.1.9")));

    // Automatic checks: opt-in setting, due after 12 hours or with no/future stamp.
    assert(settingEnabled(L"1"));
    assert(settingEnabled(L" on "));
    assert(settingEnabled(L"TRUE"));
    assert(settingEnabled(L"Yes"));
    assert(!settingEnabled(L""));
    assert(!settingEnabled(L"0"));
    assert(!settingEnabled(L"off"));
    assert(!settingEnabled(L"false"));
    assert(!settingEnabled(L"maybe"));

    const long long hour = 3600;
    assert(checkDue(0, 1000000));
    assert(checkDue(-5, 1000000));
    assert(checkDue(1000000 + 12 * hour, 1000000));  // future timestamp
    assert(checkDue(1000000, 1000000 + 12 * hour));
    assert(checkDue(1000000, 1000000 + 12 * hour + 1));
    assert(!checkDue(1000000, 1000000 + 12 * hour - 1));
    assert(!checkDue(1000000, 1000000));
    assert(parseUnixTime(L" 1700000000\r\n") == 1700000000LL);
    assert(parseUnixTime(L"") == 0);
    assert(parseUnixTime(L"-1") == 0);
    assert(parseUnixTime(L"12abc") == 0);

    // Checksum file parsing: sha256sum format, case-insensitive hex, first token only.
    auto digest = parseChecksum(
        L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  nanocast-v0.2.0-x64.zip\r\n");
    assert(digest);
    assert((*digest)[0] == 0xba && (*digest)[1] == 0x78 && (*digest)[12] == 0x5d && (*digest)[16] == 0xb0 &&
           (*digest)[31] == 0xad);
    assert(parseChecksum(L"\n\n  BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD\n"
                         L"0000000000000000000000000000000000000000000000000000000000000000  other.zip"));
    assert(!parseChecksum(L""));
    assert(!parseChecksum(L"ba7816bf"));
    assert(!parseChecksum(L"zz7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  f.zip"));
    assert(!parseChecksum(L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad0  f.zip"));

    // Fixture in the shape of /repos/.../releases/latest, with extra fields to skip.
    const std::wstring fixture = LR"JSON({
      "url": "https://api.github.com/repos/SergioJuniorCE/nanocast/releases/123",
      "html_url": "https://github.com/SergioJuniorCE/nanocast/releases/tag/v0.2.0",
      "id": 1234567890123,
      "author": {"login": "SergioJuniorCE", "id": 42, "site_admin": false},
      "tag_name": "v0.2.0",
      "name": "NanoCast 0.2.0",
      "draft": false,
      "prerelease": false,
      "created_at": "2026-01-02T03:04:05Z",
      "body": "Fixes \"quotes\" and \u0041 [nested, {object}]\n",
      "reactions": {"total_count": 0, "eyes": 0},
      "assets": [
        {
          "url": "https://api.github.com/repos/SergioJuniorCE/nanocast/releases/assets/1",
          "id": 1,
          "name": "nanocast-v0.2.0-x64.zip.sha256",
          "label": null,
          "uploader": {"login": "github-actions[bot]", "id": 41898282},
          "size": 88,
          "browser_download_url": "https://github.com/SergioJuniorCE/nanocast/releases/download/v0.2.0/nanocast-v0.2.0-x64.zip.sha256"
        },
        {
          "name": "nanocast-v0.2.0-arm64.zip",
          "size": 200,
          "browser_download_url": "https://example.invalid/arm64.zip"
        },
        {
          "name": "nanocast-v0.2.0-x64.zip",
          "size": 1500000,
          "browser_download_url": "https://github.com/SergioJuniorCE/nanocast/releases/download/v0.2.0/nanocast-v0.2.0-x64.zip"
        }
      ],
      "tarball_url": "https://api.github.com/repos/SergioJuniorCE/nanocast/tarball/v0.2.0"
    })JSON";
    Release r = mustParse(fixture);
    assert(r.tag == L"v0.2.0");
    assert(r.version == *parseVersion(L"0.2.0"));
    assert(r.versionText == L"0.2.0");
    assert(r.htmlUrl == L"https://github.com/SergioJuniorCE/nanocast/releases/tag/v0.2.0");
    assert(r.assetName == L"nanocast-v0.2.0-x64.zip");
    assert(r.assetUrl ==
           L"https://github.com/SergioJuniorCE/nanocast/releases/download/v0.2.0/nanocast-v0.2.0-x64.zip");
    assert(r.assetSize == 1500000);
    assert(r.checksumUrl ==
           L"https://github.com/SergioJuniorCE/nanocast/releases/download/v0.2.0/nanocast-v0.2.0-x64.zip.sha256");
    assert(isNewer(r, *parseVersion(L"0.1.9")));
    assert(!isNewer(r, *parseVersion(L"0.2.0")));
    assert(!isNewer(r, *parseVersion(L"0.3.0")));

    // Asset selection falls back to the first zip (never the .sha256) and leaves checksumUrl empty.
    Release fallback = mustParse(
        L"{\"tag_name\":\"v1.0.0\",\"assets\":["
        L"{\"name\":\"nanocast-v1.0.0-x64.zip.sha256\",\"size\":64,\"browser_download_url\":\"https://x/y.sha256\"},"
        L"{\"name\":\"NanoCast-OTHER.zip\",\"size\":10,\"browser_download_url\":\"https://x/other.zip\"}]}"
        L"}");
    assert(fallback.assetName == L"NanoCast-OTHER.zip");
    assert(fallback.checksumUrl.empty());
    assert(fallback.assetSize == 10);
    assert(releasePage(fallback) == kReleasePage);
    assert(parseReleaseJson(L"") == std::nullopt);

    // MSI installs pick the release's .msi; portable copies still pick the .zip when both exist.
    const std::wstring bothAssets = std::wstring(L"{\"tag_name\":\"v1.0.0\",\"assets\":[") +
        L"{\"name\":\"nanocast-v1.0.0-x64.zip.sha256\",\"size\":64,\"browser_download_url\":\"https://x/z.sha256\"},"
        L"{\"name\":\"nanocast-v1.0.0-x64.zip\",\"size\":100,\"browser_download_url\":\"https://x/z.zip\"},"
        L"{\"name\":\"nanocast-v1.0.0-x64.msi.sha256\",\"size\":64,\"browser_download_url\":\"https://x/m.msi.sha256\"},"
        L"{\"name\":\"nanocast-v1.0.0-x64.msi\",\"size\":200,\"browser_download_url\":\"https://x/m.msi\"}"
        L"]}";
    Release portable = mustParse(bothAssets);
    assert(portable.assetName == L"nanocast-v1.0.0-x64.zip");
    assert(portable.checksumUrl == L"https://x/z.sha256");
    assert(portable.assetSize == 100);
    auto msi = parseReleaseJson(bothAssets, true);
    assert(msi);
    assert(msi->assetName == L"nanocast-v1.0.0-x64.msi");
    assert(msi->assetUrl == L"https://x/m.msi");
    assert(msi->checksumUrl == L"https://x/m.msi.sha256");
    assert(msi->assetSize == 200);
    // MSI installs never fall back to the zip asset.
    assert(!parseReleaseJson(
        L"{\"tag_name\":\"v1.0.0\",\"assets\":["
        L"{\"name\":\"nanocast-v1.0.0-x64.zip\",\"size\":1,\"browser_download_url\":\"https://x/y.zip\"}]}",
        true));
    auto fallbackMsi = parseReleaseJson(
        std::wstring(L"{\"tag_name\":\"v1.0.0\",\"assets\":["
                     L"{\"name\":\"NanoCast-OTHER.MSI\",\"size\":10,\"browser_download_url\":\"https://x/o.msi\"}]}"),
        true);
    assert(fallbackMsi && fallbackMsi->assetName == L"NanoCast-OTHER.MSI");
    assert(fallbackMsi->checksumUrl.empty());

    // MSI install detection: exe must be under <LOCALAPPDATA>\Programs\NanoCast.
    const std::wstring local = L"C:\\Users\\me\\AppData\\Local";
    assert(isMsiInstall(local + L"\\Programs\\NanoCast\\nanocast.exe", local));
    assert(isMsiInstall(L"C:\\USERS\\ME\\appdata\\local\\PROGRAMS\\nanocast\\NANOCAST.EXE", local + L"\\"));
    assert(!isMsiInstall(local + L"\\Programs\\NanoCast2\\nanocast.exe", local));
    assert(!isMsiInstall(local + L"\\Programs\\Other\\nanocast.exe", local));
    assert(!isMsiInstall(L"C:\\Portable\\nanocast.exe", local));
    assert(!isMsiInstall(L"", local));
    assert(!isMsiInstall(local + L"\\Programs\\NanoCast\\nanocast.exe", L""));

    // Hands-off automatic updates: balloon wording, staged marker gating, and no duplicate installs.
    assert(autoMsiBalloonText(L"0.2.0") == L"Version 0.2.0 is ready and will install when NanoCast quits.");
    assert(autoPortableBalloonText(L"0.2.0") ==
           L"Version 0.2.0 is installed. The new version starts the next time you open NanoCast, or restart now.");
    auto pending = pendingMsiVersion(L"0.2.0\n", L"0.1.1", true);
    assert(pending && *pending == *parseVersion(L"0.2.0"));
    pending = pendingMsiVersion(L" v0.2.0 ", L"0.1.1", true);
    assert(pending && *pending == *parseVersion(L"0.2.0"));
    assert(!pendingMsiVersion(L"0.2.0", L"0.1.1", false));  // MSI file is gone
    assert(!pendingMsiVersion(L"0.1.1", L"0.1.1", true));   // already running it: never loop
    assert(!pendingMsiVersion(L"0.1.0", L"0.1.1", true));   // stale marker
    assert(!pendingMsiVersion(L"", L"0.1.1", true));
    assert(!pendingMsiVersion(L"junk", L"0.1.1", true));
    assert(!pendingMsiVersion(L"0.2.0", L"junk", true));
    assert(!releaseAlreadyStaged(L"", true, r));
    assert(!releaseAlreadyStaged(L"", false, r));
    assert(releaseAlreadyStaged(L"0.2.0", true, r));
    assert(releaseAlreadyStaged(L"0.3.0", true, r));
    assert(!releaseAlreadyStaged(L"0.1.9", true, r));
    assert(releaseAlreadyStaged(L"0.1.9", false, r));  // portable never swaps twice in one process
    assert(releaseAlreadyStaged(L"0.2.0", false, r));
    assert(!releaseAlreadyStaged(L"junk", true, r));
    assert(releaseAlreadyStaged(L"junk", false, r));
    assert(stagedMsiPath(L"C:\\x\\update") == L"C:\\x\\update\\download.msi");
    assert(pendingMsiMarkerPath(L"C:\\x\\update") == L"C:\\x\\update\\pending-msi.txt");
    assert(stagedMsiPath(L"").empty());

    // Unusable releases: draft, prerelease, beta tag, bad tag, no zip, malformed JSON.
    auto withTag = [](const wchar_t* tag, const wchar_t* flags, const wchar_t* assets) {
        return std::wstring(L"{\"tag_name\":\"") + tag + L"\"," + flags + L",\"assets\":" + assets + L"}";
    };
    const wchar_t* oneZip =
        L"[{\"name\":\"nanocast-v1.0.0-x64.zip\",\"size\":1,\"browser_download_url\":\"https://x/y.zip\"}]";
    assert(parseReleaseJson(withTag(L"v1.0.0", L"\"draft\":true,\"prerelease\":false", oneZip)) == std::nullopt);
    assert(parseReleaseJson(withTag(L"v1.0.0", L"\"draft\":false,\"prerelease\":true", oneZip)) == std::nullopt);
    assert(parseReleaseJson(withTag(L"v1.0.0-beta.1", L"\"draft\":false,\"prerelease\":false", oneZip)) == std::nullopt);
    assert(parseReleaseJson(withTag(L"not-a-version", L"\"draft\":false,\"prerelease\":false", oneZip)) == std::nullopt);
    assert(parseReleaseJson(withTag(L"v1.0.0", L"\"draft\":false,\"prerelease\":false",
                                    L"[{\"name\":\"checksums.txt\",\"size\":64,"
                                    L"\"browser_download_url\":\"https://x/s\"}]")) == std::nullopt);
    assert(parseReleaseJson(L"{\"tag_name\":\"v1.0.0\",\"assets\":[") == std::nullopt);
    assert(parseReleaseJson(L"{\"tag_name\":\"v1.0.0\" \"assets\":[]}") == std::nullopt);
    assert(parseReleaseJson(L"[]") == std::nullopt);

    // Missing flags default to usable, as GitHub always sends them false for a stable release.
    Release defaults = mustParse(withTag(L"v1.0.0", L"\"x\":null", oneZip));
    assert(defaults.versionText == L"1.0.0");

    std::puts("updates_test: all passed");
}
