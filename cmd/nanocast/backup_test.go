package main

import (
	"bytes"
	"encoding/binary"
	"encoding/hex"
	"math"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"

	"github.com/SergioJuniorCE/nanocast/internal/lzfse"
)

func bkHexBytes(t *testing.T, s string) []byte {
	t.Helper()
	out, err := hex.DecodeString(strings.ReplaceAll(s, "\n", ""))
	if err != nil {
		t.Fatal(err)
	}
	return out
}

func bkTestPng(w, h int, tail string) []byte {
	p := []byte{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A}
	be32 := func(v uint32) {
		var b [4]byte
		binary.BigEndian.PutUint32(b[:], v)
		p = append(p, b[:]...)
	}
	be32(13)
	p = append(p, 'I', 'H', 'D', 'R')
	be32(uint32(w))
	be32(uint32(h))
	p = append(p, []byte(tail)...)
	return p
}

func bkRawEntry(typ byte, path, data, lnk string) string {
	var h strings.Builder
	h.WriteString("AA01")
	bkPutLe(&h, 0, 2)
	h.WriteString("TYP")
	h.WriteByte('1')
	h.WriteByte(typ)
	h.WriteString("PAT")
	h.WriteByte('P')
	bkPutLe(&h, uint64(len(path)), 2)
	h.WriteString(path)
	if lnk != "" {
		h.WriteString("LNK")
		h.WriteByte('P')
		bkPutLe(&h, uint64(len(lnk)), 2)
		h.WriteString(lnk)
	}
	if data != "" || typ == 'F' {
		h.WriteString("DAT")
		if len(data) <= 0xFFFF {
			h.WriteByte('A')
			bkPutLe(&h, uint64(len(data)), 2)
		} else {
			h.WriteByte('B')
			bkPutLe(&h, uint64(len(data)), 4)
		}
	}
	s := []byte(h.String())
	hs := uint16(len(s))
	s[4] = byte(hs)
	s[5] = byte(hs >> 8)
	return string(s) + data
}

func bkPbzeOf(t *testing.T, plain string) []byte {
	t.Helper()
	var f strings.Builder
	f.WriteString("pbze")
	bkPutBe64(&f, 1<<20)
	bkPutBe64(&f, uint64(len(plain)))
	bkPutBe64(&f, uint64(len(plain)))
	f.WriteString(plain)
	return []byte(f.String())
}

func TestBackupTimeHelpers(t *testing.T) {
	cases := []struct {
		epoch float64
		want  string
	}{
		{1700000000, "2023-11-14T22:13:20Z"},
		{0, "1970-01-01T00:00:00Z"},
		{951782400, "2000-02-29T00:00:00Z"},
	}
	for _, c := range cases {
		if got := bkIsoTime(c.epoch); got != c.want {
			t.Errorf("bkIsoTime(%v) = %q, want %q", c.epoch, got, c.want)
		}
	}
	if got, ok := bkParseIsoTime("2023-11-14T22:13:20Z"); !ok || math.Abs(got-1700000000) > 1e-6 {
		t.Errorf("parseIsoTime = %v, %v", got, ok)
	}
	if got, ok := bkParseIsoTime("2023-11-15T00:13:20+02:00"); !ok || math.Abs(got-1700000000) > 1e-6 {
		t.Errorf("parseIsoTime offset = %v, %v", got, ok)
	}
}

func TestBackupJSON(t *testing.T) {
	j, ok := bkParseJSON([]byte(`{"b":[1,true,null,"caf\u00e9\n"],"a":{"x":-2.5}}`))
	if !ok || j.kind != bkJSONObject {
		t.Fatal("parse failed")
	}
	if v := j.get("a").get("x"); v.num != -2.5 {
		t.Errorf("x = %v", v.num)
	}
	if got := j.get("b").arr[0].i(); got != 1 {
		t.Errorf("b[0] = %d", got)
	}
	if !j.get("b").arr[1].bval() {
		t.Error("b[1] false")
	}
	if got := j.get("b").arr[3].str; got != "café\n" {
		t.Errorf("b[3] = %q", got)
	}
	want := `{"a":{"x":-2.5},"b":[1,true,null,"café\n"]}`
	if got := bkDumpJSON(j, false); got != want {
		t.Errorf("dump = %q, want %q", got, want)
	}
	for _, bad := range []string{"{bad", "[1,]", `"\ud800"`, "{\"a\":1} x"} {
		if _, ok := bkParseJSON([]byte(bad)); ok {
			t.Errorf("accepted invalid JSON %q", bad)
		}
	}
}

