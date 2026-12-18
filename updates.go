package main

// Update checking and installation from GitHub Releases, adapted from the C++
// updates.h to MyGo's release artifacts: the NSIS installer
// (nanocast-setup-<version>-amd64.exe) for installed copies and the portable
// executable (nanocast-<version>-amd64.exe), with the release workflow's
// portable zip and legacy zip/MSI names kept as fallbacks for older releases.

import (
	"archive/zip"
	"crypto/sha256"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"
)

const (
	updAPIURL            = "https://api.github.com/repos/SergioJuniorCE/nanocast/releases/latest"
	updReleasePageURL    = "https://github.com/SergioJuniorCE/nanocast/releases"
	updUserAgent         = "NanoCast-Windows"
	updCheckInterval     = 12 * 60 * 60
	updCheckFileName     = "update-check.txt"
	updGitHubHeadersKey  = "Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n"
	updUpdateReadyTitle  = "NanoCast update ready"
	updInstallerFileName = "download-setup.exe"
	updInstallerMarker   = "pending-installer.txt"
	updLegacyMsiFileName = "download.msi"
	updLegacyMsiMarker   = "pending-msi.txt"
)

// ---- Version ----

type updVersion struct {
	major, minor, patch int
	beta                int // -1 for a stable release
}

func updStableVersion(major, minor, patch int) updVersion {
	return updVersion{major: major, minor: minor, patch: patch, beta: -1}
}

func updIsPrerelease(v updVersion) bool { return v.beta >= 0 }

func updVersionEqual(a, b updVersion) bool {
	return a.major == b.major && a.minor == b.minor && a.patch == b.patch && a.beta == b.beta
}

func updVersionLess(a, b updVersion) bool {
	if a.major != b.major {
		return a.major < b.major
	}
	if a.minor != b.minor {
		return a.minor < b.minor
	}
	if a.patch != b.patch {
		return a.patch < b.patch
	}
	if a.beta < 0 && b.beta < 0 {
		return false
	}
	if a.beta >= 0 && b.beta < 0 {
		return true
	}
	if a.beta < 0 {
		return false
	}
	return a.beta < b.beta
}

func updVersionString(v updVersion) string {
	s := fmt.Sprintf("%d.%d.%d", v.major, v.minor, v.patch)
	if v.beta >= 0 {
		s += fmt.Sprintf("-beta.%d", v.beta)
	}
	return s
}

func updParseNumber(text string) (int, bool) {
	if text == "" {
		return 0, false
	}
	value := 0
	for _, c := range text {
		if c < '0' || c > '9' {
			return 0, false
		}
		digit := int(c - '0')
		if value > (2147483647-digit)/10 {
			return 0, false
		}
		value = value*10 + digit
	}
	return value, true
}

func updParseVersion(text string) (updVersion, bool) {
	text = strings.TrimFunc(text, unicode.IsSpace)
	if strings.HasPrefix(text, "v") {
		text = text[1:]
	}
	dash := strings.IndexByte(text, '-')
	base := text
	suffixText := ""
	if dash >= 0 {
		base = text[:dash]
		suffixText = text[dash+1:]
	}
	fields := strings.Split(base, ".")
	if len(fields) != 3 {
		return updVersion{}, false
	}
	major, ok1 := updParseNumber(fields[0])
	minor, ok2 := updParseNumber(fields[1])
	patch, ok3 := updParseNumber(fields[2])
	if !ok1 || !ok2 || !ok3 {
		return updVersion{}, false
	}
	v := updVersion{major: major, minor: minor, patch: patch, beta: -1}
	if dash >= 0 {
		suffix := strings.Split(suffixText, ".")
		if len(suffix) != 2 || suffix[0] != "beta" {
			return updVersion{}, false
		}
		beta, ok := updParseNumber(suffix[1])
		if !ok {
			return updVersion{}, false
		}
		v.beta = beta
	}
	return v, true
}

// ---- Settings, schedule and checksum ----

func updSettingEnabled(value string) bool {
	v := strings.ToLower(strings.TrimSpace(value))
	return v == "1" || v == "on" || v == "true" || v == "yes"
}

