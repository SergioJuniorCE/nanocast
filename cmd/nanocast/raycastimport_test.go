package main

import (
	"bytes"
	"encoding/binary"
	"encoding/hex"
	"math"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func rayHex(t *testing.T, s string) []byte {
	t.Helper()
	out, err := hex.DecodeString(s)
	if err != nil {
		t.Fatal(err)
	}
	return out
}

func TestRaycastScryptVectors(t *testing.T) {
	key := rayScrypt(nil, nil, 16, 1, 1, 64)
	want := "77d6576238657b203b19ca42c18a0497f16b4844e3074ae8dfdffa3fede21442" +
		"fcd0069ded0948f8326a753a0fc81f17e8d3e0fb2e0d3628cf35e20c38d18906"
	if hex.EncodeToString(key) != want {
		t.Errorf("vector 1 = %x", key)
	}
	key = rayScrypt([]byte("password"), []byte("NaCl"), 1024, 8, 16, 64)
	want = "fdbabe1c9d3472007856e7190d01e9fe7c6ad7cbc8237830e77376634b373162" +
		"2eaf30d92e22a3886ff109279d9830dac727afb94a83ee6d8360cbdfa2cc0640"
	if hex.EncodeToString(key) != want {
		t.Errorf("vector 2 = %x", key)
	}
	if got := rayScrypt([]byte("password"), []byte("NaCl"), 3, 8, 1, 32); len(got) != 0 {
		t.Errorf("invalid N accepted: %x", got)
	}
}

func TestRaycastAESGCMVectors(t *testing.T) {
	key := make([]byte, 32)
	for i := range key {
		key[i] = byte(i)
	}
	iv12 := make([]byte, 12)
	for i := range iv12 {
		iv12[i] = byte(i)
	}
	iv16 := make([]byte, 16)
	for i := range iv16 {
		iv16[i] = byte(i)
	}
	pt := []byte("synthetic raycast payload example")
	ct, tag, ok := rayAESGCMSeal(key, iv12, pt)
	if !ok || hex.EncodeToString(ct) != "347bb86fad80b672ee61e5eac88a191ef7f6f7558917301d5c4780fd7c0470de64" ||
		hex.EncodeToString(tag) != "586c6149bccc9035a9083be21389212f" {
		t.Errorf("iv12 seal = %x %x", ct, tag)
	}
	back, ok := rayAESGCMOpen(key, iv12, ct, tag)
	if !ok || string(back) != string(pt) {
		t.Error("iv12 open")
	}
	ct, tag, _ = rayAESGCMSeal(key, iv16, pt)
	if hex.EncodeToString(ct) != "1415ce0251813e41fedfa9482cc74dc020931bc01ee1bc22201e28adef94bca60d" ||
		hex.EncodeToString(tag) != "7e5b159252705fdf0373c72410529357" {
		t.Errorf("iv16 seal = %x %x", ct, tag)
	}
	back, ok = rayAESGCMOpen(key, iv16, ct, tag)
	if !ok || string(back) != string(pt) {
		t.Error("iv16 open")
	}
	tag[0] ^= 1
	if _, ok := rayAESGCMOpen(key, iv16, ct, tag); ok {
		t.Error("tampered tag accepted")
	}
	zeroKey := make([]byte, 32)
	zeroIV := make([]byte, 12)
	zeroPt := make([]byte, 16)
	ct, tag, _ = rayAESGCMSeal(zeroKey, zeroIV, zeroPt)
	if hex.EncodeToString(ct) != "cea7403d4d606b6e074ec5d3baf39d18" ||
		hex.EncodeToString(tag) != "d0d1c8a799996bf0265b98b5d48ab919" {
		t.Errorf("zero vector = %x %x", ct, tag)
	}
}

func TestRaycastGzip(t *testing.T) {
	headerGz := rayHex(t, rayFixtureHeaderGzip)
	out, status := rayGunzip(headerGz, 1<<20)
	if status != rayGunzipOk || !strings.Contains(string(out), `"schemaVersion":3`) {
		t.Errorf("header gunzip = %v %q", status, out)
	}
	payloadGz := rayHex(t, rayFixturePayloadGzip)
	out, status = rayGunzip(payloadGz, 512<<20)
	if status != rayGunzipOk || !strings.HasPrefix(string(out), `{"raycast_version":"1.104.24"`) {
		t.Errorf("payload gunzip = %v %q", status, out[:min(len(out), 40)])
	}
	if _, status := rayGunzip(payloadGz, 16); status != rayGunzipTooLarge {
		t.Errorf("small limit status = %v", status)
	}
	junk := make([]byte, 32)
	if _, status := rayGunzip(junk, 1000); status != rayGunzipNotGzip {
		t.Errorf("junk status = %v", status)
	}
	corrupt := append([]byte(nil), payloadGz...)
	corrupt[len(corrupt)/2] ^= 0xff
	if _, status := rayGunzip(corrupt, 1000); status == rayGunzipOk {
		t.Error("corrupt gzip accepted")
	}
}

func rayBuildFixture(t *testing.T, headerHex, keyHex, payloadHex string, iv []byte) []byte {
	t.Helper()
	headerGz := rayHex(t, headerHex)
	payloadGz := rayHex(t, payloadHex)
	key := rayHex(t, keyHex)
	ct, tag, ok := rayAESGCMSeal(key, iv, payloadGz)
	if !ok {
		t.Fatal("seal failed")
	}
	file := []byte("RAYCFG3\n")
	var lenBuf [4]byte
	binary.LittleEndian.PutUint32(lenBuf[:], uint32(len(headerGz)))
	file = append(file, lenBuf[:]...)
	file = append(file, headerGz...)
	file = append(file, ct...)
	file = append(file, tag...)
	return file
}

func rayTestFixture(t *testing.T) []byte {
	t.Helper()
	salt := bytes.Repeat([]byte{0x22}, 16)
	iv := bytes.Repeat([]byte{0x33}, 16)
	key := rayScrypt([]byte("12345678"), salt, 16384, 8, 1, 32)
	if len(key) != 32 {
		t.Fatal("key")
	}
	return rayBuildFixture(t, rayFixtureHeaderGzip, hex.EncodeToString(key), rayFixturePayloadGzip, iv)
}

func TestRaycastDecryptContainer(t *testing.T) {
	file := rayTestFixture(t)
	if !rayIsExport(file) || rayIsExport(file[:7]) {
		t.Error("isExport")
	}
	payload, err := rayDecrypt(file, "12345678")
	if err != rayErrNone || !strings.HasPrefix(string(payload), `{"raycast_version":"1.104.24"`) {
		t.Errorf("decrypt = %v %q", err, payload)
	}
	if _, ok := bkParseJSON(payload); !ok {
		t.Error("payload JSON invalid")
	}
	if _, err := rayDecrypt(file, "wrong-passphrase"); err != rayErrIncorrectPassphrase {
		t.Errorf("wrong passphrase = %v", err)
	}
	badTag := append([]byte(nil), file...)
	badTag[len(badTag)-1] ^= 1
	if _, err := rayDecrypt(badTag, "12345678"); err != rayErrIncorrectPassphrase {
		t.Errorf("bad tag = %v", err)
	}
	if _, err := rayDecrypt([]byte("HI"), "12345678"); err != rayErrNotRaycastFile {
		t.Errorf("not raycast = %v", err)
	}
	cut := append([]byte(nil), file[:10]...)
	if _, err := rayDecrypt(cut, "12345678"); err != rayErrCorrupt {
		t.Errorf("cut = %v", err)
	}
	badLen := append([]byte(nil), file...)
	for i := 8; i < 12; i++ {
		badLen[i] = 0
	}
	if _, err := rayDecrypt(badLen, "12345678"); err != rayErrCorrupt {
		t.Errorf("bad len = %v", err)
	}
	salt := bytes.Repeat([]byte{0x22}, 16)
	iv := bytes.Repeat([]byte{0x33}, 16)
	key := rayScrypt([]byte("12345678"), salt, 16384, 8, 1, 32)
	schema4 := rayBuildFixture(t, rayFixtureSchema4Gzip, hex.EncodeToString(key), rayFixturePayloadGzip, iv)
	if _, err := rayDecrypt(schema4, "12345678"); err != rayErrCorrupt {
		t.Errorf("schema4 = %v", err)
	}
}

func TestRaycastJSON(t *testing.T) {
	text := `{"s":"a\n\"b\" \u00e9 \ud83d\ude00","n":-12,"b":true,"z":null,"a":[1,2]}`
	j, ok := bkParseJSON([]byte(text))
	if !ok || j.kind != bkJSONObject {
		t.Fatal("parse failed")
	}
	if s := j.get("s"); s == nil || s.str != "a\n\"b\" é 😀" {
		t.Errorf("s = %+v", s)
	}
	if n, ok := j.get("n").getInt(); !ok || n != -12 {
		t.Errorf("n = %v %v", n, ok)
	}
	if !j.get("b").bval() || j.get("z").kind != bkJSONNull || len(j.get("a").arr) != 2 {
		t.Error("values")
	}
	for _, bad := range []string{`{"a":1,}`, `{"a":1} x`, `"\ud800"`} {
		if _, ok := bkParseJSON([]byte(bad)); ok {
			t.Errorf("accepted %q", bad)
		}
	}
}

func TestRaycastPayloadMapping(t *testing.T) {
	payload, err := rayDecrypt(rayTestFixture(t), "12345678")
	if err != rayErrNone {
		t.Fatal(err)
	}
	root, ok := bkParseJSON(payload)
	if !ok {
		t.Fatal("parse payload")
	}
	var parsed rayParsed
	rayMapPayload(&root, 1700000000.0, &parsed)
	if len(parsed.quicklinks) != 2 ||
		parsed.quicklinks[0].name != "Search" || parsed.quicklinks[0].link != "https://example.com/?q={argument}" ||
		parsed.quicklinks[1].name != "Dash" || parsed.quicklinks[1].link != "dash://{argument}" {
		t.Errorf("quicklinks = %+v", parsed.quicklinks)
	}
	if len(parsed.snippets) != 1 || parsed.snippets[0].name != "Sig" || parsed.snippets[0].keyword != "!sig" ||
		parsed.snippets[0].text != "Best,\nMe" {
		t.Errorf("snippets = %+v", parsed.snippets)
	}
	if len(parsed.aliases) != 1 || parsed.aliases[0].name != "browser" || parsed.aliases[0].target != "Safari" {
		t.Errorf("aliases = %+v", parsed.aliases)
	}
	if len(parsed.favorites) != 1 || parsed.favorites[0].target != "Safari" {
		t.Errorf("favorites = %+v", parsed.favorites)
	}
	if len(parsed.hotkeys) != 3 {
		t.Errorf("hotkeys = %+v", parsed.hotkeys)
	}
	sawSafari, sawClip, sawEmoji := false, false, false
	for _, h := range parsed.hotkeys {
		switch h.target {
		case "Safari":
			sawSafari = true
			if h.chord != "Alt+Win+S" {
				t.Errorf("safari chord = %q", h.chord)
			}
		case "nanocast:clipboard":
			sawClip = true
			if h.chord != "Shift+Win+C" {
				t.Errorf("clipboard chord = %q", h.chord)
			}
		case "nanocast:emoji":
			sawEmoji = true
			if h.chord != "Ctrl+Alt+Space" {
				t.Errorf("emoji chord = %q", h.chord)
			}
		}
	}
	if !sawSafari || !sawClip || !sawEmoji {
		t.Errorf("missing hotkeys: %+v", parsed.hotkeys)
	}
	if len(parsed.clips) != 2 {
		t.Fatalf("clips = %+v", parsed.clips)
	}
	if parsed.clips[0].text != "plain text" || !parsed.clips[0].pinned ||
		math.Abs(parsed.clips[0].createdAt-978307200.123) > 1e-6 {
		t.Errorf("clip 0 = %+v", parsed.clips[0])
	}
	if parsed.clips[1].text != "ordinary" || parsed.clips[1].pinned ||
		math.Abs(parsed.clips[1].createdAt-978393600.0) > 1e-6 {
		t.Errorf("clip 1 = %+v", parsed.clips[1])
	}
	if parsed.skippedClips != 1 {
		t.Errorf("skippedClips = %d", parsed.skippedClips)
	}

	if got := rayRewrittenLink("https://x/{query}"); got != "https://x/{argument}" {
		t.Errorf("rewrite query = %q", got)
	}
	if got := rayRewrittenLink("https://x/{Query | raw}"); got != "https://x/{argument | raw}" {
		t.Errorf("rewrite query raw = %q", got)
	}
	if got := rayRewrittenLink("https://x/{clipboard}"); got != "https://x/{clipboard}" {
		t.Errorf("rewrite clipboard = %q", got)
	}
	if got := rayRewrittenLink("https://x/{broken"); got != "https://x/{broken" {
		t.Errorf("rewrite broken = %q", got)
	}
	if got, ok := rayParseIso8601("2001-01-01T00:00:00.123Z"); !ok || math.Abs(got-978307200.123) > 1e-6 {
		t.Errorf("iso frac = %v %v", got, ok)
	}
	if got, ok := rayParseIso8601("2001-01-01T01:00:00+01:00"); !ok || got != 978307200.0 {
		t.Errorf("iso offset = %v %v", got, ok)
	}
	if _, ok := rayParseIso8601("invalid"); ok {
		t.Error("invalid iso accepted")
	}
	if _, ok := rayParseIso8601("2001-13-01T00:00:00Z"); ok {
		t.Error("invalid month accepted")
	}
	if name, ok := rayAppNameFromPath("/Applications/Google Chrome.app"); !ok || name != "Google Chrome" {
		t.Errorf("app name = %q %v", name, ok)
	}
	if _, ok := rayAppNameFromPath("/Applications/.app"); ok {
		t.Error("empty app name accepted")
	}
}

func TestRaycastMergeSettings(t *testing.T) {
	ini := "; keep this comment\r\n[General]\r\nhotkey=Ctrl+Shift+Space\r\n\r\n[Quicklinks]\r\nSearch=old-link\r\n" +
		"Existing=https://existing.example/\r\n\r\n[Aliases]\r\nbrowser=OldApp\r\n\r\n[Favorites]\r\n1=Safari\r\n\r\n" +
		"[Hotkeys]\r\nCtrl+Alt+T=Notepad\r\n"
	var summary raySummary
	parsed := rayParsed{
		quicklinks: []rayQuicklink{{"Existing", "https://new.example/"}, {"New Link", "https://new.example/"}},
		aliases:    []rayAlias{{"Browser", "Other"}, {"newalias", "NewApp"}},
		favorites:  []rayFavorite{{"Safari"}, {"Notes"}},
		hotkeys: []rayHotkey{{"Ctrl+Alt+T", "Safari"}, {"Ctrl+Alt+T", "NewApp"},
			{"Ctrl+Alt+J", "Notepad"}, {"Ctrl+Alt+K", "NewApp"}},
	}
	merged := rayMergeSettings(ini, &parsed, &summary)
	if !summary.settingsChanged ||
		summary.quicklinks.imported != 1 || summary.quicklinks.skipped != 1 ||
		summary.aliases.imported != 1 || summary.aliases.skipped != 1 ||
		summary.favorites.imported != 1 || summary.favorites.skipped != 1 ||
		summary.hotkeys.imported != 1 || summary.hotkeys.skipped != 3 {
		t.Errorf("summary = %+v", summary)
	}
	if !strings.Contains(merged, "; keep this comment") || !strings.Contains(merged, "hotkey=Ctrl+Shift+Space") {
		t.Error("comment/hotkey not preserved")
	}
	ql := raySectionEntries(merged, "Quicklinks")
	if len(ql) != 3 || ql[0][0] != "Search" || ql[0][1] != "old-link" ||
		ql[2][0] != "New Link" || ql[2][1] != "https://new.example/" {
		t.Errorf("quicklinks = %v", ql)
	}
	aliases := raySectionEntries(merged, "Aliases")
	if len(aliases) != 2 || aliases[1][0] != "newalias" || aliases[1][1] != "NewApp" {
		t.Errorf("aliases = %v", aliases)
	}
	favs := bkParseFavorites(func() string {
		s, e, ok := rayFindSection(merged, "Favorites")
		if !ok {
			return ""
		}
		return merged[s:e]
	}())
	if len(favs) != 2 || favs[1] != "Notes" {
		t.Errorf("favorites = %v", favs)
	}
	hk := raySectionEntries(merged, "Hotkeys")
	if len(hk) != 2 || hk[1][0] != "Ctrl+Alt+K" || hk[1][1] != "NewApp" {
		t.Errorf("hotkeys = %v", hk)
	}
	var freshSummary raySummary
	fresh := rayParsed{quicklinks: []rayQuicklink{{"Q", "https://q/"}}}
	freshText := rayMergeSettings("[General]\r\nhotkey=Alt+Space", &fresh, &freshSummary)
	if !strings.Contains(freshText, "\r\n[Quicklinks]\r\nQ=https://q/") || !freshSummary.settingsChanged {
		t.Errorf("fresh = %q", freshText)
	}
}

func TestRaycastMergeSnippets(t *testing.T) {
	existing := "[Existing]\nkeyword=!e\n---\nOld body\n===\n"
	parsed := rayParsed{snippets: []raySnippet{
		{"Existing", "", "Old body"},
		{"New", " !n ", "Line 1\nLine 2"},
		{"Trailing", "", "Ends with newline\n"},
		{"Bad", "", "a\n===\nb"},
		{"Other", "!n", "Line 1\nLine 2"},
	}}
	var summary raySummary
	merged := rayMergeSnippets(existing, &parsed, &summary)
	if !summary.snippetsChanged || summary.snippets.imported != 3 || summary.snippets.skipped != 2 {
		t.Errorf("summary = %+v", summary.snippets)
	}
	back := bkSnippetParse(merged)
	if len(back) != 4 ||
		back[0].name != "Existing" || back[0].text != "Old body" ||
		back[1].name != "New" || back[1].keyword != "!n" || back[1].text != "Line 1\nLine 2" ||
		back[2].name != "Trailing" || back[2].text != "Ends with newline\n" ||
		back[3].name != "Other" || back[3].text != "Line 1\nLine 2" {
		t.Errorf("parsed back = %+v", back)
	}
	var summary2 raySummary
	again := rayParsed{snippets: parsed.snippets}
	noChange := rayMergeSnippets(merged, &again, &summary2)
	if summary2.snippetsChanged || noChange != merged || summary2.snippets.imported != 0 || summary2.snippets.skipped != 5 {
		t.Errorf("remerge = %+v changed=%v", summary2.snippets, summary2.snippetsChanged)
	}
	var combined raySummary
	rayMergeSettings("", &rayParsed{}, &combined)
	rayMergeSnippets(existing, &parsed, &combined)
	if combined.snippets.imported != 3 || combined.snippets.skipped != 2 {
		t.Errorf("combined = %+v", combined.snippets)
	}
}

func TestRaycastMergeClipboard(t *testing.T) {
	history := &bkClipHistory{}
	if !history.add("plain text", 1.0) {
		t.Fatal("add")
	}
	var summary raySummary
	cp := rayParsed{clips: []rayClip{
		{"plain text", 10.0, false},
		{"imported pinned", 978307200.123, true},
		{"imported plain", 978393600.0, false},
		{strings.Repeat("x", bkClipMaxChars+1), 5.0, false},
	}, skippedClips: 1}
	rayMergeClipboard(history, &cp, 1700000000.0, &summary)
	if !summary.clipboardChanged || summary.clipboard.imported != 2 || summary.clipboard.skipped != 3 {
		t.Errorf("summary = %+v", summary.clipboard)
	}
	if len(history.entries) != 3 {
		t.Errorf("entries = %d", len(history.entries))
	}
	foundPinned, foundPlain := false, false
	for _, e := range history.entries {
		if e.text == "imported pinned" {
			foundPinned = true
			if !e.isPinned() || math.Abs(e.pinnedAt-978307200.123) > 1e-6 || math.Abs(e.copiedAt-978307200.123) > 1e-6 {
				t.Errorf("pinned entry = %+v", e)
			}
		}
		if e.text == "imported plain" {
			foundPlain = true
			if e.isPinned() || math.Abs(e.copiedAt-978393600.0) > 1e-6 {
				t.Errorf("plain entry = %+v", e)
			}
		}
	}
	if !foundPinned || !foundPlain {
		t.Errorf("entries = %+v", history.entries)
	}
	var summary2 raySummary
	rayMergeClipboard(history, &rayParsed{clips: []rayClip{{"plain text", 2.0, false}}}, 1700000000.0, &summary2)
	if summary2.clipboardChanged || summary2.clipboard.skipped != 1 {
		t.Errorf("second summary = %+v", summary2.clipboard)
	}
}

func TestRaycastFileImport(t *testing.T) {
	requireWindowsDPAPI(t)
	dir := t.TempDir()
	existing := "; keep\r\n[General]\r\nhotkey=Alt+Space\r\n\r\n[Quicklinks]\r\nExisting=https://existing.example/\r\n"
	if err := os.WriteFile(filepath.Join(dir, "settings.ini"), []byte(existing), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "snippets.ini"), []byte("[Existing]\n---\nold\n===\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	var summary raySummary
	raw := rayTestFixture(t)
	if errText := rayImportBytes(dir, raw, "12345678", 1700000000.0, &summary); errText != "" {
		t.Fatal(errText)
	}
	if !summary.settingsChanged || !summary.snippetsChanged || !summary.clipboardChanged {
		t.Errorf("summary = %+v", summary)
	}
	settings, err := os.ReadFile(filepath.Join(dir, "settings.ini"))
	if err != nil {
		t.Fatal(err)
	}
	settingsText := string(settings)
	if !strings.Contains(settingsText, "; keep") || !strings.Contains(settingsText, "Search=https://example.com/?q={argument}") ||
		!strings.Contains(settingsText, "browser=Safari") || !strings.Contains(settingsText, "Ctrl+Alt+Space=nanocast:emoji") {
		t.Errorf("settings after import:\n%s", settingsText)
	}
	snippets, _ := os.ReadFile(filepath.Join(dir, "snippets.ini"))
	if !strings.Contains(string(snippets), "[Sig]") || !strings.Contains(string(snippets), "keyword=!sig") {
		t.Errorf("snippets after import:\n%s", snippets)
	}
	entries, err := os.ReadDir(dir)
	if err != nil {
		t.Fatal(err)
	}
	hasSettingsBak, hasSnippetsBak, hasClips := false, false, false
	for _, e := range entries {
		name := e.Name()
		if strings.HasPrefix(name, "settings.ini.bak-") {
			hasSettingsBak = true
		}
		if strings.HasPrefix(name, "snippets.ini.bak-") {
			hasSnippetsBak = true
		}
		if name == "clipboard.bin" {
			hasClips = true
		}
	}
	if !hasSettingsBak || !hasSnippetsBak || !hasClips {
		t.Errorf("backups/clips missing: settingsBak=%v snippetsBak=%v clips=%v", hasSettingsBak, hasSnippetsBak, hasClips)
	}
	history := bkClipLoad(filepath.Join(dir, "clipboard.bin"), filepath.Join(dir, "clips"))
	if len(history.entries) != 2 {
		t.Errorf("clipboard entries = %d", len(history.entries))
	}
	foundPlain, foundPinned := false, false
	for _, e := range history.entries {
		if e.text == "plain text" && e.isPinned() {
			foundPinned = true
		}
		if e.text == "ordinary" && !e.isPinned() {
			foundPlain = true
		}
	}
	if !foundPinned || !foundPlain {
		t.Errorf("clipboard = %+v", history.entries)
	}
	// Importing again only skips duplicates and does not create new backups.
	entriesBefore := len(entries)
	var summary2 raySummary
	if errText := rayImportBytes(dir, raw, "12345678", 1700000000.0, &summary2); errText != "" {
		t.Fatal(errText)
	}
	if summary2.settingsChanged || summary2.snippetsChanged || summary2.clipboardChanged {
		t.Errorf("reimport changed files: %+v", summary2)
	}
	entries2, _ := os.ReadDir(dir)
	if len(entries2) != entriesBefore {
		t.Errorf("reimport created backups: %d -> %d", entriesBefore, len(entries2))
	}
	// Wrong passphrase leaves everything alone.
	var summary3 raySummary
	if errText := rayImportBytes(dir, raw, "wrong", 1700000000.0, &summary3); errText != rayErrorText(rayErrIncorrectPassphrase) {
		t.Errorf("wrong passphrase error = %q", errText)
	}
}