func TestBackupArchiveRoundTrip(t *testing.T) {
	bundle := bkBundle{}
	bundle["manifest.json"] = bkBundleFile{data: `{"format":2}`, mtime: 1700000000}
	bundle["clipboard/images/a.png"] = bkBundleFile{data: strings.Repeat("Z", 200000)}
	bundle["notes/empty.md"] = bkBundleFile{data: ""}
	var plain string
	if !bkEncodeArchive(bundle, &plain) {
		t.Fatal("encode failed")
	}
	if !strings.HasPrefix(plain, "AA01") {
		t.Fatal("bad archive magic")
	}
	decoded := bkBundle{}
	if r, msg := bkDecodeArchive([]byte(plain), decoded); r != bkArchiveOk {
		t.Fatalf("decode = %v %q", r, msg)
	}
	if len(decoded) != 3 ||
		decoded["manifest.json"].data != `{"format":2}` ||
		decoded["manifest.json"].mtime != 1700000000 ||
		decoded["clipboard/images/a.png"].data != bundle["clipboard/images/a.png"].data {
		t.Errorf("decoded mismatch: %+v", decoded)
	}
	if f, ok := decoded["notes/empty.md"]; !ok || f.data != "" {
		t.Error("empty note missing")
	}

	var archive []byte
	if ok, msg := bkPackArchive(bundle, &archive); !ok {
		t.Fatalf("pack: %s", msg)
	}
	if len(archive) <= 12 || string(archive[:4]) != "pbze" || bkReadBe64(archive[4:12]) != 1<<20 {
		t.Errorf("bad pbze header")
	}
	unpacked := bkBundle{}
	if ok, msg := bkUnpackArchive(archive, unpacked); !ok {
		t.Fatalf("unpack: %s", msg)
	}
	if unpacked["manifest.json"].data != `{"format":2}` {
		t.Error("unpacked mismatch")
	}
	if ok, msg := bkUnpackArchive([]byte("nope"), unpacked); ok || msg == "" {
		t.Error("garbage accepted")
	}

	bad := bkBundle{}
	if r, _ := bkDecodeArchive([]byte(bkRawEntry('F', "../escape.txt", "x", "")), bad); r != bkArchiveOk || len(bad) != 0 {
		t.Errorf("hostile path not skipped: %v %v", r, len(bad))
	}
	if r, _ := bkDecodeArchive([]byte(bkRawEntry('L', "notes", "", "/etc")), bad); r != bkArchiveSymlink {
		t.Errorf("symlink result = %v", r)
	}
	escaped := bkBundle{}
	if ok, _ := bkUnpackArchive(bkPbzeOf(t, bkRawEntry('F', `C:\evil.txt`, "x", "")), escaped); !ok || len(escaped) != 0 {
		t.Errorf("escaped = %v, ok=%v", escaped, ok)
	}

	// An 8-byte timespec (subtype 'S') for MTM is still read as the mtime.
	var raw strings.Builder
	raw.WriteString("AA01")
	bkPutLe(&raw, 0, 2)
	raw.WriteString("TYP1F")
	raw.WriteString("PATP")
	bkPutLe(&raw, 4, 2)
	raw.WriteString("a.md")
	raw.WriteString("DATA")
	bkPutLe(&raw, 2, 2)
	raw.WriteString("MTMS")
	bkPutLe(&raw, 1700000000, 8)
	s := []byte(raw.String())
	sz := uint16(len(s))
	s[4], s[5] = byte(sz), byte(sz>>8)
	mtm := bkBundle{}
	if r, msg := bkDecodeArchive(append(s, 'h', 'i'), mtm); r != bkArchiveOk || mtm["a.md"].data != "hi" || mtm["a.md"].mtime != 1700000000 {
		t.Errorf("MTM S decode: %v %q %+v", r, msg, mtm)
	}
}

func TestBackupLZFSE(t *testing.T) {
	// Uncompressed block + end marker.
	var stream []byte
	putLe := func(v uint32) {
		var b [4]byte
		binary.LittleEndian.PutUint32(b[:], v)
		stream = append(stream, b[:]...)
	}
	putLe(0x2d787662)
	putLe(5)
	stream = append(stream, "hello"...)
	putLe(0x24787662)
	var out []byte
	if !lzfse.Decompress(stream, &out, 5) || string(out) != "hello" {
		t.Errorf("uncompressed = %q", out)
	}
	if lzfse.Decompress(stream, &out, 6) {
		t.Error("expected size mismatch accepted")
	}
	corrupt := append([]byte(nil), stream...)
	corrupt[0] = 'x'
	if lzfse.Decompress(corrupt, &out, 5) {
		t.Error("corrupt accepted")
	}

	smallHex := "6276786e5a0000003d000000e01054686520717569636b2062726f776e20666f78206a756d7073206f7665722074" +
		"001fea6c617a7920646f672e20382df012e120060000000000000062767824"
	small := bkHexBytes(t, smallHex)
	expectedSmall := strings.Repeat("The quick brown fox jumps over the lazy dog. ", 2)
	if !lzfse.Decompress(small, &out, len(expectedSmall)) || string(out) != expectedSmall {
		t.Errorf("LZVN stream failed: %q", out)
	}

	bigHex := "62767832a82f00000401600700ca0050b4a7cebbe4e200109e0000003f04c00f7c090220000022802000804f023f8e00" +
		"2000200000200000800000000000700400c00100000000004f0000003038e0f039fb097e829fe027f8097e829fe02718" +
		"000000000000000000f0008c71f4000c38628c71300e38184fc018000000000000000000000000000000000000000000" +
		"000000000000000000000000000000000008004f0777f8ffffffffffffffffff4f29a59c73be378410bef7de7b841032" +
		"c61863608cb1b5d65abbd65a4a29a5d4fffff7de7bef524a19638c311a634c290f97a2da04a8c7b8e51bc2881e153ebf" +
		"ff205effd1919be7c7b2b3f89101f5db1cf0cbb7d80e3d1eb578f667bcf1b6b694788906000000000000000000009003" +
		"090808080808080812101010101010102420202040404040808080808080808020010101010101014102040404040404" +
		"040912101010101010242020202040404090808080808080802001010101010101410202040404040404090808080808" +
		"08081210600f4f7080800001410202020202020282040404040404040409080810101010102420202020202020484040" +
		"404040408020010101014102028204040404040404040908080810101010242020202020202048404040404040401001" +
		"010181f997c000014102020202028260b9d5fa05ea0362767824"
	big := bkHexBytes(t, bigHex)
	var expectedBig strings.Builder
	for i := 0; i < 200; i++ {
		expectedBig.WriteString("line " + padNum(i, 4) + ": backup format test data, repeated and repetitive.\n")
	}
	if !lzfse.Decompress(big, &out, expectedBig.Len()) || string(out) != expectedBig.String() {
		t.Errorf("FSE v2 stream failed, got %d bytes want %d", len(out), expectedBig.Len())
	}
	if lzfse.Decompress(big[:len(big)-4], &out, expectedBig.Len()) {
		t.Error("truncated stream accepted")
	}
}