func updCheckDue(lastCheckedUnix, nowUnix int64) bool {
	if lastCheckedUnix <= 0 {
		return true
	}
	if lastCheckedUnix > nowUnix {
		return true
	}
	return nowUnix-lastCheckedUnix >= updCheckInterval
}

func updParseUnixTime(text string) int64 {
	text = strings.TrimSpace(text)
	if text == "" {
		return 0
	}
	var value int64
	for _, c := range text {
		if c < '0' || c > '9' {
			return 0
		}
		digit := int64(c - '0')
		if value > (9223372036854775807-digit)/10 {
			return 0
		}
		value = value*10 + digit
	}
	return value
}

func updHexDigit(c byte) int {
	switch {
	case c >= '0' && c <= '9':
		return int(c - '0')
	case c >= 'a' && c <= 'f':
		return int(c-'a') + 10
	case c >= 'A' && c <= 'F':
		return int(c-'A') + 10
	}
	return -1
}

// First whitespace-separated line token: 64 hex digits, then whitespace or end.
func updParseChecksum(text string) ([32]byte, bool) {
	var digest [32]byte
	i := 0
	for i < len(text) {
		r, size := decodeRuneInString(text[i:])
		if !unicode.IsSpace(r) {
			break
		}
		i += size
	}
	for k := 0; k < 64; k++ {
		if i >= len(text) {
			return digest, false
		}
		d := updHexDigit(text[i])
		i++
		if d < 0 {
			return digest, false
		}
		if k%2 == 0 {
			digest[k/2] = byte(d << 4)
		} else {
			digest[k/2] |= byte(d)
		}
	}
	if i < len(text) {
		r, _ := decodeRuneInString(text[i:])
		if !unicode.IsSpace(r) {
			return digest, false
		}
	}
	return digest, true
}

func decodeRuneInString(s string) (rune, int) {
	return utf8.DecodeRuneInString(s)
}

// ---- Release JSON ----

type updRawAsset struct {
	name string
	url  string
	size int64
}

type updRelease struct {
	version     updVersion
	versionText string
	tag         string
	htmlURL     string
	assetName   string
	assetURL    string
	checksumURL string
	assetSize   int64
}

func updReleasePage(release *updRelease) string {
	if release.htmlURL == "" {
		return updReleasePageURL
	}
	return release.htmlURL
}

func updIsNewer(release *updRelease, running updVersion) bool {
	return updVersionLess(running, release.version)
}

func updEndsWithIgnoreCase(s, suffix string) bool {
	return len(s) >= len(suffix) && strings.EqualFold(s[len(s)-len(suffix):], suffix)
}

func updPickAsset(assets []updRawAsset, tag, versionText string, installer bool) *updRawAsset {
	matches := func(a *updRawAsset, name string) bool { return strings.EqualFold(a.name, name) }
	find := func(names ...string) *updRawAsset {
		for _, want := range names {
			for i := range assets {
				if matches(&assets[i], want) {
					return &assets[i]
				}
			}
		}
		return nil
	}
	if installer {
		if a := find("nanocast-setup-"+versionText+"-amd64.exe", "nanocast-setup-"+tag+"-amd64.exe",
			"nanocast-setup-"+versionText+"-x64.exe", "nanocast-setup-"+tag+"-x64.exe"); a != nil {
			return a
		}
		// Legacy MSI fallback.
		if a := find("nanocast-"+tag+"-x64.msi", "nanocast-"+versionText+"-x64.msi", "nanocast-"+tag+"-amd64.msi",
			"nanocast-"+versionText+"-amd64.msi"); a != nil {
			return a
		}
		for i := range assets {
			name := assets[i].name
			if updEndsWithIgnoreCase(name, ".exe") && strings.Contains(strings.ToLower(name), "setup") &&
				!strings.Contains(strings.ToLower(name), "arm64") {
				return &assets[i]
			}
		}
		for i := range assets {
			if updEndsWithIgnoreCase(assets[i].name, ".msi") {
				return &assets[i]
			}
		}
		return nil
	}
	// Portable copy: MyGo's exe first.
	if a := find("nanocast-"+versionText+"-amd64.exe", "NanoCast-"+versionText+"-amd64.exe",
		"nanocast-"+tag+"-amd64.exe", "NanoCast-"+tag+"-amd64.exe",
		"nanocast-"+versionText+"-x64.exe", "NanoCast-"+versionText+"-x64.exe",
		"nanocast-"+tag+"-x64.exe", "NanoCast-"+tag+"-x64.exe",
		"NanoCast.exe", "nanocast.exe"); a != nil {
		return a
	}
	// Legacy zip fallback for older releases.
	if a := find("nanocast-"+tag+"-x64.zip", "nanocast-"+versionText+"-x64.zip"); a != nil {
		return a
	}
	for i := range assets {
		nameLower := strings.ToLower(assets[i].name)
		if updEndsWithIgnoreCase(nameLower, ".exe") && !strings.Contains(nameLower, "setup") &&
			!strings.Contains(nameLower, "arm64") {
			return &assets[i]
		}
	}
	for i := range assets {
		nameLower := strings.ToLower(assets[i].name)
		if updEndsWithIgnoreCase(nameLower, ".zip") && !strings.Contains(nameLower, "arm64") {
			return &assets[i]
		}
	}
	return nil
}

