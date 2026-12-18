package main

import (
	"crypto/sha256"
	"encoding/hex"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestUpdateVersionParseAndCompare(t *testing.T) {
	v010, ok := updParseVersion("v0.1.0")
	if !ok || v010.major != 0 || v010.minor != 1 || v010.patch != 0 || updIsPrerelease(v010) {
		t.Errorf("v0.1.0 = %+v %v", v010, ok)
	}
	if got := updVersionString(v010); got != "0.1.0" {
		t.Errorf("versionString = %q", got)
	}
	v120, ok := updParseVersion("  1.2.3  ")
	if !ok || updVersionString(v120) != "1.2.3" {
		t.Errorf("1.2.3 = %+v %v", v120, ok)
	}
	beta, ok := updParseVersion("v1.2.3-beta.4")
	if !ok || !updIsPrerelease(beta) || beta.beta != 4 || updVersionString(beta) != "1.2.3-beta.4" {
		t.Errorf("beta = %+v %v", beta, ok)
	}
	if b0, ok := updParseVersion("1.2.3-beta.0"); !ok || b0.beta != 0 {
		t.Errorf("beta.0 = %+v %v", b0, ok)
	}
	for _, bad := range []string{"", "   ", "v1.2", "v1.2.3.4", "v1..3", "v-1.2.3", "v+1.2.3", "v1.2.x",
		"v1.2.3-rc.1", "v1.2.3-beta", "v1.2.3-beta.x", "v1.2.3-beta.1.2", "v2147483648.0.0"} {
		if _, ok := updParseVersion(bad); ok {
			t.Errorf("accepted %q", bad)
		}
	}
	if v, ok := updParseVersion("2147483647.0.0"); !ok || v.major != 2147483647 {
		t.Errorf("max int version rejected")
	}
	less := func(a, b string) bool {
		va, _ := updParseVersion(a)
		vb, _ := updParseVersion(b)
		return updVersionLess(va, vb)
	}
	if !less("0.1.0", "0.2.0") || !less("0.2.0", "0.10.0") || !less("1.0.0", "1.0.1") ||
		!less("1.0.0-beta.2", "1.0.0-beta.10") || !less("1.0.0-beta.10", "1.0.0") {
		t.Error("version ordering")
	}
	if less("1.0.0", "1.0.0") || less("0.2.0", "0.1.9") {
		t.Error("version ordering false positives")
	}
	a, _ := updParseVersion("1.0.0")
	b, _ := updParseVersion("v1.0.0")
	if !updVersionEqual(a, b) {
		t.Error("v prefix equality")
	}
}

func TestUpdateSettingsScheduleChecksum(t *testing.T) {
	for _, s := range []string{"1", " on ", "TRUE", "Yes"} {
		if !updSettingEnabled(s) {
			t.Errorf("settingEnabled(%q) false", s)
		}
	}
	for _, s := range []string{"", "0", "off", "false", "maybe"} {
		if updSettingEnabled(s) {
			t.Errorf("settingEnabled(%q) true", s)
		}
	}
	const hour = int64(3600)
	if !updCheckDue(0, 1000000) || !updCheckDue(-5, 1000000) || !updCheckDue(1000000+12*hour, 1000000) ||
		!updCheckDue(1000000, 1000000+12*hour) || !updCheckDue(1000000, 1000000+12*hour+1) ||
		updCheckDue(1000000, 1000000+12*hour-1) || updCheckDue(1000000, 1000000) {
		t.Error("checkDue")
	}
	if updParseUnixTime(" 1700000000\r\n") != 1700000000 || updParseUnixTime("") != 0 ||
		updParseUnixTime("-1") != 0 || updParseUnixTime("12abc") != 0 {
		t.Error("parseUnixTime")
	}
	digest, ok := updParseChecksum("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  nanocast-v0.2.0-x64.zip\r\n")
	if !ok || digest[0] != 0xba || digest[1] != 0x78 || digest[12] != 0x5d || digest[16] != 0xb0 || digest[31] != 0xad {
		t.Errorf("checksum parse = %x %v", digest, ok)
	}
	if _, ok := updParseChecksum("\n\n  BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD\n" +
		"0000000000000000000000000000000000000000000000000000000000000000  other.zip"); !ok {
		t.Error("leading blanks/uppercase")
	}
	for _, bad := range []string{
		"", "ba7816bf",
		"zz7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  f.zip",
		"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad0  f.zip",
	} {
		if _, ok := updParseChecksum(bad); ok {
			t.Errorf("accepted checksum %q", bad)
		}
	}
}

const updTestFixture = `{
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
      "name": "nanocast-setup-0.2.0-amd64.exe.sha256",
      "label": null,
      "size": 88,
      "browser_download_url": "https://github.com/SergioJuniorCE/nanocast/releases/download/v0.2.0/nanocast-setup-0.2.0-amd64.exe.sha256"
    },
    {
      "name": "nanocast-setup-0.2.0-amd64.exe",
      "size": 1500000,
      "browser_download_url": "https://github.com/SergioJuniorCE/nanocast/releases/download/v0.2.0/nanocast-setup-0.2.0-amd64.exe"
    },
    {
      "name": "nanocast-0.2.0-amd64.exe.sha256",
      "size": 88,
      "browser_download_url": "https://github.com/SergioJuniorCE/nanocast/releases/download/v0.2.0/nanocast-0.2.0-amd64.exe.sha256"
    },
    {
      "name": "nanocast-0.2.0-amd64.exe",
      "size": 900000,
      "browser_download_url": "https://github.com/SergioJuniorCE/nanocast/releases/download/v0.2.0/nanocast-0.2.0-amd64.exe"
    }
  ],
  "tarball_url": "https://api.github.com/repos/SergioJuniorCE/nanocast/tarball/v0.2.0"
}`

func mustParseRelease(t *testing.T, json string, installer bool) updRelease {
	t.Helper()
	r, ok := updParseReleaseJSON(json, installer)
	if !ok {
		t.Fatalf("parse release failed")
	}
	return r
}

func TestUpdateReleaseJSON(t *testing.T) {
	r := mustParseRelease(t, updTestFixture, false)
	if r.tag != "v0.2.0" || !updVersionEqual(r.version, updStableVersion(0, 2, 0)) || r.versionText != "0.2.0" {
		t.Errorf("release fields = %+v", r)
	}
	if r.htmlURL != "https://github.com/SergioJuniorCE/nanocast/releases/tag/v0.2.0" {
		t.Errorf("html = %q", r.htmlURL)
	}
	if r.assetName != "nanocast-0.2.0-amd64.exe" ||
		r.assetURL != "https://github.com/SergioJuniorCE/nanocast/releases/download/v0.2.0/nanocast-0.2.0-amd64.exe" ||
		r.assetSize != 900000 {
		t.Errorf("portable asset = %+v", r)
	}
	if r.checksumURL != "https://github.com/SergioJuniorCE/nanocast/releases/download/v0.2.0/nanocast-0.2.0-amd64.exe.sha256" {
		t.Errorf("checksum = %q", r.checksumURL)
	}
	if !updIsNewer(&r, updStableVersion(0, 1, 9)) || updIsNewer(&r, updStableVersion(0, 2, 0)) ||
		updIsNewer(&r, updStableVersion(0, 3, 0)) {
		t.Error("isNewer")
	}
	inst := mustParseRelease(t, updTestFixture, true)
	if inst.assetName != "nanocast-setup-0.2.0-amd64.exe" ||
		inst.checksumURL != "https://github.com/SergioJuniorCE/nanocast/releases/download/v0.2.0/nanocast-setup-0.2.0-amd64.exe.sha256" ||
		inst.assetSize != 1500000 {
		t.Errorf("installer asset = %+v", inst)
	}

	// Asset selection fallback never picks a .sha256, and leaves checksumUrl empty.
	fallback := mustParseRelease(t, `{"tag_name":"v1.0.0","assets":[`+
		`{"name":"nanocast-v1.0.0-x64.zip.sha256","size":64,"browser_download_url":"https://x/y.sha256"},`+
		`{"name":"NanoCast-OTHER.zip","size":10,"browser_download_url":"https://x/other.zip"}]}`, false)
	if fallback.assetName != "NanoCast-OTHER.zip" || fallback.checksumURL != "" || fallback.assetSize != 10 {
		t.Errorf("fallback = %+v", fallback)
	}
	if updReleasePage(&fallback) != updReleasePageURL {
		t.Error("release page fallback")
	}
	if _, ok := updParseReleaseJSON("", false); ok {
		t.Error("empty release accepted")
	}

	// Legacy zip/MSI releases still parse for older installs.
	bothAssets := `{"tag_name":"v1.0.0","assets":[` +
		`{"name":"nanocast-v1.0.0-x64.zip.sha256","size":64,"browser_download_url":"https://x/z.sha256"},` +
		`{"name":"nanocast-v1.0.0-x64.zip","size":100,"browser_download_url":"https://x/z.zip"},` +
		`{"name":"nanocast-v1.0.0-x64.msi.sha256","size":64,"browser_download_url":"https://x/m.msi.sha256"},` +
		`{"name":"nanocast-v1.0.0-x64.msi","size":200,"browser_download_url":"https://x/m.msi"}]}`
	portable := mustParseRelease(t, bothAssets, false)
	if portable.assetName != "nanocast-v1.0.0-x64.zip" || portable.checksumURL != "https://x/z.sha256" {
		t.Errorf("legacy portable = %+v", portable)
	}
	msi, ok := updParseReleaseJSON(bothAssets, true)
	if !ok || msi.assetName != "nanocast-v1.0.0-x64.msi" || msi.assetURL != "https://x/m.msi" ||
		msi.checksumURL != "https://x/m.msi.sha256" {
		t.Errorf("legacy msi = %+v %v", msi, ok)
	}
	if _, ok := updParseReleaseJSON(`{"tag_name":"v1.0.0","assets":[`+
		`{"name":"nanocast-v1.0.0-x64.zip","size":1,"browser_download_url":"https://x/y.zip"}]}`, true); ok {
		t.Error("installer mode fell back to zip")
	}

	// Unusable releases.
	withTag := func(tag, flags, assets string) string {
		return `{"tag_name":"` + tag + `",` + flags + `,"assets":` + assets + `}`
	}
	oneExe := `[{"name":"nanocast-1.0.0-amd64.exe","size":1,"browser_download_url":"https://x/y.exe"}]`
	if _, ok := updParseReleaseJSON(withTag("v1.0.0", `"draft":true,"prerelease":false`, oneExe), false); ok {
		t.Error("draft accepted")
	}
	if _, ok := updParseReleaseJSON(withTag("v1.0.0", `"draft":false,"prerelease":true`, oneExe), false); ok {
		t.Error("prerelease accepted")
	}
	if _, ok := updParseReleaseJSON(withTag("v1.0.0-beta.1", `"draft":false,"prerelease":false`, oneExe), false); ok {
		t.Error("beta tag accepted")
	}
	if _, ok := updParseReleaseJSON(withTag("not-a-version", `"draft":false,"prerelease":false`, oneExe), false); ok {
		t.Error("bad tag accepted")
	}
	if _, ok := updParseReleaseJSON(withTag("v1.0.0", `"draft":false,"prerelease":false`,
		`[{"name":"checksums.txt","size":64,"browser_download_url":"https://x/s"}]`), false); ok {
		t.Error("release without exe/zip accepted")
	}
	for _, bad := range []string{`{"tag_name":"v1.0.0","assets":[`, `{"tag_name":"v1.0.0" "assets":[]}`, `[]`} {
		if _, ok := updParseReleaseJSON(bad, false); ok {
			t.Errorf("malformed JSON accepted: %s", bad)
		}
	}
	defaults := mustParseRelease(t, withTag("v1.0.0", `"x":null`, oneExe), false)
	if defaults.versionText != "1.0.0" {
		t.Errorf("defaults = %+v", defaults)
	}
}

// The release workflow publishes the MyGo NSIS installer and a portable
// executable (plus a portable zip for manual downloads); the updater must pick
// those exact asset names and their .sha256 checksum sidecars.
func TestUpdateReleaseWorkflowAssets(t *testing.T) {
	releaseJSON := `{
  "tag_name": "v0.2.0",
  "draft": false,
  "prerelease": false,
  "assets": [
    {"name": "nanocast-setup-0.2.0-amd64.exe.sha256", "size": 88, "browser_download_url": "https://x/nanocast-setup-0.2.0-amd64.exe.sha256"},
    {"name": "nanocast-setup-0.2.0-amd64.exe", "size": 1500000, "browser_download_url": "https://x/nanocast-setup-0.2.0-amd64.exe"},
    {"name": "nanocast-0.2.0-amd64.exe.sha256", "size": 88, "browser_download_url": "https://x/nanocast-0.2.0-amd64.exe.sha256"},
    {"name": "nanocast-0.2.0-amd64.exe", "size": 900000, "browser_download_url": "https://x/nanocast-0.2.0-amd64.exe"},
    {"name": "nanocast-v0.2.0-x64.zip.sha256", "size": 88, "browser_download_url": "https://x/nanocast-v0.2.0-x64.zip.sha256"},
    {"name": "nanocast-v0.2.0-x64.zip", "size": 1000000, "browser_download_url": "https://x/nanocast-v0.2.0-x64.zip"}
  ]
}`
	installer := mustParseRelease(t, releaseJSON, true)
	if installer.assetName != "nanocast-setup-0.2.0-amd64.exe" ||
		installer.assetURL != "https://x/nanocast-setup-0.2.0-amd64.exe" ||
		installer.checksumURL != "https://x/nanocast-setup-0.2.0-amd64.exe.sha256" {
		t.Errorf("installer asset = %+v", installer)
	}
	portable := mustParseRelease(t, releaseJSON, false)
	if portable.assetName != "nanocast-0.2.0-amd64.exe" ||
		portable.assetURL != "https://x/nanocast-0.2.0-amd64.exe" ||
		portable.checksumURL != "https://x/nanocast-0.2.0-amd64.exe.sha256" {
		t.Errorf("portable asset = %+v", portable)
	}

	if got := updPickAsset([]updRawAsset{
		{name: "nanocast-v0.2.0-x64.zip", url: "https://x/zip"},
	}, "v0.2.0", "0.2.0", false); got == nil || got.name != "nanocast-v0.2.0-x64.zip" {
		t.Errorf("portable zip pick = %+v", got)
	}
}

func TestUpdateInstallDetectionAndStaging(t *testing.T) {
	local := `C:\Users\me\AppData\Local`
	if !updIsInstall(local+`\Programs\NanoCast\nanocast.exe`, local) ||
		!updIsInstall(`C:\USERS\ME\appdata\local\PROGRAMS\nanocast\NANOCAST.EXE`, local+`\`) {
		t.Error("install detection false negative")
	}
	for _, exe := range []string{local + `\Programs\NanoCast2\nanocast.exe`, local + `\Programs\Other\nanocast.exe`,
		`C:\Portable\nanocast.exe`, ""} {
		if updIsInstall(exe, local) {
			t.Errorf("install detection false positive: %q", exe)
		}
	}
	if updIsInstall(local+`\Programs\NanoCast\nanocast.exe`, "") {
		t.Error("empty localAppData accepted")
	}
	if got := updAutoInstallerBalloonText("0.2.0"); got != "Version 0.2.0 is ready and will install when NanoCast quits." {
		t.Errorf("balloon = %q", got)
	}
	if got := updAutoPortableBalloonText("0.2.0"); got != "Version 0.2.0 is installed. The new version starts the next time you open NanoCast, or restart now." {
		t.Errorf("portable balloon = %q", got)
	}
	if v, ok := updPendingInstallerVersion("0.2.0\n", "0.1.1", true); !ok || v != updStableVersion(0, 2, 0) {
		t.Error("pending marker")
	}
	if v, ok := updPendingInstallerVersion(" v0.2.0 ", "0.1.1", true); !ok || v != updStableVersion(0, 2, 0) {
		t.Error("pending marker v")
	}
	for _, c := range []struct {
		marker, running string
		exists          bool
	}{
		{"0.2.0", "0.1.1", false}, {"0.1.1", "0.1.1", true}, {"0.1.0", "0.1.1", true},
		{"", "0.1.1", true}, {"junk", "0.1.1", true}, {"0.2.0", "junk", true},
	} {
		if _, ok := updPendingInstallerVersion(c.marker, c.running, c.exists); ok {
			t.Errorf("pending accepted %+v", c)
		}
	}
	r := mustParseRelease(t, updTestFixture, true)
	if updReleaseAlreadyStaged("", true, &r) || updReleaseAlreadyStaged("", false, &r) ||
		!updReleaseAlreadyStaged("0.2.0", true, &r) || !updReleaseAlreadyStaged("0.3.0", true, &r) ||
		updReleaseAlreadyStaged("0.1.9", true, &r) || !updReleaseAlreadyStaged("0.1.9", false, &r) ||
		!updReleaseAlreadyStaged("junk", false, &r) || updReleaseAlreadyStaged("junk", true, &r) {
		t.Error("releaseAlreadyStaged")
	}
	if updStagedInstallerPath(`C:\x\update`) != filepath.Join(`C:\x\update`, "download-setup.exe") ||
		updPendingInstallerMarkerPath(`C:\x\update`) != filepath.Join(`C:\x\update`, "pending-installer.txt") ||
		updStagedInstallerPath("") != "" {
		t.Error("staged paths")
	}
}

func TestUpdatePortableSwap(t *testing.T) {
	root := t.TempDir()
	exe := filepath.Join(root, "NanoCast.exe")
	if err := os.WriteFile(exe, []byte("old"), 0o644); err != nil {
		t.Fatal(err)
	}
	newExe := filepath.Join(root, "new.tmp")
	if err := os.WriteFile(newExe, []byte("new"), 0o644); err != nil {
		t.Fatal(err)
	}
	var errText string
	if !updInstallStagedPortable(exe, newExe, &errText) {
		t.Fatalf("swap failed: %s", errText)
	}
	if got, _ := os.ReadFile(exe); string(got) != "new" {
		t.Errorf("exe = %q", got)
	}
	if got, _ := os.ReadFile(exe + ".old"); string(got) != "old" {
		t.Errorf(".old = %q", got)
	}
	updRemoveOldExe(exe)
	if updFileExists(exe + ".old") {
		t.Error(".old not removed")
	}

	// Failure to place the new exe restores the old one and leaves no .old.
	if err := os.WriteFile(exe, []byte("old2"), 0o644); err != nil {
		t.Fatal(err)
	}
	if updInstallStagedPortable(exe, filepath.Join(root, "missing.exe"), &errText) {
		t.Error("swap with missing new exe succeeded")
	}
	if got, _ := os.ReadFile(exe); string(got) != "old2" {
		t.Errorf("exe after rollback = %q", got)
	}
	if updFileExists(exe + ".old") {
		t.Error(".old left after rollback")
	}
	if errText == "" || !strings.Contains(errText, "Could not replace NanoCast") {
		t.Errorf("error text = %q", errText)
	}

	// updSwapPortable stages beside the exe and swaps.
	srcDir := t.TempDir()
	src := filepath.Join(srcDir, "downloaded.exe")
	if err := os.WriteFile(src, []byte("new3"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(exe, []byte("old3"), 0o644); err != nil {
		t.Fatal(err)
	}
	needsPage := false
	if !updSwapPortable(src, exe, &errText, &needsPage) || needsPage {
		t.Fatalf("swapPortable failed: %s page=%v", errText, needsPage)
	}
	if got, _ := os.ReadFile(exe); string(got) != "new3" {
		t.Errorf("exe after swapPortable = %q", got)
	}
	entries, _ := os.ReadDir(root)
	for _, e := range entries {
		if strings.HasPrefix(e.Name(), "ncu") {
			t.Errorf("leftover temp file %s", e.Name())
		}
	}
}

func TestUpdateDownloadVerified(t *testing.T) {
	content := []byte("abc")
	sum := sha256.Sum256(content)
	hexSum := strings.ToLower(hex.EncodeToString(sum[:]))
	oldGet, oldDownload := updHTTPGetBody, updHTTPDownload
	defer func() { updHTTPGetBody, updHTTPDownload = oldGet, oldDownload }()

	updHTTPGetBody = func(url string, headers map[string]string, maxBytes int64) (string, bool) {
		return hexSum + "  nanocast-0.2.0-amd64.exe\n", true
	}
	updHTTPDownload = func(url, destPath string) bool {
		return os.WriteFile(destPath, content, 0o644) == nil
	}
	release := updRelease{assetURL: "https://example.invalid/exe", checksumURL: "https://example.invalid/sha"}
	dir := t.TempDir()
	dest := filepath.Join(dir, "update.exe")
	var errText string
	if !updDownloadVerified(&release, dest, &errText) {
		t.Fatalf("downloadVerified failed: %s", errText)
	}
	if got, _ := os.ReadFile(dest); string(got) != "abc" {
		t.Errorf("downloaded = %q", got)
	}
	if got, ok := updSha256File(dest); !ok || strings.ToLower(hex.EncodeToString(got[:])) != hexSum {
		t.Error("sha256File")
	}

	// Checksum mismatch discards the download.
	updHTTPGetBody = func(url string, headers map[string]string, maxBytes int64) (string, bool) {
		return strings.Repeat("0", 64) + "  nanocast-0.2.0-amd64.exe\n", true
	}
	if updDownloadVerified(&release, dest, &errText) {
		t.Error("mismatched checksum accepted")
	}
	if updFileExists(dest) {
		t.Error("bad download not discarded")
	}
	if !strings.Contains(errText, "SHA-256 checksum") {
		t.Errorf("mismatch error = %q", errText)
	}

	// Missing checksum asset.
	updHTTPGetBody = func(url string, headers map[string]string, maxBytes int64) (string, bool) { return "", false }
	noChecksum := updRelease{assetURL: "https://example.invalid/exe"}
	if updDownloadVerified(&noChecksum, dest, &errText) || !strings.Contains(errText, "no SHA-256 checksum") {
		t.Errorf("no checksum: %v %q", false, errText)
	}
	// Unreadable checksum body.
	updHTTPGetBody = func(url string, headers map[string]string, maxBytes int64) (string, bool) {
		return "not-a-checksum", true
	}
	if updDownloadVerified(&release, dest, &errText) || !strings.Contains(errText, "checksum file could not be read") {
		t.Errorf("bad checksum body = %q", errText)
	}
}