func TestBackupHotkeyMapping(t *testing.T) {
	ck, cm, ok := bkBindingFromWindowsText("Ctrl+Alt+K")
	if !ok || ck != 0x28 || cm != bkCarbonControl|bkCarbonOption {
		t.Errorf("Ctrl+Alt+K -> %x %x %v", ck, cm, ok)
	}
	if got := bkWindowsTextFromBinding(ck, cm); got != "Ctrl+Alt+K" {
		t.Errorf("round trip = %q", got)
	}
	ck, cm, _ = bkBindingFromWindowsText("Alt+Space")
	if ck != 0x31 || cm != bkCarbonOption || bkWindowsTextFromBinding(ck, cm) != "Alt+Space" {
		t.Errorf("Alt+Space = %x %x", ck, cm)
	}
	ck, cm, _ = bkBindingFromWindowsText("Ctrl+Shift+F5")
	if got := bkWindowsTextFromBinding(ck, cm); got != "Ctrl+Shift+F5" {
		t.Errorf("F5 round trip = %q", got)
	}
	if _, _, ok := bkBindingFromWindowsText("Ctrl+Unknown"); ok {
		t.Error("unknown accepted")
	}
	combo := bkComposerHotkeyJSON(0x28, bkCarbonControl|bkCarbonOption)
	ck2, cm2, ok := bkBindingFromJSON(&combo)
	if !ok || ck2 != 0x28 || cm2 != bkCarbonControl|bkCarbonOption {
		t.Errorf("bindingFromJSON = %x %x %v", ck2, cm2, ok)
	}
	doubleTap, _ := bkParseJSON([]byte(`{"doubleTap":{"_0":"command"}}`))
	if _, _, ok := bkBindingFromJSON(&doubleTap); ok {
		t.Error("doubleTap accepted")
	}
	root, _ := bkParseJSON([]byte(`{"combo":{"_0":{"carbonKeyCode":96,"carbonModifiers":0}}}`))
	if _, _, ok := bkBindingFromJSON(&root); !ok || bkWindowsTextFromBinding(96, 0) != "F5" {
		t.Errorf("F5 binding failed")
	}
	if got := bkWindowsTextFromBinding(0x7A, 0); got != "F1" {
		t.Errorf("F1 = %q", got)
	}
}

func TestBackupSnippetMarkdown(t *testing.T) {
	s := bkSnippet{name: `Meeting "Notes"`, keyword: "!notes", text: "Line one\nLine two\tend"}
	md := bkSerializeSnippetMarkdown(s)
	if !strings.Contains(md, "name: \"Meeting \\\"Notes\\\"\"\n") || !strings.Contains(md, "keyword: \"!notes\"\n") {
		t.Errorf("markdown = %q", md)
	}
	ps, ok := bkParseSnippetMarkdown(md, "meeting-notes.md")
	if !ok || ps.snippet != s {
		t.Errorf("round trip = %+v %v", ps, ok)
	}
	ps, ok = bkParseSnippetMarkdown("plain body\nline 2", "hello-world.md")
	if !ok || ps.snippet.name != "Hello World" || ps.snippet.text != "plain body\nline 2" || ps.snippet.keyword != "" {
		t.Errorf("fallback = %+v", ps)
	}
	if _, ok := bkParseSnippetMarkdown("---\nname: \"Caf\\u00e9\"\n---\n", "x.md"); ok {
		t.Error("bad escape accepted")
	}
	if _, ok := bkParseSnippetMarkdown("---\nunknown: \"x\"\n---\n", "x.md"); ok {
		t.Error("unknown frontmatter accepted")
	}
	if _, ok := bkParseSnippetMarkdown("---\nname: \"A\"\nname: \"B\"\n---\n", "x.md"); ok {
		t.Error("duplicate key accepted")
	}
	ps, ok = bkParseSnippetMarkdown("---\nname: \"Caf\\nline\"\n---\nok", "x.md")
	if !ok || ps.snippet.name != "Caf\nline" || ps.snippet.text != "ok" {
		t.Errorf("escaped newline = %+v", ps)
	}
	ps, ok = bkParseSnippetMarkdown("---\nname: \"A\"\nkeyword: \"k\"\nenabled: false\nshow_confirmation: true\npinned: true\n---\nbody", "a.md")
	if !ok || ps.enabled || !ps.showsConfirmation || !ps.pinned || ps.snippet.text != "body" {
		t.Errorf("flags = %+v", ps)
	}
}

func bkTestModel(t *testing.T, t0 float64) (bkModel, map[string][]byte, string) {
	t.Helper()
	var m bkModel
	m.hotkey = "Ctrl+Shift+Space"
	m.clipboardHotkey = "Alt+Shift+V"
	m.clipboardHistory = false
	m.aliases = []bkAlias{{"aa", "Visual Studio Code"}, {"zz", "nanocast:clipboard"}}
	m.favorites = []string{"Visual Studio Code", "Calculator"}
	m.quicklinks = [][2]string{{"Search Google", "https://www.google.com/search?q={query}"}, {"Notes", `C:\Users\me\Notes`}}
	m.commands = []bkCommand{{"Silent", "notepad.exe {query}", "command:Silent"}, {"Say", "!cmd.exe /d /c echo {query}", "command:Say"}}
	m.hotkeys = [][2]string{{"Ctrl+Alt+G", "quicklink:Search Google"}, {"Ctrl+Alt+L", "nanocast:lock-screen"},
		{"Ctrl+Alt+S", "command:Say"}, {"Ctrl+Alt+T", "Windows Terminal"}, {"Ctrl+Alt+W", "nanocast:window-left-half"}}
	m.snippets = []bkSnippet{{"Café", "", "line1\nline2"}, {"Signature", "!sig", "Best,\nMe"}}
	m.notes = []bkNoteFile{{"Café.md", "note", 1700000005}, {"Hello.md", "# Hello\nworld\n", 1700000010}}
	m.ranking = map[string]bkRankVisit{
		"server:index":       {anchor: t0 + 1000, openedAt: t0, terms: []string{"term", "win"}},
		"nanocast:clipboard": {anchor: t0 + 2000, openedAt: t0 + 5},
	}
	png := bkTestPng(2, 3, "image-payload")
	hash := bkHashBytes(png)
	images := map[string][]byte{hash: png}
	m.images = images
	m.clips.entries = []bkClipEntry{
		{kind: bkClipText, text: "second\nline", copiedAt: t0 + 20},
		{kind: bkClipImage, hash: hash, width: 2, height: 3, bytes: uint32(len(png)), copiedAt: t0 + 15, pinnedAt: t0 + 40},
		{kind: bkClipText, text: "pinned first", copiedAt: t0 + 10, pinnedAt: t0 + 30},
		{kind: bkClipFiles, paths: []string{`C:\Temp\file.txt`}, copiedAt: t0 + 5},
	}
	return m, images, hash
}