func updParseReleaseJSON(text string, installer bool) (updRelease, bool) {
	var release updRelease
	root, ok := bkParseJSON([]byte(text))
	if !ok || root.kind != bkJSONObject {
		return release, false
	}
	tag := ""
	htmlURL := ""
	draft, prerelease := false, false
	var assets []updRawAsset
	if v := root.get("tag_name"); v != nil {
		if v.kind != bkJSONString {
			return release, false
		}
		tag = v.str
	}
	if v := root.get("html_url"); v != nil {
		if v.kind != bkJSONString {
			return release, false
		}
		htmlURL = v.str
	}
	if v := root.get("draft"); v != nil {
		if v.kind != bkJSONBool {
			return release, false
		}
		draft = v.b
	}
	if v := root.get("prerelease"); v != nil {
		if v.kind != bkJSONBool {
			return release, false
		}
		prerelease = v.b
	}
	if v := root.get("assets"); v != nil {
		if v.kind != bkJSONArray {
			return release, false
		}
		for i := range v.arr {
			item := &v.arr[i]
			if item.kind != bkJSONObject {
				return release, false
			}
			var asset updRawAsset
			if n := item.get("name"); n != nil {
				if n.kind != bkJSONString {
					return release, false
				}
				asset.name = n.str
			}
			if u := item.get("browser_download_url"); u != nil {
				if u.kind != bkJSONString {
					return release, false
				}
				asset.url = u.str
			}
			if size := item.get("size"); size != nil {
				if size.kind != bkJSONNumber {
					return release, false
				}
				v, ok := size.getInt()
				if !ok {
					return release, false
				}
				asset.size = v
			}
			assets = append(assets, asset)
		}
	}
	version, ok := updParseVersion(tag)
	if !ok || draft || prerelease || updIsPrerelease(version) {
		return release, false
	}
	release.version = version
	release.versionText = updVersionString(version)
	release.tag = tag
	release.htmlURL = htmlURL
	asset := updPickAsset(assets, release.tag, release.versionText, installer)
	if asset == nil || asset.url == "" {
		return release, false
	}
	release.assetName = asset.name
	release.assetURL = asset.url
	release.assetSize = asset.size
	for i := range assets {
		if strings.EqualFold(assets[i].name, asset.name+".sha256") {
			release.checksumURL = assets[i].url
			break
		}
	}
	return release, true
}

// ---- Platform paths and install detection ----

func updIsInstall(exePath, localAppData string) bool {
	if exePath == "" || localAppData == "" {
		return false
	}
	normalize := func(s string) string {
		s = strings.ReplaceAll(s, "/", "\\")
		return strings.ToLower(s)
	}
	root := normalize(localAppData)
	for strings.HasSuffix(root, "\\") {
		root = root[:len(root)-1]
	}
	root += "\\programs\\nanocast\\"
	return strings.HasPrefix(normalize(exePath), root)
}

func updLocalAppData() string { return os.Getenv("LOCALAPPDATA") }