func TestBackupModelRoundTrip(t *testing.T) {
	const t0 = 1700000000.0
	m, images, hash := bkTestModel(t, t0)
	exported := bkBundle{}
	var exp bkExportSummary
	if !bkBuildBundle(&m, "0.1.0", t0, exported, &exp) {
		t.Fatal("build failed")
	}
	for _, key := range []string{"manifest.json", "settings.json", "quicklinks.json", "custom-commands.json",
		"window-management.json", "clipboard/items.jsonl", "learning/ranking.json", "learning/emoji.json",
		"learning/calculator.json", "clipboard/images/" + hash + ".png", "snippets/café.md", "snippets/signature.md",
		"notes/Café.md", "notes/Hello.md"} {
		if _, ok := exported[key]; !ok {
			t.Errorf("missing export entry %q", key)
		}
	}
	if exp.manifest.format != 2 || exp.manifest.count("configuration") != 1 || exp.manifest.count("quicklinks") != 2 ||
		exp.manifest.count("customCommands") != 2 || exp.manifest.count("snippets") != 2 || exp.manifest.count("notes") != 2 ||
		exp.manifest.count("clipboard") != 4 || exp.manifest.count("learning") != 2 ||
		exp.missingImages != 0 || exp.skippedHotkeys != 0 {
		t.Errorf("export summary = %+v", exp)
	}
	clipLines := exported["clipboard/items.jsonl"].data
	if !strings.Contains(clipLines, `\n`) || strings.Count(clipLines, "\n") != 4 {
		t.Errorf("clipboard jsonl = %q", clipLines)
	}
	manifest, ok := bkParseJSON([]byte(exported["manifest.json"].data))
	if !ok || manifest.get("format").i() != 2 {
		t.Error("manifest parse")
	}
	var archive []byte
	if ok, msg := bkPackArchive(exported, &archive); !ok {
		t.Fatalf("pack: %s", msg)
	}
	unpacked := bkBundle{}
	if ok, msg := bkUnpackArchive(archive, unpacked); !ok {
		t.Fatalf("unpack: %s", msg)
	}
	var patch bkPatch
	var summary bkImportSummary
	var errText string
	if !bkParseBundle(unpacked, &patch, &summary, &errText) {
		t.Fatalf("parseBundle: %s", errText)
	}
	var restored bkModel
	bkApplyPatch(&restored, &patch, &summary, t0)
	if restored.hotkey != m.hotkey || restored.clipboardHotkey != m.clipboardHotkey || restored.clipboardHistory != m.clipboardHistory {
		t.Error("settings mismatch")
	}
	if len(restored.aliases) != len(m.aliases) || len(restored.favorites) != len(m.favorites) ||
		len(restored.quicklinks) != len(m.quicklinks) || len(restored.commands) != len(m.commands) {
		t.Error("list mismatch")
	}
	for i := range m.aliases {
		if restored.aliases[i] != m.aliases[i] {
			t.Errorf("alias %d mismatch", i)
		}
	}
	for i := range m.commands {
		if restored.commands[i].name != m.commands[i].name || restored.commands[i].line != m.commands[i].line ||
			restored.commands[i].id != m.commands[i].id {
			t.Errorf("command %d mismatch", i)
		}
	}
	hkByTarget := map[string]string{}
	for _, h := range restored.hotkeys {
		hkByTarget[h[1]] = h[0]
	}
	for _, h := range m.hotkeys {
		if hkByTarget[h[1]] != h[0] {
			t.Errorf("hotkey %v lost", h)
		}
	}
	if len(restored.snippets) != len(m.snippets) || len(restored.notes) != len(m.notes) {
		t.Error("snippets/notes count mismatch")
	}
	for i := range m.snippets {
		if restored.snippets[i] != m.snippets[i] {
			t.Errorf("snippet %d mismatch: %+v", i, restored.snippets[i])
		}
	}
	if len(restored.ranking) != len(m.ranking) {
		t.Error("ranking count mismatch")
	}
	if restored.ranking["server:index"].anchor != t0+1000 || restored.ranking["server:index"].openedAt != t0 {
		t.Errorf("ranking data mismatch: %+v", restored.ranking["server:index"])
	}
	if len(restored.clips.entries) != 4 {
		t.Fatalf("clips = %d", len(restored.clips.entries))
	}
	for i := 0; i < 4; i++ {
		e, o := restored.clips.entries[i], m.clips.entries[i]
		if e.kind != o.kind || e.text != o.text || e.hash != o.hash || e.copiedAt != o.copiedAt ||
			e.pinnedAt != o.pinnedAt || e.width != o.width || e.height != o.height {
			t.Errorf("clip %d mismatch: %+v vs %+v", i, e, o)
		}
		if e.kind == bkClipFiles && (len(e.paths) != 1 || e.paths[0] != o.paths[0]) {
			t.Errorf("clip paths mismatch")
		}
	}
	if !bytes.Equal(restored.images[hash], images[hash]) {
		t.Error("image mismatch")
	}
	if summary.clipboard != 4 || summary.snippets != 2 || summary.notes != 2 || summary.learning != 2 ||
		summary.quicklinks != 2 || summary.customCommands != 2 || summary.settingsFields != 1 ||
		summary.favorites != 2 || summary.aliases != 2 || summary.ignoredHotkeys != 0 ||
		summary.ignoredSettings != 0 || summary.ignoredWindowItems != 0 {
		t.Errorf("summary = %+v", summary)
	}

	var again bkImportSummary
	bkApplyPatch(&restored, &patch, &again, t0)
	if len(restored.snippets) != 2 || len(restored.notes) != 4 || len(restored.clips.entries) != 4 {
		t.Errorf("reapply counts: %d %d %d", len(restored.snippets), len(restored.notes), len(restored.clips.entries))
	}
	if again.clipboard != 0 || again.snippets != 0 || again.notes != 2 {
		t.Errorf("reapply summary = %+v", again)
	}
}

func TestBackupExportShape(t *testing.T) {
	const t0 = 1700000000.5
	const refEpoch = 978307200.0
	var m bkModel
	m.hotkey = "Ctrl+Shift+Space"
	m.clipboardHotkey = "Alt+Shift+V"
	m.clipboardHistory = false
	m.aliases = []bkAlias{{"vs", "Visual Studio Code"}}
	m.favorites = []string{"Calculator"}
	m.quicklinks = [][2]string{{"Search", "https://example.com/?q={query}"}}
	m.commands = []bkCommand{{"Say", "!cmd.exe /d /c echo {query}", "command:Say"}}
	m.hotkeys = [][2]string{{"Ctrl+Alt+G", "quicklink:Search"}, {"Ctrl+Alt+S", "command:Say"},
		{"Ctrl+Alt+L", "nanocast:lock-screen"}, {"Ctrl+Alt+W", "nanocast:window-left-half"}, {"Ctrl+Alt+T", "Windows Terminal"}}
	m.snippets = []bkSnippet{{"Meeting Notes", "!sig", "Line 1\nLine 2"}}
	m.notes = []bkNoteFile{{"Upper.MD", "upper note", 1700000000}, {"Hello.md", "# Hello", 1700000001}}
	m.ranking = map[string]bkRankVisit{"server:index": {anchor: t0 + 1000, openedAt: t0, terms: []string{"term"}}}
	png := bkTestPng(2, 3, "shape")
	hash := bkHashBytes(png)
	m.images = map[string][]byte{hash: png}
	m.clips.entries = []bkClipEntry{
		{kind: bkClipText, text: "one\ntwo", copiedAt: t0},
		{kind: bkClipImage, hash: hash, width: 2, height: 3, bytes: uint32(len(png)), copiedAt: t0 + 1, pinnedAt: t0 + 2},
		{kind: bkClipFiles, paths: []string{`C:\Temp\f.txt`}, copiedAt: t0 + 3},
	}
	b := bkBundle{}
	var sum bkExportSummary
	if !bkBuildBundle(&m, "0.1.1", t0, b, &sum) {
		t.Fatal("build")
	}
	manifest, ok := bkParseJSON([]byte(b["manifest.json"].data))
	if !ok || manifest.kind != bkJSONObject || len(manifest.obj) != 4 {
		t.Fatal("manifest shape")
	}
	if manifest.get("format").i() != 2 || manifest.get("appVersion").str != "0.1.1" {
		t.Error("manifest fields")
	}
	for _, key := range []string{"configuration", "clipboard", "snippets", "notes", "quicklinks", "customCommands",
		"windowManagement", "learning"} {
		if c := manifest.get("counts").get(key); c == nil || c.kind != bkJSONNumber {
			t.Errorf("missing count %q", key)
		}
	}
	if manifest.get("counts").get("notes").i() != 2 {
		t.Error("notes count")
	}
	ql, _ := bkParseJSON([]byte(b["quicklinks.json"].data))
	q := ql.get("quicklinks").arr[0]
	if created := q.get("createdAt"); created.kind != bkJSONNumber || math.Abs(created.num-(t0-refEpoch)) > 1e-6 {
		t.Errorf("createdAt = %+v", created)
	}
	if id := q.get("id").str; len(id) != 36 || strings.Count(id, "-") != 4 {
		t.Errorf("bad uuid %q", id)
	}
	if !strings.Contains(b["settings.json"].data, `"Windows Terminal"`) ||
		!strings.Contains(b["settings.json"].data, `"command:clipboard-history"`) ||
		!strings.Contains(b["settings.json"].data, `"lock-screen"`) ||
		!strings.Contains(b["settings.json"].data, `"left-half"`) {
		t.Error("hotkey maps missing in settings.json")
	}
	cc, _ := bkParseJSON([]byte(b["custom-commands.json"].data))
	cmd := cc.get("customCommands").arr[0]
	if cmd.get("command").str != "cmd.exe /d /c echo {query}" || !cmd.get("showsOutput").bval() {
		t.Error("custom command shape")
	}
	if !strings.Contains(b["snippets/meeting-notes.md"].data, `name: "Meeting Notes"`) ||
		!strings.Contains(b["snippets/meeting-notes.md"].data, "Line 1\nLine 2") {
		t.Error("snippet markdown")
	}
	if _, ok := b["notes/Upper.md"]; !ok {
		t.Error("Upper.MD not lowercased to Upper.md")
	}
	if _, ok := b["notes/Upper.MD"]; ok {
		t.Error("Upper.MD should not exist")
	}
	if strings.Count(b["clipboard/items.jsonl"].data, "\n") != 3 {
		t.Error("clip lines count")
	}
	if !strings.Contains(b["clipboard/items.jsonl"].data, `"one\ntwo"`) {
		t.Error("clip text newline escaping")
	}
	rk, _ := bkParseJSON([]byte(b["learning/ranking.json"].data))
	if rk.get("server:index").get("searchTerms").arr[0].str != "term" {
		t.Error("ranking shape")
	}
}