func updUpdateDir(localAppData string) string {
	if localAppData == "" {
		return ""
	}
	return filepath.Join(localAppData, "NanoCast", "update")
}

func updAutoInstallerBalloonText(version string) string {
	return "Version " + version + " is ready and will install when NanoCast quits."
}

func updAutoPortableBalloonText(version string) string {
	return "Version " + version +
		" is installed. The new version starts the next time you open NanoCast, or restart now."
}

func updPendingInstallerVersion(markerText, runningVersionText string, installerExists bool) (updVersion, bool) {
	if !installerExists {
		return updVersion{}, false
	}
	marked, ok1 := updParseVersion(markerText)
	running, ok2 := updParseVersion(runningVersionText)
	if !ok1 || !ok2 || !updVersionLess(running, marked) {
		return updVersion{}, false
	}
	return marked, true
}

func updReleaseAlreadyStaged(stagedVersionText string, installer bool, release *updRelease) bool {
	if stagedVersionText == "" {
		return false
	}
	if !installer {
		return true
	}
	staged, ok := updParseVersion(stagedVersionText)
	return ok && !updVersionLess(staged, release.version)
}

func updStagedInstallerPath(updateDir string) string {
	if updateDir == "" {
		return ""
	}
	return filepath.Join(updateDir, updInstallerFileName)
}

func updPendingInstallerMarkerPath(updateDir string) string {
	if updateDir == "" {
		return ""
	}
	return filepath.Join(updateDir, updInstallerMarker)
}

func updStagedMsiPath(updateDir string) string {
	if updateDir == "" {
		return ""
	}
	return filepath.Join(updateDir, updLegacyMsiFileName)
}

func updPendingMsiMarkerPath(updateDir string) string {
	if updateDir == "" {
		return ""
	}
	return filepath.Join(updateDir, updLegacyMsiMarker)
}

// ---- Files, SHA-256, download and install ----

func updSha256File(path string) ([32]byte, bool) {
	var digest [32]byte
	f, err := os.Open(path)
	if err != nil {
		return digest, false
	}
	defer f.Close()
	h := sha256.New()
	if _, err := io.Copy(h, f); err != nil {
		return digest, false
	}
	copy(digest[:], h.Sum(nil))
	return digest, true
}

func updFolderWritable(dir string) bool {
	if dir == "" {
		return false
	}
	f, err := os.CreateTemp(dir, "tcu*")
	if err != nil {
		return false
	}
	name := f.Name()
	_ = f.Close()
	_ = os.Remove(name)
	return true
}

func updFolderOf(path string) string {
	if path == "" {
		return ""
	}
	return filepath.Dir(path)
}

func updEnsureDir(path string) bool {
	if path == "" {
		return false
	}
	if info, err := os.Stat(path); err == nil {
		return info.IsDir()
	}
	return os.MkdirAll(path, 0o755) == nil
}

func updRemoveTree(dir string) {
	if dir != "" {
		_ = os.RemoveAll(dir)
	}
}

func updReadLastCheck(path string) int64 {
	if path == "" {
		return 0
	}
	data, err := os.ReadFile(path)
	if err != nil {
		return 0
	}
	return updParseUnixTime(string(data))
}

func updWriteLastCheck(path string, unixTime int64) bool {
	if path == "" {
		return false
	}
	return os.WriteFile(path, []byte(fmt.Sprintf("%d", unixTime)), 0o644) == nil
}

func updRemoveOldExe(exePath string) {
	if exePath == "" {
		return
	}
	_ = os.Remove(exePath + ".old")
	folder := updFolderOf(exePath)
	if folder != "" {
		_ = os.Remove(filepath.Join(folder, "nanocast-ext.exe.old"))
	}
}

func updFileExists(path string) bool {
	if path == "" {
		return false
	}
	info, err := os.Stat(path)
	return err == nil && !info.IsDir()
}

func updReadMarker(path string) string {
	if path == "" {
		return ""
	}
	data, err := os.ReadFile(path)
	if err != nil {
		return ""
	}
	return string(data)
}