func TestBackupUpstreamFixture(t *testing.T) {
	b := bkBundle{}
	b["manifest.json"] = bkBundleFile{data: "{\n  \"appVersion\": \"1.2.3\",\n  \"counts\": {\n    \"clipboard\": 2,\n    \"configuration\": 1,\n" +
		"    \"customCommands\": 1,\n    \"learning\": 1,\n    \"notes\": 1,\n    \"quicklinks\": 1,\n" +
		"    \"snippets\": 1,\n    \"windowManagement\": 0\n  },\n  \"createdAt\": \"2023-11-14T22:13:20Z\",\n" +
		"  \"format\": 2,\n  \"futureField\": true\n}\n"}
	b["settings.json"] = bkBundleFile{data: "{\n  \"favoriteApps\": [\"com.apple.Safari\", \"Calculator\"],\n" +
		"  \"hiddenLauncherItems\": [],\n  \"hiddenLauncherKinds\": [],\n" +
		"  \"hotkeys\": {\n    \"apps\": {\"com.apple.Safari\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 1, " +
		"\"carbonModifiers\": 4096}}}},\n" +
		"    \"commands\": {\"command:search-files\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 34, " +
		"\"carbonModifiers\": 2048}}}},\n" +
		"    \"systemActions\": {\"lock-screen\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 40, " +
		"\"carbonModifiers\": 4096}}}},\n" +
		"    \"togglePalette\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 49, \"carbonModifiers\": 6144}}}\n  },\n" +
		"  \"launcherAliases\": {\"vs\": \"com.apple.Safari\"},\n  \"pinnedEmoji\": [],\n" +
		"  \"settings\": {\"clipboardEnabled\": true, \"launchAtLogin\": false, \"appearance\": \"dark\"}\n}\n"}
	const quickID = "11111111-2222-3333-8444-555555555555"
	b["quicklinks.json"] = bkBundleFile{data: "{\n  \"hotkeys\": {\"quicklinks\": {\"" + quickID + "\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 3, " +
		"\"carbonModifiers\": 4096}}}}},\n" +
		"  \"quicklinks\": [{\"createdAt\": 694321445, \"id\": \"" + quickID + "\", " +
		"\"isEnabled\": true, \"link\": \"https://example.com/?q={query}\", \"name\": \"Example\", " +
		"\"pinnedAt\": 694321445, \"showsInRootSearch\": true, \"futureField\": {\"x\": 1}}]\n}\n"}
	const cmdID = "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee"
	b["custom-commands.json"] = bkBundleFile{data: "{\n  \"customCommands\": [{\"arguments\": [], \"command\": \"echo hi\", \"id\": \"" + cmdID + "\", " +
		"\"isEnabled\": true, \"loadsShellEnvironment\": false, \"name\": \"Hi\", \"requiresConfirmation\": " +
		"false, \"showsConfirmation\": false, \"showsInRootSearch\": true, \"showsOutput\": true, " +
		"\"futureField\": 7}],\n" +
		"  \"hotkeys\": {\"customCommands\": {\"" + cmdID + "\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 17, " +
		"\"carbonModifiers\": 4096}}}}}" + "\n}\n"}
	b["window-management.json"] = bkBundleFile{data: "{\"customWindowSizes\":[],\"hotkeys\":{},\"windowLayouts\":[],\"windowRooms\":[]}"}
	png := bkTestPng(5, 7, "mac-image")
	b["clipboard/images/abc.png"] = bkBundleFile{data: string(png)}
	b["clipboard/items.jsonl"] = bkBundleFile{data: "{\"createdAt\":\"2023-11-14T22:13:20Z\",\"kind\":\"text\",\"sourceBundleID\":\"com.apple.Safari\"," +
		"\"text\":\"one\\ntwo\"}\n" +
		"{\"createdAt\":\"2023-11-14T22:13:30Z\",\"imageName\":\"abc.png\",\"kind\":\"image\"," +
		"\"pinnedAt\":\"2023-11-14T22:14:00Z\"}\n"}
	b["snippets/signature.md"] = bkBundleFile{data: "---\nname: \"Signature\"\nkeyword: \"!sig\"\nenabled: true\nshow_confirmation: false\n---\nBest,\nMe"}
	b["notes/Hello.md"] = bkBundleFile{data: "# Hello\nbody", mtime: 1700000000}
	b["learning/ranking.json"] = bkBundleFile{data: "{\n  \"server:index\": {\n    \"anchor\": \"2023-11-15T00:00:00Z\",\n    \"openedAt\": " +
		"\"2023-11-14T22:13:20Z\",\n    \"searchTerms\": [\"term\"],\n    \"futureField\": true\n  }\n}\n"}
	b["learning/emoji.json"] = bkBundleFile{data: "[]"}
	b["learning/calculator.json"] = bkBundleFile{data: "[]"}
	var raw []byte
	if ok, msg := bkPackArchive(b, &raw); !ok {
		t.Fatal(msg)
	}
	out := bkBundle{}
	if ok, msg := bkUnpackArchive(raw, out); !ok {
		t.Fatal(msg)
	}
	var patch bkPatch
	var summary bkImportSummary
	var errText string
	if !bkParseBundle(out, &patch, &summary, &errText) {
		t.Fatal(errText)
	}
	var m bkModel
	bkApplyPatch(&m, &patch, &summary, 1700000000)
	if !m.clipboardHistory || len(m.aliases) != 1 || m.aliases[0].name != "vs" ||
		m.aliases[0].target != "com.apple.Safari" {
		t.Errorf("settings patch: %+v", m)
	}
	if len(m.favorites) != 2 || m.favorites[0] != "com.apple.Safari" || m.favorites[1] != "Calculator" {
		t.Errorf("favorites = %v", m.favorites)
	}
	if len(m.quicklinks) != 1 || m.quicklinks[0] != [2]string{"Example", "https://example.com/?q={query}"} {
		t.Errorf("quicklinks = %v", m.quicklinks)
	}
	if len(m.commands) != 1 || m.commands[0].name != "Hi" || m.commands[0].line != "!echo hi" {
		t.Errorf("commands = %v", m.commands)
	}
	if m.hotkey != "Ctrl+Alt+Space" || m.clipboardHotkey != "" {
		t.Errorf("hotkeys = %q %q", m.hotkey, m.clipboardHotkey)
	}
	wantHK := map[string]string{
		"Ctrl+S": "com.apple.Safari", "Alt+I": "nanocast:files", "Ctrl+K": "nanocast:lock-screen",
		"Ctrl+F": "quicklink:Example", "Ctrl+T": "command:Hi",
	}
	if len(m.hotkeys) != 5 {
		t.Errorf("hotkeys = %v", m.hotkeys)
	}
	for _, hk := range m.hotkeys {
		if wantHK[hk[0]] != hk[1] {
			t.Errorf("unexpected hotkey %v", hk)
		}
	}
	if len(m.snippets) != 1 || m.snippets[0].name != "Signature" || m.snippets[0].text != "Best,\nMe" {
		t.Errorf("snippets = %+v", m.snippets)
	}
	if len(m.notes) != 1 || m.notes[0].name != "Hello.md" || m.notes[0].data != "# Hello\nbody" {
		t.Errorf("notes = %+v", m.notes)
	}
	if len(m.clips.entries) != 2 || m.clips.entries[0].kind != bkClipImage || m.clips.entries[0].width != 5 ||
		m.clips.entries[0].height != 7 || m.clips.entries[0].pinnedAt != 1700000040 ||
		m.clips.entries[1].kind != bkClipText || m.clips.entries[1].text != "one\ntwo" ||
		m.clips.entries[1].copiedAt != 1700000000 {
		t.Errorf("clips = %+v", m.clips.entries)
	}
	if len(m.ranking) != 1 || m.ranking["server:index"].terms[0] != "term" {
		t.Errorf("ranking = %+v", m.ranking)
	}
	if summary.ignoredSettings != 2 {
		t.Errorf("ignoredSettings = %d, want 2", summary.ignoredSettings)
	}

	// Manifest version mismatch is rejected with a descriptive error.
	bad := bkBundle{"manifest.json": {data: `{"format":1,"appVersion":"1","createdAt":"2023-01-01T00:00:00Z","counts":{}}`}}
	if bkParseBundle(bad, &patch, &summary, &errText) || !strings.Contains(errText, "format 1") || !strings.Contains(errText, "expected 2") {
		t.Errorf("format mismatch: %v %q", false, errText)
	}
	if bkParseBundle(bkBundle{}, &patch, &summary, &errText) || errText == "" {
		t.Error("empty bundle accepted")
	}
}

func TestBackupSettingsIniEditing(t *testing.T) {
	original := "; top comment\r\n[General]\r\n; keep this comment\r\nhotkey=Alt+Space\r\nclipboardHistory=off\r\n" +
		"other=keep\r\n\r\n[Aliases]\r\n; alias comment\r\naa=old\r\n\r\n[Favorites]\r\n1=Old\r\n\r\n" +
		"[Quicklinks]\r\nOld=https://old\r\n\r\n[Commands]\r\nOld=old.exe\r\n\r\n[Hotkeys]\r\n" +
		"Ctrl+Alt+T=Windows Terminal\r\n\r\n[Other]\r\nx=y\r\n"
	var patch bkPatch
	bTrue := true
	patch.clipboardHistory = &bTrue
	hk := "Ctrl+Shift+Space"
	patch.hotkey = &hk
	ch := "Alt+Shift+V"
	patch.clipboardHotkey = &ch
	aliases := []bkAlias{{"vs", "Visual Studio Code"}}
	patch.aliases = &aliases
	favs := []string{"Calculator", "Notepad"}
	patch.favorites = &favs
	ql := [][2]string{{"Google", "https://google.com"}}
	patch.quicklinks = &ql
	cmds := []bkCommand{{"Say", "!cmd.exe /c echo hi", "command:Say"}}
	patch.commands = &cmds
	lines := [][2]string{{"Ctrl+Alt+T", "Windows Terminal"}, {"Ctrl+Alt+C", "nanocast:clipboard"}}
	patch.hotkeyLines = &lines
	updated := bkApplySettingsIniText(original, &patch)
	for _, want := range []string{
		"; top comment\r\n", "; keep this comment\r\n", "hotkey=Ctrl+Shift+Space\r\n", "clipboardHistory=on\r\n",
		"clipboardHotkey=Alt+Shift+V\r\n", "other=keep\r\n", "vs=Visual Studio Code\r\n", "; alias comment\r\n",
		"1=Calculator\r\n2=Notepad\r\n", "Google=https://google.com\r\n", "Say=!cmd.exe /c echo hi\r\n",
		"[Hotkeys]\r\nCtrl+Alt+T=Windows Terminal\r\nCtrl+Alt+C=nanocast:clipboard\r\n", "[Other]\r\nx=y\r\n",
	} {
		if !strings.Contains(updated, want) {
			t.Errorf("updated missing %q\n%s", want, updated)
		}
	}
	if strings.Contains(updated, "aa=old") || strings.Contains(updated, "Old=https://old") || strings.Contains(updated, "Old=old.exe") {
		t.Errorf("old entries kept:\n%s", updated)
	}
	if bkIniValue(updated, "General", "hotkey") != "Ctrl+Shift+Space" {
		t.Error("iniValue")
	}
}