func updWriteMarker(path, text string) bool {
	if path == "" {
		return false
	}
	var b strings.Builder
	for _, r := range text {
		if r < 0x80 {
			b.WriteRune(r)
		} else {
			b.WriteByte('?')
		}
	}
	return os.WriteFile(path, []byte(b.String()), 0o644) == nil
}

// HTTP boundaries; tests replace these to avoid network access.
var (
	updHTTPGetBody = func(url string, headers map[string]string, maxBytes int64) (string, bool) {
		req, err := http.NewRequest("GET", url, nil)
		if err != nil {
			return "", false
		}
		req.Header.Set("User-Agent", updUserAgent)
		for k, v := range headers {
			req.Header.Set(k, v)
		}
		client := &http.Client{Timeout: 30 * time.Second}
		resp, err := client.Do(req)
		if err != nil {
			return "", false
		}
		defer resp.Body.Close()
		if resp.StatusCode != 200 {
			return "", false
		}
		data, err := io.ReadAll(io.LimitReader(resp.Body, maxBytes+1))
		if err != nil || int64(len(data)) > maxBytes {
			return "", false
		}
		return string(data), true
	}
	updHTTPDownload = func(url, destPath string) bool {
		req, err := http.NewRequest("GET", url, nil)
		if err != nil {
			return false
		}
		req.Header.Set("User-Agent", updUserAgent)
		client := &http.Client{Timeout: 10 * time.Minute}
		resp, err := client.Do(req)
		if err != nil {
			return false
		}
		defer resp.Body.Close()
		if resp.StatusCode != 200 {
			return false
		}
		f, err := os.Create(destPath)
		if err != nil {
			return false
		}
		_, copyErr := io.Copy(f, resp.Body)
		closeErr := f.Close()
		if copyErr != nil || closeErr != nil {
			_ = os.Remove(destPath)
			return false
		}
		return true
	}
)

func updDownloadVerified(release *updRelease, destPath string, errText *string) bool {
	if release.checksumURL == "" {
		*errText = "This release has no SHA-256 checksum file, so NanoCast will not install it."
		return false
	}
	_ = os.Remove(destPath)
	checksumBody, ok := updHTTPGetBody(release.checksumURL, nil, 4<<20)
	if !ok {
		*errText = "Could not download the update checksum."
		return false
	}
	expected, ok := updParseChecksum(checksumBody)
	if !ok {
		*errText = "The update checksum file could not be read."
		return false
	}
	if !updHTTPDownload(release.assetURL, destPath) {
		*errText = "Could not download the update."
		return false
	}
	actual, ok := updSha256File(destPath)
	if !ok || actual != expected {
		_ = os.Remove(destPath)
		*errText = "The downloaded update did not match its SHA-256 checksum, so it was discarded."
		return false
	}
	return true
}

func updInstallStagedPortable(exePath, newExe string, errText *string) bool {
	oldExe := exePath + ".old"
	_ = os.Remove(oldExe)
	savedExe := os.Rename(exePath, oldExe) == nil
	if savedExe && os.Rename(newExe, exePath) == nil {
		return true
	}
	restored := true
	if savedExe {
		if err := os.Rename(oldExe, exePath); err != nil {
			restored = false
		}
	}
	if restored {
		*errText = "Could not replace NanoCast. Check folder permissions and try again."
	} else {
		*errText = "Rollback failed. Restore the .old file in the NanoCast folder or reinstall NanoCast."
	}
	return false
}

func updCopyFile(src, dst string) bool {
	in, err := os.Open(src)
	if err != nil {
		return false
	}
	defer in.Close()
	out, err := os.Create(dst)
	if err != nil {
		return false
	}
	_, copyErr := io.Copy(out, in)
	closeErr := out.Close()
	return copyErr == nil && closeErr == nil
}

// updSwapPortable stages newExe beside the running exe so each rename is on
// the same volume, then swaps it in with rollback on failure.
func updSwapPortable(newExe, exePath string, errText *string, needsPage *bool) bool {
	folder := updFolderOf(exePath)
	if folder == "" {
		*errText = "Could not stage NanoCast. Check folder permissions and try again."
		*needsPage = true
		return false
	}
	tmp, err := os.CreateTemp(folder, "ncu*")
	if err != nil {
		*errText = "Could not stage NanoCast. Check folder permissions and try again."
		*needsPage = true
		return false
	}
	tmpPath := tmp.Name()
	_ = tmp.Close()
	_ = os.Remove(tmpPath)
	if !updCopyFile(newExe, tmpPath) {
		*errText = "Could not stage NanoCast. Check folder permissions and try again."
		*needsPage = true
		return false
	}
	if updInstallStagedPortable(exePath, tmpPath, errText) {
		return true
	}
	_ = os.Remove(tmpPath)
	*needsPage = true
	return false
}

func updExtractZipExe(zipPath, destDir string) (string, bool) {
	zr, err := zip.OpenReader(zipPath)
	if err != nil {
		return "", false
	}
	defer zr.Close()
	var entry *zip.File
	for _, f := range zr.File {
		base := strings.ToLower(filepath.Base(f.Name))
		if base == "nanocast.exe" || base == "nanocast-ext.exe" {
			if base == "nanocast.exe" {
				entry = f
				break
			}
		}
	}
	if entry == nil {
		for _, f := range zr.File {
			if updEndsWithIgnoreCase(f.Name, ".exe") {
				entry = f
				break
			}
		}
	}
	if entry == nil {
		return "", false
	}
	if !updEnsureDir(destDir) {
		return "", false
	}
	rc, err := entry.Open()
	if err != nil {
		return "", false
	}
	defer rc.Close()
	dest := filepath.Join(destDir, "nanocast.exe")
	out, err := os.Create(dest)
	if err != nil {
		return "", false
	}
	_, copyErr := io.Copy(out, rc)
	closeErr := out.Close()
	if copyErr != nil || closeErr != nil {
		_ = os.Remove(dest)
		return "", false
	}
	return dest, true
}

func updPrepareAndSwap(release *updRelease, updateDir, exePath string, errText *string, needsPage *bool) bool {
	if updateDir == "" || exePath == "" {
		*errText = "NanoCast could not find its install or update folder."
		return false
	}
	if !updFolderWritable(updFolderOf(exePath)) {
		*errText = "The folder NanoCast runs from is not writable."
		*needsPage = true
		return false
	}
	if !updEnsureDir(updateDir) {
		*errText = "Could not create the update folder."
		return false
	}
	lower := strings.ToLower(release.assetName)
	if strings.HasSuffix(lower, ".zip") {
		zipPath := filepath.Join(updateDir, "download.zip")
		extractDir := filepath.Join(updateDir, "extracted")
		updRemoveTree(extractDir)
		if !updDownloadVerified(release, zipPath, errText) {
			return false
		}
		exe, ok := updExtractZipExe(zipPath, extractDir)
		_ = os.Remove(zipPath)
		if !ok {
			updRemoveTree(extractDir)
			*errText = "The update archive could not be extracted."
			return false
		}
		swapped := updSwapPortable(exe, exePath, errText, needsPage)
		updRemoveTree(extractDir)
		_ = os.Remove(updateDir)
		return swapped
	}
	if strings.HasSuffix(lower, ".exe") {
		exePathNew := filepath.Join(updateDir, "download.exe")
		if !updDownloadVerified(release, exePathNew, errText) {
			return false
		}
		swapped := updSwapPortable(exePathNew, exePath, errText, needsPage)
		_ = os.Remove(exePathNew)
		_ = os.Remove(updateDir)
		return swapped
	}
	*errText = "The update archive could not be extracted."
	return false
}

func updPrepareInstallerUpdate(release *updRelease, updateDir string, outPath *string, errText *string) bool {
	if updateDir == "" {
		*errText = "NanoCast could not find its update folder."
		return false
	}
	if !updEnsureDir(updateDir) {
		*errText = "Could not create the update folder."
		return false
	}
	lower := strings.ToLower(release.assetName)
	if strings.HasSuffix(lower, ".msi") {
		path := updStagedMsiPath(updateDir)
		if !updDownloadVerified(release, path, errText) {
			return false
		}
		*outPath = path
		return true
	}
	path := updStagedInstallerPath(updateDir)
	if !updDownloadVerified(release, path, errText) {
		return false
	}
	*outPath = path
	return true
}