func TestBackupDiskRoundTrip(t *testing.T) {
	requireWindowsDPAPI(t)
	dir := t.TempDir()
	settingsText := "; keep this comment\r\n[General]\r\nhotkey=Ctrl+Shift+Space\r\nclipboardHotkey=Alt+Shift+V\r\n" +
		"clipboardHistory=off\r\n\r\n[Aliases]\r\nvs=Visual Studio Code\r\n\r\n[Favorites]\r\n1=Calculator\r\n\r\n" +
		"[Quicklinks]\r\nSearch=https://example.com/?q={query}\r\n\r\n[Commands]\r\nSay=!cmd.exe /d /c echo {query}\r\n\r\n" +
		"[Hotkeys]\r\nCtrl+Alt+T=Windows Terminal\r\nCtrl+Alt+G=quicklink:Search\r\n"
	if !bkWriteTextAtomic(filepath.Join(dir, "settings.ini"), settingsText, false) {
		t.Fatal("write settings")
	}
	snippetsIni := "[Signature]\r\nkeyword=!sig\r\n---\r\nBest,\r\nMe\r\n===\r\n\r\n[Hi]\r\n---\r\nHello\r\n===\r\n"
	if !bkWriteTextAtomic(filepath.Join(dir, "snippets.ini"), snippetsIni, false) {
		t.Fatal("write snippets")
	}
	const now = 1700000000.0
	visits := map[string]bkRankVisit{"server:index": {anchor: now + 1000, openedAt: now, terms: []string{"term"}}}
	if !bkRankingSave(visits, filepath.Join(dir, "launcher-ranking.tsv")) {
		t.Fatal("save ranking")
	}
	png := bkTestPng(4, 5, "disk-image")
	hash := bkHashBytes(png)
	clips := &bkClipHistory{dir: filepath.Join(dir, "clips")}
	clips.entries = append(clips.entries,
		bkClipEntry{kind: bkClipText, text: "clip text", copiedAt: now + 2, pinnedAt: now + 3},
		bkClipEntry{kind: bkClipImage, hash: hash, width: 4, height: 5, bytes: uint32(len(png)), copiedAt: now + 1})
	if !bkClipWriteImage(filepath.Join(dir, "clips"), hash, png) {
		t.Fatal("write image")
	}
	if !bkClipSave(clips, filepath.Join(dir, "clipboard.bin")) {
		t.Fatal("save clips")
	}
	if err := os.MkdirAll(filepath.Join(dir, "notes"), 0o755); err != nil {
		t.Fatal(err)
	}
	if !bkWriteTextAtomic(filepath.Join(dir, "notes", "Hello.md"), "# Hello\r\nbody", false) {
		t.Fatal("write note")
	}

	var errText string
	var gathered bkModel
	if !bkGatherFromDisk(dir, now, true, &gathered, &errText) {
		t.Fatal(errText)
	}
	if gathered.hotkey != "Ctrl+Shift+Space" || gathered.clipboardHistory ||
		len(gathered.aliases) != 1 || len(gathered.quicklinks) != 1 || len(gathered.commands) != 1 ||
		len(gathered.hotkeys) != 2 || len(gathered.snippets) != 2 || len(gathered.notes) != 1 ||
		len(gathered.clips.entries) != 2 || !bytes.Equal(gathered.images[hash], png) || len(gathered.ranking) != 1 {
		t.Errorf("gathered mismatch: %+v", gathered)
	}
	backupFile := filepath.Join(dir, "out.tinycast")
	var exported bkExportSummary
	if !bkExportToFile(dir, backupFile, now, &exported, &errText) {
		t.Fatal(errText)
	}
	if exported.manifest.count("clipboard") != 2 || exported.manifest.count("snippets") != 2 ||
		exported.manifest.count("notes") != 1 || exported.manifest.count("learning") != 1 ||
		exported.manifest.count("quicklinks") != 1 || exported.manifest.count("customCommands") != 1 {
		t.Errorf("export counts = %+v", exported.manifest.counts)
	}

	// Modify live data before restore.
	modified := strings.Replace(settingsText, "Ctrl+Shift+Space", "Ctrl+Alt+Space", 1)
	if !bkWriteTextAtomic(filepath.Join(dir, "settings.ini"), modified, false) {
		t.Fatal("modify settings")
	}
	if !bkRankingSave(map[string]bkRankVisit{"wrong": {anchor: now + 5000, openedAt: now}}, filepath.Join(dir, "launcher-ranking.tsv")) {
		t.Fatal("modify ranking")
	}
	if !bkWriteTextAtomic(filepath.Join(dir, "snippets.ini"), "[Existing]\r\n---\r\nOld\r\n===\r\n", false) {
		t.Fatal("modify snippets")
	}
	_ = os.Remove(filepath.Join(dir, "notes", "Hello.md"))
	if !bkWriteTextAtomic(filepath.Join(dir, "notes", "Existing.md"), "existing note", false) {
		t.Fatal("modify notes")
	}
	existingClips := &bkClipHistory{dir: filepath.Join(dir, "clips")}
	existingClips.entries = append(existingClips.entries, bkClipEntry{kind: bkClipText, text: "existing clip", copiedAt: now + 100})
	if !bkClipSave(existingClips, filepath.Join(dir, "clipboard.bin")) {
		t.Fatal("modify clips")
	}

	var prepared bkPreparedRestore
	if !bkPrepareRestoreFile(backupFile, &prepared, &errText) {
		t.Fatal(errText)
	}
	if prepared.manifest.count("clipboard") != 2 || len(prepared.patch.notes) != 1 {
		t.Error("prepared mismatch")
	}
	var summary bkImportSummary
	var backupDir string
	if !bkApplyRestoreDisk(dir, &prepared, &summary, now, &backupDir, &errText) {
		t.Fatal(errText)
	}
	for _, p := range []string{
		filepath.Join(backupDir, "settings.ini"),
		filepath.Join(backupDir, "snippets.ini"),
		filepath.Join(backupDir, "notes", "Existing.md"),
		filepath.Join(backupDir, "clips", hash+".bin"),
	} {
		if !bkFileExists(p) {
			t.Errorf("backup file missing: %s", p)
		}
	}
	var restored bkModel
	if !bkGatherFromDisk(dir, now, true, &restored, &errText) {
		t.Fatal(errText)
	}
	if restored.hotkey != "Ctrl+Shift+Space" || restored.clipboardHotkey != "Alt+Shift+V" || restored.clipboardHistory {
		t.Errorf("restored settings: %+v", restored)
	}
	if len(restored.aliases) != 1 || len(restored.favorites) != 1 || len(restored.quicklinks) != 1 ||
		len(restored.commands) != 1 || len(restored.hotkeys) != 2 {
		t.Errorf("restored lists: %+v", restored)
	}
	if len(restored.snippets) != 3 || len(restored.notes) != 2 {
		t.Errorf("restored snippets/notes: %d %d", len(restored.snippets), len(restored.notes))
	}
	if len(restored.clips.entries) != 3 {
		t.Errorf("restored clips = %d", len(restored.clips.entries))
	}
	if len(restored.images) != 1 || !bytes.Equal(restored.images[hash], png) {
		t.Error("restored images")
	}
	if len(restored.ranking) != 1 || restored.ranking["server:index"].anchor == 0 {
		t.Errorf("restored ranking = %+v", restored.ranking)
	}
	settingsBytes, _ := os.ReadFile(filepath.Join(dir, "settings.ini"))
	settingsDecoded := bkDecodeText(settingsBytes)
	if !strings.Contains(settingsDecoded, "; keep this comment") || bkIniValue(settingsDecoded, "General", "hotkey") != "Ctrl+Shift+Space" {
		t.Errorf("restored settings text:\n%s", settingsDecoded)
	}
	if summary.hotkeys != 4 || summary.clipboard != 2 || summary.snippets != 2 || summary.notes != 1 || summary.learning != 1 {
		t.Errorf("summary = %+v", summary)
	}
	if !strings.Contains(bkRestoreSummaryText(&summary), "Applied") {
		t.Error("summary text")
	}
}

func TestReloadImportedDataPicksUpRewrittenFiles(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	if err := os.WriteFile(filepath.Join(l.configDir, "settings.ini"), []byte("[Quicklinks]\nYak Wiki=https://example.com/{query}\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l.reloadImportedData()
	l.query.Set("yak wiki")
	if !slices.Contains(titleList(l.filterResults()), "Yak Wiki") {
		t.Errorf("restored quicklink missing: %v", titleList(l.filterResults()))
	}
}
